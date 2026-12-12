"""Writes firmware/sdkconfig.defaults.local from config.json and .env.

Run from the repo root (CMake does this at configure time):
uv run --project tools python tools/gen_config.py
"""

from pathlib import Path
from typing import TYPE_CHECKING, Final

from bridge.config import RocketConfig, RocketSecrets
from markcom.kconfig import render_kconfig_defaults
from markcom.runner import run

if TYPE_CHECKING:
    from pydantic import BaseModel

KCONFIG_PREFIX: Final[str] = "ROCKET_"
CONFIG_PATH: Final[Path] = Path("config.json")
OUT_PATH: Final[Path] = Path("firmware/sdkconfig.defaults.local")
# editor tooling, never built into the rocket; its lists and pattern aren't Kconfig types either
NOT_FOR_ROCKET: Final[frozenset[str]] = frozenset({"log_level", "clangd"})


def write_defaults(rocket: RocketConfig, secrets: RocketSecrets) -> None:
    groups: list[tuple[str, BaseModel]] = [
        (name, getattr(rocket, name))
        for name in type(rocket).model_fields
        if name not in NOT_FOR_ROCKET
    ]
    text: str = "".join(
        render_kconfig_defaults(f"{KCONFIG_PREFIX}{name.upper()}_", [group])
        for name, group in groups
    )
    OUT_PATH.write_text(text + render_kconfig_defaults(KCONFIG_PREFIX, [secrets]), encoding="utf-8")


if __name__ == "__main__":
    run(write_defaults, CONFIG_PATH, RocketConfig, RocketSecrets)
