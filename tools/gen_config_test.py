from pathlib import Path
from typing import Final

from bridge.config import RocketSecrets

REPO_ROOT: Final[Path] = Path(__file__).parent.parent


def test_env_example_keys_match_secret_fields() -> None:
    lines: list[str] = (REPO_ROOT / ".env.example").read_text(encoding="utf-8").splitlines()
    keys: set[str] = {line.split("=", 1)[0] for line in lines if "=" in line}
    assert keys == {name.upper() for name in RocketSecrets.model_fields}


def test_env_example_has_a_placeholder_for_every_key() -> None:
    lines: list[str] = (REPO_ROOT / ".env.example").read_text(encoding="utf-8").splitlines()
    assignments: list[str] = [line for line in lines if "=" in line and not line.startswith("#")]
    assert assignments
    assert [line for line in assignments if line.endswith("=")] == []
