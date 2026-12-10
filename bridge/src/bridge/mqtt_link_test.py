import asyncio
import json
from collections.abc import Callable
from datetime import UTC, datetime
from pathlib import Path
from types import SimpleNamespace
from typing import Final, Self, override

import pytest
from markcom.runner import run
from pydantic import SecretStr

from bridge.codec import (
    DiagFrame,
    Frame,
    ProfileAck,
    ProtocolLib,
    Reset,
    SampleFlag,
    SetProfile,
    StatsFrame,
    StatsSample,
)
from bridge.commands import Clock
from bridge.config import DEFAULT_MQTT_PORT, BridgeSecrets, RocketConfig
from bridge.main import run_bridge, start
from bridge.mqtt_link import MqttClient, MqttRocketLink, PahoMqttClient
from bridge.state import IdState

REPO_ROOT: Final[Path] = Path(__file__).resolve().parents[3]
CONFIG: Final[RocketConfig] = RocketConfig.model_validate_json(
    (REPO_ROOT / "config.json").read_text(encoding="utf-8")
)
PREFIX: Final[str] = CONFIG.topic_prefix
NOW: Final[datetime] = datetime(2030, 1, 2, 3, 4, 5, tzinfo=UTC)
LIB: Final[ProtocolLib] = ProtocolLib()
SAMPLE: Final[StatsSample] = StatsSample(
    thrust_pct=50, temp_4c=10, fuel_left_pct=90, flags=SampleFlag.LOW_FUEL
)
STATS: Final[StatsFrame] = StatsFrame(time_4s=3, flight=True, samples=(SAMPLE,) * 4)
TIMEOUT_S: Final[float] = 5
EX_CONFIG: Final[int] = 78
SUBSCRIPTIONS_AFTER_RECONNECT: Final[int] = 4


class FakeClock(Clock):
    @override
    async def sleep(self, seconds: float) -> None:
        await asyncio.Event().wait()

    @override
    def now(self) -> datetime:
        return NOW


class FakeMqttClient(MqttClient):
    def __init__(self) -> None:
        self.published: asyncio.Queue[tuple[str, bytes, int]] = asyncio.Queue()
        self.subscribed: list[tuple[str, int]] = []
        self.stopped: bool = False
        self.started: asyncio.Event = asyncio.Event()
        self._on_connect: Callable[[], None] | None = None
        self._on_message: Callable[[str, bytes], None] | None = None

    @override
    def start(
        self, on_connect: Callable[[], None], on_message: Callable[[str, bytes], None]
    ) -> None:
        self._on_connect = on_connect
        self._on_message = on_message
        self.started.set()

    @override
    def subscribe(self, topic: str, qos: int) -> None:
        self.subscribed.append((topic, qos))

    @override
    def publish(self, topic: str, payload: bytes, qos: int) -> None:
        self.published.put_nowait((topic, payload, qos))

    @override
    def stop(self) -> None:
        self.stopped = True

    def connect(self) -> None:
        assert self._on_connect is not None
        self._on_connect()

    def deliver(self, topic: str, payload: bytes) -> None:
        assert self._on_message is not None
        self._on_message(topic, payload)


class Harness:
    def __init__(self, tmp_path: Path) -> None:
        self.client: FakeMqttClient = FakeMqttClient()
        self.state: IdState = IdState(tmp_path / "state.json")
        self.task: asyncio.Task[None] | None = None

    async def __aenter__(self) -> Self:
        self.task = asyncio.create_task(
            run_bridge(CONFIG, self.client, LIB, self.state, FakeClock())
        )
        await asyncio.wait_for(self.client.started.wait(), TIMEOUT_S)
        self.client.connect()
        return self

    async def __aexit__(self, *_: object) -> None:
        assert self.task is not None
        self.task.cancel()
        await asyncio.gather(self.task, return_exceptions=True)

    async def next_publish(self) -> tuple[str, bytes, int]:
        return await asyncio.wait_for(self.client.published.get(), TIMEOUT_S)

    def send_down(self, frame: Frame) -> None:
        self.client.deliver(f"{PREFIX}/down", LIB.encode(frame))


async def test_down_stats_publishes_one_json_per_sample_on_stats(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.send_down(STATS)
        topics: list[str] = [(await harness.next_publish())[0] for _ in range(4)]
        assert topics == [f"{PREFIX}/stats"] * 4


async def test_stats_json_content_and_qos(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.send_down(STATS)
        _, payload, qos = await harness.next_publish()
        body: dict[str, object] = json.loads(payload)
        assert (body["thrust_pct"], body["mission_time_s"], body["low_fuel"], qos) == (
            50,
            12,
            True,
            0,
        )


async def test_down_diag_publishes_json_on_diag(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.send_down(DiagFrame(reason=3))
        topic, payload, qos = await harness.next_publish()
        assert (topic, json.loads(payload)["reset_reason"], qos) == (
            f"{PREFIX}/diag",
            "ESP_RST_SW",
            0,
        )


async def test_cmd_profile_publishes_set_profile_on_up_with_qos_1(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/cmd", b'{"profile": [[1.0, 50]]}')
        topic, payload, qos = await harness.next_publish()
        frame: Frame | None = LIB.decode(payload)
        assert (topic, qos, isinstance(frame, SetProfile)) == (f"{PREFIX}/up", 1, True)


async def test_cmd_time_off_the_0_1_s_grid_is_dropped_before_float_rounding(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/cmd", b'{"profile": [[0.10000000000000000001, 5]]}')
        harness.client.deliver(f"{PREFIX}/cmd", b'{"profile": [[0.2, 5]]}')
        _, payload, _ = await harness.next_publish()
        frame: Frame | None = LIB.decode(payload)
        assert isinstance(frame, SetProfile)
        assert [point.time_ds for point in frame.points] == [2]


async def test_cmd_reset_publishes_reset_on_up(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/cmd", b'{"reset": true}')
        _, payload, _ = await harness.next_publish()
        assert isinstance(LIB.decode(payload), Reset)


async def test_ack_stops_resending(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/cmd", b'{"profile": [[1.0, 50]]}')
        _, payload, _ = await harness.next_publish()
        sent: Frame | None = LIB.decode(payload)
        assert isinstance(sent, SetProfile)
        harness.send_down(ProfileAck(command_id=sent.command_id, accepted=True, points_minus_1=0))
        harness.send_down(DiagFrame(reason=1))
        assert (await harness.next_publish())[0] == f"{PREFIX}/diag"


@pytest.mark.parametrize(
    "payload",
    [
        b"not json",
        b"[1, 2]",
        b'{"unknown": 1}',
        b"",
    ],
)
async def test_bad_cmd_is_dropped_and_bridge_keeps_working(tmp_path: Path, payload: bytes) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/cmd", payload)
        harness.send_down(DiagFrame(reason=1))
        assert (await harness.next_publish())[0] == f"{PREFIX}/diag"


@pytest.mark.parametrize("corrupt_index", [0, 1, -1])
async def test_bad_down_frame_is_dropped_and_bridge_keeps_working(
    tmp_path: Path, corrupt_index: int
) -> None:
    good: bytearray = bytearray(LIB.encode(DiagFrame(reason=1)))
    good[corrupt_index] ^= 0xFF
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/down", bytes(good))
        harness.send_down(DiagFrame(reason=2))
        _, payload, _ = await harness.next_publish()
        assert json.loads(payload)["reset_reason"] == "ESP_RST_EXT"


async def test_connect_subscribes_down_qos_0_and_cmd_qos_1(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        assert harness.client.subscribed == [(f"{PREFIX}/down", 0), (f"{PREFIX}/cmd", 1)]


async def test_reconnect_resubscribes_and_resumes(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.connect()
        harness.send_down(DiagFrame(reason=1))
        await harness.next_publish()
        assert len(harness.client.subscribed) == SUBSCRIPTIONS_AFTER_RECONNECT


async def test_unknown_topic_is_ignored(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.client.deliver(f"{PREFIX}/other", b"x")
        harness.send_down(DiagFrame(reason=1))
        assert (await harness.next_publish())[0] == f"{PREFIX}/diag"


async def test_link_exit_stops_client() -> None:
    client: FakeMqttClient = FakeMqttClient()
    async with MqttRocketLink(CONFIG, client):
        pass
    assert client.stopped


class FakePahoClient:
    def __init__(self, client_id: str) -> None:
        self.client_id: str = client_id
        self.on_connect: Callable[..., None] | None = None
        self.on_message: Callable[..., None] | None = None
        self.calls: list[tuple[str, tuple[object, ...]]] = []
        self.connected: bool = True

    def is_connected(self) -> bool:
        return self.connected

    def username_pw_set(self, *args: object) -> None:
        self.calls.append(("auth", args))

    def reconnect_delay_set(self, *args: object) -> None:
        self.calls.append(("delay", args))

    def connect_async(self, *args: object) -> None:
        self.calls.append(("connect", args))

    def loop_start(self) -> None:
        self.calls.append(("loop_start", ()))

    def loop_stop(self) -> None:
        self.calls.append(("loop_stop", ()))

    def disconnect(self) -> None:
        self.calls.append(("disconnect", ()))

    def subscribe(self, *args: object) -> None:
        self.calls.append(("subscribe", args))

    def publish(self, *args: object) -> None:
        self.calls.append(("publish", args))


def make_paho(cfg: RocketConfig = CONFIG) -> tuple[PahoMqttClient, FakePahoClient]:
    fake: list[FakePahoClient] = []

    def factory(_version: object, client_id: str) -> FakePahoClient:
        fake.append(FakePahoClient(client_id))
        return fake[0]

    secrets: BridgeSecrets = BridgeSecrets.model_construct(
        mqtt_user=SecretStr("user"), mqtt_password=SecretStr("pass")
    )
    return PahoMqttClient(cfg, secrets, factory), fake[0]


def test_paho_adapter_connects_with_credentials_and_forwards_events() -> None:
    adapter, fake = make_paho()
    connects: list[str] = []
    messages: list[tuple[str, bytes]] = []
    adapter.start(
        lambda: connects.append("c"), lambda topic, payload: messages.append((topic, payload))
    )
    assert fake.on_connect is not None
    assert fake.on_message is not None
    fake.on_connect(None, None, None, None, None)
    fake.on_message(None, None, SimpleNamespace(topic="t", payload=b"p"))
    adapter.subscribe("t", 1)
    adapter.publish("t", b"p", 1)
    adapter.stop()
    names: list[str] = [name for name, _ in fake.calls]
    assert (connects, messages, names) == (
        ["c"],
        [("t", b"p")],
        [
            "auth",
            "delay",
            "connect",
            "loop_start",
            "subscribe",
            "publish",
            "disconnect",
            "loop_stop",
        ],
    )


def test_paho_adapter_uses_port_1883_when_uri_has_none() -> None:
    adapter, fake = make_paho(CONFIG.model_copy(update={"broker_uri": "mqtt://192.0.2.1"}))
    adapter.start(lambda: None, lambda _topic, _payload: None)
    assert ("connect", ("192.0.2.1", DEFAULT_MQTT_PORT, CONFIG.mqtt_keepalive_s)) in fake.calls


def test_paho_adapter_skips_publish_while_disconnected() -> None:
    adapter, fake = make_paho()
    fake.connected = False
    adapter.publish("t", b"p", 1)
    assert [name for name, _ in fake.calls if name == "publish"] == []


def test_missing_secret_fails_start_up_with_config_exit_code(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    config_path: Path = tmp_path / "config.json"
    config_path.write_text(
        (REPO_ROOT / "config.json").read_text(encoding="utf-8"), encoding="utf-8"
    )
    monkeypatch.chdir(tmp_path)
    monkeypatch.delenv("MQTT_USER", raising=False)
    monkeypatch.delenv("MQTT_PASSWORD", raising=False)
    with pytest.raises(SystemExit) as exit_info:
        run(start, config_path, RocketConfig, BridgeSecrets)
    assert exit_info.value.code == EX_CONFIG
