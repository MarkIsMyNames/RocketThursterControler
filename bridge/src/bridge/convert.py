from datetime import datetime
from typing import Final

from bridge._protocol import lib
from bridge.codec import DiagFrame, SampleFlag, StatsFrame

FRAME_TIME_STEP_S: Final[int] = lib.PROTO_FRAME_TIME_STEP_S
FRAME_TIME_WRAP: Final[int] = 1 << lib.PROTO_TIME_4S_BITS
SAMPLE_PERIOD_S: Final[int] = 1
TEMP_STEP_C: Final[int] = lib.PROTO_TEMP_STEP_C
PROTOCOL_RESET_PREFIX: Final[str] = "PROTO_RESET_"
# the JSON keeps ESP-IDF's names, which Grafana already shows
JSON_RESET_PREFIX: Final[str] = "ESP_RST_"
RESET_REASON_NAMES: Final[dict[int, str]] = {
    getattr(lib, name): JSON_RESET_PREFIX + name.removeprefix(PROTOCOL_RESET_PREFIX)
    for name in dir(lib)
    if name.startswith(PROTOCOL_RESET_PREFIX)
}
POWER_LOSS_REASONS: Final[frozenset[int]] = frozenset({
    lib.PROTO_RESET_POWERON,
    lib.PROTO_RESET_BROWNOUT,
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
        if frame.reason in POWER_LOSS_REASONS:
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
        "reset_reason": RESET_REASON_NAMES[frame.reason],
        "received_at": received_at.isoformat(),
    }
