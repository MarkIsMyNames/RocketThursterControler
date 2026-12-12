import ast
from pathlib import Path
from typing import Final

import pytest

from bridge._protocol import lib

STUB: Final[Path] = Path(__file__).with_name("_protocol.pyi")
LIB_CLASS: Final[str] = "_Lib"


def stub_lib_names() -> list[str]:
    tree: ast.Module = ast.parse(STUB.read_text(encoding="utf-8"))
    lib_class: ast.ClassDef = next(
        node for node in tree.body if isinstance(node, ast.ClassDef) and node.name == LIB_CLASS
    )
    return [
        node.target.id
        if isinstance(node, ast.AnnAssign) and isinstance(node.target, ast.Name)
        else node.name
        for node in lib_class.body
        if isinstance(node, ast.AnnAssign | ast.FunctionDef)
    ]


@pytest.mark.parametrize("name", stub_lib_names())
def test_every_name_the_stub_declares_exists_in_the_compiled_library(name: str) -> None:
    assert hasattr(lib, name)
