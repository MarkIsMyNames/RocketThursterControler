from pathlib import Path
from typing import Final

import pytest

from helpers.ast_scan import Allowlists, Firmware
from helpers.build_config import missing_flags, tidy_problems

REPO: Final = Path(__file__).resolve().parent.parent
FIRMWARE: Final = REPO / "firmware"
ALLOW: Final = Allowlists.load(Path(__file__).resolve().parent / "allowlists.toml")
CLANG_TIDY: Final = REPO / ".clang-tidy"
PRE_COMMIT: Final = REPO / ".pre-commit-config.yaml"
CI: Final = REPO / ".github" / "workflows" / "ci.yml"
UNUSED_RESULT_FLAGS: Final = ("-Werror=unused-result",)
WARNING_FLAGS: Final = ("-Wall", "-Wextra", "-Werror", "-pedantic")
RETURN_CHECKS: Final = ("bugprone-unused-return-value", "cert-err33-c")
CPPCHECK_STRICT: Final = "cppcheck --enable=all --error-exitcode=1"
CLANG_TIDY_RUN: Final = "clang-tidy -p build-host --quiet"
GOOD_TIDY: Final = "Checks: >\n  bugprone-*,\n  cert-*\nWarningsAsErrors: '*'\n"
GOOD_CMAKE: Final = "set(F -Wall -Wextra -Werror -pedantic -Werror=unused-result)\n"


def project_sources() -> list[Path]:
    roots = [FIRMWARE / "components", FIRMWARE / "main"]
    return [
        path
        for root in roots
        for pattern in ("*.c", "*.h")
        for path in root.rglob(pattern)
        if "coremqtt" not in path.parts and not path.name.endswith("_test.c")
    ]


def strict_cmake_files() -> list[Path]:
    components = [
        path
        for path in (FIRMWARE / "components").glob("*/CMakeLists.txt")
        if "SRCS" in path.read_text(encoding="utf-8") and path.parent.name != "coremqtt"
    ]
    return [*components, FIRMWARE / "main" / "CMakeLists.txt", FIRMWARE / "test" / "CMakeLists.txt"]


@pytest.fixture(scope="module")
def firmware() -> Firmware:
    return Firmware.scan(project_sources(), ALLOW)


def planted(tmp_path: Path, source: str) -> Firmware:
    path = tmp_path / "planted.c"
    path.write_text(source, encoding="utf-8")
    return Firmware.scan([path], ALLOW)


def planted_file(tmp_path: Path, name: str, text: str) -> Path:
    path = tmp_path / name
    path.write_text(text, encoding="utf-8")
    return path


def test_scan_reads_project_sources(firmware: Firmware) -> None:
    assert len(firmware.functions()) > 0


def test_rule_1_simple_control_flow(firmware: Firmware) -> None:
    assert firmware.rule_1_jumps_and_recursion() == []


@pytest.mark.parametrize(
    "source",
    [
        "void f(void) { goto out; out: return; }",
        "void f(void) { jmp_buf b; setjmp(b); }",
        "void f(void) { longjmp(b, 1); }",
        "void f(void) { f(); }",
        "void g(void); void f(void) { g(); } void g(void) { f(); }",
    ],
)
def test_rule_1_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_1_jumps_and_recursion() != []


def test_rule_2_fixed_loop_bounds(firmware: Firmware) -> None:
    assert firmware.rule_2_loop_bounds() == []


@pytest.mark.parametrize(
    "source",
    [
        "void f(int n) { for (int i = 0; i < n; i++) {} }",
        "void f(int n) { while (n > 0) { n--; } }",
        "void f(int n) { do { n--; } while (n > 0); }",
        "void helper_run(void) { for (;;) {} }",
    ],
)
def test_rule_2_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_2_loop_bounds() != []


def test_rule_3_no_allocation_after_init(firmware: Firmware) -> None:
    assert firmware.rule_3_allocation() == []


@pytest.mark.parametrize(
    "source",
    [
        "void f(void) { int *p = malloc(4); free(p); }",
        "static void g(void) { free(0); } void f_init(void) { g(); } void h(void) { g(); }",
        "void t_init(void) { xTaskCreate(0, 0, 0, 0, 0, 0); }",
        "void q_init(void) { xQueueCreate(1, 1); }",
    ],
)
def test_rule_3_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_3_allocation() != []


def test_rule_3_allows_allocation_in_init(tmp_path: Path) -> None:
    source = "static void g(void) { free(0); } void f_init(void) { g(); }"
    assert planted(tmp_path, source).rule_3_allocation() == []


def test_rule_4_functions_at_most_60_lines(firmware: Firmware) -> None:
    assert firmware.rule_4_function_length() == []


def test_rule_4_detects_planted(tmp_path: Path) -> None:
    source = "int f(int x) {\n" + "  x++;\n" * 60 + "  return x;\n}\n"
    assert planted(tmp_path, source).rule_4_function_length() != []


def test_rule_5_two_assertions_per_function(firmware: Firmware) -> None:
    assert firmware.rule_5_assertions() == []


def test_rule_5_detects_planted(tmp_path: Path) -> None:
    source = "int f(int x) { CHECK(x > 0); return x; }"
    assert planted(tmp_path, source).rule_5_assertions() != []


def test_rule_6_smallest_data_scope(firmware: Firmware) -> None:
    assert firmware.rule_6_globals() == []


@pytest.mark.parametrize(
    "source",
    [
        "int counter;",
        "struct s { int a; } shared;",
        "static int only_f; void f(void) { only_f++; }",
        "static int shared; void f(void) { shared++; } void g(void) { shared--; }",
    ],
)
def test_rule_6_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_6_globals() != []


def test_rule_6_allows_constants(tmp_path: Path) -> None:
    source = "static const int k = 1; enum { E = 2 }; typedef int t; extern int e; int p(void);"
    assert planted(tmp_path, source).rule_6_globals() == []


def test_rule_7_check_returns() -> None:
    assert missing_flags(strict_cmake_files(), UNUSED_RESULT_FLAGS) == []
    assert tidy_problems(CLANG_TIDY, RETURN_CHECKS) == []


@pytest.mark.parametrize(
    ("cmake", "tidy"),
    [
        ("set(F -Wall)\n", GOOD_TIDY),
        (
            GOOD_CMAKE,
            "Checks: >\n  bugprone-*,\n  cert-*,\n  -cert-err33-c\nWarningsAsErrors: '*'\n",
        ),
        (GOOD_CMAKE, "Checks: >\n  cert-*\nWarningsAsErrors: '*'\n"),
    ],
)
def test_rule_7_detects_planted(tmp_path: Path, cmake: str, tidy: str) -> None:
    cmake_file = planted_file(tmp_path, "CMakeLists.txt", cmake)
    tidy_file = planted_file(tmp_path, ".clang-tidy", tidy)
    found = missing_flags([cmake_file], UNUSED_RESULT_FLAGS) + tidy_problems(
        tidy_file, RETURN_CHECKS
    )
    assert found != []


def test_rule_8_limited_preprocessor(firmware: Firmware) -> None:
    assert firmware.rule_8_preprocessor() == []


@pytest.mark.parametrize(
    "source",
    [
        "#define JOIN(a, b) a##b\n",
        "#define LOG(...) printf(__VA_ARGS__)\n",
        "#define SQUARE(x) ((x) * (x))\n",
        "#if DEBUG\n#endif\n",
        "#ifdef DEBUG\n#endif\n",
        "#ifndef PLANTED_H\n#define OTHER_H\n#endif\n",
        "#define CHECK(cond) ((cond) ? (void)0 : check_failed(__FILE__, __LINE__))\n",
    ],
)
def test_rule_8_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_8_preprocessor() != []


def test_rule_8_allows_guard_constant_and_include(tmp_path: Path) -> None:
    source = '#ifndef PLANTED_H\n#define PLANTED_H\n#include "x.h"\n#define LIMIT 10\n#endif\n'
    assert planted(tmp_path, source).rule_8_preprocessor() == []


def test_rule_9_restricted_pointers(firmware: Firmware) -> None:
    assert firmware.rule_9_pointers() == []


@pytest.mark.parametrize(
    "source",
    [
        "void f(int **p) { (void)p; }",
        "void f(char * const * p) { (void)p; }",
        "void (*hook)(void);",
        "void g(void) {} void f(void) { register_cb(g); }",
        "void g(void) {} void f(void) { cb = &g; }",
    ],
)
def test_rule_9_detects_planted(tmp_path: Path, source: str) -> None:
    assert planted(tmp_path, source).rule_9_pointers() != []


def test_rule_10_all_warnings_and_static_analysis() -> None:
    assert missing_flags(strict_cmake_files(), WARNING_FLAGS) == []
    assert tidy_problems(CLANG_TIDY, ()) == []
    for runner in (PRE_COMMIT, CI):
        text = runner.read_text(encoding="utf-8")
        assert CPPCHECK_STRICT in text
        assert CLANG_TIDY_RUN in text


@pytest.mark.parametrize(
    ("cmake", "tidy"),
    [
        ("set(F -Wall -Wextra -Werror)\n", GOOD_TIDY),
        (GOOD_CMAKE, "Checks: >\n  bugprone-*\nWarningsAsErrors: ''\n"),
    ],
)
def test_rule_10_detects_planted(tmp_path: Path, cmake: str, tidy: str) -> None:
    cmake_file = planted_file(tmp_path, "CMakeLists.txt", cmake)
    tidy_file = planted_file(tmp_path, ".clang-tidy", tidy)
    assert missing_flags([cmake_file], WARNING_FLAGS) + tidy_problems(tidy_file, ()) != []


def test_bounded_functions_only(firmware: Firmware) -> None:
    assert firmware.extra_bounded_functions() == []


@pytest.mark.parametrize(
    "call",
    [
        "strcmp(a, b)",
        "strcpy(a, b)",
        "strcat(a, b)",
        "strlen(a)",
        "sprintf(a, b)",
        "vsprintf(a, b, c)",
        "gets(a)",
        "atoi(a)",
        "atol(a)",
    ],
)
def test_bounded_functions_only_detects_planted(tmp_path: Path, call: str) -> None:
    source = f"void f(char *a, char *b, int c) {{ (void){call}; }}"
    assert planted(tmp_path, source).extra_bounded_functions() != []
