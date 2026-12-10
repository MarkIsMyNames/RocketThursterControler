"""Writes firmware/sdkconfig.defaults.local from config.json and .env.

Run from the repo root (CMake does this at configure time):
uv run --project tools python tools/gen_config.py config.json firmware/sdkconfig.defaults.local
"""

import argparse
import functools
from pathlib import Path
from typing import Final

from bridge.config import RocketConfig, RocketSecrets
from markcom.config import BaseAppConfig
from markcom.runner import run
from pydantic import BaseModel, SecretStr

KCONFIG_PREFIX: Final[str] = "CONFIG_ROCKET_"
# markcom's own keys (log_level) set up the bridge's logging; the firmware has no use for them
MARKCOM_KEYS: Final[frozenset[str]] = frozenset(BaseAppConfig.model_fields)


def quote_kconfig_string(text: str) -> str:
    escaped: str = text.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def render_value(value: str | int | SecretStr) -> str:
    if isinstance(value, SecretStr):
        return quote_kconfig_string(value.get_secret_value())
    if isinstance(value, str):
        return quote_kconfig_string(value)
    return str(value)


def render_model(model: BaseModel) -> list[str]:
    return [
        f"{KCONFIG_PREFIX}{name.upper()}={render_value(getattr(model, name))}"
        for name in type(model).model_fields
        if name not in MARKCOM_KEYS
    ]


def render_defaults(config: RocketConfig, secrets: RocketSecrets) -> str:
    lines: list[str] = [*render_model(config), *render_model(secrets)]
    return "\n".join(lines) + "\n"


def write_defaults(out: Path, config: RocketConfig, secrets: RocketSecrets) -> None:
    out.write_text(render_defaults(config, secrets), encoding="utf-8")


def main(config: Path, out: Path) -> None:
    run(functools.partial(write_defaults, out), config, RocketConfig, RocketSecrets)


if __name__ == "__main__":
    parser: argparse.ArgumentParser = argparse.ArgumentParser()
    parser.add_argument("config", type=Path)
    parser.add_argument("out", type=Path)
    arguments: argparse.Namespace = parser.parse_args()
    main(arguments.config, arguments.out)
