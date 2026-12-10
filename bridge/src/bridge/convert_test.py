from datetime import UTC, datetime
from typing import Final

import pytest

from bridge.codec import DiagFrame, SampleFlag, StatsFrame, StatsSample
from bridge.convert import TimeUnwrapper, diag_to_json, stats_to_json

RECEIVED_AT: Final[datetime] = datetime(2026, 12, 9, 12, 0, tzinfo=UTC)
RECEIVED_TEXT: Final[str] = "2026-12-09T12:00:00+00:00"


def stats_frame(time_4s: int) -> StatsFrame:
    return StatsFrame(
        time_4s=time_4s,
        flight=True,
        samples=(
            StatsSample(50, 150, 90, SampleFlag(0)),
            StatsSample(60, 151, 89, SampleFlag.LOW_FUEL),
            StatsSample(0, 152, 88, SampleFlag.NO_PROFILE),
            StatsSample(0, 255, 87, SampleFlag.SENSOR_FAULT | SampleFlag.LOW_FUEL),
        ),
    )


def test_stats_frame_becomes_four_samples_one_second_apart() -> None:
    assert stats_to_json(stats_frame(10), TimeUnwrapper(), RECEIVED_AT) == [
        {
            "mission_time_s": 40,
            "flight": True,
            "thrust_pct": 50,
            "max_temp_c": 600,
            "fuel_left_pct": 90,
            "low_fuel": False,
            "no_profile": False,
            "sensor_fault": False,
            "received_at": RECEIVED_TEXT,
        },
        {
            "mission_time_s": 41,
            "flight": True,
            "thrust_pct": 60,
            "max_temp_c": 604,
            "fuel_left_pct": 89,
            "low_fuel": True,
            "no_profile": False,
            "sensor_fault": False,
            "received_at": RECEIVED_TEXT,
        },
        {
            "mission_time_s": 42,
            "flight": True,
            "thrust_pct": 0,
            "max_temp_c": 608,
            "fuel_left_pct": 88,
            "low_fuel": False,
            "no_profile": True,
            "sensor_fault": False,
            "received_at": RECEIVED_TEXT,
        },
        {
            "mission_time_s": 43,
            "flight": True,
            "thrust_pct": 0,
            "max_temp_c": 1020,
            "fuel_left_pct": 87,
            "low_fuel": True,
            "no_profile": False,
            "sensor_fault": True,
            "received_at": RECEIVED_TEXT,
        },
    ]


@pytest.mark.parametrize(
    ("raw_times", "expected_s"),
    [
        ([0, 1, 2], [0, 4, 8]),
        ([2046, 2047, 0, 1], [8184, 8188, 8192, 8196]),
        ([2047, 0, 2047, 0], [8188, 8192, 16380, 16384]),
        ([10, 9, 11], [40, 36, 44]),
        ([1500, 400], [6000, 9792]),
        ([1000, 100], [4000, 400]),
    ],
)
def test_frame_time_unwraps_from_previous_frame(
    raw_times: list[int], expected_s: list[int]
) -> None:
    unwrap: TimeUnwrapper = TimeUnwrapper()
    assert [unwrap.unwrap(raw) for raw in raw_times] == expected_s


@pytest.mark.parametrize(
    ("reason", "restarts"), [(1, True), (9, True), (3, False), (4, False), (6, False)]
)
def test_power_loss_diag_restarts_the_mission_clock(reason: int, *, restarts: bool) -> None:
    unwrap: TimeUnwrapper = TimeUnwrapper()
    _ = [unwrap.unwrap(raw) for raw in (2046, 2047, 0)]
    unwrap.on_diag(DiagFrame(reason))
    assert unwrap.unwrap(1) == (4 if restarts else 8196)


@pytest.mark.parametrize(
    ("reason", "name"), [(0, "ESP_RST_UNKNOWN"), (4, "ESP_RST_PANIC"), (15, "ESP_RST_CPU_LOCKUP")]
)
def test_diag_becomes_reset_reason_name(reason: int, name: str) -> None:
    assert diag_to_json(DiagFrame(reason), RECEIVED_AT) == {
        "reset_reason": name,
        "received_at": RECEIVED_TEXT,
    }
