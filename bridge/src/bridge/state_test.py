from pathlib import Path

import pytest
from pydantic import ValidationError

from bridge.state import IdState


def test_missing_file_starts_both_counters_at_zero(tmp_path: Path) -> None:
    state: IdState = IdState(tmp_path / "state.json")
    assert (state.next_profile_id(), state.next_reset_id()) == (1, 1)


def test_reload_keeps_counters(tmp_path: Path) -> None:
    path: Path = tmp_path / "state.json"
    first: IdState = IdState(path)
    first.next_profile_id()
    first.next_profile_id()
    first.next_reset_id()
    reloaded: IdState = IdState(path)
    assert (reloaded.next_profile_id(), reloaded.next_reset_id()) == (3, 2)


@pytest.mark.parametrize(
    ("saved", "expected"),
    [
        ('{"profile_id": 65535, "reset_id": 255}', (0, 0)),
        ('{"profile_id": 9, "reset_id": 254}', (10, 255)),
    ],
)
def test_counters_wrap(tmp_path: Path, saved: str, expected: tuple[int, int]) -> None:
    path: Path = tmp_path / "state.json"
    path.write_text(saved, encoding="utf-8")
    state: IdState = IdState(path)
    assert (state.next_profile_id(), state.next_reset_id()) == expected


@pytest.mark.parametrize(
    "saved",
    ['{"profile_id": 1}', '{"profile_id": 1, "reset_id": 256}', "not json"],
)
def test_corrupt_file_fails(tmp_path: Path, saved: str) -> None:
    path: Path = tmp_path / "state.json"
    path.write_text(saved, encoding="utf-8")
    with pytest.raises(ValidationError):
        IdState(path)
