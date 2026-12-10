import re
import tomllib
from collections.abc import Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Final

import lizard

from helpers.callgraph import CallGraph

TOKEN_RE: Final = re.compile(
    r"""
    (?P<comment>//[^\n]*|/\*.*?\*/)
    |(?P<directive>^[ \t]*\#(?:\\\n|[^\n])*)
    |(?P<string>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
    |(?P<ident>[A-Za-z_]\w*)
    |(?P<number>\.?\d(?:[\w.]|[eEpP][+-])*)
    |(?P<punct>->|\+\+|--|<<=?|>>=?|[<>!=]=|&&|\|\||\#\#|[-+*/%&|^]=|\.\.\.|\S)
    """,
    re.DOTALL | re.MULTILINE | re.VERBOSE,
)
MAX_FUNCTION_LINES: Final = 60
MIN_ASSERTIONS: Final = 2
ASSERTION_NAMES: Final = frozenset({"CHECK", "configASSERT"})
BANNED_CALLS: Final = frozenset({
    "strcmp",
    "strcpy",
    "strcat",
    "strlen",
    "sprintf",
    "vsprintf",
    "gets",
    "atoi",
    "atol",
})
JUMP_NAMES: Final = frozenset({"goto", "setjmp", "longjmp"})
HEAP_CALLS: Final = frozenset({
    "malloc",
    "calloc",
    "realloc",
    "free",
    "pvPortMalloc",
    "vPortFree",
    "heap_caps_malloc",
})
DYNAMIC_RTOS_CALLS: Final = frozenset({
    "xTaskCreate",
    "xTaskCreatePinnedToCore",
    "xQueueCreate",
    "xTimerCreate",
    "xSemaphoreCreateBinary",
    "xSemaphoreCreateMutex",
    "xSemaphoreCreateCounting",
    "xEventGroupCreate",
    "xStreamBufferCreate",
    "xMessageBufferCreate",
})
INIT_SUFFIX: Final = "_init"
FOR_CLAUSES: Final = 3
GUARD_DIRECTIVES: Final = 2
LOOP_COUNTER_RE: Final = re.compile(
    r"^\w+\s*<=?\s*(?:\(\s*\w+\s*\)\s*)?(?:[A-Z][A-Z0-9_]*|\d+[uUlL]*)$"
)
CONSTANT_DEFINE_RE: Final = re.compile(r"^#\s*define\s+[A-Z][A-Z0-9_]*\s+\(?-?[\w.]+\)?$")
GUARD_IFNDEF_RE: Final = re.compile(r"^#\s*ifndef\s+([A-Z][A-Z0-9_]*_H)$")
GUARD_DEFINE_RE: Final = re.compile(r"^#\s*define\s+([A-Z][A-Z0-9_]*_H)$")
ALLOWED_DIRECTIVE_RE: Final = re.compile(r"^#\s*(?:include\s+[<\"][\w./]+[>\"]|endif)$")
CHECK_DEFINE: Final = "#define CHECK(cond) ((cond) ? (void)0 : check_failed(__FILE__, __LINE__))"
DECL_SKIP_WORDS: Final = frozenset({"typedef", "extern", "_Static_assert", "static_assert"})
CONST_WORD: Final = "const"
STATIC_WORD: Final = "static"
ADDRESS_CONTEXT: Final = frozenset({"(", ",", "=", "&", "return", "?", ":"})


@dataclass(frozen=True)
class Token:
    kind: str
    text: str
    line: int


@dataclass(frozen=True)
class Function:
    path: Path
    name: str
    body: tuple[Token, ...]


@dataclass(frozen=True)
class Allowlists:
    super_loops: frozenset[str]
    callbacks: frozenset[str]
    assertion_exempt: frozenset[str]
    globals: frozenset[str]

    @staticmethod
    def load(path: Path) -> "Allowlists":
        table = tomllib.loads(path.read_text(encoding="utf-8"))

        def names(section: str) -> frozenset[str]:
            entries: list[dict[str, str]] = table[section]
            return frozenset(entry["name"] for entry in entries)

        return Allowlists(
            super_loops=names("super_loops"),
            callbacks=names("callbacks"),
            assertion_exempt=names("assertion_exempt"),
            globals=names("globals"),
        )


def tokenize(source: str) -> list[Token]:
    return [
        Token(kind, match.group(), source.count("\n", 0, match.start()) + 1)
        for match in TOKEN_RE.finditer(source)
        for kind in (match.lastgroup or "",)
        if kind != "comment"
    ]


def code_tokens(tokens: Sequence[Token]) -> list[Token]:
    return [token for token in tokens if token.kind != "directive"]


def matching_close(tokens: Sequence[Token], start: int) -> int:
    pairs = {"(": ")", "{": "}", "[": "]"}
    opener = tokens[start].text
    depth = 0
    for index in range(start, len(tokens)):
        depth += (tokens[index].text == opener) - (tokens[index].text == pairs[opener])
        if depth == 0:
            return index
    return len(tokens) - 1


@dataclass(frozen=True)
class SourceFile:
    path: Path
    tokens: tuple[Token, ...]

    @staticmethod
    def read(path: Path) -> "SourceFile":
        return SourceFile(path, tuple(tokenize(path.read_text(encoding="utf-8"))))

    def top_level(self) -> Iterator[tuple[Token, ...]]:
        tokens = code_tokens(self.tokens)
        group_start = 0
        index = 0
        while index < len(tokens):
            text = tokens[index].text
            if text in {"(", "["}:
                index = matching_close(tokens, index)
            elif text == "{":
                close = matching_close(tokens, index)
                is_function = index > 0 and tokens[index - 1].text == ")"
                index = close
                if is_function:
                    yield tuple(tokens[group_start : close + 1])
                    group_start = close + 1
            elif text == ";":
                yield tuple(tokens[group_start : index + 1])
                group_start = index + 1
            index += 1

    def functions(self) -> list[Function]:
        found: list[Function] = []
        for group in self.top_level():
            if group[-1].text != "}" or not any(t.text == "(" for t in group):
                continue
            paren = next(i for i, t in enumerate(group) if t.text == "(")
            brace = next(i for i, t in enumerate(group) if t.text == "{")
            found.append(Function(self.path, group[paren - 1].text, group[brace:]))
        return found

    def mutable_globals(self) -> list[tuple[str, bool]]:
        found: list[tuple[str, bool]] = []
        for group in self.top_level():
            words = {t.text for t in group}
            if group[-1].text != ";" or words & DECL_SKIP_WORDS or CONST_WORD in words:
                continue
            declarator = _declarator(group)
            if declarator is not None:
                found.append((declarator, STATIC_WORD in words))
        return found


def _declarator(group: Sequence[Token]) -> str | None:
    depth = 0
    last_ident: str | None = None
    for token in group:
        if depth == 0 and token.text in {"=", "[", ";", ","}:
            return last_ident
        if depth == 0 and token.text == "(":
            return None
        if token.text == "{":
            last_ident = None
        depth += (token.text in {"{", "("}) - (token.text in {"}", ")"})
        if depth == 0 and token.kind == "ident":
            last_ident = token.text
    return None


@dataclass(frozen=True)
class Firmware:
    files: tuple[SourceFile, ...]
    allow: Allowlists

    @staticmethod
    def scan(paths: Sequence[Path], allow: Allowlists) -> "Firmware":
        return Firmware(tuple(SourceFile.read(p) for p in sorted(paths)), allow)

    def functions(self) -> list[Function]:
        return [f for source in self.files for f in source.functions()]

    def call_graph(self) -> CallGraph:
        functions = self.functions()
        defined = {f.name for f in functions}
        return CallGraph({
            f.name: {name for name in called_names(f.body) if name in defined} for f in functions
        })

    def rule_1_jumps_and_recursion(self) -> list[str]:
        jumps = [
            f"{source.path}:{t.line}: {t.text}"
            for source in self.files
            for t in source.tokens
            if t.text in JUMP_NAMES
        ]
        return jumps + [f"recursion: {' -> '.join(c)}" for c in self.call_graph().cycles()]

    def rule_2_loop_bounds(self) -> list[str]:
        return [
            f"{f.path}:{f.body[i].line}: {f.name} has an unbounded {f.body[i].text}"
            for f in self.functions()
            for i in range(len(f.body))
            if f.body[i].text in {"for", "while", "do"}
            and not (_is_bounded_for(f.body, i) or _is_allowed_super_loop(f, i, self.allow))
        ]

    def rule_3_allocation(self) -> list[str]:
        functions = self.functions()
        dynamic = [
            f"{f.path}: {f.name} calls {name}"
            for f in functions
            for name in called_names(f.body) & DYNAMIC_RTOS_CALLS
        ]
        allocators = {f.name for f in functions if called_names(f.body) & HEAP_CALLS}
        graph = self.call_graph()
        late = [
            f"allocation reachable outside *{INIT_SUFFIX}: {' <- '.join(path)}"
            for name in sorted(allocators)
            for path in graph.paths_to_roots(name, stop=lambda n: n.endswith(INIT_SUFFIX))
        ]
        return dynamic + late

    def rule_4_function_length(self) -> list[str]:
        return [
            f"{source.path}:{fn.start_line}: {fn.name} is {fn.length} lines"
            for source in self.files
            for fn in lizard.analyze_file(str(source.path)).function_list
            if fn.length > MAX_FUNCTION_LINES
        ]

    def rule_5_assertions(self) -> list[str]:
        return [
            f"{f.path}:{f.body[0].line}: {f.name} has {count} assertions"
            for f in self.functions()
            for count in (sum(t.text in ASSERTION_NAMES for t in f.body),)
            if count < MIN_ASSERTIONS and f.name not in self.allow.assertion_exempt
        ]

    def rule_6_globals(self) -> list[str]:
        return [
            f"{source.path}: mutable file-scope {name} (static={is_static})"
            for source in self.files
            for name, is_static in source.mutable_globals()
            if f"{source.path.name}:{name}" not in self.allow.globals
        ]

    def rule_8_preprocessor(self) -> list[str]:
        return [
            f"{source.path}:{line}: {text}"
            for source in self.files
            for line, text in _bad_directives(source)
        ]

    def rule_9_pointers(self) -> list[str]:
        functions = self.functions()
        defined = {f.name for f in functions}
        problems: list[str] = []
        for source in self.files:
            tokens = code_tokens(source.tokens)
            problems += [
                f"{source.path}:{a.line}: double pointer"
                for a, b in zip(_without_const(tokens), _without_const(tokens)[1:], strict=False)
                if a.text == "*" and b.text == "*"
            ]
            problems += [
                f"{source.path}:{tokens[i].line}: function pointer"
                for i in range(len(tokens) - 2)
                if tokens[i].text == "(" and tokens[i + 1].text == "*" and _fn_ptr_decl(tokens, i)
            ]
            problems += [
                f"{source.path}:{t.line}: address of {t.text} taken"
                for i, t in enumerate(tokens)
                if t.text in defined
                and t.text not in self.allow.callbacks
                and tokens[i - 1].text in ADDRESS_CONTEXT
                and (i + 1 == len(tokens) or tokens[i + 1].text != "(")
            ]
        return problems

    def extra_bounded_functions(self) -> list[str]:
        return [
            f"{f.path}: {f.name} calls {name}"
            for f in self.functions()
            for name in called_names(f.body) & BANNED_CALLS
        ]


def called_names(body: Sequence[Token]) -> set[str]:
    return {
        body[i].text
        for i in range(len(body) - 1)
        if body[i].kind == "ident" and body[i + 1].text == "("
    }


def _without_const(tokens: Sequence[Token]) -> list[Token]:
    return [t for t in tokens if t.text != CONST_WORD]


def _fn_ptr_decl(tokens: Sequence[Token], open_index: int) -> bool:
    close = matching_close(tokens, open_index)
    return close + 1 < len(tokens) and tokens[close + 1].text == "("


def _is_bounded_for(body: Sequence[Token], index: int) -> bool:
    if body[index].text != "for":
        return False
    close = matching_close(body, index + 1)
    header = " ".join(t.text for t in body[index + 2 : close]).split(";")
    if len(header) != FOR_CLAUSES:
        return False
    clauses = [c.strip() for c in header[1].split("&&")]
    return any(LOOP_COUNTER_RE.match(c.replace(" ", "")) for c in clauses)


def _is_allowed_super_loop(function: Function, index: int, allow: Allowlists) -> bool:
    body = function.body
    is_forever = [t.text for t in body[index : index + 4]] == ["for", "(", ";", ";"]
    return is_forever and function.name in allow.super_loops


def _bad_directives(source: SourceFile) -> list[tuple[int, str]]:
    directives = [t for t in source.tokens if t.kind == "directive"]
    texts = [" ".join(t.text.replace("\\\n", " ").split()) for t in directives]
    guard: set[int] = set()
    if (
        len(texts) >= GUARD_DIRECTIVES
        and (opener := GUARD_IFNDEF_RE.match(texts[0]))
        and (definer := GUARD_DEFINE_RE.match(texts[1]))
        and opener.group(1) == definer.group(1)
    ):
        guard = {0, 1}
    return [
        (directives[i].line, text)
        for i, text in enumerate(texts)
        if i not in guard
        and not ALLOWED_DIRECTIVE_RE.match(text)
        and not CONSTANT_DEFINE_RE.match(text)
        and not (text == CHECK_DEFINE and source.path.name == "check.h")
    ]
