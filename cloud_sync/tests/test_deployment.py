import json
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from cloud_sync import check_deployment as deployment


DIGEST = "sha256:" + "a" * 64
IMAGE = "example.local/lingya@" + DIGEST


def base_model():
    return {
        "services": {
            "postgres": {
                "image": IMAGE, "restart": "no", "networks": {"database": None},
                "volumes": [
                    {"type": "bind", "source": "/test/pg", "target": "/var/lib/postgresql/data", "bind": {}},
                    {"type": "bind", "source": "/test/.proof", "target": "/run/lingya-db-mount-proof",
                     "read_only": True, "bind": {}},
                ],
            },
            "sync-api": {"image": IMAGE},
            "migrate": {"image": IMAGE},
        },
        "networks": {"database": {"internal": True}},
    }


class DeploymentTests(unittest.TestCase):
    def test_final_caddy_binding_matches_the_explicitly_allowed_address(self):
        model = base_model()
        port = {"host_ip": "127.0.0.1", "target": 443, "published": "443", "protocol": "tcp"}
        model["services"]["caddy"] = {"image": IMAGE, "ports": [port]}
        deployment.validate(model, "127.0.0.1")
        port["host_ip"] = "0.0.0.0"
        with self.assertRaisesRegex(ValueError, r"127\.0\.0\.1"):
            deployment.validate(model, "127.0.0.1")
        deployment.validate(model, "0.0.0.0")
        model["services"]["caddy"]["image"] = "caddy:2.10.2"
        with self.assertRaisesRegex(ValueError, "caddy.*摘要"):
            deployment.validate(model, "0.0.0.0")

    def test_rejects_published_database_and_dependency_restart_paths(self):
        for service, overrides in (
            ("postgres", {"ports": [{"target": 5432}]}),
            ("postgres", {"network_mode": "host"}),
            ("postgres", {"restart": "unless-stopped"}),
            ("sync-api", {"depends_on": {"postgres": {}}}),
            ("migrate", {"depends_on": {"postgres": {}}}),
        ):
            with self.subTest(service=service, overrides=overrides):
                model = base_model()
                model["services"][service].update(overrides)
                with self.assertRaises(ValueError):
                    deployment.validate(model, None)

    def test_refuses_to_start_when_the_local_image_digest_differs(self):
        output = [json.dumps(base_model()), json.dumps([{"RepoDigests": ["test@sha256:" + "b" * 64]}])]
        with patch.object(subprocess, "check_output", side_effect=output), patch.object(subprocess, "run") as run:
            with self.assertRaisesRegex(ValueError, "实际摘要"):
                deployment.deploy("postgres", None)
            self.assertEqual(run.call_count, 1)
            self.assertEqual(run.call_args.args[0][0], "sh")

    def test_restart_runs_new_disk_check_before_docker_can_start(self):
        unit = (deployment.DIRECTORY / "lingya-course-postgres.service").read_text(encoding="utf-8")
        self.assertIn("RequiresMountsFor=/mnt/lingya-course", unit)
        self.assertIn("Restart=always", unit)
        self.assertIn("check_deployment.py postgres", unit)
        for failure in ("wrong-disk", "missing-disk"):
            with self.subTest(failure=failure):
                rendered = json.dumps(base_model())
                inspected = json.dumps([{"RepoDigests": [IMAGE]}])
                with patch.object(subprocess, "check_output", side_effect=[rendered, inspected, rendered]):
                    with patch.object(subprocess, "run", side_effect=[None, None, subprocess.CalledProcessError(1, failure)]) as run:
                        deployment.deploy("postgres", None)
                        with self.assertRaises(subprocess.CalledProcessError):
                            deployment.deploy("postgres", None)
                        first_check, first_start, second_check = [call.args[0] for call in run.call_args_list]
                        self.assertIn("check-data-disk.sh", Path(first_check[1]).name)
                        self.assertIn("--exit-code-from", first_start)
                        self.assertEqual(second_check, first_check)
                        self.assertEqual(json.loads(run.call_args_list[1].kwargs["input"]), base_model())


if __name__ == "__main__":
    unittest.main()
