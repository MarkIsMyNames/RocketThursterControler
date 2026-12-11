"""Run with: uv run python src/bridge/build_cffi.py ../config.json (after the CMake host build)."""

import argparse
from pathlib import Path
from typing import Final

import cffi
from markcom.runner import run
from markcom.secrets import NoSecrets

from bridge.config import RocketConfig

REPO_ROOT: Final[Path] = Path(__file__).resolve().parents[3]
HEADER_DIR: Final[Path] = REPO_ROOT / "firmware" / "components" / "protocol" / "include"
HEADER: Final[Path] = HEADER_DIR / "protocol.h"
MODULE_NAME: Final[str] = "bridge._protocol"
SOURCE_ROOT: Final[Path] = Path(__file__).resolve().parents[1]
LIBRARY_NAME: Final[str] = "protocol"
PREPROCESSOR_MARK: Final[str] = "#"


def declarations(header: Path) -> str:
    lines: list[str] = header.read_text(encoding="utf-8").splitlines()
    return "\n".join(line for line in lines if not line.startswith(PREPROCESSOR_MARK))


def build_binding(config: RocketConfig, _secrets: NoSecrets) -> None:
    library_dir: str = str((REPO_ROOT / config.protocol.lib_path).parent)
    builder: cffi.FFI = cffi.FFI()
    builder.cdef(declarations(HEADER))
    builder.set_source(
        MODULE_NAME,
        f'#include "{HEADER.name}"',
        include_dirs=[str(HEADER_DIR)],
        libraries=[LIBRARY_NAME],
        library_dirs=[library_dir],
        extra_link_args=[f"-Wl,-rpath,{library_dir}"],
    )
    builder.compile(tmpdir=str(SOURCE_ROOT))


def main(config: Path) -> None:
    run(build_binding, config, RocketConfig, NoSecrets)


if __name__ == "__main__":
    parser: argparse.ArgumentParser = argparse.ArgumentParser()
    parser.add_argument("config", type=Path)
    arguments: argparse.Namespace = parser.parse_args()
    main(arguments.config)
