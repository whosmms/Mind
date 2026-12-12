from contextlib import asynccontextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
from typing import Annotated
from uuid import UUID

import anyio
from fastapi import Depends, FastAPI, Header, HTTPException, Query, Request, Response
from fastapi.responses import JSONResponse
from fastapi.concurrency import run_in_threadpool
from pydantic import BaseModel, Field
from psycopg import OperationalError
from psycopg_pool import PoolTimeout

from .auth import SupabaseAuth
from .config import secret
from .store import MAX_BYTES, Mutation, Store, etag

STRONG_TAG = re.compile(r'"([0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12})"')


class RestoreBody(BaseModel):
    revision: Annotated[int, Field(strict=True, ge=1, le=2**63 - 1)]


def require_base(value):
    match = STRONG_TAG.fullmatch(value or "")
    if not match:
        raise HTTPException(428 if value is None else 400, "需要有效的强 If-Match 版本")
    return UUID(match[1])


def validate_project(checker: Path, content: bytes) -> str:
    with TemporaryDirectory(prefix="lingya-check-") as directory:
        upload = Path(directory) / "project.lingya"
        upload.write_bytes(content)
        try:
            run = subprocess.run([str(checker), str(upload)], capture_output=True,
                                 timeout=10, check=False)
        except (OSError, subprocess.TimeoutExpired) as exc:
            raise HTTPException(503, "工程校验暂时不可用") from exc
        if run.returncode == 1:
            raise HTTPException(422, "工程未通过格式校验")
        try:
            title = json.loads(run.stdout)["title"]
            if run.returncode != 0 or not isinstance(title, str):
                raise ValueError()
            return title
        except (ValueError, KeyError, TypeError) as exc:
            raise HTTPException(503, "工程校验器未返回有效结果") from exc


async def bounded_body(request: Request, limit: int) -> bytes:
    data = bytearray()
    async for chunk in request.stream():
        if len(chunk) > limit - len(data):
            raise HTTPException(413, "请求体超过允许大小")
        data.extend(chunk)
    return bytes(data)


def mutation_response(result):
    headers = {"ETag": result["etag"], "X-Lingya-Revision": str(result["revision"])}
    if result["status"] == 204:
        return Response(status_code=204, headers=headers)
    return JSONResponse({"revision": result["revision"], "etag": result["etag"]},
                        status_code=result["status"], headers=headers)


def create_app():
    store = Store(secret("DATABASE_URL"), int(os.getenv("VERSION_LIMIT", "30")),
                  int(os.getenv("OWNER_BYTES_LIMIT", str(512 * 1024 * 1024))))
    auth = SupabaseAuth(os.environ["SUPABASE_URL"], os.getenv("SUPABASE_AUDIENCE", "authenticated"),
                        os.getenv("SUPABASE_JWT_SECRET"))
    checker = Path(os.environ["PROJECT_CHECKER"]).resolve()

    @asynccontextmanager
    async def lifespan(_app):
        if not checker.is_file() or not os.access(checker, os.X_OK):
            raise RuntimeError("工程校验程序不可用")
        _app.state.upload_slots = anyio.Semaphore(2)
        store.pool.open()
        try:
            await run_in_threadpool(store.pool.wait, 8)
            await run_in_threadpool(store.ready)
            yield
        finally:
            await run_in_threadpool(store.pool.close)

    app = FastAPI(title="灵芽思维同步服务", lifespan=lifespan,
                  docs_url=None, redoc_url=None, openapi_url=None)
    owner_arg = Depends(auth)
    page_size = Query(50, ge=1, le=100)
    page_offset = Query(0, ge=0, le=1000000)
    operation_arg = Header(alias="Idempotency-Key")

    @app.exception_handler(OperationalError)
    @app.exception_handler(PoolTimeout)
    async def unavailable(_request, _error):
        return JSONResponse({"detail": "数据库暂时不可用"}, status_code=503)

    @app.get("/health")
    def health():
        store.ready()
        return {"status": "ok"}

    @app.get("/v1/projects")
    def projects(owner: UUID = owner_arg, limit: int = page_size, offset: int = page_offset):
        rows = store.list_projects(owner, limit + 1, offset)
        for row in rows:
            row["etag"] = etag(row.pop("head_etag"))
        return {"items": rows[:limit], "next_offset": offset + limit if len(rows) > limit else None}

    def snapshot(owner, project, revision, condition):
        row = store.read(owner, project, revision)
        tag = etag(row["version_id"])
        headers = {"ETag": tag, "X-Lingya-Revision": str(row["revision"]),
                   "X-Content-SHA256": row["sha256"], "Cache-Control": "private, no-store"}
        if condition and any(part.strip().removeprefix("W/") in ("*", tag)
                             for part in condition.split(",")):
            return Response(status_code=304, headers=headers)
        return Response(row["content"], media_type="application/octet-stream", headers=headers)

    @app.get("/v1/projects/{project}")
    def head(project: UUID, owner: UUID = owner_arg, if_none_match: str | None = Header(None)):
        return snapshot(owner, project, None, if_none_match)

    @app.put("/v1/projects/{project}")
    async def upload(request: Request, project: UUID, operation: UUID = operation_arg,
                     owner: UUID = owner_arg, if_match: str | None = Header(None),
                     if_none_match: str | None = Header(None)):
        if if_none_match is not None:
            if if_none_match != "*" or if_match is not None:
                raise HTTPException(400, "创建只接受 If-None-Match: *")
            action, base = "create", None
        else:
            action, base = "update", require_base(if_match)
        try:
            app.state.upload_slots.acquire_nowait()
        except anyio.WouldBlock as exc:
            raise HTTPException(503, "上传处理繁忙，请稍后重试") from exc
        try:
            with anyio.fail_after(30):
                content = await bounded_body(request, MAX_BYTES)
            event = Mutation(action, project, operation, base, sha256(content).hexdigest())
            old_result = await run_in_threadpool(store.replay, owner, event)
            if old_result is not None:
                return mutation_response(old_result)
            title = await run_in_threadpool(validate_project, checker, content)
            result = await run_in_threadpool(store.mutate, owner, event, content, title)
            return mutation_response(result)
        except TimeoutError as exc:
            raise HTTPException(408, "上传超时") from exc
        finally:
            app.state.upload_slots.release()

    @app.get("/v1/projects/{project}/versions")
    def versions(project: UUID, owner: UUID = owner_arg,
                 limit: int = page_size, offset: int = page_offset):
        rows = store.list_versions(owner, project, limit + 1, offset)
        for row in rows:
            row["etag"] = etag(row.pop("version_id"))
        return {"items": rows[:limit], "next_offset": offset + limit if len(rows) > limit else None}

    @app.get("/v1/projects/{project}/versions/{revision}")
    def version(project: UUID, revision: int, owner: UUID = owner_arg,
                if_none_match: str | None = Header(None)):
        if not 1 <= revision <= 2**63 - 1:
            raise HTTPException(404, "版本不存在")
        return snapshot(owner, project, revision, if_none_match)

    @app.post("/v1/projects/{project}/restore")
    async def restore(request: Request, project: UUID, operation: UUID = operation_arg,
                      owner: UUID = owner_arg, if_match: str | None = Header(None)):
        base = require_base(if_match)
        try:
            with anyio.fail_after(10):
                body = await bounded_body(request, 256)
            source = RestoreBody.model_validate_json(body)
        except ValueError as exc:
            raise HTTPException(422, "需要有效的历史版本号") from exc
        except TimeoutError as exc:
            raise HTTPException(408, "恢复请求超时") from exc
        event = Mutation("restore", project, operation, base, revision=source.revision)
        return mutation_response(await run_in_threadpool(store.mutate, owner, event))

    @app.delete("/v1/projects/{project}")
    def delete(project: UUID, operation: UUID = operation_arg, owner: UUID = owner_arg,
               if_match: str | None = Header(None)):
        return mutation_response(store.mutate(owner, Mutation("delete", project, operation,
                                                              require_base(if_match))))

    @app.delete("/v1/projects/{project}/trash")
    def purge(project: UUID, operation: UUID = operation_arg, owner: UUID = owner_arg,
              if_match: str | None = Header(None)):
        return mutation_response(store.mutate(owner, Mutation("purge", project, operation,
                                                              require_base(if_match))))

    return app
