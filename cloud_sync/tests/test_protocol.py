from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import time
import unittest
from unittest.mock import patch
from uuid import uuid4

from fastapi.testclient import TestClient
import jwt
from psycopg.conninfo import conninfo_to_dict

from cloud_sync.api import create_app
from cloud_sync.auth import SupabaseAuth
from cloud_sync.store import MAX_BYTES

FIXTURES = Path(__file__).resolve().parents[2] / "tests" / "fixtures"
ORIGIN = "https://abcdefghijklmnopqrst.supabase.co"
ISSUER = ORIGIN + "/auth/v1"
TEST_SECRET = "local-protocol-test-only-signing-secret"
DSN = os.getenv("LINGYA_TEST_DATABASE_URL")


def token(owner, **extra):
    claims = {"sub": str(owner), "role": "authenticated", "aud": "authenticated",
              "iss": ISSUER, "iat": int(time.time()), "exp": int(time.time()) + 120}
    claims.update(extra)
    return jwt.encode(claims, TEST_SECRET, algorithm="HS256")


class AuthTests(unittest.TestCase):
    def test_verify_asymmetric_token_without_external_request(self):
        from cryptography.hazmat.primitives.asymmetric import ec
        from fastapi import HTTPException, Request

        owner = uuid4()
        private_key = ec.generate_private_key(ec.SECP256R1())
        claims = jwt.decode(token(owner), TEST_SECRET, algorithms=["HS256"],
                            audience="authenticated", issuer=ISSUER)
        encoded = jwt.encode(claims, private_key, algorithm="ES256", headers={"kid": "local"})
        auth = SupabaseAuth(ORIGIN, "authenticated")

        def request(value):
            return Request({"type": "http", "headers": [(b"authorization", b"Bearer " + value.encode())]})

        class Key:
            key = private_key.public_key()

        with patch.object(auth.keys, "get_signing_key_from_jwt", return_value=Key()):
            self.assertEqual(auth(request(encoded)), owner)
            other = ec.generate_private_key(ec.SECP256R1())
            wrong_signature = jwt.encode(claims, other, algorithm="ES256", headers={"kid": "local"})
            with self.assertRaises(HTTPException) as caught:
                auth(request(wrong_signature))
            self.assertEqual(caught.exception.status_code, 401)


@unittest.skipUnless(DSN, "需要独立的本机 PostgreSQL 测试库")
class SyncProtocolTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        connection = conninfo_to_dict(DSN)
        if connection.get("host") not in ("127.0.0.1", "::1", "localhost") or (
            connection.get("dbname") != "lingya_sync_test"
        ):
            raise RuntimeError("数据库测试仅允许本机的 lingya_sync_test 隔离库")
        cls.env = patch.dict(os.environ, {
            "DATABASE_URL": DSN, "DATABASE_URL_FILE": "",
            "SUPABASE_URL": ORIGIN, "SUPABASE_AUDIENCE": "authenticated",
            "SUPABASE_JWT_SECRET": TEST_SECRET, "VERSION_LIMIT": "4",
            "OWNER_BYTES_LIMIT": str(MAX_BYTES),
        })
        cls.env.start()
        cls.addClassCleanup(cls.env.stop)
        cls.client = TestClient(create_app())
        cls.client.__enter__()
        cls.addClassCleanup(cls.client.__exit__, None, None, None)
        cls.original = (FIXTURES / "minimal.lingya").read_bytes()
        cls.older_compat = (FIXTURES / "long-chinese.lingya").read_bytes()

    def setUp(self):
        self.owner = uuid4()
        self.other = uuid4()
        self.auth = {"Authorization": "Bearer " + token(self.owner)}
        self.other_auth = {"Authorization": "Bearer " + token(self.other)}
        self.path = f"/v1/projects/{uuid4()}"
        self.create_headers = dict(self.auth, **{"If-None-Match": "*",
                                                  "Idempotency-Key": str(uuid4())})

    def update_headers(self, base, operation=None):
        return dict(self.auth, **{"If-Match": base, "Idempotency-Key": str(operation or uuid4())})

    def create(self):
        reply = self.client.put(self.path, content=self.original, headers=self.create_headers)
        self.assertEqual(reply.status_code, 201, reply.text)
        return reply

    def test_auth_validation_and_owner_isolation(self):
        self.assertEqual(self.client.get("/health").status_code, 200)
        self.assertEqual(self.client.get("/v1/projects").status_code, 401)
        for changes in ({"iss": "https://invalid.example"}, {"aud": "unrelated"},
                        {"exp": 1}, {"role": "anon"}):
            header = {"Authorization": "Bearer " + token(self.owner, **changes)}
            self.assertEqual(self.client.get("/v1/projects", headers=header).status_code, 401)
        first = self.create()
        self.assertEqual(self.client.get("/v1/projects?limit=1", headers=self.other_auth)
                         .json()["items"], [])
        for suffix in ("", "/versions", "/versions/1"):
            self.assertEqual(self.client.get(self.path + suffix, headers=self.other_auth).status_code, 404)
        self.assertEqual(self.client.post(
            self.path + "/restore", json={"revision": 1},
            headers=dict(self.other_auth, **{"If-Match": first.headers["ETag"],
                                             "Idempotency-Key": str(uuid4())})).status_code, 404)

    def test_byte_upload_replay_two_devices_and_version_history(self):
        start = self.create()
        initial_tag = start.headers["ETag"]
        restored = self.client.put(self.path, content=self.original, headers=self.create_headers)
        self.assertEqual((restored.status_code, restored.headers["ETag"]), (201, initial_tag))
        self.assertEqual(self.client.put(self.path, content=self.older_compat,
                                        headers=self.create_headers).status_code, 409)
        alternatives = [self.older_compat, self.original + b"\n"]
        updates = [self.update_headers(initial_tag), self.update_headers(initial_tag)]
        with ThreadPoolExecutor(max_workers=2) as workers:
            replies = list(workers.map(
                lambda args: self.client.put(self.path, content=args[0], headers=args[1]),
                zip(alternatives, updates)))
        self.assertEqual(sorted(reply.status_code for reply in replies), [200, 412])
        winner = next(i for i, reply in enumerate(replies) if reply.status_code == 200)
        finished = replies[winner]
        resent = self.client.put(self.path, content=alternatives[winner], headers=updates[winner])
        self.assertEqual(resent.json(), finished.json())
        current = self.client.get(self.path, headers=self.auth)
        self.assertEqual(current.status_code, 200)
        self.assertEqual(current.content, alternatives[winner])
        self.assertEqual(current.headers["X-Content-SHA256"], sha256(current.content).hexdigest())
        self.assertEqual(self.client.get(
            self.path, headers=dict(self.auth, **{"If-None-Match": current.headers["ETag"]})).status_code, 304)
        history = self.client.get(self.path + "/versions?limit=1", headers=self.auth).json()
        self.assertEqual(history["items"][0]["revision"], 2)
        self.assertEqual(history["next_offset"], 1)
        self.assertEqual(self.client.get(self.path + "/versions/1", headers=self.auth).content,
                         self.original)
        restored = self.client.post(self.path + "/restore", json={"revision": 1},
                                    headers=self.update_headers(current.headers["ETag"]))
        self.assertEqual(restored.status_code, 200, restored.text)
        self.assertEqual(restored.json()["revision"], 3)
        self.assertEqual(self.client.get(self.path, headers=self.auth).content, self.original)

    def test_delete_tombstone_and_restore(self):
        initial = self.create().headers["ETag"]
        delete_headers = self.update_headers(initial)
        deleted = self.client.delete(self.path, headers=delete_headers)
        self.assertEqual(deleted.status_code, 204)
        self.assertEqual(self.client.delete(self.path, headers=delete_headers).headers["ETag"],
                         deleted.headers["ETag"])
        self.assertEqual(self.client.get(self.path, headers=self.auth).status_code, 404)
        self.assertEqual(self.client.put(self.path, content=self.original,
                                        headers=self.update_headers(initial)).status_code, 412)
        metadata = self.client.get("/v1/projects", headers=self.auth).json()["items"][0]
        self.assertTrue(metadata["deleted_at"])
        self.assertEqual(self.client.get(self.path + "/versions/1", headers=self.auth).content,
                         self.original)
        restored = self.client.post(self.path + "/restore", json={"revision": 1},
                                    headers=self.update_headers(metadata["etag"]))
        self.assertEqual(restored.status_code, 200)
        self.assertEqual(self.client.get(self.path, headers=self.auth).content, self.original)

    def test_rejects_invalid_and_measures_actual_size(self):
        bad = (FIXTURES / "bad-unknown-field.lingya").read_bytes()
        self.assertEqual(self.client.put(self.path, content=bad, headers=self.create_headers).status_code, 422)
        headers = dict(self.create_headers, **{"Content-Length": "2"})
        oversized = self.client.put(self.path, content=b" " * (MAX_BYTES + 1), headers=headers)
        self.assertEqual(oversized.status_code, 413)
        self.assertEqual(self.client.get("/v1/projects", headers=self.auth).json()["items"], [])

    def test_retention_and_replay_of_removed_version(self):
        first = self.create()
        head = first.headers["ETag"]
        for step in range(1, 6):
            project = json.loads(self.original)
            project["title"] = f"Version {step}"
            reply = self.client.put(self.path, content=json.dumps(project).encode(),
                                    headers=self.update_headers(head))
            self.assertEqual(reply.status_code, 200, reply.text)
            head = reply.headers["ETag"]
        rows = self.client.get(self.path + "/versions", headers=self.auth).json()["items"]
        self.assertEqual([row["revision"] for row in rows], [6, 5, 4, 3])
        self.assertEqual(self.client.get(self.path + "/versions/1", headers=self.auth).status_code, 404)
        replayed = self.client.put(self.path, content=self.original, headers=self.create_headers)
        self.assertEqual(replayed.headers["ETag"], first.headers["ETag"])

    def test_account_byte_quota_rolls_back_the_entire_update(self):
        sample = self.original.ljust(4 * 1024 * 1024, b" ")
        first = self.client.put(self.path, content=sample, headers=self.create_headers)
        self.assertEqual(first.status_code, 201, first.text)
        second = self.client.put(self.path, content=sample,
                                 headers=self.update_headers(first.headers["ETag"]))
        self.assertEqual(second.status_code, 200, second.text)
        full = self.client.put(self.path, content=sample,
                               headers=self.update_headers(second.headers["ETag"]))
        self.assertEqual(full.status_code, 413)
        versions = self.client.get(self.path + "/versions", headers=self.auth).json()["items"]
        self.assertEqual([row["revision"] for row in versions], [2, 1])
        self.assertEqual(self.client.get(self.path, headers=self.auth).headers["ETag"],
                         second.headers["ETag"])

    def test_purge_requires_owner_and_tombstone_and_releases_quota(self):
        sample = self.original.ljust(4 * 1024 * 1024, b" ")
        created = self.client.put(self.path, content=sample, headers=self.create_headers)
        self.assertEqual(created.status_code, 201, created.text)
        updated = self.client.put(self.path, content=sample,
                                  headers=self.update_headers(created.headers["ETag"]))
        self.assertEqual(updated.status_code, 200, updated.text)
        purge_route = self.path + "/trash"
        self.assertEqual(self.client.delete(purge_route, headers=self.update_headers(
            updated.headers["ETag"])).status_code, 409)
        deleted = self.client.delete(self.path, headers=self.update_headers(updated.headers["ETag"]))
        self.assertEqual(deleted.status_code, 204, deleted.text)
        new_path = f"/v1/projects/{uuid4()}"
        new_headers = dict(self.auth, **{"If-None-Match": "*", "Idempotency-Key": str(uuid4())})
        full = self.client.put(new_path, content=sample, headers=new_headers)
        self.assertEqual(full.status_code, 413)
        self.assertEqual(full.headers["X-Lingya-Error"], "quota-exceeded")
        before = self.client.get("/v1/projects", headers=self.auth).json()["items"][0]
        self.assertEqual(before["stored_bytes"], len(sample) * 2)
        self.assertEqual(self.client.delete(purge_route, headers=self.update_headers(
            updated.headers["ETag"])).status_code, 412)
        purge_headers = self.update_headers(deleted.headers["ETag"])
        self.assertEqual(self.client.delete(purge_route, headers=dict(
            purge_headers, **self.other_auth)).status_code, 404)
        purged = self.client.delete(purge_route, headers=purge_headers)
        self.assertEqual(purged.status_code, 204, purged.text)
        self.assertEqual(self.client.delete(purge_route, headers=purge_headers).headers["ETag"],
                         purged.headers["ETag"])
        metadata = self.client.get("/v1/projects", headers=self.auth).json()["items"][0]
        self.assertEqual(metadata["stored_bytes"], 0)
        self.assertTrue(metadata["purged_at"])
        self.assertEqual(self.client.get(self.path + "/versions/1", headers=self.auth).status_code, 404)
        self.assertEqual(self.client.put(new_path, content=sample, headers=new_headers).status_code, 201)
        self.assertEqual(self.client.put(self.path, content=sample,
            headers=dict(self.create_headers, **{"Idempotency-Key": str(uuid4())})).status_code, 412)
