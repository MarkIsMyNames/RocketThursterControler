import logging
from dataclasses import dataclass
from enum import IntFlag
from typing import TYPE_CHECKING, Final

from bridge._protocol import ffi, lib

if TYPE_CHECKING:
    from bridge._protocol import ByteArray, FrameBody, NativeFrame, SetProfileBody, SizePointer

LOGGER: Final[logging.Logger] = logging.getLogger(__name__)


class SampleFlag(IntFlag):
    LOW_FUEL = lib.PROTO_FLAG_LOW_FUEL
    NO_PROFILE = lib.PROTO_FLAG_NO_PROFILE
    SENSOR_FAULT = lib.PROTO_FLAG_SENSOR_FAULT


@dataclass(frozen=True, slots=True)
class StatsSample:
    thrust_pct: int
    temp_4c: int
    fuel_left_pct: int
    flags: SampleFlag


@dataclass(frozen=True, slots=True)
class StatsFrame:
    time_4s: int
    flight: bool
    samples: tuple[StatsSample, ...]


@dataclass(frozen=True, slots=True)
class ProfileAck:
    command_id: int
    accepted: bool
    points_minus_1: int


@dataclass(frozen=True, slots=True)
class ResetAck:
    reset_id: int


@dataclass(frozen=True, slots=True)
class DiagFrame:
    reason: int


@dataclass(frozen=True, slots=True)
class ProfilePoint:
    time_ds: int
    thrust_pct: int


@dataclass(frozen=True, slots=True)
class SetProfile:
    command_id: int
    points: tuple[ProfilePoint, ...]


@dataclass(frozen=True, slots=True)
class Reset:
    reset_id: int


type Frame = StatsFrame | ProfileAck | ResetAck | DiagFrame | SetProfile | Reset


class EncodeError(ValueError):
    def __init__(self, status: str) -> None:
        super().__init__(status)
        self.status: str = status


def status_name(status: int) -> str:
    return ffi.string(ffi.cast("proto_status_t", status))


class ProtocolLib:
    def encode(self, frame: Frame) -> bytes:
        native: NativeFrame = ffi.new("frame_t *")
        try:
            self._fill(native, frame)
        except (OverflowError, IndexError) as error:
            raise EncodeError(status_name(lib.PROTO_ERR_RANGE)) from error
        out: ByteArray = ffi.new("uint8_t[]", lib.PROTO_MAX_FRAME)
        length: SizePointer = ffi.new("size_t *")
        status: int = lib.frame_encode(native, out, lib.PROTO_MAX_FRAME, length)
        if status != lib.PROTO_OK:
            raise EncodeError(status_name(status))
        return bytes(ffi.buffer(out, length[0]))

    def decode(self, data: bytes) -> Frame | None:
        native: NativeFrame = ffi.new("frame_t *")
        status: int = lib.frame_decode(data, len(data), native)
        if status != lib.PROTO_OK:
            LOGGER.warning("Dropped frame of %d bytes: %s", len(data), status_name(status))
            return None
        return self._read(native)

    @staticmethod
    def _fill(native: "NativeFrame", frame: Frame) -> None:
        body: FrameBody = native.body
        match frame:
            case StatsFrame():
                native.type = lib.FRAME_STATS
                body.stats.time_4s = frame.time_4s
                body.stats.flight = frame.flight
                for slot, sample in zip(body.stats.s, frame.samples, strict=True):
                    slot.thrust = sample.thrust_pct
                    slot.temp_q = sample.temp_4c
                    slot.fuel = sample.fuel_left_pct
                    slot.flags = sample.flags
            case ProfileAck():
                native.type = lib.FRAME_PROFILE_ACK
                body.profile_ack.id = frame.command_id
                body.profile_ack.accepted = frame.accepted
                body.profile_ack.points_minus_1 = frame.points_minus_1
            case ResetAck():
                native.type = lib.FRAME_RESET_ACK
                body.reset_ack.id = frame.reset_id
            case DiagFrame():
                native.type = lib.FRAME_DIAG
                body.diag.reason = frame.reason
            case SetProfile():
                native.type = lib.FRAME_SET_PROFILE
                body.set_profile.id = frame.command_id
                body.set_profile.count = len(frame.points)
                for index, point in enumerate(frame.points):
                    body.set_profile.time[index] = point.time_ds
                    body.set_profile.thrust[index] = point.thrust_pct
            case Reset():
                native.type = lib.FRAME_RESET
                body.reset.id = frame.reset_id

    @staticmethod
    def _read(native: "NativeFrame") -> Frame | None:
        body: FrameBody = native.body
        frame: Frame | None = None
        match native.type:
            case lib.FRAME_STATS:
                frame = StatsFrame(
                    time_4s=body.stats.time_4s,
                    flight=body.stats.flight,
                    samples=tuple(
                        StatsSample(
                            thrust_pct=slot.thrust,
                            temp_4c=slot.temp_q,
                            fuel_left_pct=slot.fuel,
                            flags=SampleFlag(slot.flags),
                        )
                        for slot in body.stats.s
                    ),
                )
            case lib.FRAME_PROFILE_ACK:
                frame = ProfileAck(
                    command_id=body.profile_ack.id,
                    accepted=body.profile_ack.accepted,
                    points_minus_1=body.profile_ack.points_minus_1,
                )
            case lib.FRAME_RESET_ACK:
                frame = ResetAck(reset_id=body.reset_ack.id)
            case lib.FRAME_DIAG:
                frame = DiagFrame(reason=body.diag.reason)
            case lib.FRAME_SET_PROFILE:
                profile: SetProfileBody = body.set_profile
                frame = SetProfile(
                    command_id=profile.id,
                    points=tuple(
                        ProfilePoint(time_ds=profile.time[index], thrust_pct=profile.thrust[index])
                        for index in range(profile.count)
                    ),
                )
            case lib.FRAME_RESET:
                frame = Reset(reset_id=body.reset.id)
            case unknown_type:
                LOGGER.error("Dropped frame of unknown type %d", unknown_type)
        return frame
