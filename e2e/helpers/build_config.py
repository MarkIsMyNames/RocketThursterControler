import re
from collections.abc import Sequence
from fnmatch import fnmatch
from pathlib import Path
from typing import Final

DISABLED_PREFIX: Final = "-"
WARNINGS_AS_ERRORS_ALL: Final = "WarningsAsErrors: '*'"
CHECKS_KEY: Final = "Checks:"
CMAKE_WORD_SPLIT: Final = re.compile(r"[\s()]+")


def missing_flags(cmake_files: Sequence[Path], flags: Sequence[str]) -> list[str]:
    return [
        f"{path}: missing {flag}"
        for path in cmake_files
        for words in (set(CMAKE_WORD_SPLIT.split(path.read_text(encoding="utf-8"))),)
        for flag in flags
        if flag not in words
    ]


def tidy_check_globs(tidy_text: str) -> list[str]:
    after_key = tidy_text.split(CHECKS_KEY, 1)[1]
    block = after_key.split("\n", 1)[1].split("\n" + "WarningsAsErrors", 1)[0]
    return [glob.strip() for glob in block.replace(",", "\n").split() if glob.strip() != ">"]


def tidy_problems(tidy_file: Path, required: Sequence[str]) -> list[str]:
    text = tidy_file.read_text(encoding="utf-8")
    globs = tidy_check_globs(text)
    enabled = [g for g in globs if not g.startswith(DISABLED_PREFIX)]
    disabled = [g.removeprefix(DISABLED_PREFIX) for g in globs if g.startswith(DISABLED_PREFIX)]
    off = [
        f"{tidy_file}: {check} not enabled"
        for check in required
        if not any(fnmatch(check, g) for g in enabled) or any(fnmatch(check, g) for g in disabled)
    ]
    strict = [] if WARNINGS_AS_ERRORS_ALL in text else [f"{tidy_file}: warnings are not errors"]
    return off + strict
