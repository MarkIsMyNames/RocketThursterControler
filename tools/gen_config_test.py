import json
import os
from pathlib import Path
from typing import Final

import pytest
from bridge.config import RocketConfig, RocketSecrets
from hypothesis import given
from hypothesis import strategies as st

from gen_config import main, render_defaults

REPO_ROOT: Final[Path] = Path(__file__).parent.parent
SECRET_VARIABLES: Final[dict[str, str]] = {
    "WIFI_SSID": "lab-net",
    "WIFI_PASSWORD": "pass-word",
    "MQTT_USER": "rocket",
    "MQTT_PASSWORD": "s3cret",
}
VALID_CONFIG: Final[dict[str, str | int]] = json.loads(
    (REPO_ROOT / "config.json").read_text(encoding="utf-8")
)
GOLDEN_DEFAULTS: Final[str] = """\
CONFIG_ROCKET_PROTOCOL_VERSION=0
CONFIG_ROCKET_DERATE_START_C=600
CONFIG_ROCKET_DERATE_ZERO_C=700
CONFIG_ROCKET_RISE_SHUTDOWN_C_PER_S=50
CONFIG_ROCKET_RISE_MIN_C=450
CONFIG_ROCKET_SLEW_UP_PCT_PER_S=25
CONFIG_ROCKET_SLEW_DOWN_PCT_PER_S=50
CONFIG_ROCKET_CRITICAL_RECHECK_S=30
CONFIG_ROCKET_TANK_G=5000
CONFIG_ROCKET_FLOW_G_PER_S_FULL=50
CONFIG_ROCKET_LOW_FUEL_CONFIRM_COUNT=10
CONFIG_ROCKET_LOW_FUEL_READ_PERIOD_MS=20
CONFIG_ROCKET_STATS_SAMPLE_PERIOD_S=1
CONFIG_ROCKET_STATS_SAMPLES_PER_FRAME=4
CONFIG_ROCKET_WATCHDOG_TIMEOUT_MS=2000
CONFIG_ROCKET_SUPERVISOR_WAIT_MS=1500
CONFIG_ROCKET_PROFILE_POINTS=128
CONFIG_ROCKET_QUEUE_STATUS=4
CONFIG_ROCKET_QUEUE_FRAME=64
CONFIG_ROCKET_QUEUE_COMMAND=8
CONFIG_ROCKET_QUEUE_RESULT=16
CONFIG_ROCKET_CONTROL_PERIOD_MS=10
CONFIG_ROCKET_NTC_BETA=3950
CONFIG_ROCKET_NTC_OHM=10000
CONFIG_ROCKET_FIXED_OHM=10000
CONFIG_ROCKET_ADC_MV_MIN=100
CONFIG_ROCKET_ADC_MV_MAX=3100
CONFIG_ROCKET_BROKER_URI="mqtt://192.0.2.1:1883"
CONFIG_ROCKET_TOPIC_PREFIX="cs4447/teamX/rocket"
CONFIG_ROCKET_MQTT_KEEPALIVE_S=10
CONFIG_ROCKET_MQTT_RECONNECT_S=2
CONFIG_ROCKET_MQTT_BUFFER_BYTES=512
CONFIG_ROCKET_COMMAND_RESEND_MS=500
CONFIG_ROCKET_BRIDGE_STATE_PATH="bridge/state.json"
CONFIG_ROCKET_PROTOCOL_LIB_PATH="build-host/libprotocol.so"
CONFIG_ROCKET_WIFI_SSID="lab-net"
CONFIG_ROCKET_WIFI_PASSWORD="pass-word"
CONFIG_ROCKET_MQTT_USER="rocket"
CONFIG_ROCKET_MQTT_PASSWORD="s3cret"
"""


@pytest.fixture
def folder(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    for name in SECRET_VARIABLES:
        monkeypatch.delenv(name, raising=False)
    # the pinned markcom reads .env from the working directory
    monkeypatch.chdir(tmp_path)
    return tmp_path


def run_main(
    folder: Path, config: dict[str, str | int], secrets: dict[str, str]
) -> tuple[int, Path]:
    config_path: Path = folder / "config.json"
    config_path.write_text(json.dumps(config), encoding="utf-8")
    lines: str = "".join(f"{name}={value}\n" for name, value in secrets.items())
    (folder / ".env").write_text(lines, encoding="utf-8")
    out: Path = folder / "sdkconfig.defaults.local"
    try:
        main(config_path, out)
    except SystemExit as error:
        return int(error.code or 0), out
    return 0, out


def test_valid_config_and_secrets_write_the_golden_defaults(folder: Path) -> None:
    code, out = run_main(folder, VALID_CONFIG, SECRET_VARIABLES)
    assert code == 0
    assert out.read_text(encoding="utf-8") == GOLDEN_DEFAULTS


def test_render_defaults_matches_the_golden_defaults() -> None:
    config: RocketConfig = RocketConfig.model_validate(VALID_CONFIG)
    secrets: RocketSecrets = RocketSecrets.model_validate({
        name.lower(): value for name, value in SECRET_VARIABLES.items()
    })
    assert render_defaults(config, secrets) == GOLDEN_DEFAULTS


def test_missing_key_exits_with_config_error(folder: Path) -> None:
    config: dict[str, str | int] = {k: v for k, v in VALID_CONFIG.items() if k != "tank_g"}
    code, out = run_main(folder, config, SECRET_VARIABLES)
    assert code == os.EX_CONFIG
    assert not out.exists()


def test_unknown_key_exits_with_config_error(folder: Path) -> None:
    code, out = run_main(folder, {**VALID_CONFIG, "surprise": 1}, SECRET_VARIABLES)
    assert code == os.EX_CONFIG
    assert not out.exists()


@pytest.mark.parametrize("name", sorted(SECRET_VARIABLES))
def test_empty_secret_exits_with_config_error(folder: Path, name: str) -> None:
    code, out = run_main(folder, VALID_CONFIG, {**SECRET_VARIABLES, name: ""})
    assert code == os.EX_CONFIG
    assert not out.exists()


@pytest.mark.parametrize("name", sorted(SECRET_VARIABLES))
def test_missing_secret_exits_with_config_error(folder: Path, name: str) -> None:
    secrets: dict[str, str] = {k: v for k, v in SECRET_VARIABLES.items() if k != name}
    code, out = run_main(folder, VALID_CONFIG, secrets)
    assert code == os.EX_CONFIG
    assert not out.exists()


@pytest.mark.parametrize(
    ("key", "value"),
    [
        ("low_fuel_confirm_count", 0),
        ("profile_points", 129),
        ("queue_frame", 60),
        ("protocol_version", 16),
        ("derate_start_c", 800),
        ("supervisor_wait_ms", 2000),
        ("adc_mv_min", 3100),
        ("tank_g", -1),
        ("tank_g", "5000"),
        ("broker_uri", "mqtt://broker.example.org:1883"),
        ("broker_uri", "http://192.0.2.1:1883"),
        ("broker_uri", "mqtt://192.0.2.1:99999"),
    ],
)
def test_out_of_range_value_exits_with_config_error(
    folder: Path, key: str, value: str | int
) -> None:
    code, out = run_main(folder, {**VALID_CONFIG, key: value}, SECRET_VARIABLES)
    assert code == os.EX_CONFIG
    assert not out.exists()


def test_env_example_keys_match_secret_fields() -> None:
    lines: list[str] = (REPO_ROOT / ".env.example").read_text(encoding="utf-8").splitlines()
    keys: set[str] = {line.split("=", 1)[0] for line in lines if "=" in line}
    assert keys == {name.upper() for name in RocketSecrets.model_fields}


def test_env_example_has_a_placeholder_for_every_key() -> None:
    lines: list[str] = (REPO_ROOT / ".env.example").read_text(encoding="utf-8").splitlines()
    assignments: list[str] = [line for line in lines if "=" in line and not line.startswith("#")]
    assert assignments
    assert [line for line in assignments if line.endswith("=")] == []


@given(text=st.text(alphabet=st.characters(blacklist_categories=("Cc", "Cs")), min_size=1))
def test_secret_text_round_trips_through_a_quoted_kconfig_string(text: str) -> None:
    config: RocketConfig = RocketConfig.model_validate(VALID_CONFIG)
    secrets: RocketSecrets = RocketSecrets.model_validate({
        "wifi_ssid": text,
        "wifi_password": "p",
        "mqtt_user": "u",
        "mqtt_password": "m",
    })
    line: str = next(
        row
        for row in render_defaults(config, secrets).splitlines()
        if row.startswith("CONFIG_ROCKET_WIFI_SSID=")
    )
    quoted: str = line.split("=", 1)[1]
    assert quoted.startswith('"')
    assert quoted.endswith('"')
    assert "\n" not in line
    assert quoted[1:-1].replace("\\\\", "\0").replace('\\"', '"').replace("\0", "\\") == text
