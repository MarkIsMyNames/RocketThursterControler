"""Writes firmware/sdkconfig.defaults.local from config.json and .env.

Run from the repo root (CMake does this at configure time):
uv run --project tools python tools/gen_config.py
"""

from pathlib import Path
from typing import Final

from bridge.config import RocketConfig, RocketSecrets
from markcom.kconfig import write_kconfig_defaults
from markcom.runner import run

KCONFIG_PREFIX: Final[str] = "ROCKET_"
CONFIG_PATH: Final[Path] = Path("config.json")
OUT_PATH: Final[Path] = Path("firmware/sdkconfig.defaults.local")


def write_defaults(rocket: RocketConfig, secrets: RocketSecrets) -> None:
    write_kconfig_defaults(OUT_PATH, KCONFIG_PREFIX, [rocket, secrets])


if __name__ == "__main__":
    run(write_defaults, CONFIG_PATH, RocketConfig, RocketSecrets)
