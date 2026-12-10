import binascii
from typing import Final

import pytest
from hypothesis import given
from hypothesis import strategies as st

from bridge.codec import (
    DiagFrame,
    EncodeError,
    Frame,
    ProfileAck,
    ProfilePoint,
    ProtocolLib,
    Reset,
    ResetAck,
    SampleFlag,
    SetProfile,
    StatsFrame,
    StatsSample,
)

LIB: Final[ProtocolLib] = ProtocolLib()
CRC_INIT: Final[int] = 0xFFFF

ids16 = st.integers(0, 0xFFFF)
ids8 = st.integers(0, 0xFF)
thrust = st.integers(0, 100)
samples = st.builds(
    StatsSample,
    thrust_pct=thrust,
    temp_4c=st.integers(0, 255),
    fuel_left_pct=st.integers(0, 127),
    flags=st.sampled_from(list(SampleFlag)) | st.just(SampleFlag(0)),
)


@st.composite
def profiles(draw: st.DrawFn) -> SetProfile:
    first: int = draw(st.integers(0, (1 << 25) - 1))
    gaps: list[int] = draw(st.lists(st.integers(1, (1 << 17) - 1), max_size=127))
    times: list[int] = [first]
    for gap in gaps:
        times.append(times[-1] + gap)
    points: tuple[ProfilePoint, ...] = tuple(
        ProfilePoint(time_ds=time, thrust_pct=draw(thrust)) for time in times
    )
    return SetProfile(command_id=draw(ids16), points=draw(st.sampled_from([(), points])))


frames: st.SearchStrategy[Frame] = st.one_of(
    st.builds(
        StatsFrame,
        time_4s=st.integers(0, 2047),
        flight=st.booleans(),
        samples=st.tuples(samples, samples, samples, samples),
    ),
    st.builds(
        ProfileAck, command_id=ids16, accepted=st.booleans(), points_minus_1=st.integers(0, 127)
    ),
    st.builds(ResetAck, reset_id=ids8),
    st.builds(DiagFrame, reason=st.integers(0, 15)),
    profiles(),
    st.builds(Reset, reset_id=ids8),
)


@given(frames)
def test_every_frame_round_trips(frame: Frame) -> None:
    assert LIB.decode(LIB.encode(frame)) == frame


@given(frames)
def test_encoded_frame_ends_with_little_endian_crc(frame: Frame) -> None:
    encoded: bytes = LIB.encode(frame)
    assert int.from_bytes(encoded[-2:], "little") == binascii.crc_hqx(encoded[:-2], CRC_INIT)


@given(st.binary(max_size=400))
def test_decode_of_any_bytes_never_raises(data: bytes) -> None:
    LIB.decode(data)


@pytest.mark.parametrize(
    "data",
    [
        bytes.fromhex("50019104"),
        bytes.fromhex("51019103"),
        bytes.fromhex("f0019103"),
        bytes.fromhex("5001"),
    ],
)
def test_bad_crc_version_type_or_length_is_dropped(data: bytes) -> None:
    assert LIB.decode(data) is None


@pytest.mark.parametrize(
    "frame",
    [
        SetProfile(command_id=1, points=(ProfilePoint(0, 101),)),
        SetProfile(command_id=1, points=(ProfilePoint(10, 5), ProfilePoint(10, 5))),
        SetProfile(command_id=1, points=(ProfilePoint(0, 5), ProfilePoint(1 << 17, 5))),
        SetProfile(command_id=1, points=(ProfilePoint(1 << 25, 5),)),
        SetProfile(command_id=1 << 16, points=()),
        SetProfile(command_id=1, points=tuple(ProfilePoint(i, 0) for i in range(129))),
        DiagFrame(reason=16),
    ],
)
def test_values_that_do_not_fit_raise_encode_error(frame: Frame) -> None:
    with pytest.raises(EncodeError):
        LIB.encode(frame)
