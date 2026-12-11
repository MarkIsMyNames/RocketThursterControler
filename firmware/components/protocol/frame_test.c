#include <stdint.h>
#include <string.h>

#include "crc16.h"
#include "protocol.h"
#include "unity.h"

enum {
  MAX_THRUST = 100,
  FIRST_TIME_MAX = (1 << 25) - 1,
  GAP_MAX = (1 << 17) - 1,
  WIRE_SLACK = 8,
  POISON_BYTE = 0xA5,
  BYTE_MASK = 0xFF,
  BYTE_BITS = 8,
  TIME_4S_MAX = 2047,
  TIME_4S_OVER = 2048,
  TEMP_Q_MAX = 255,
  FUEL_MAX = 127,
  FLAGS_ALL = 7,
  DIAG_MAX = 15,
  DIAG_OVER = 16,
  NIBBLE_MASK = 0x0F,
  STATS_LEN = 17,
  PROFILE_ACK_LEN = 6,
  SHORT_FRAME_LEN = 4,
  EMPTY_PROFILE_LEN = 5,
  ONE_POINT_PROFILE_LEN = 9,
  POINT_EXTRA_BYTES = 3,
  FULL_PROFILE_LEN = 390,
  MAX_ID16 = 0xFFFF,
  MAX_ID8 = 255,
  PROFILE_ID = 7,
  EMPTY_PROFILE_ID = 0xBEEF,
  THRUST_MODULUS = 101,
  THRUST_INVALID_FIRST = 101,
  THRUST_INVALID_END = 128,
  POINTS_OVER = PROTO_MAX_POINTS + 1,
  POINTS_OVER_FIELD = 128,
  RESET_GOLDEN_ID = 0x12,
  UNKNOWN_TYPE_FIRST = 6,
  UNKNOWN_TYPE_END = 16,
  UNKNOWN_TYPE_ENCODE = 9,
  TYPE_SHIFT = 4,
  VERSION_BIT = 0x01,
  CRC_FLIP_MASK = 0x10,
  THRUST_BYTE_OFFSET = 6,
  THRUST_SHIFT = 1,
  SMALL_BUFFER = 16,
  TRUNCATED_LEN = 2,
  STATS_SAMPLES = 4,
  FLAG_ONE = 0x01,
  COUNT_END = 4,
  SPOT_POINT = 5
};

static frame_t sent;
static frame_t received;
static uint8_t wire[PROTO_MAX_FRAME + WIRE_SLACK];

void setUp(void) {
  (void)memset(&sent, 0, sizeof sent);
  (void)memset(&received, POISON_BYTE, sizeof received);
  (void)memset(wire, 0, sizeof wire);
}
void tearDown(void) {}

static size_t encode_ok(void) {
  size_t len = 0U;
  TEST_ASSERT_EQUAL(PROTO_OK, frame_encode(&sent, wire, sizeof wire, &len));
  return len;
}

static void reseal(size_t len) {
  const uint16_t crc = crc16_ccitt_false(wire, len - 2U);
  wire[len - 2U] = (uint8_t)(crc & BYTE_MASK);
  wire[len - 1U] = (uint8_t)(crc >> BYTE_BITS);
}

static void assert_round_trip(size_t expected_len) {
  const size_t len = encode_ok();
  TEST_ASSERT_EQUAL_size_t(expected_len, len);
  TEST_ASSERT_EQUAL(PROTO_OK, frame_decode(wire, len, &received));
  TEST_ASSERT_EQUAL(sent.type, received.type);
}

static void fill_stats(uint8_t level) {
  sent.type = FRAME_STATS;
  sent.body.stats.time_4s = (level != 0U) ? TIME_4S_MAX : 0U;
  sent.body.stats.flight = level != 0U;
  for (size_t i = 0U; i < STATS_SAMPLES; i++) {
    sent.body.stats.s[i].thrust = (level != 0U) ? MAX_THRUST : 0U;
    sent.body.stats.s[i].temp_q = (level != 0U) ? TEMP_Q_MAX : 0U;
    sent.body.stats.s[i].fuel = (level != 0U) ? FUEL_MAX : 0U;
    sent.body.stats.s[i].flags = (level != 0U) ? FLAGS_ALL : 0U;
  }
}

static void test_stats_round_trip_min_max(void) {
  for (uint8_t level = 0U; level < 2U; level++) {
    fill_stats(level);
    assert_round_trip(STATS_LEN);
    TEST_ASSERT_EQUAL_MEMORY(&sent.body.stats, &received.body.stats, sizeof sent.body.stats);
  }
}

static void test_profile_ack_round_trip_min_max(void) {
  static const profile_ack_t cases[] = {{0U, false, 0U}, {MAX_ID16, true, FUEL_MAX}};
  for (size_t i = 0U; i < 2U; i++) {
    sent.type = FRAME_PROFILE_ACK;
    sent.body.profile_ack = cases[i];
    assert_round_trip(PROFILE_ACK_LEN);
    TEST_ASSERT_EQUAL_UINT16(cases[i].id, received.body.profile_ack.id);
    TEST_ASSERT_EQUAL(cases[i].accepted, received.body.profile_ack.accepted);
    TEST_ASSERT_EQUAL_UINT8(cases[i].points_minus_1, received.body.profile_ack.points_minus_1);
  }
}

static void test_short_frames_round_trip_min_max(void) {
  static const uint8_t values[] = {0U, MAX_ID8};
  for (size_t i = 0U; i < 2U; i++) {
    sent.type = FRAME_RESET_ACK;
    sent.body.reset_ack.id = values[i];
    assert_round_trip(SHORT_FRAME_LEN);
    TEST_ASSERT_EQUAL_UINT8(values[i], received.body.reset_ack.id);
    sent.type = FRAME_RESET;
    sent.body.reset.id = values[i];
    assert_round_trip(SHORT_FRAME_LEN);
    TEST_ASSERT_EQUAL_UINT8(values[i], received.body.reset.id);
    sent.type = FRAME_DIAG;
    sent.body.diag.reason = values[i] & NIBBLE_MASK;
    assert_round_trip(SHORT_FRAME_LEN);
    TEST_ASSERT_EQUAL_UINT8(values[i] & NIBBLE_MASK, received.body.diag.reason);
  }
}

static void test_empty_profile_is_5_bytes(void) {
  sent.type = FRAME_SET_PROFILE;
  sent.body.set_profile.id = EMPTY_PROFILE_ID;
  assert_round_trip(EMPTY_PROFILE_LEN);
  TEST_ASSERT_EQUAL_UINT8(0U, received.body.set_profile.count);
  TEST_ASSERT_EQUAL_UINT16(EMPTY_PROFILE_ID, received.body.set_profile.id);
}

static void fill_full_profile(void) {
  sent.type = FRAME_SET_PROFILE;
  sent.body.set_profile.id = PROFILE_ID;
  sent.body.set_profile.count = PROTO_MAX_POINTS;
  sent.body.set_profile.time[0] = FIRST_TIME_MAX;
  sent.body.set_profile.thrust[0] = MAX_THRUST;
  for (size_t i = 1U; i < PROTO_MAX_POINTS; i++) {
    sent.body.set_profile.time[i] = sent.body.set_profile.time[i - 1U] + ((i % 2U != 0U) ? 1U : GAP_MAX);
    sent.body.set_profile.thrust[i] = (uint8_t)(i % THRUST_MODULUS);
  }
}

static void test_full_profile_is_390_bytes_with_absolute_times(void) {
  fill_full_profile();
  assert_round_trip(FULL_PROFILE_LEN);
  TEST_ASSERT_EQUAL_UINT8(PROTO_MAX_POINTS, received.body.set_profile.count);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(sent.body.set_profile.time, received.body.set_profile.time, PROTO_MAX_POINTS);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(sent.body.set_profile.thrust, received.body.set_profile.thrust, PROTO_MAX_POINTS);
}

static void test_point_count_follows_length(void) {
  for (unsigned count = 1U; count < COUNT_END; count++) {
    fill_full_profile();
    sent.body.set_profile.count = (uint8_t)count;
    assert_round_trip(ONE_POINT_PROFILE_LEN + (POINT_EXTRA_BYTES * (count - 1U)));
    TEST_ASSERT_EQUAL_UINT8((uint8_t)count, received.body.set_profile.count);
  }
}

static void test_golden_reset_crc_little_endian(void) {
  sent.type = FRAME_RESET;
  sent.body.reset.id = RESET_GOLDEN_ID;
  const size_t len = encode_ok();
  const uint8_t golden[] = {0x50U, 0x12U, 0xC3U, 0x21U};
  TEST_ASSERT_EQUAL_size_t(SHORT_FRAME_LEN, len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(golden, wire, SHORT_FRAME_LEN);
}

static void test_golden_diag_header_nibbles(void) {
  sent.type = FRAME_DIAG;
  sent.body.diag.reason = DIAG_MAX;
  (void)encode_ok();
  const uint8_t golden[] = {0x30U, 0x0FU, 0x75U, 0xE9U};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(golden, wire, SHORT_FRAME_LEN);
}

static void test_wrong_version_rejected(void) {
  sent.type = FRAME_RESET;
  const size_t len = encode_ok();
  wire[0] |= VERSION_BIT;
  reseal(len);
  TEST_ASSERT_EQUAL(PROTO_ERR_VERSION, frame_decode(wire, len, &received));
}

static void test_unknown_types_rejected(void) {
  for (unsigned type = UNKNOWN_TYPE_FIRST; type < UNKNOWN_TYPE_END; type++) {
    sent.type = FRAME_RESET;
    const size_t len = encode_ok();
    wire[0] = (uint8_t)(type << TYPE_SHIFT);
    reseal(len);
    TEST_ASSERT_EQUAL(PROTO_ERR_TYPE, frame_decode(wire, len, &received));
  }
}

static void test_flipped_bit_fails_crc(void) {
  fill_stats(1U);
  const size_t len = encode_ok();
  for (size_t byte = 1U; byte < len; byte++) {
    wire[byte] ^= CRC_FLIP_MASK;
    TEST_ASSERT_EQUAL(PROTO_ERR_CRC, frame_decode(wire, len, &received));
    wire[byte] ^= CRC_FLIP_MASK;
  }
}

static void test_wrong_lengths_rejected(void) {
  fill_stats(0U);
  const size_t len = encode_ok();
  TEST_ASSERT_EQUAL(PROTO_ERR_LENGTH, frame_decode(wire, len - 1U, &received));
  TEST_ASSERT_EQUAL(PROTO_ERR_LENGTH, frame_decode(wire, len + 1U, &received));
  TEST_ASSERT_EQUAL(PROTO_ERR_LENGTH, frame_decode(wire, TRUNCATED_LEN, &received));
  fill_full_profile();
  sent.body.set_profile.count = 2U;
  const size_t plen = encode_ok();
  TEST_ASSERT_EQUAL(PROTO_ERR_LENGTH, frame_decode(wire, plen + 1U, &received));
  TEST_ASSERT_EQUAL(PROTO_ERR_LENGTH, frame_decode(wire, PROFILE_ACK_LEN, &received));
}

static void test_bad_thrust_rejected_on_encode(void) {
  for (unsigned thrust = THRUST_INVALID_FIRST; thrust < THRUST_INVALID_END; thrust++) {
    size_t len = 0U;
    fill_full_profile();
    sent.body.set_profile.thrust[SPOT_POINT] = (uint8_t)thrust;
    TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
    fill_stats(0U);
    sent.body.stats.s[STATS_SAMPLES - 1U].thrust = (uint8_t)thrust;
    TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  }
}

static void test_bad_thrust_rejected_on_decode(void) {
  fill_full_profile();
  sent.body.set_profile.count = 1U;
  const size_t len = encode_ok();
  wire[THRUST_BYTE_OFFSET] = (uint8_t)((wire[THRUST_BYTE_OFFSET] & FLAG_ONE) | (THRUST_INVALID_FIRST << THRUST_SHIFT));
  reseal(len);
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_decode(wire, len, &received));
}

static void test_zero_gap_rejected(void) {
  size_t len = 0U;
  fill_full_profile();
  sent.body.set_profile.count = 2U;
  sent.body.set_profile.time[1] = sent.body.set_profile.time[0];
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  sent.body.set_profile.time[1] = sent.body.set_profile.time[0] + 1U;
  len = encode_ok();
  wire[THRUST_BYTE_OFFSET] = (uint8_t)(wire[THRUST_BYTE_OFFSET] & FLAG_ONE);
  for (size_t i = THRUST_BYTE_OFFSET + 1U; i < THRUST_BYTE_OFFSET + 1U + POINT_EXTRA_BYTES; i++) {
    wire[i] = 0U;
  }
  reseal(len);
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_decode(wire, len, &received));
}

static void test_too_many_points_rejected(void) {
  size_t len = 0U;
  fill_full_profile();
  sent.body.set_profile.count = POINTS_OVER;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  fill_full_profile();
  len = encode_ok();
  wire[len] = FLAG_ONE;
  wire[len + 1U] = 0U;
  wire[len + 2U] = 0U;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_decode(wire, len + 3U, &received));
}

static void test_field_overflow_rejected_on_encode(void) {
  size_t len = 0U;
  fill_stats(0U);
  sent.body.stats.time_4s = TIME_4S_OVER;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  sent.type = FRAME_DIAG;
  sent.body.diag.reason = DIAG_OVER;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  sent.type = FRAME_PROFILE_ACK;
  sent.body.profile_ack.points_minus_1 = POINTS_OVER_FIELD;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  fill_full_profile();
  sent.body.set_profile.time[0] = FIRST_TIME_MAX + 1U;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
  fill_full_profile();
  sent.body.set_profile.time[2] = sent.body.set_profile.time[1] + GAP_MAX + 1U;
  TEST_ASSERT_EQUAL(PROTO_ERR_RANGE, frame_encode(&sent, wire, sizeof wire, &len));
}

static void test_unknown_type_rejected_on_encode(void) {
  size_t len = 0U;
  const int bad_type = UNKNOWN_TYPE_ENCODE;
  (void)memcpy(&sent.type, &bad_type, sizeof sent.type);
  TEST_ASSERT_EQUAL(PROTO_ERR_TYPE, frame_encode(&sent, wire, sizeof wire, &len));
}

static void test_small_buffer_rejected(void) {
  size_t len = 0U;
  fill_stats(0U);
  TEST_ASSERT_EQUAL(PROTO_ERR_BUFFER, frame_encode(&sent, wire, SMALL_BUFFER, &len));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_stats_round_trip_min_max);
  RUN_TEST(test_profile_ack_round_trip_min_max);
  RUN_TEST(test_short_frames_round_trip_min_max);
  RUN_TEST(test_empty_profile_is_5_bytes);
  RUN_TEST(test_full_profile_is_390_bytes_with_absolute_times);
  RUN_TEST(test_point_count_follows_length);
  RUN_TEST(test_golden_reset_crc_little_endian);
  RUN_TEST(test_golden_diag_header_nibbles);
  RUN_TEST(test_wrong_version_rejected);
  RUN_TEST(test_unknown_types_rejected);
  RUN_TEST(test_flipped_bit_fails_crc);
  RUN_TEST(test_wrong_lengths_rejected);
  RUN_TEST(test_bad_thrust_rejected_on_encode);
  RUN_TEST(test_bad_thrust_rejected_on_decode);
  RUN_TEST(test_zero_gap_rejected);
  RUN_TEST(test_too_many_points_rejected);
  RUN_TEST(test_field_overflow_rejected_on_encode);
  RUN_TEST(test_unknown_type_rejected_on_encode);
  RUN_TEST(test_small_buffer_rejected);
  return UNITY_END();
}
