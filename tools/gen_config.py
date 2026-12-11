"""Writes firmware/sdkconfig.defaults.local from config.json and .env.

Run from the repo root (CMake does this at configure time):
uv run --project tools python tools/gen_config.py config.json firmware/sdkconfig.defaults.local
"""

import argparse
from pathlib import Path
from typing import Final

from bridge.config import RocketConfig, RocketSecrets
from markcom.kconfig import write_kconfig_defaults
from markcom.runner import run

KCONFIG_PREFIX: Final[str] = "ROCKET_"


def main(config: Path, out: Path) -> None:
    run(
        lambda rocket, secrets: write_kconfig_defaults(out, KCONFIG_PREFIX, [rocket, secrets]),
        config,
        RocketConfig,
        RocketSecrets,
    )


if __name__ == "__main__":
    parser: argparse.ArgumentParser = argparse.ArgumentParser()
    parser.add_argument("config", type=Path)
    parser.add_argument("out", type=Path)
    arguments: argparse.Namespace = parser.parse_args()
    main(arguments.config, arguments.out)
