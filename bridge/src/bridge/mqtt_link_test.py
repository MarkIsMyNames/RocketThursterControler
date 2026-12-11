import asyncio
import json
from collections.abc import AsyncGenerator, AsyncIterator
from contextlib import asynccontextmanager
from datetime import UTC, datetime
from pathlib import Path
from typing import Final, Self, override

import aiomqtt
import pytest
from markcom.runner import run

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
from bridge.config import BridgeSecrets, RocketConfig
from bridge.main import run_bridge, start
from bridge.mqtt_link import MqttRocketLink, MqttSession
from bridge.state import IdState

REPO_ROOT: Final[Path] = Path(__file__).resolve().parents[3]
CONFIG: Final[RocketConfig] = RocketConfig.model_validate_json(
    (REPO_ROOT / "config.json").read_text(encoding="utf-8")
)
PREFIX: Final[str] = CONFIG.mqtt.topic_prefix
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
    """Resend waits never end, so a test sees each command once; the reconnect wait ends at once."""

    @override
    async def sleep(self, seconds: float) -> None:
        if seconds != CONFIG.mqtt.reconnect_s:
            await asyncio.Event().wait()

    @override
    def now(self) -> datetime:
        return NOW


class FakeSession(MqttSession):
    def __init__(self, broker: "FakeBroker") -> None:
        self._broker: FakeBroker = broker
        self.inbox: asyncio.Queue[tuple[str, bytes] | None] = asyncio.Queue()

    @override
    async def subscribe(self, topic: str, qos: int) -> None:
        self._broker.subscribed.append((topic, qos))

    @override
    async def publish(self, topic: str, payload: bytes, qos: int) -> None:
        self._broker.published.put_nowait((topic, payload, qos))

    @override
    async def messages(self) -> AsyncIterator[tuple[str, bytes]]:
        self._broker.listening.put_nowait(self)
        while (message := await self.inbox.get()) is not None:
            yield message
        message_text: str = "connection dropped"
        raise aiomqtt.MqttError(message_text)


class FakeBroker:
    def __init__(self) -> None:
        self.published: asyncio.Queue[tuple[str, bytes, int]] = asyncio.Queue()
        self.subscribed: list[tuple[str, int]] = []
        self.listening: asyncio.Queue[FakeSession] = asyncio.Queue()
        self.session: FakeSession | None = None
        self.closed: bool = False

    @asynccontextmanager
    async def connect(self) -> AsyncGenerator[MqttSession]:
        try:
            yield FakeSession(self)
        finally:
            self.closed = True

    def deliver(self, topic: str, payload: bytes) -> None:
        assert self.session is not None
        self.session.inbox.put_nowait((topic, payload))

    def drop(self) -> None:
        assert self.session is not None
        self.session.inbox.put_nowait(None)


class Harness:
    def __init__(self, tmp_path: Path) -> None:
        self.broker: FakeBroker = FakeBroker()
        self.state: IdState = IdState(tmp_path / "state.json")
        self.task: asyncio.Task[None] | None = None

    async def __aenter__(self) -> Self:
        self.task = asyncio.create_task(
            run_bridge(CONFIG, self.broker.connect, LIB, self.state, FakeClock())
        )
        await self.wait_connected()
        return self

    async def __aexit__(self, *_: object) -> None:
        assert self.task is not None
        self.task.cancel()
        await asyncio.gather(self.task, return_exceptions=True)

    async def wait_connected(self) -> None:
        self.broker.session = await asyncio.wait_for(self.broker.listening.get(), TIMEOUT_S)

    async def next_publish(self) -> tuple[str, bytes, int]:
        return await asyncio.wait_for(self.broker.published.get(), TIMEOUT_S)

    def send_down(self, frame: Frame) -> None:
        self.broker.deliver(f"{PREFIX}/down", LIB.encode(frame))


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
        harness.broker.deliver(f"{PREFIX}/cmd", b'{"profile": [[1.0, 50]]}')
        topic, payload, qos = await harness.next_publish()
        frame: Frame | None = LIB.decode(payload)
        assert (topic, qos, isinstance(frame, SetProfile)) == (f"{PREFIX}/up", 1, True)


async def test_cmd_time_off_the_0_1_s_grid_is_dropped_before_float_rounding(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.broker.deliver(f"{PREFIX}/cmd", b'{"profile": [[0.10000000000000000001, 5]]}')
        harness.broker.deliver(f"{PREFIX}/cmd", b'{"profile": [[0.2, 5]]}')
        _, payload, _ = await harness.next_publish()
        frame: Frame | None = LIB.decode(payload)
        assert isinstance(frame, SetProfile)
        assert [point.time_ds for point in frame.points] == [2]


async def test_cmd_reset_publishes_reset_on_up(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.broker.deliver(f"{PREFIX}/cmd", b'{"reset": true}')
        _, payload, _ = await harness.next_publish()
        assert isinstance(LIB.decode(payload), Reset)


async def test_ack_stops_resending(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.broker.deliver(f"{PREFIX}/cmd", b'{"profile": [[1.0, 50]]}')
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
        harness.broker.deliver(f"{PREFIX}/cmd", payload)
        harness.send_down(DiagFrame(reason=1))
        assert (await harness.next_publish())[0] == f"{PREFIX}/diag"


@pytest.mark.parametrize("corrupt_index", [0, 1, -1])
async def test_bad_down_frame_is_dropped_and_bridge_keeps_working(
    tmp_path: Path, corrupt_index: int
) -> None:
    good: bytearray = bytearray(LIB.encode(DiagFrame(reason=1)))
    good[corrupt_index] ^= 0xFF
    async with Harness(tmp_path) as harness:
        harness.broker.deliver(f"{PREFIX}/down", bytes(good))
        harness.send_down(DiagFrame(reason=2))
        _, payload, _ = await harness.next_publish()
        assert json.loads(payload)["reset_reason"] == "ESP_RST_EXT"


async def test_connect_subscribes_down_qos_0_and_cmd_qos_1(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        assert harness.broker.subscribed == [(f"{PREFIX}/down", 0), (f"{PREFIX}/cmd", 1)]


async def test_reconnect_resubscribes_and_resumes(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.broker.drop()
        await harness.wait_connected()
        harness.send_down(DiagFrame(reason=1))
        await harness.next_publish()
        assert len(harness.broker.subscribed) == SUBSCRIPTIONS_AFTER_RECONNECT


async def test_unknown_topic_is_ignored(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        harness.broker.deliver(f"{PREFIX}/other", b"x")
        harness.send_down(DiagFrame(reason=1))
        assert (await harness.next_publish())[0] == f"{PREFIX}/diag"


async def test_publish_while_disconnected_is_skipped() -> None:
    broker: FakeBroker = FakeBroker()
    await MqttRocketLink(CONFIG, broker.connect, FakeClock()).send(b"frame")
    assert broker.published.empty()


async def test_link_exit_closes_the_connection(tmp_path: Path) -> None:
    async with Harness(tmp_path) as harness:
        pass
    assert harness.broker.closed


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
