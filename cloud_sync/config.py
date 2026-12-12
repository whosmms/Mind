import os
from pathlib import Path


def secret(name: str) -> str:
    file = os.environ.get(name + "_FILE")
    value = Path(file).read_text(encoding="utf-8").strip() if file else os.environ[name]
    if not value:
        raise ValueError(f"{name} 为空")
    return value
