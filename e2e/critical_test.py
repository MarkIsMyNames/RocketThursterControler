from pathlib import Path

from markcom.critical import check_project

CRITICAL_SETTINGS = Path(__file__).parent.parent / "firmware" / "critical.json"


def test_firmware_meets_nasa_and_misra_rules() -> None:
    assert check_project(CRITICAL_SETTINGS) == {}
