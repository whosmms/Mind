from dataclasses import dataclass
from hashlib import sha256
import json
from uuid import UUID, uuid4

from fastapi import HTTPException
from psycopg.rows import dict_row
from psycopg.types.json import Jsonb
from psycopg_pool import ConnectionPool

MAX_BYTES = 10 * 1024 * 1024


def etag(value: UUID) -> str:
    return f'"{value}"'


@dataclass(frozen=True)
class Mutation:
    action: str
    project: UUID
    operation: UUID
    base: UUID | None
    digest: str = ""
    revision: int | None = None

    def fingerprint(self) -> str:
        fields = [self.action, str(self.project), str(self.base), self.digest, self.revision]
        return sha256(json.dumps(fields, separators=(",", ":")).encode()).hexdigest()


class Store:
    def __init__(self, dsn: str, version_limit: int, owner_bytes: int):
        if version_limit < 1 or owner_bytes < MAX_BYTES:
            raise ValueError("云端保留限额无效")
        self.pool = ConnectionPool(
            dsn, min_size=1, max_size=5, max_waiting=8, timeout=5, open=False,
            kwargs={"row_factory": dict_row, "options": "-c statement_timeout=12000"},
        )
        self.version_limit = version_limit
        self.owner_bytes = owner_bytes

    def ready(self):
        with self.pool.connection() as db:
            db.execute("SELECT purged_at FROM projects LIMIT 0")

    def list_projects(self, owner, limit, offset):
        with self.pool.connection() as db:
            return db.execute(
                """SELECT p.id,p.title,p.head_revision,p.head_etag,p.updated_at,p.deleted_at,
                          p.purged_at,
                          (SELECT coalesce(sum(v.size_bytes),0) FROM project_versions v
                           WHERE v.project_id=p.id) AS stored_bytes
                   FROM projects p WHERE p.owner_id=%s
                   ORDER BY updated_at DESC,id LIMIT %s OFFSET %s""",
                (owner, limit, offset),
            ).fetchall()

    def _project(self, db, owner, project, *, lock=False):
        sql = """SELECT id,title,head_revision,head_etag,updated_at,deleted_at,purged_at
                 FROM projects WHERE owner_id=%s AND id=%s"""
        return db.execute(sql + (" FOR UPDATE" if lock else ""), (owner, project)).fetchone()

    def list_versions(self, owner, project, limit, offset):
        with self.pool.connection() as db:
            if not self._project(db, owner, project):
                raise HTTPException(404, "工程不存在")
            return db.execute(
                """SELECT v.revision,v.version_id,v.base_revision,v.title,v.sha256,
                          v.size_bytes,v.created_at
                   FROM project_versions v JOIN projects p ON v.project_id=p.id
                   WHERE p.owner_id=%s AND p.id=%s
                   ORDER BY v.revision DESC LIMIT %s OFFSET %s""",
                (owner, project, limit, offset),
            ).fetchall()

    def read(self, owner, project, revision):
        with self.pool.connection() as db:
            row = db.execute(
                """SELECT v.revision,v.version_id,v.sha256,v.content
                   FROM project_versions v JOIN projects p ON v.project_id=p.id
                   WHERE p.owner_id=%s AND p.id=%s AND
                         ((%s::bigint IS NULL AND p.deleted_at IS NULL AND
                           v.revision=p.head_revision) OR v.revision=%s::bigint)""",
                (owner, project, revision, revision),
            ).fetchone()
            if not row:
                raise HTTPException(404, "工程或版本不存在")
            return row

    def _replay(self, db, owner, event):
        row = db.execute(
            """SELECT request_hash,result FROM sync_operations
               WHERE owner_id=%s AND idempotency_key=%s""",
            (owner, event.operation),
        ).fetchone()
        if row and row["request_hash"] != event.fingerprint():
            raise HTTPException(409, "操作编号已用于不同的请求")
        return row["result"] if row else None

    def replay(self, owner, event):
        with self.pool.connection() as db:
            return self._replay(db, owner, event)

    def mutate(self, owner, event, content=None, title=None):
        with self.pool.connection() as db, db.transaction():
            # 同一账号的变更串行计算总额度，项目行锁保护版本指针。
            db.execute("SELECT pg_advisory_xact_lock(hashtextextended(%s, 0))", (str(owner),))
            old_result = self._replay(db, owner, event)
            if old_result is not None:
                return old_result
            project = self._project(db, owner, event.project, lock=True)
            version_id = uuid4()
            if event.action == "create":
                if project or not db.execute(
                    """INSERT INTO projects(id,owner_id,title,head_revision,head_etag)
                       VALUES (%s,%s,%s,1,%s) ON CONFLICT (id) DO NOTHING RETURNING id""",
                    (event.project, owner, title, version_id),
                ).fetchone():
                    raise HTTPException(412, "工程已存在，请保留本地副本")
                base_revision, revision, status = None, 1, 201
            else:
                if not project:
                    raise HTTPException(404, "工程不存在")
                if project["head_etag"] != event.base or (
                    project["deleted_at"] and event.action not in ("restore", "purge")
                ):
                    raise HTTPException(412, "云端工程已更新或删除")
                if project["purged_at"]:
                    raise HTTPException(404, "云端版本已永久清空")
                if event.action == "purge" and not project["deleted_at"]:
                    raise HTTPException(409, "请先将工程移入回收站")
                base_revision = project["head_revision"]
                revision, status = base_revision + 1, 200

            if event.action in ("delete", "purge"):
                revision, status = base_revision, 204
                if event.action == "purge":
                    db.execute("DELETE FROM project_versions WHERE project_id=%s", (event.project,))
                    db.execute(
                        """UPDATE projects SET purged_at=now(),updated_at=now(),head_etag=%s
                           WHERE id=%s AND owner_id=%s""",
                        (version_id, event.project, owner),
                    )
                else:
                    db.execute(
                        """UPDATE projects SET deleted_at=now(),updated_at=now(),head_etag=%s
                           WHERE id=%s AND owner_id=%s""",
                        (version_id, event.project, owner),
                    )
            else:
                digest = event.digest
                if event.action == "restore":
                    source = db.execute(
                        """SELECT title,content,sha256 FROM project_versions
                           WHERE project_id=%s AND revision=%s""",
                        (event.project, event.revision),
                    ).fetchone()
                    if not source:
                        raise HTTPException(404, "要恢复的版本不存在")
                    title, content, digest = source["title"], source["content"], source["sha256"]
                db.execute(
                    """INSERT INTO project_versions(project_id,revision,version_id,base_revision,
                                                    title,content,sha256,size_bytes)
                       VALUES (%s,%s,%s,%s,%s,%s,%s,%s)""",
                    (event.project, revision, version_id, base_revision, title, content,
                     digest, len(content)),
                )
                db.execute(
                    """UPDATE projects SET title=%s,head_revision=%s,head_etag=%s,
                                           updated_at=now(),deleted_at=NULL
                       WHERE id=%s AND owner_id=%s""",
                    (title, revision, version_id, event.project, owner),
                )
                db.execute(
                    """DELETE FROM project_versions WHERE project_id=%s AND revision IN (
                         SELECT revision FROM project_versions WHERE project_id=%s
                         ORDER BY revision DESC OFFSET %s)""",
                    (event.project, event.project, self.version_limit),
                )
                used = db.execute(
                    """SELECT coalesce(sum(v.size_bytes),0) AS bytes FROM project_versions v
                       JOIN projects p ON p.id=v.project_id WHERE p.owner_id=%s""",
                    (owner,),
                ).fetchone()["bytes"]
                if used > self.owner_bytes:
                    raise HTTPException(
                        413, "云端容量已满。回收站中的工程版本仍计入配额，可永久清空已删除工程释放空间。",
                        headers={"X-Lingya-Error": "quota-exceeded"},
                    )

            result = {"status": status, "revision": revision, "etag": etag(version_id)}
            db.execute(
                """INSERT INTO sync_operations(owner_id,idempotency_key,project_id,request_hash,result)
                   VALUES (%s,%s,%s,%s,%s)""",
                (owner, event.operation, event.project, event.fingerprint(), Jsonb(result)),
            )
            return result
