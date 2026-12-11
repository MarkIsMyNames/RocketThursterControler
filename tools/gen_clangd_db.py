# stock clang has no esp32 target: the editor parses target files as i686, tidy uses esp-clang

import json
import os
import re
import shutil
import sys
from pathlib import Path
from typing import Final

HOST_DB: Final[Path] = Path("build-host/compile_commands.json")
CONFIGS: Final[tuple[str, ...]] = ("flight", "bench")
EDITOR_DIR: Final[Path] = Path("build/clangd")
TIDY_DIR: Final[Path] = Path("build/tidy-drivers")
COMPILE_DB: Final[str] = "compile_commands.json"
BUILD_DIR: Final[Path] = Path("build")
TOOLCHAIN_CFLAGS: Final[Path] = Path("toolchain/cflags")
CFLAGS_SUFFIX: Final[str] = ".cflags"
FILE_KEY: Final[str] = "file"
COMMAND_KEY: Final[str] = "command"
ENCODING: Final[str] = "utf-8"
FLAG_SEPARATOR: Final[str] = " "
JSON_INDENT: Final[int] = 2
IDF_PATH_VARIABLE: Final[str] = "IDF_PATH"
GCC: Final[str] = "xtensa-esp32-elf-gcc"
PICOLIBC_INCLUDE: Final[Path] = Path("picolibc/include")
DEFAULT_IDF_PATH: Final[Path] = Path.home() / "esp/esp-idf"
# the toolchain's generic xtensa config goes last, so the esp32 one wins
TIDY_CLANG: Final[str] = "clang --target=xtensa-esp-elf -mcpu=esp32 -idirafter"
TARGET_FILES: Final[re.Pattern[str]] = re.compile(
    r"/components/(drivers|tasks)/|/components/markcom_c/ring_lock_freertos[.]c$|/firmware/main/"
)
CFLAGS_FILE: Final[re.Pattern[str]] = re.compile(
    r'^@"?.*/build/(?P<config>flight|bench)/toolchain/cflags"?$'
)
GCC_ONLY_FLAGS: Final[frozenset[str]] = frozenset({
    "-mlongcalls",
    "-fno-shrink-wrap",
    "-fno-tree-switch-conversion",
    "-fstrict-volatile-bitfields",
    "-fno-jump-tables",
    "-Wno-old-style-declaration",
    "-fno-malloc-dce",
    "-fzero-init-padding-bits=all",
})
SPECS_FLAG: Final[str] = "-specs="
SYSTEM_INCLUDE: Final[str] = "-isystem"
INCLUDE: Final[str] = "-I"
COREMQTT_DIR: Final[str] = "/coremqtt-src/"
EDITOR_CLANG: Final[str] = (
    f"clang --target=i686-unknown-elf -ffreestanding -nostdlibinc {SYSTEM_INCLUDE}"
)

type Entry = dict[str, str]


def _is_gcc_only(flag: str) -> bool:
    return flag in GCC_ONLY_FLAGS or flag.strip('"').startswith(SPECS_FLAG)


def strip_gcc_only(flags: list[str]) -> list[str]:
    return [flag for flag in flags if not _is_gcc_only(flag)]


def _cflags_path(directory: Path, config: str) -> Path:
    return directory / f"{config}{CFLAGS_SUFFIX}"


def _clang_flag(flag: str, cflags_dir: Path, idf: Path) -> str:
    response: re.Match[str] | None = CFLAGS_FILE.match(flag)
    if response is not None:
        return f"@{_cflags_path(cflags_dir, response['config'])}"
    # as system headers, ESP-IDF's and coreMQTT's own warnings stay hidden
    if flag.startswith(f"{INCLUDE}{idf}/") or (flag.startswith(INCLUDE) and COREMQTT_DIR in flag):
        return SYSTEM_INCLUDE + flag.removeprefix(INCLUDE)
    return flag


def _first_per_file(entries: list[Entry]) -> list[Entry]:
    first: dict[str, Entry] = {entry[FILE_KEY]: entry for entry in reversed(entries)}
    return list(reversed(first.values()))


def target_entries(target: list[Entry], compiler: str, cflags_dir: Path, idf: Path) -> list[Entry]:
    return [
        {
            **entry,
            COMMAND_KEY: FLAG_SEPARATOR.join([
                compiler,
                *(
                    _clang_flag(flag, cflags_dir, idf)
                    for flag in strip_gcc_only(entry[COMMAND_KEY].split(FLAG_SEPARATOR)[1:])
                ),
            ]),
        }
        for entry in _first_per_file(target)
        if TARGET_FILES.search(entry[FILE_KEY])
    ]


def clangd_entries(
    host: list[Entry], target: list[Entry], picolibc: Path, cflags_dir: Path, idf: Path
) -> list[Entry]:
    # clangd takes one command per file; the host build compiles some files twice
    kept_host: list[Entry] = _first_per_file(host)
    host_files: set[str] = {entry[FILE_KEY] for entry in kept_host}
    editor: list[Entry] = target_entries(
        [entry for entry in target if entry[FILE_KEY] not in host_files],
        f"{EDITOR_CLANG} {picolibc}",
        cflags_dir,
        idf,
    )
    return [*kept_host, *editor]


def tidy_entries(target: list[Entry], picolibc: Path, cflags_dir: Path, idf: Path) -> list[Entry]:
    return target_entries(target, f"{TIDY_CLANG} {picolibc}", cflags_dir, idf)


def _read_entries(path: Path) -> list[Entry]:
    entries: list[Entry] = json.loads(path.read_text(encoding=ENCODING))
    return entries


def picolibc_include(gcc: str | None) -> Path:
    if gcc is None:
        not_on_path: str = f"{GCC} is not on PATH"
        raise FileNotFoundError(not_on_path)
    # picolibc sits beside the toolchain's bin/, where gcc -print-sysroot points
    include: Path = Path(gcc).resolve().parent.parent / PICOLIBC_INCLUDE
    if not include.is_dir():
        not_found: str = f"no picolibc headers at {include}; is {gcc} an ESP-IDF 6 toolchain?"
        raise FileNotFoundError(not_found)
    return include


def _write_cflags(repo: Path, directory: Path) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    config: str
    for config in CONFIGS:
        source: Path = repo / BUILD_DIR / config / TOOLCHAIN_CFLAGS
        kept: list[str] = strip_gcc_only(source.read_text(encoding=ENCODING).splitlines())
        _cflags_path(directory, config).write_text(
            "".join(f"{flag}\n" for flag in kept), encoding=ENCODING
        )


def _write_entries(directory: Path, entries: list[Entry]) -> None:
    (directory / COMPILE_DB).write_text(json.dumps(entries, indent=JSON_INDENT), encoding=ENCODING)


def write_compile_dbs(repo: Path, picolibc: Path, idf: Path) -> None:
    editor_dir: Path = repo / EDITOR_DIR
    tidy_dir: Path = repo / TIDY_DIR
    target: list[Entry] = [
        entry
        for config in CONFIGS
        for entry in _read_entries(repo / BUILD_DIR / config / COMPILE_DB)
    ]
    directory: Path
    for directory in (editor_dir, tidy_dir):
        _write_cflags(repo, directory)
    _write_entries(
        editor_dir, clangd_entries(_read_entries(repo / HOST_DB), target, picolibc, editor_dir, idf)
    )
    _write_entries(tidy_dir, tidy_entries(target, picolibc, tidy_dir, idf))


def main() -> int:
    write_compile_dbs(
        Path.cwd(),
        picolibc_include(shutil.which(GCC)),
        Path(os.environ.get(IDF_PATH_VARIABLE, DEFAULT_IDF_PATH)),
    )
    return os.EX_OK


if __name__ == "__main__":
    sys.exit(main())
