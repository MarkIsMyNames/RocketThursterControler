import json
from pathlib import Path
from typing import Final

import pytest
from bridge.config import Clangd, RocketConfig
from hypothesis import given
from hypothesis import strategies as st

from gen_clangd_db import (
    Entry,
    clangd_entries,
    picolibc_include,
    strip_gcc_only,
    tidy_entries,
    write_compile_dbs,
)

IDF: Final[Path] = Path("/idf")
PICOLIBC: Final[Path] = Path("/tc/picolibc/include")
CONFIG: Final[Clangd] = RocketConfig.model_validate_json(
    (Path(__file__).parent.parent / "config.json").read_text(encoding="utf-8")
).clangd.model_copy(
    update={"editor_dir": Path("/repo/build/clangd"), "tidy_dir": Path("/repo/build/tidy-drivers")}
)
DRIVER: Final[str] = "/repo/firmware/components/drivers/valve_sg90.c"
CORE: Final[str] = "/repo/firmware/components/core/engine.c"


def flight(file: str, command: str) -> Entry:
    return {"directory": "/repo/build/flight", "command": command, "file": file}


def host(file: str) -> Entry:
    return {"directory": "/repo/build-host", "command": "cc -c x.c", "file": file}


def commands(entries: list[Entry]) -> dict[str, str]:
    return {entry["file"]: entry["command"] for entry in entries}


def test_a_target_file_gets_a_clang_command_on_picolibc() -> None:
    result: list[Entry] = clangd_entries(
        [], [flight(DRIVER, "gcc -DX -c a.c")], PICOLIBC, IDF, CONFIG
    )
    assert commands(result) == {
        DRIVER: "clang --target=i686-unknown-elf -ffreestanding -nostdlibinc "
        "-isystem /tc/picolibc/include -DX -c a.c"
    }


@pytest.mark.parametrize(
    "flag", ["-mlongcalls", "-fno-jump-tables", "-specs=picolibc.specs", '"-specs=x"']
)
def test_gcc_only_flags_are_dropped(flag: str) -> None:
    result: list[Entry] = clangd_entries(
        [], [flight(DRIVER, f"gcc {flag} -c a.c")], PICOLIBC, IDF, CONFIG
    )
    assert flag not in commands(result)[DRIVER].split(" ")


@pytest.mark.parametrize(
    ("flag", "expected"),
    [
        ("-I/idf/components/log/include", "-isystem/idf/components/log/include"),
        (
            "-I/repo/build/flight/_deps/coremqtt-src/source",
            "-isystem/repo/build/flight/_deps/coremqtt-src/source",
        ),
        ("-I/repo/firmware/components/core/include", "-I/repo/firmware/components/core/include"),
        ("@/repo/build/flight/toolchain/cflags", "@/repo/build/clangd/flight.cflags"),
        ('@"/repo/build/bench/toolchain/cflags"', "@/repo/build/clangd/bench.cflags"),
    ],
)
def test_flags_are_rewritten_for_clang(flag: str, expected: str) -> None:
    result: list[Entry] = clangd_entries([], [flight(DRIVER, f"gcc {flag}")], PICOLIBC, IDF, CONFIG)
    assert commands(result)[DRIVER].split(" ")[-1] == expected


def test_host_entries_are_kept_and_win_over_flight() -> None:
    result: list[Entry] = clangd_entries(
        [host(DRIVER)], [flight(DRIVER, "gcc -c a.c")], PICOLIBC, IDF, CONFIG
    )
    assert commands(result) == {DRIVER: "cc -c x.c"}


def test_flight_files_outside_the_target_folders_are_left_out() -> None:
    assert clangd_entries([], [flight(CORE, "gcc -c a.c")], PICOLIBC, IDF, CONFIG) == []


@given(st.lists(st.sampled_from(["-mlongcalls", "-specs=a", "-DX", "-Iinc", "-O2"])))
def test_strip_gcc_only_keeps_exactly_the_clang_flags(lines: list[str]) -> None:
    assert strip_gcc_only(lines, CONFIG) == [
        line for line in lines if line in {"-DX", "-Iinc", "-O2"}
    ]


def test_picolibc_include_sits_beside_the_toolchain_bin(tmp_path: Path) -> None:
    (tmp_path / "picolibc" / "include").mkdir(parents=True)
    gcc: Path = tmp_path / "bin" / "xtensa-esp32-elf-gcc"
    assert picolibc_include(str(gcc), CONFIG) == tmp_path.resolve() / "picolibc" / "include"


def test_picolibc_include_without_picolibc_headers_raises(tmp_path: Path) -> None:
    with pytest.raises(FileNotFoundError):
        picolibc_include(str(tmp_path / "bin" / "xtensa-esp32-elf-gcc"), CONFIG)


def test_picolibc_include_without_gcc_raises() -> None:
    with pytest.raises(FileNotFoundError):
        picolibc_include(None, CONFIG)


def test_tidy_entries_target_xtensa_and_keep_the_first_build_of_a_file() -> None:
    result: list[Entry] = tidy_entries(
        [flight(DRIVER, "gcc -DFLIGHT"), flight(DRIVER, "gcc -DBENCH"), flight(CORE, "gcc")],
        PICOLIBC,
        IDF,
        CONFIG,
    )
    assert commands(result) == {
        DRIVER: "clang --target=xtensa-esp-elf -mcpu=esp32 -idirafter /tc/picolibc/include -DFLIGHT"
    }


def test_write_compile_dbs_writes_the_editor_and_tidy_databases(tmp_path: Path) -> None:
    config: Clangd = CONFIG.model_copy(
        update={
            "host_build": tmp_path / "build-host",
            "firmware_builds": [tmp_path / "build/flight", tmp_path / "build/bench"],
            "editor_dir": tmp_path / "build/clangd",
            "tidy_dir": tmp_path / "build/tidy-drivers",
        }
    )
    config.host_build.mkdir()
    (config.host_build / "compile_commands.json").write_text(json.dumps([host(CORE)]))
    for build in config.firmware_builds:
        (build / "toolchain").mkdir(parents=True)
        (build / "compile_commands.json").write_text(json.dumps([flight(DRIVER, "gcc -DX")]))
        (build / "toolchain/cflags").write_text("-mlongcalls\n-O2\n")
    write_compile_dbs(PICOLIBC, IDF, config)
    editor: list[Entry] = json.loads((config.editor_dir / "compile_commands.json").read_text())
    tidy: list[Entry] = json.loads((config.tidy_dir / "compile_commands.json").read_text())
    assert sorted(commands(editor)) == sorted([CORE, DRIVER])
    assert list(commands(tidy)) == [DRIVER]
    assert (config.tidy_dir / "bench.cflags").read_text() == "-O2\n"


def test_a_file_built_twice_on_the_host_keeps_its_first_command() -> None:
    second: Entry = {**host(CORE), "command": "cc -DOTHER -c x.c"}
    result: list[Entry] = clangd_entries([host(CORE), second], [], PICOLIBC, IDF, CONFIG)
    assert result == [host(CORE)]
