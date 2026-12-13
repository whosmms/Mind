"""在隔离 Linux Docker 中验证真实构建上下文和最终镜像。"""

from io import BytesIO
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from uuid import uuid4
from zipfile import ZipFile


ROOT = Path(__file__).resolve().parents[2]
DOCKERFILE = "cloud_sync/Dockerfile"
FIXTURES = (
    ".env", "cloud_sync/.env", "cloud_sync/.env.production",
    "cloud_sync/secrets/fake-dsn", "cloud_sync/certificates/fake-key.pem",
    "cloud_sync/data/PG_VERSION", "cloud_sync/postgres-data/PG_VERSION",
    "cloud_sync/local_config.py", "cloud_sync/migrations/private-fixture/.env",
    "src/secrets/private-fixture", "src/certificates/fake-key.pem", "src/.env.local",
)


def main():
    archive = subprocess.check_output(["git", "archive", "--format=zip", "HEAD", "CMakeLists.txt",
                                       "src", "tools/validate_project.cpp", "cloud_sync"], cwd=ROOT)
    with TemporaryDirectory(prefix="lingya-image-check-") as scratch:
        workspace = Path(scratch) / "source"
        with ZipFile(BytesIO(archive)) as sources:
            sources.extractall(workspace)
        for fixture in FIXTURES:
            path = workspace / fixture
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("synthetic-test-fixture\n", encoding="utf-8")

        dockerfile = workspace / DOCKERFILE
        with dockerfile.open("a", encoding="utf-8") as output:
            output.write("\nFROM scratch AS context-check\nCOPY . /context/\n")
        context = Path(scratch) / "exported"
        build = ["docker", "build", "-f", DOCKERFILE]
        subprocess.run([*build, "--target", "context-check", "--output", f"type=local,dest={context}", "."],
                       check=True, cwd=workspace)
        for fixture in FIXTURES:
            if (context / "context" / fixture).exists():
                raise RuntimeError(f"模拟凭据进入了构建上下文 {fixture}")
        if not (context / "context/cloud_sync/api.py").is_file():
            raise RuntimeError("构建上下文缺少应用文件")

        allowed = [f"cloud_sync/{module}.py" for module in ("api", "auth", "config", "migrate", "store")]
        allowed += [path.relative_to(workspace).as_posix()
                    for path in (workspace / "cloud_sync/migrations").glob("*.sql")]
        tag = f"lingya-image-check:{uuid4().hex}"
        subprocess.run([*build, "--target", "runtime", "-t", tag, "."], check=True, cwd=workspace)
        try:
            check = ("import sys; from pathlib import Path; "
                     "files = {str(p) for p in Path('cloud_sync').rglob('*') if p.is_file()}; "
                     "assert files == set(sys.argv[1:]), sorted(files ^ set(sys.argv[1:])); "
                     "from cloud_sync import api, migrate")
            subprocess.run(["docker", "run", "--rm", "--network", "none", "--entrypoint", "python",
                            tag, "-c", check, *allowed], check=True)
        finally:
            subprocess.run(["docker", "image", "rm", tag], check=True)
    print("构建上下文和最终镜像均通过模拟凭据排除检查。")


if __name__ == "__main__":
    main()
