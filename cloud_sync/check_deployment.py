import argparse
from ipaddress import ip_address
import json
import os
from pathlib import Path
import re
import subprocess
import sys


DIRECTORY = Path(__file__).resolve().parent
PROJECT = "lingya-course"
COMPOSE = ["docker", "compose", "--project-directory", str(DIRECTORY), "-p", PROJECT,
           "--profile", "database", "--profile", "migration"]
PINNED = re.compile(r"[^\s@]+@sha256:[0-9a-f]{64}")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def validate(model, expected_bind):
    services = model["services"]
    expected = {"postgres", "migrate", "sync-api"}
    if expected_bind is not None:
        expected.add("caddy")
    require(set(services) == expected, "Compose 的有效服务列表与预期不一致。")
    for name, service in services.items():
        require(PINNED.fullmatch(service.get("image", "")), f"{name} 必须使用 SHA-256 镜像摘要。")
        require("build" not in service and not service.get("network_mode"),
                f"{name} 不允许现场构建或覆盖网络模式。")
        require(not service.get("ports") or name == "caddy", f"{name} 不允许发布宿主机端口。")
        require("postgres" not in (service.get("depends_on") or {}),
                f"{name} 不允许直接启动 PostgreSQL，数据库由 systemd 管理。")

    database = services["postgres"]
    require(database.get("restart") == "no", "Docker 不得自动重启 PostgreSQL。")
    require(set(database["networks"]) == {"database"} and model["networks"]["database"]["internal"],
            "PostgreSQL 只能接内部数据库网络。")
    if expected_bind is not None:
        ports = services["caddy"].get("ports", [])
        require(len(ports) == 1, "Caddy 必须只发布一个 HTTPS 端口。")
        port = ports[0]
        require(port.get("host_ip") == expected_bind and port.get("target") == 443
                and str(port.get("published")) == "443" and port.get("protocol") == "tcp",
                f"Caddy 的有效端口必须为 {expected_bind} 的 TCP 443。")


def disk_paths(database):
    paths = {}
    for target in ("/var/lib/postgresql/data", "/run/lingya-db-mount-proof"):
        matches = [mount for mount in database.get("volumes", []) if mount.get("target") == target]
        require(len(matches) == 1, f"PostgreSQL 必须提供唯一的 {target} 绑定。")
        mount = matches[0]
        require(mount.get("type") == "bind" and "bind" in mount
                and not mount["bind"].get("create_host_path", False),
                f"{target} 必须绑定已有的宿主机路径。")
        if target == "/run/lingya-db-mount-proof":
            require(mount.get("read_only"), "数据盘标记必须只读挂载。")
        paths[target] = mount["source"]
    return tuple(paths.values())


def running_container(service, healthy=False):
    filters = ["--filter", f"label=com.docker.compose.project={PROJECT}",
               "--filter", f"label=com.docker.compose.service={service}"]
    if healthy:
        filters += ["--filter", "health=healthy"]
    running = subprocess.check_output(["docker", "ps", "-q", *filters], text=True).splitlines()
    require(len(running) <= 1, f"发现多个 {service} 容器，请核对 Compose 项目归属。")
    return running[0] if running else None


def deploy(action, expected_bind):
    if action == "stop-postgres":
        if container := running_container("postgres"):
            subprocess.run(["docker", "stop", "--timeout", "30", container], check=True)
        return

    files = ["-f", str(DIRECTORY / "compose.yml")]
    if expected_bind is not None:
        files += ["-f", str(DIRECTORY / "compose.https.yml")]
    rendered = subprocess.check_output([*COMPOSE, *files, "config", "--format", "json"], encoding="utf-8")
    model = json.loads(rendered)
    validate(model, expected_bind)
    services = model["services"]
    data, proof = disk_paths(services["postgres"])
    if action in ("postgres", "check"):
        subprocess.run(["sh", str(DIRECTORY / "check-data-disk.sh"),
                        os.environ.get("LINGYA_DB_EXPECTED_UUID", ""), data, proof], check=True)

    for image in dict.fromkeys(service["image"] for service in services.values()):
        inspected = subprocess.check_output(["docker", "image", "inspect", image], text=True)
        _, digest = image.rsplit("@", 1)
        require(any(ref.endswith("@" + digest) for ref in json.loads(inspected)[0]["RepoDigests"] or []),
                "本机 Docker 镜像的实际摘要与 Compose 不一致。")

    if action == "check":
        print("部署预检通过。")
        return
    if action in ("migrate", "api"):
        require(running_container("postgres", healthy=True), "等待 systemd 启动 PostgreSQL 且健康检查通过。")
    if action == "proxy":
        require(running_container("sync-api", healthy=True), "同步 API 尚未通过健康检查。")

    commands = {
        "postgres": ["up", "--no-deps", "--no-build", "--pull", "never", "--exit-code-from", "postgres", "postgres"],
        "migrate": ["run", "--rm", "--no-deps", "--pull", "never", "migrate"],
        "api": ["up", "--no-deps", "--no-build", "--pull", "never", "--wait", "sync-api"],
        "proxy": ["up", "--no-deps", "--no-build", "--pull", "never", "--wait", "caddy"],
    }
    # Compose 再次读入最终配置时，保留已解析配置中的字面美元符号。
    subprocess.run([*COMPOSE, "-f", "-", *commands[action]],
                   input=json.dumps(model).replace("$", "$$"), encoding="utf-8", check=True)


def main():
    parser = argparse.ArgumentParser(description="验证并运行灵芽思维独立部署项目。")
    parser.add_argument("action", choices=("check", "postgres", "stop-postgres", "migrate", "api", "proxy"))
    parser.add_argument("--https-bind", type=ip_address, help="启用独立 HTTPS 配置并核对实际监听 IP。")
    args = parser.parse_args()
    if args.https_bind is not None and args.action not in ("check", "proxy"):
        parser.error("只有 check 和 proxy 支持 --https-bind。")
    expected_bind = str(args.https_bind) if args.https_bind else None
    if args.action == "proxy" and expected_bind is None:
        expected_bind = "127.0.0.1"
    try:
        deploy(args.action, expected_bind)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print(f"部署操作已停止。{error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
