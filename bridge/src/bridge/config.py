from ipaddress import IPv4Address
from typing import Annotated, Final, Self
from urllib.parse import SplitResult, urlsplit

from markcom.config import BaseAppConfig
from markcom.secrets import BaseSecrets
from pydantic import AfterValidator, Field, SecretStr, model_validator

MAX_PROTOCOL_VERSION: Final[int] = 15
MAX_TEMP_C: Final[int] = 1020
MAX_ADC_MV: Final[int] = 3300
MAX_QUEUE_DEPTH: Final[int] = 1024
MAX_PROFILE_POINTS: Final[int] = 128
MAX_PERCENT: Final[int] = 100
MAX_OHM: Final[int] = 1_000_000
MAX_TANK_G: Final[int] = 100_000
MAX_MS: Final[int] = 10_000
MAX_SECONDS: Final[int] = 3600
MAX_BUFFER_BYTES: Final[int] = 4096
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

type Percent = Annotated[int, Field(ge=0, le=MAX_PERCENT)]
type Celsius = Annotated[int, Field(ge=0, le=MAX_TEMP_C)]
type Millis = Annotated[int, Field(ge=1, le=MAX_MS)]
type Seconds = Annotated[int, Field(ge=1, le=MAX_SECONDS)]
type Ohms = Annotated[int, Field(ge=1, le=MAX_OHM)]
type PercentPerSecond = Annotated[int, Field(ge=1, le=MAX_PERCENT)]
type QueueDepth = Annotated[int, Field(ge=2, le=MAX_QUEUE_DEPTH)]
type Text = Annotated[str, Field(min_length=1)]


class RocketConfig(BaseAppConfig):
    protocol_version: Annotated[int, Field(ge=0, le=MAX_PROTOCOL_VERSION)]
    derate_start_c: Celsius
    derate_zero_c: Celsius
    rise_shutdown_c_per_s: Annotated[int, Field(ge=1, le=MAX_TEMP_C)]
    rise_min_c: Celsius
    slew_up_pct_per_s: PercentPerSecond
    slew_down_pct_per_s: PercentPerSecond
    critical_recheck_s: Seconds
    tank_g: Annotated[int, Field(ge=1, le=MAX_TANK_G)]
    flow_g_per_s_full: Annotated[int, Field(ge=1, le=1000)]
    low_fuel_confirm_count: Annotated[int, Field(ge=1, le=MAX_PERCENT)]
    low_fuel_read_period_ms: Millis
    stats_sample_period_s: Seconds
    stats_samples_per_frame: Annotated[
        int, Field(ge=STATS_SAMPLES_PER_FRAME, le=STATS_SAMPLES_PER_FRAME)
    ]
    watchdog_timeout_ms: Millis
    supervisor_wait_ms: Millis
    profile_points: Annotated[int, Field(ge=1, le=MAX_PROFILE_POINTS)]
    queue_status: QueueDepth
    queue_frame: QueueDepth
    queue_command: QueueDepth
    queue_result: QueueDepth
    control_period_ms: Millis
    ntc_beta: Annotated[int, Field(ge=1, le=MAX_MS)]
    ntc_ohm: Ohms
    fixed_ohm: Ohms
    adc_mv_min: Annotated[int, Field(ge=0, le=MAX_ADC_MV)]
    adc_mv_max: Annotated[int, Field(ge=0, le=MAX_ADC_MV)]
    broker_uri: BrokerUri
    topic_prefix: Text
    mqtt_keepalive_s: Seconds
    mqtt_reconnect_s: Seconds
    mqtt_buffer_bytes: Annotated[int, Field(ge=1, le=MAX_BUFFER_BYTES)]
    command_resend_ms: Millis
    bridge_state_path: Text
    protocol_lib_path: Text

    @model_validator(mode="after")
    def check_ordering(self) -> Self:
        if not self.derate_start_c < self.derate_zero_c:
            message: str = "need derate_start_c < derate_zero_c"
            raise ValueError(message)
        if not self.adc_mv_min < self.adc_mv_max:
            message = "need adc_mv_min < adc_mv_max"
            raise ValueError(message)
        if not self.supervisor_wait_ms < self.watchdog_timeout_ms:
            message = "need supervisor_wait_ms < watchdog_timeout_ms"
            raise ValueError(message)
        queues: tuple[int, ...] = (
            self.queue_status,
            self.queue_frame,
            self.queue_command,
            self.queue_result,
        )
        if any(depth & (depth - 1) for depth in queues):
            message = "queue depths must be powers of two"
            raise ValueError(message)
        return self

    def broker_address(self) -> tuple[str, int]:
        parts: SplitResult = urlsplit(self.broker_uri)
        return str(IPv4Address(parts.hostname)), parts.port or DEFAULT_MQTT_PORT


class RocketSecrets(BaseSecrets):
    wifi_ssid: Annotated[SecretStr, Field(min_length=1)]
    wifi_password: Annotated[SecretStr, Field(min_length=1)]
    mqtt_user: Annotated[SecretStr, Field(min_length=1)]
    mqtt_password: Annotated[SecretStr, Field(min_length=1)]


class BridgeSecrets(BaseSecrets):
    mqtt_user: Annotated[SecretStr, Field(min_length=1)]
    mqtt_password: Annotated[SecretStr, Field(min_length=1)]
