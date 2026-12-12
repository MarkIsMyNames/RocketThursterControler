# Typed view of the cffi binding that build_cffi.py compiles from protocol.h.
from collections.abc import Buffer, MutableSequence, Sequence
from typing import Final, Literal, overload, type_check_only

@type_check_only
class StatsSlot:
    thrust: int
    temp_q: int
    fuel: int
    flags: int

@type_check_only
class StatsBody:
    time_4s: int
    flight: bool
    s: Sequence[StatsSlot]

@type_check_only
class ProfileAckBody:
    id: int
    accepted: bool
    points_minus_1: int

@type_check_only
class IdBody:
    id: int

@type_check_only
class DiagBody:
    reason: int

@type_check_only
class SetProfileBody:
    id: int
    count: int
    time: MutableSequence[int]
    thrust: MutableSequence[int]

@type_check_only
class FrameBody:
    stats: StatsBody
    profile_ack: ProfileAckBody
    reset_ack: IdBody
    diag: DiagBody
    set_profile: SetProfileBody
    reset: IdBody

@type_check_only
class NativeFrame:
    type: int
    body: FrameBody

@type_check_only
class SizePointer:
    def __getitem__(self, index: int, /) -> int: ...

@type_check_only
class ByteArray: ...

@type_check_only
class StatusValue: ...

@type_check_only
class _Ffi:
    @overload
    def new(self, cdecl: Literal["frame_t *"], /) -> NativeFrame: ...
    @overload
    def new(self, cdecl: Literal["size_t *"], /) -> SizePointer: ...
    @overload
    def new(self, cdecl: Literal["uint8_t[]"], init: int, /) -> ByteArray: ...
    def buffer(self, cdata: ByteArray, size: int, /) -> Buffer: ...
    def cast(self, cdecl: Literal["proto_status_t"], value: int, /) -> StatusValue: ...
    def string(self, cdata: StatusValue, /) -> str: ...

@type_check_only
class _Lib:
    PROTO_MAX_POINTS: Final[int]
    PROTO_STATS_SAMPLES: Final[int]
    PROTO_MAX_FRAME: Final[int]
    PROTO_QOS_TELEMETRY: Final[int]
    PROTO_QOS_COMMAND: Final[int]
    PROTO_DS_PER_S: Final[int]
    PROTO_FRAME_TIME_STEP_S: Final[int]
    PROTO_TIME_4S_BITS: Final[int]
    PROTO_TEMP_STEP_C: Final[int]
    PROTO_THRUST_BITS: Final[int]
    PROTO_FIRST_TIME_BITS: Final[int]
    PROTO_FLAG_LOW_FUEL: Final[int]
    PROTO_FLAG_NO_PROFILE: Final[int]
    PROTO_FLAG_SENSOR_FAULT: Final[int]
    PROTO_RESET_POWERON: Final[int]
    PROTO_RESET_BROWNOUT: Final[int]
    PROTO_OK: Final[int]
    PROTO_ERR_RANGE: Final[int]
    FRAME_STATS: Final[int]
    FRAME_PROFILE_ACK: Final[int]
    FRAME_RESET_ACK: Final[int]
    FRAME_DIAG: Final[int]
    FRAME_SET_PROFILE: Final[int]
    FRAME_RESET: Final[int]
    def frame_encode(
        self, frame: NativeFrame, out: ByteArray, cap: int, length: SizePointer, /
    ) -> int: ...
    def frame_decode(self, data: bytes, length: int, out: NativeFrame, /) -> int: ...

ffi: Final[_Ffi]
lib: Final[_Lib]
