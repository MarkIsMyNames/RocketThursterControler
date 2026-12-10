import asyncio
import json
from collections.abc import AsyncIterator
from datetime import UTC, datetime
from pathlib import Path
from typing import Final, override

import pytest
from hypothesis import HealthCheck, given, settings
from hypothesis import strategies as st

from bridge.codec import DiagFrame, Frame, ProfileAck, ProtocolLib, ResetAck
from bridge.commands import Clock, CommandSender
from bridge.link import RocketLink
from bridge.state import IdState

REPO_ROOT: Final[Path] = Path(__file__).resolve().parents[3]
SAMPLE_COMMANDS: Final[list[dict[str, object]]] = json.loads(
    (REPO_ROOT / "sample_commands.json").read_text(encoding="utf-8")
)
PROFILE: Final[dict[str, object]] = {"profile": [[1.0, 50]]}
RESET: Final[dict[str, object]] = {"reset": True}
SETTLE_STEPS: Final[int] = 20


async def settle() -> None:
    for _ in range(SETTLE_STEPS):
        await asyncio.sleep(0)


class FakeLink(RocketLink):
    def __init__(self) -> None:
        self.sent: list[bytes] = []

    @override
    async def send(self, frame: bytes) -> None:
        self.sent.append(frame)

    @override
    async def receive(self) -> AsyncIterator[bytes]:
        for frame in self.sent:
            yield frame


class FakeClock(Clock):
    def __init__(self) -> None:
        self.slept: list[float] = []
        self._sleepers: list[asyncio.Future[None]] = []

    @override
    async def sleep(self, seconds: float) -> None:
        self.slept.append(seconds)
        sleeper: asyncio.Future[None] = asyncio.get_running_loop().create_future()
        self._sleepers.append(sleeper)
        await sleeper

    @override
    def now(self) -> datetime:
        return datetime(2026, 12, 9, tzinfo=UTC)

    async def tick(self) -> None:
        sleepers, self._sleepers = self._sleepers, []
        for sleeper in [sleeper for sleeper in sleepers if not sleeper.cancelled()]:
            sleeper.set_result(None)
        await settle()


class Rig:
    def __init__(self, tmp_path: Path) -> None:
        self.link: FakeLink = FakeLink()
        self.clock: FakeClock = FakeClock()
        self.state_path: Path = tmp_path / "state.json"
        self.sender: CommandSender = CommandSender(
            self.link, ProtocolLib(), IdState(self.state_path), self.clock
        )

    async def submit(self, command: dict[str, object]) -> None:
        await self.sender.submit(command)
        await settle()


@pytest.fixture
async def rig(tmp_path: Path) -> AsyncIterator[Rig]:
    made: Rig = Rig(tmp_path)
    async with made.sender:
        yield made


@pytest.mark.parametrize(
    ("command", "expected"),
    [
        (SAMPLE_COMMANDS[0], "400100000000003200503200c85802785802008183"),
        (SAMPLE_COMMANDS[1], "40010000e2"),
        (SAMPLE_COMMANDS[2], "50019103"),
    ],
)
async def test_sample_commands_encode_to_expected_bytes(
    rig: Rig, command: dict[str, object], expected: str
) -> None:
    await rig.submit(command)
    assert rig.link.sent == [bytes.fromhex(expected)]


async def test_ids_are_assigned_and_persisted(rig: Rig, tmp_path: Path) -> None:
    await rig.submit(PROFILE)
    await rig.submit(PROFILE)
    await rig.submit(RESET)
    saved: object = json.loads(rig.state_path.read_text(encoding="utf-8"))
    reloaded_next: int = IdState(tmp_path / "state.json").next_profile_id()
    assert (saved, reloaded_next) == ({"profile_id": 2, "reset_id": 1}, 3)


async def test_resends_every_half_second_until_matching_ack(rig: Rig) -> None:
    await rig.submit(PROFILE)
    await rig.clock.tick()
    await rig.clock.tick()
    rig.sender.on_ack(ProfileAck(command_id=1, accepted=True, points_minus_1=0))
    await rig.clock.tick()
    assert (len(rig.link.sent), set(rig.clock.slept)) == (3, {0.5})


@pytest.mark.parametrize(
    "ack",
    [
        ProfileAck(command_id=2, accepted=True, points_minus_1=0),
        ResetAck(reset_id=1),
        DiagFrame(reason=1),
    ],
)
async def test_other_frames_do_not_stop_resend(rig: Rig, ack: Frame) -> None:
    await rig.submit(PROFILE)
    rig.sender.on_ack(ack)
    await rig.clock.tick()
    assert rig.link.sent[1:] == rig.link.sent[:1]


async def test_reset_ack_stops_reset_resend(rig: Rig) -> None:
    await rig.submit(RESET)
    rig.sender.on_ack(ResetAck(reset_id=1))
    await rig.clock.tick()
    assert len(rig.link.sent) == 1


async def test_new_profile_cancels_pending_reset(rig: Rig) -> None:
    await rig.submit(RESET)
    await rig.submit(PROFILE)
    reset_frame: bytes = rig.link.sent[0]
    await rig.clock.tick()
    assert rig.link.sent[2:] == [rig.link.sent[1]]
    assert reset_frame not in rig.link.sent[1:]


@pytest.mark.parametrize(
    "command",
    [
        {},
        {"reset": False},
        {"reset": True, "extra": 1},
        {"profile": [[1.0, 101]]},
        {"profile": [[1.0, -1]]},
        {"profile": [[1.0, 5.5]]},
        {"profile": [[0.05, 5]]},
        {"profile": [[1.25, 5]]},
        {"profile": [[-1.0, 5]]},
        {"profile": [[1.0, 5], [1.0, 5]]},
        {"profile": [[0.0, 5], [20000.0, 5]]},
        {"profile": [[3355443.2, 5]]},
        {"profile": [[float("nan"), 5]]},
        {"profile": [[i / 10, 5] for i in range(129)]},
        {"profile": "abc"},
    ],
)
async def test_unencodable_command_is_dropped_with_a_log(
    rig: Rig, command: dict[str, object], caplog: pytest.LogCaptureFixture
) -> None:
    await rig.submit(command)
    assert (rig.link.sent, len(caplog.records) > 0) == ([], True)


json_values = st.recursive(
    st.none() | st.booleans() | st.integers() | st.floats() | st.text(),
    lambda children: st.lists(children) | st.dictionaries(st.text(), children),
    max_leaves=10,
)


@settings(suppress_health_check=[HealthCheck.function_scoped_fixture])
@given(st.dictionaries(st.sampled_from(["profile", "reset", "other"]), json_values, max_size=2))
async def test_command_parsing_never_raises(tmp_path: Path, command: dict[str, object]) -> None:
    made: Rig = Rig(tmp_path)
    async with made.sender:
        await made.submit(command)
