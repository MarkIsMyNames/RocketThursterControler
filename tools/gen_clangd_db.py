# stock clang has no esp32 target: the editor parses target files as i686, tidy uses esp-clang

import json
import re
import shutil
from pathlib import Path
from typing import ClassVar, Final

from markcom.config import BaseAppConfig, NonEmptyText
from markcom.runner import run
from markcom.secrets import BaseSecrets
from pydantic import Field
from pydantic_settings import SettingsConfigDict

CONFIG_PATH: Final[Path] = Path("tools/clangd_db.json")
COMPILE_DB: Final[str] = "compile_commands.json"
TOOLCHAIN_CFLAGS: Final[Path] = Path("toolchain/cflags")
CFLAGS_SUFFIX: Final[str] = ".cflags"
FILE_KEY: Final[str] = "file"
COMMAND_KEY: Final[str] = "command"
ENCODING: Final[str] = "utf-8"
FLAG_SEPARATOR: Final[str] = " "
JSON_INDENT: Final[int] = 2
RESPONSE_FILE: Final[str] = "@"
QUOTE: Final[str] = '"'
SPECS_FLAG: Final[str] = "-specs="
SYSTEM_INCLUDE: Final[str] = "-isystem"
INCLUDE: Final[str] = "-I"

type Entry = dict[str, str]


class ClangdDbConfig(BaseAppConfig):
    host_build: Path
    firmware_builds: list[Path] = Field(min_length=1)
    editor_dir: Path
    tidy_dir: Path
    gcc: NonEmptyText
    picolibc_include: Path
    editor_compiler: NonEmptyText
    # the toolchain's generic xtensa config goes last, so the esp32 one wins
    tidy_compiler: NonEmptyText
    target_files: re.Pattern[str]
    system_header_dirs: list[NonEmptyText]
    gcc_only_flags: frozenset[NonEmptyText]


class ToolchainEnv(BaseSecrets):
    # set by ESP-IDF's export.sh, never by .env, which holds the rocket's secrets
    model_config: ClassVar[SettingsConfigDict] = SettingsConfigDict(env_file=None)
    idf_path: Path


def _is_gcc_only(flag: str, config: ClangdDbConfig) -> bool:
    return flag in config.gcc_only_flags or flag.strip(QUOTE).startswith(SPECS_FLAG)


def strip_gcc_only(flags: list[str], config: ClangdDbConfig) -> list[str]:
    return [flag for flag in flags if not _is_gcc_only(flag, config)]


def _cflags_path(directory: Path, build: Path) -> Path:
    return directory / f"{build.name}{CFLAGS_SUFFIX}"


def _response_build(flag: str, config: ClangdDbConfig) -> Path | None:
    if not flag.startswith(RESPONSE_FILE):
        return None
    response: str = flag.removeprefix(RESPONSE_FILE).strip(QUOTE)
    builds: list[Path] = [
        build
        for build in config.firmware_builds
        if response.endswith(str(build / TOOLCHAIN_CFLAGS))
    ]
    return builds[0] if builds else None


def _is_system_header(flag: str, idf: Path, config: ClangdDbConfig) -> bool:
    return flag.startswith(f"{INCLUDE}{idf}/") or (
        flag.startswith(INCLUDE) and any(part in flag for part in config.system_header_dirs)
    )


def _clang_flag(flag: str, cflags_dir: Path, idf: Path, config: ClangdDbConfig) -> str:
    build: Path | None = _response_build(flag, config)
    if build is not None:
        return f"{RESPONSE_FILE}{_cflags_path(cflags_dir, build)}"
    # as system headers, ESP-IDF's and fetched libraries' own warnings stay hidden
    if _is_system_header(flag, idf, config):
        return SYSTEM_INCLUDE + flag.removeprefix(INCLUDE)
    return flag


def _first_per_file(entries: list[Entry]) -> list[Entry]:
    first: dict[str, Entry] = {entry[FILE_KEY]: entry for entry in reversed(entries)}
    return list(reversed(first.values()))


def _clang_command(
    gcc_command: str, compiler: str, cflags_dir: Path, idf: Path, config: ClangdDbConfig
) -> str:
    gcc_flags: list[str] = strip_gcc_only(gcc_command.split(FLAG_SEPARATOR)[1:], config)
    clang_flags: list[str] = [_clang_flag(flag, cflags_dir, idf, config) for flag in gcc_flags]
    return FLAG_SEPARATOR.join([compiler, *clang_flags])


def _target_entries(
    target: list[Entry], compiler: str, cflags_dir: Path, idf: Path, config: ClangdDbConfig
) -> list[Entry]:
    return [
        {
            **entry,
            COMMAND_KEY: _clang_command(entry[COMMAND_KEY], compiler, cflags_dir, idf, config),
        }
        for entry in _first_per_file(target)
        if config.target_files.search(entry[FILE_KEY])
    ]


def clangd_entries(
    host: list[Entry], target: list[Entry], picolibc: Path, idf: Path, config: ClangdDbConfig
) -> list[Entry]:
    # clangd takes one command per file; the host build compiles some files twice
    kept_host: list[Entry] = _first_per_file(host)
    host_files: set[str] = {entry[FILE_KEY] for entry in kept_host}
    editor: list[Entry] = _target_entries(
        [entry for entry in target if entry[FILE_KEY] not in host_files],
        f"{config.editor_compiler} {picolibc}",
        config.editor_dir.resolve(),
        idf,
        config,
    )
    return [*kept_host, *editor]


def tidy_entries(
    target: list[Entry], picolibc: Path, idf: Path, config: ClangdDbConfig
) -> list[Entry]:
    return _target_entries(
        target, f"{config.tidy_compiler} {picolibc}", config.tidy_dir.resolve(), idf, config
    )


def _read_entries(path: Path) -> list[Entry]:
    entries: list[Entry] = json.loads(path.read_text(encoding=ENCODING))
    return entries


def picolibc_include(gcc: str | None, config: ClangdDbConfig) -> Path:
    if gcc is None:
        not_on_path: str = f"{config.gcc} is not on PATH"
        raise FileNotFoundError(not_on_path)
    # picolibc sits beside the toolchain's bin/, where gcc -print-sysroot points
    include: Path = Path(gcc).resolve().parent.parent / config.picolibc_include
    if not include.is_dir():
        not_found: str = f"no picolibc headers at {include}; is {gcc} an ESP-IDF 6 toolchain?"
        raise FileNotFoundError(not_found)
    return include


def _write_cflags(directory: Path, config: ClangdDbConfig) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    for build in config.firmware_builds:
        kept: list[str] = strip_gcc_only(
            (build / TOOLCHAIN_CFLAGS).read_text(encoding=ENCODING).splitlines(), config
        )
        _cflags_path(directory, build).write_text(
            "".join(f"{flag}\n" for flag in kept), encoding=ENCODING
        )


def _write_entries(directory: Path, entries: list[Entry]) -> None:
    (directory / COMPILE_DB).write_text(json.dumps(entries, indent=JSON_INDENT), encoding=ENCODING)


def write_compile_dbs(picolibc: Path, idf: Path, config: ClangdDbConfig) -> None:
    target: list[Entry] = [
        entry for build in config.firmware_builds for entry in _read_entries(build / COMPILE_DB)
    ]
    for directory in (config.editor_dir, config.tidy_dir):
        _write_cflags(directory, config)
    host: list[Entry] = _read_entries(config.host_build / COMPILE_DB)
    _write_entries(config.editor_dir, clangd_entries(host, target, picolibc, idf, config))
    _write_entries(config.tidy_dir, tidy_entries(target, picolibc, idf, config))


def write_from_toolchain(config: ClangdDbConfig, env: ToolchainEnv) -> None:
    write_compile_dbs(picolibc_include(shutil.which(config.gcc), config), env.idf_path, config)


if __name__ == "__main__":
    run(write_from_toolchain, CONFIG_PATH, ClangdDbConfig, ToolchainEnv)
