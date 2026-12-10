from datetime import datetime
from enum import IntEnum
from typing import Final

from bridge.codec import DiagFrame, SampleFlag, StatsFrame

FRAME_TIME_STEP_S: Final[int] = 4
FRAME_TIME_WRAP: Final[int] = 1 << 11
SAMPLE_PERIOD_S: Final[int] = 1
TEMP_STEP_C: Final[int] = 4


class ResetReason(IntEnum):
    ESP_RST_UNKNOWN = 0
    ESP_RST_POWERON = 1
    ESP_RST_EXT = 2
    ESP_RST_SW = 3
    ESP_RST_PANIC = 4
    ESP_RST_INT_WDT = 5
    ESP_RST_TASK_WDT = 6
    ESP_RST_WDT = 7
    ESP_RST_DEEPSLEEP = 8
    ESP_RST_BROWNOUT = 9
    ESP_RST_SDIO = 10
    ESP_RST_USB = 11
    ESP_RST_JTAG = 12
    ESP_RST_EFUSE = 13
    ESP_RST_PWR_GLITCH = 14
    ESP_RST_CPU_LOCKUP = 15


POWER_LOSS_REASONS: Final[frozenset[ResetReason]] = frozenset({
    ResetReason.ESP_RST_POWERON,
    ResetReason.ESP_RST_BROWNOUT,
})


class TimeUnwrapper:
    def __init__(self) -> None:
        self._last_raw: int | None = None
        self._wraps: int = 0

    def unwrap(self, time_4s: int) -> int:
        # a short step back is a late or repeated frame, not a wrap
        if self._last_raw is not None and self._last_raw - time_4s > FRAME_TIME_WRAP // 2:
            self._wraps += 1
        self._last_raw = time_4s
        return (self._wraps * FRAME_TIME_WRAP + time_4s) * FRAME_TIME_STEP_S

    def on_diag(self, frame: DiagFrame) -> None:
        """Power loss restarts the rocket's mission clock at 0, so unwrapping starts again."""
        if ResetReason(frame.reason) in POWER_LOSS_REASONS:
            self._last_raw = None
            self._wraps = 0


def stats_to_json(
    frame: StatsFrame, unwrap: TimeUnwrapper, received_at: datetime
) -> list[dict[str, object]]:
    start_s: int = unwrap.unwrap(frame.time_4s)
    return [
        {
            "mission_time_s": start_s + index * SAMPLE_PERIOD_S,
            "flight": frame.flight,
            "thrust_pct": sample.thrust_pct,
            "max_temp_c": sample.temp_4c * TEMP_STEP_C,
            "fuel_left_pct": sample.fuel_left_pct,
            "low_fuel": SampleFlag.LOW_FUEL in sample.flags,
            "no_profile": SampleFlag.NO_PROFILE in sample.flags,
            "sensor_fault": SampleFlag.SENSOR_FAULT in sample.flags,
            "received_at": received_at.isoformat(),
        }
        for index, sample in enumerate(frame.samples)
    ]


def diag_to_json(frame: DiagFrame, received_at: datetime) -> dict[str, object]:
    return {
        "reset_reason": ResetReason(frame.reason).name,
        "received_at": received_at.isoformat(),
    }
