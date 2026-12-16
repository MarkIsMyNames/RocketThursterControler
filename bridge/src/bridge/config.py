import re
from ipaddress import IPv4Address
from pathlib import Path
from typing import Annotated, Final, Self
from urllib.parse import SplitResult, urlsplit

from markcom.config import BaseAppConfig, NonEmptyText, StrictModel
from markcom.secrets import BaseSecrets, NonEmptySecret
from pydantic import AfterValidator, Field, model_validator

# 4-bit field in every frame
MAX_PROTOCOL_VERSION: Final[int] = 15
# STATS carries temperature in 8 bits of 4 °C
MAX_TEMP_C: Final[int] = 1020
# the ADC reads up to the 3.3 V rail
MAX_ADC_MV: Final[int] = 3300
# PROFILE_ACK carries points - 1 in 7 bits
MAX_PROFILE_POINTS: Final[int] = 128
MAX_PERCENT: Final[int] = 100
# fuel_debounce_init takes a uint8_t
MAX_CONFIRM_COUNT: Final[int] = 255
STATS_SAMPLES_PER_FRAME: Final[int] = 4
MQTT_SCHEME: Final[str] = "mqtt"
DEFAULT_MQTT_PORT: Final[int] = 1883


# mqtt://<IPv4>[:port]: the rocket does no DNS lookup, so a host name is rejected here
def _check_broker_uri(uri: str) -> str:
    parts: SplitResult = urlsplit(uri)
    if parts.scheme != MQTT_SCHEME or parts.hostname is None:
        message: str = f"broker_uri must be mqtt://<IPv4 address>[:port], got {uri!r}"
        raise ValueError(message)
    IPv4Address(parts.hostname)
    _ = parts.port
    return uri


type BrokerUri = Annotated[str, AfterValidator(_check_broker_uri)]

type Celsius = Annotated[int, Field(ge=0, le=MAX_TEMP_C)]
type Millis = Annotated[int, Field(ge=1)]
type Seconds = Annotated[int, Field(ge=1)]
type Ohms = Annotated[int, Field(ge=1)]
type PercentPerSecond = Annotated[int, Field(ge=1, le=MAX_PERCENT)]
type QueueDepth = Annotated[int, Field(ge=1)]
type ProtocolVersion = Annotated[int, Field(ge=0, le=MAX_PROTOCOL_VERSION)]
type ProfilePoints = Annotated[int, Field(ge=1, le=MAX_PROFILE_POINTS)]
type Grams = Annotated[int, Field(ge=1)]
type GramsPerSecond = Annotated[int, Field(ge=1)]
type ConfirmCount = Annotated[int, Field(ge=1, le=MAX_CONFIRM_COUNT)]
type SamplesPerFrame = Annotated[int, Field(ge=STATS_SAMPLES_PER_FRAME, le=STATS_SAMPLES_PER_FRAME)]
type NtcBeta = Annotated[int, Field(ge=1)]
type Millivolts = Annotated[int, Field(ge=0, le=MAX_ADC_MV)]
type BufferBytes = Annotated[int, Field(ge=1)]


class Protocol(StrictModel):
    version: ProtocolVersion
    lib_path: NonEmptyText


class Temperature(StrictModel):
    derate_start_c: Celsius
    derate_zero_c: Celsius
    rise_shutdown_c_per_s: Celsius
    rise_min_c: Celsius
    critical_recheck_s: Seconds

    @model_validator(mode="after")
    def check_derate_order(self) -> Self:
        if not self.derate_start_c < self.derate_zero_c:
            message: str = "need derate_start_c < derate_zero_c"
            raise ValueError(message)
        return self


class Thrust(StrictModel):
    slew_up_pct_per_s: PercentPerSecond
    slew_down_pct_per_s: PercentPerSecond
    profile_points: ProfilePoints


class Fuel(StrictModel):
    tank_g: Grams
    flow_g_per_s_full: GramsPerSecond
    low_confirm_count: ConfirmCount
    low_read_period_ms: Millis


class Stats(StrictModel):
    sample_period_s: Seconds
    samples_per_frame: SamplesPerFrame


class Timing(StrictModel):
    control_period_ms: Millis
    watchdog_timeout_ms: Millis
    supervisor_wait_ms: Millis

    @model_validator(mode="after")
    def check_watchdog_order(self) -> Self:
        if not self.supervisor_wait_ms < self.watchdog_timeout_ms:
            message: str = "need supervisor_wait_ms < watchdog_timeout_ms"
            raise ValueError(message)
        return self


class Queue(StrictModel):
    status: QueueDepth
    frame: QueueDepth
    command: QueueDepth
    result: QueueDepth


class Sensor(StrictModel):
    ntc_beta: NtcBeta
    ntc_ohm: Ohms
    fixed_ohm: Ohms
    adc_mv_min: Millivolts
    adc_mv_max: Millivolts

    @model_validator(mode="after")
    def check_adc_order(self) -> Self:
        if not self.adc_mv_min < self.adc_mv_max:
            message: str = "need adc_mv_min < adc_mv_max"
            raise ValueError(message)
        return self


class Mqtt(StrictModel):
    broker_uri: BrokerUri
    topic_prefix: NonEmptyText
    down_topic: NonEmptyText
    up_topic: NonEmptyText
    cmd_topic: NonEmptyText
    stats_topic: NonEmptyText
    diag_topic: NonEmptyText
    keepalive_s: Seconds
    reconnect_s: Seconds
    buffer_bytes: BufferBytes
    command_resend_ms: Millis

    def broker_address(self) -> tuple[str, int]:
        parts: SplitResult = urlsplit(self.broker_uri)
        return str(IPv4Address(parts.hostname)), parts.port or DEFAULT_MQTT_PORT


class BridgeConfig(StrictModel):
    state_path: NonEmptyText


class Clangd(StrictModel):
    host_build: Path
    firmware_builds: list[Path] = Field(min_length=1)
    editor_dir: Path
    tidy_dir: Path
    gcc: NonEmptyText
    picolibc_include: Path
    editor_compiler: NonEmptyText
    # the toolchain's generic xtensa config goes last, so the esp32 one wins
    tidy_compiler: NonEmptyText
    target_files: re.Pattern[str]
    system_header_dirs: list[NonEmptyText]
    gcc_only_flags: frozenset[NonEmptyText]


class RocketConfig(BaseAppConfig):
    protocol: Protocol
    temperature: Temperature
    thrust: Thrust
    fuel: Fuel
    stats: Stats
    timing: Timing
    queue: Queue
    sensor: Sensor
    mqtt: Mqtt
    bridge: BridgeConfig
    clangd: Clangd


# .env is shared with the rocket's build, so the bridge accepts the Wi-Fi keys without needing them
class BridgeSecrets(BaseSecrets):
    mqtt_user: NonEmptySecret
    mqtt_password: NonEmptySecret
    wifi_ssid: NonEmptySecret | None = None
    wifi_password: NonEmptySecret | None = None


# the rocket also joins Wi-Fi, so it needs those credentials
class RocketSecrets(BridgeSecrets):
    wifi_ssid: NonEmptySecret
    wifi_password: NonEmptySecret
