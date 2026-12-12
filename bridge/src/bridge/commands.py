import asyncio
import logging
from datetime import UTC, datetime
from decimal import Decimal
from types import TracebackType
from typing import Annotated, Final, Literal, Protocol, Self, override

from pydantic import BaseModel, ConfigDict, Field, TypeAdapter, ValidationError

from bridge._protocol import lib
from bridge.codec import (
    EncodeError,
    Frame,
    ProfileAck,
    ProfilePoint,
    ProtocolLib,
    Reset,
    ResetAck,
    SetProfile,
)
from bridge.link import RocketLink
from bridge.state import IdState

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)
DEFAULT_RESEND_S: Final[float] = 0.5
TENTHS_PER_SECOND: Final[int] = lib.PROTO_DS_PER_S
MAX_POINTS: Final[int] = lib.PROTO_MAX_POINTS
MAX_FIRST_TIME_S: Final[Decimal] = Decimal(1 << lib.PROTO_FIRST_TIME_BITS) / TENTHS_PER_SECOND
TIME_STEP_S: Final[Decimal] = Decimal("0.1")
MAX_THRUST_FIELD: Final[int] = (1 << lib.PROTO_THRUST_BITS) - 1


class Clock(Protocol):
    async def sleep(self, seconds: float) -> None: ...

    def now(self) -> datetime: ...


class SystemClock(Clock):
    @override
    async def sleep(self, seconds: float) -> None:
        await asyncio.sleep(seconds)

    @override
    def now(self) -> datetime:
        return datetime.now(UTC)


type Seconds = Annotated[
    Decimal, Field(ge=0, lt=MAX_FIRST_TIME_S, multiple_of=TIME_STEP_S, allow_inf_nan=False)
]
type Percent = Annotated[int, Field(strict=True, ge=0, le=MAX_THRUST_FIELD)]


class ProfileCommand(BaseModel):
    model_config = ConfigDict(frozen=True, extra="forbid")

    profile: Annotated[list[tuple[Seconds, Percent]], Field(max_length=MAX_POINTS)]


class ResetCommand(BaseModel):
    model_config = ConfigDict(frozen=True, extra="forbid")

    reset: Literal[True]


COMMAND_ADAPTER: Final[TypeAdapter[ProfileCommand | ResetCommand]] = TypeAdapter(
    ProfileCommand | ResetCommand
)
type PendingKey = tuple[type[SetProfile | Reset], int]


class CommandSender:
    def __init__(
        self,
        link: RocketLink,
        lib: ProtocolLib,
        state: IdState,
        clock: Clock,
        resend_s: float = DEFAULT_RESEND_S,
    ) -> None:
        self._link: RocketLink = link
        self._lib: ProtocolLib = lib
        self._state: IdState = state
        self._clock: Clock = clock
        self._resend_s: float = resend_s
        self._pending: dict[PendingKey, asyncio.Task[None]] = {}

    async def __aenter__(self) -> Self:
        return self

    async def __aexit__(
        self,
        exc_type: type[BaseException] | None,
        exc: BaseException | None,
        traceback: TracebackType | None,
    ) -> None:
        tasks: list[asyncio.Task[None]] = list(self._pending.values())
        self._pending.clear()
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)

    async def submit(self, command_json: dict[str, object]) -> None:
        try:
            command: ProfileCommand | ResetCommand = COMMAND_ADAPTER.validate_python(command_json)
        except ValidationError as error:
            LOGGER.warning("Dropped command that is not a valid command: %s", error)
            return
        frame: SetProfile | Reset = self._to_frame(command)
        try:
            encoded: bytes = self._lib.encode(frame)
        except EncodeError as error:
            LOGGER.warning("Dropped command that can't be encoded: %s", error.status)
            return
        if isinstance(frame, SetProfile):
            self._cancel(Reset)
        key: PendingKey = (type(frame), self._id_of(frame))
        LOGGER.info("Sending %s ID %d", key[0].__name__, key[1])
        self._pending[key] = asyncio.create_task(self._resend(encoded))

    def on_ack(self, frame: Frame) -> None:
        match frame:
            case ProfileAck():
                self._stop((SetProfile, frame.command_id))
            case ResetAck():
                self._stop((Reset, frame.reset_id))
            case _:
                pass

    def _to_frame(self, command: ProfileCommand | ResetCommand) -> SetProfile | Reset:
        if isinstance(command, ResetCommand):
            return Reset(reset_id=self._state.next_reset_id())
        return SetProfile(
            command_id=self._state.next_profile_id(),
            points=tuple(
                ProfilePoint(time_ds=int(seconds * TENTHS_PER_SECOND), thrust_pct=percent)
                for seconds, percent in command.profile
            ),
        )

    @staticmethod
    def _id_of(frame: SetProfile | Reset) -> int:
        return frame.command_id if isinstance(frame, SetProfile) else frame.reset_id

    async def _resend(self, encoded: bytes) -> None:
        while True:
            await self._link.send(encoded)
            await self._clock.sleep(self._resend_s)

    def _stop(self, key: PendingKey) -> None:
        task: asyncio.Task[None] | None = self._pending.pop(key, None)
        if task is not None:
            LOGGER.info("Stopped resending %s ID %d", key[0].__name__, key[1])
            task.cancel()

    def _cancel(self, kind: type[Reset]) -> None:
        for key in [key for key in self._pending if key[0] is kind]:
            self._stop(key)
