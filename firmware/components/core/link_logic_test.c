#include "link_logic.h"

#include <stdint.h>
#include <string.h>

#include "crc16.h"
#include "fakes.h"
#include "protocol.h"
#include "ring.h"
#include "unity.h"

enum {
  CMD_DEPTH = 8,
  FRAME_DEPTH = 64,
  OUT_CAP = 2,
  OVERFILL = 70,
  SAVED_PROFILE_ID = 100,
  SAVED_RESET_ID = 10,
  NEWER_RESET_ID = 11,
  OLDER_RESET_ID = 9,
  NEWER_PROFILE_ID = 101,
  OLDER_PROFILE_ID = 99,
  WRAPPED_RESET_ID = 3,
  WRAPPED_PROFILE_ID = 2,
  HEADER_SET_PROFILE = 0x40,
  HEADER_BAD_VERSION = 0x41,
  HEADER_RESET = 0x50,
  ONE_POINT_BYTES = 9,
  TWO_POINT_BYTES = 12,
  LEFTOVER_BYTES = 10,
  TOO_MANY_POINTS_BYTES = 393,
  THRUST_ALL_ONES = 0xFE,
  THRUST_BYTE = 6,
  POINTS_SENT = 5,
  HALF_THRUST = 50,
  FIRST_TIME_DS = 20,
  GAP_DS = 10,
  BYTE_BITS = 8,
  BYTE_MASK = 0xFF,
  CRC_BYTES = 2,
  WIRE_CAP = 32,
  FRAME_QUEUE_MAX_BYTES = 2048,
};

static link_logic_t logic;
static command_ids_t ids;
static uint8_t cmd_storage[CMD_DEPTH * sizeof(frame_t)];
static uint8_t frame_storage[FRAME_DEPTH * sizeof(down_frame_t)];
static ring_t cmd_q;
static ring_t frame_q;
static frame_t out[OUT_CAP];

void setUp(void) {
  fakes_reset();
  ids = (command_ids_t){.last_profile_id = SAVED_PROFILE_ID,
                        .has_profile_id = true,
                        .last_reset_id = SAVED_RESET_ID,
                        .has_reset_id = true};
  link_logic_init(&logic, &ids);
  ring_init(&cmd_q, cmd_storage, sizeof(frame_t), CMD_DEPTH, RING_FULL_REJECT);
  ring_init(&frame_q, frame_storage, sizeof(down_frame_t), FRAME_DEPTH, RING_FULL_DROP_OLDEST);
  (void)memset(out, 0, sizeof out);
}
void tearDown(void) {}

static size_t encode(const frame_t* f, uint8_t* wire) {
  size_t len = 0U;
  TEST_ASSERT_EQUAL(PROTO_OK, frame_encode(f, wire, PROTO_MAX_FRAME, &len));
  return len;
}

static size_t rx_reset(uint8_t id) {
  const frame_t f = {.type = FRAME_RESET, .body.reset.id = id};
  uint8_t wire[PROTO_MAX_FRAME] = {0};
  const size_t len = encode(&f, wire);
  return link_logic_on_rx(&logic, wire, len, &cmd_q, out, OUT_CAP);
}

static size_t rx_profile(uint16_t id) {
  frame_t f = {.type = FRAME_SET_PROFILE};
  f.body.set_profile.id = id;
  f.body.set_profile.count = 1U;
  f.body.set_profile.time[0] = FIRST_TIME_DS;
  f.body.set_profile.thrust[0] = HALF_THRUST;
  uint8_t wire[PROTO_MAX_FRAME] = {0};
  const size_t len = encode(&f, wire);
  return link_logic_on_rx(&logic, wire, len, &cmd_q, out, OUT_CAP);
}

static void fill_cmd_q(void) {
  const frame_t filler = {.type = FRAME_RESET, .body.reset.id = 0U};
  for (size_t i = 0U; i < CMD_DEPTH; i++) {
    TEST_ASSERT_EQUAL_INT(RING_PUSHED, ring_push(&cmd_q, &filler));
  }
}

static void seal_crc(uint8_t* wire, size_t len) {
  const uint16_t crc = crc16_ccitt_false(wire, len - CRC_BYTES);
  wire[len - CRC_BYTES] = (uint8_t)(crc & BYTE_MASK);
  wire[len - 1U] = (uint8_t)(crc >> BYTE_BITS);
}

/* raw SET_PROFILE with a valid CRC and zeroed points, for frames frame_encode refuses to build */
static size_t raw_profile(uint8_t* wire, size_t len, uint16_t id) {
  (void)memset(wire, 0, len);
  wire[0] = HEADER_SET_PROFILE;
  wire[1] = (uint8_t)(id & BYTE_MASK);
  wire[2] = (uint8_t)(id >> BYTE_BITS);
  seal_crc(wire, len);
  return len;
}

static void test_reset_new_is_queued_kept_and_acked(void) {
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(NEWER_RESET_ID));
  TEST_ASSERT_EQUAL(FRAME_RESET_ACK, out[0].type);
  TEST_ASSERT_EQUAL_UINT8(NEWER_RESET_ID, out[0].body.reset_ack.id);
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_EQUAL(FRAME_RESET, queued.type);
  TEST_ASSERT_EQUAL_UINT8(NEWER_RESET_ID, ids.last_reset_id);
  TEST_ASSERT_EQUAL_UINT32(0U, fake_store_save_count());
}

static void check_reset_ack_only(uint8_t id) {
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(id));
  TEST_ASSERT_EQUAL(FRAME_RESET_ACK, out[0].type);
  TEST_ASSERT_EQUAL_UINT8(id, out[0].body.reset_ack.id);
  frame_t queued;
  TEST_ASSERT_FALSE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_EQUAL_UINT8(SAVED_RESET_ID, ids.last_reset_id);
}

static void test_reset_repeat_acks_only(void) { check_reset_ack_only(SAVED_RESET_ID); }
static void test_reset_older_acks_only(void) { check_reset_ack_only(OLDER_RESET_ID); }

static void test_reset_repeat_after_new_acks_only(void) {
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(NEWER_RESET_ID));
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(NEWER_RESET_ID));
  TEST_ASSERT_FALSE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_EQUAL_UINT8(NEWER_RESET_ID, ids.last_reset_id);
}

static void test_reset_queue_full_gets_no_ack_and_keeps_old_id(void) {
  fill_cmd_q();
  TEST_ASSERT_EQUAL_size_t(0U, rx_reset(NEWER_RESET_ID));
  TEST_ASSERT_EQUAL_UINT8(SAVED_RESET_ID, ids.last_reset_id);
}

static void test_reset_resent_after_full_queue_is_new(void) {
  fill_cmd_q();
  TEST_ASSERT_EQUAL_size_t(0U, rx_reset(NEWER_RESET_ID));
  frame_t drained;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &drained));
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(NEWER_RESET_ID));
  TEST_ASSERT_EQUAL_UINT8(NEWER_RESET_ID, ids.last_reset_id);
}

static void test_reset_keeps_profile_id(void) {
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(NEWER_RESET_ID));
  TEST_ASSERT_EQUAL_UINT16(SAVED_PROFILE_ID, ids.last_profile_id);
  TEST_ASSERT_TRUE(ids.has_profile_id);
}

static void test_reset_without_last_id_is_new(void) {
  ids.has_reset_id = false;
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(OLDER_RESET_ID));
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_TRUE(ids.has_reset_id);
  TEST_ASSERT_EQUAL_UINT8(OLDER_RESET_ID, ids.last_reset_id);
}

static void test_reset_wraps_as_newer(void) {
  ids.last_reset_id = UINT8_MAX;
  TEST_ASSERT_EQUAL_size_t(1U, rx_reset(WRAPPED_RESET_ID));
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
}

static void test_valid_profile_is_queued_without_ack(void) {
  TEST_ASSERT_EQUAL_size_t(0U, rx_profile(NEWER_PROFILE_ID));
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
  TEST_ASSERT_EQUAL(FRAME_SET_PROFILE, queued.type);
  TEST_ASSERT_EQUAL_UINT16(NEWER_PROFILE_ID, queued.body.set_profile.id);
}

static void test_profile_older_id_still_goes_to_control(void) {
  TEST_ASSERT_EQUAL_size_t(0U, rx_profile(OLDER_PROFILE_ID));
  frame_t queued;
  TEST_ASSERT_TRUE(ring_pop(&cmd_q, &queued));
}

static void test_profile_queue_full_gets_no_ack(void) {
  fill_cmd_q();
  TEST_ASSERT_EQUAL_size_t(0U, rx_profile(NEWER_PROFILE_ID));
}

static void check_rejected_at_once(const uint8_t* wire, size_t len) {
  TEST_ASSERT_EQUAL_size_t(1U, link_logic_on_rx(&logic, wire, len, &cmd_q, out, OUT_CAP));
  TEST_ASSERT_EQUAL(FRAME_PROFILE_ACK, out[0].type);
  TEST_ASSERT_EQUAL_UINT16(NEWER_PROFILE_ID, out[0].body.profile_ack.id);
  TEST_ASSERT_FALSE(out[0].body.profile_ack.accepted);
  frame_t queued;
  TEST_ASSERT_FALSE(ring_pop(&cmd_q, &queued));
}

static void test_profile_thrust_over_100_rejected(void) {
  uint8_t wire[ONE_POINT_BYTES] = {0};
  (void)raw_profile(wire, sizeof wire, NEWER_PROFILE_ID);
  wire[THRUST_BYTE] = THRUST_ALL_ONES;
  seal_crc(wire, sizeof wire);
  check_rejected_at_once(wire, sizeof wire);
}

static void test_profile_zero_gap_rejected(void) {
  uint8_t wire[TWO_POINT_BYTES] = {0};
  check_rejected_at_once(wire, raw_profile(wire, sizeof wire, NEWER_PROFILE_ID));
}

static void test_profile_leftover_bytes_rejected(void) {
  uint8_t wire[LEFTOVER_BYTES] = {0};
  check_rejected_at_once(wire, raw_profile(wire, sizeof wire, NEWER_PROFILE_ID));
}

static void check_dropped(const uint8_t* wire, size_t len) {
  TEST_ASSERT_EQUAL_size_t(0U, link_logic_on_rx(&logic, wire, len, &cmd_q, out, OUT_CAP));
  frame_t queued;
  TEST_ASSERT_FALSE(ring_pop(&cmd_q, &queued));
}

static void test_bad_crc_dropped(void) {
  uint8_t wire[LEFTOVER_BYTES] = {0};
  (void)raw_profile(wire, sizeof wire, NEWER_PROFILE_ID);
  wire[sizeof wire - 1U] ^= 1U;
  check_dropped(wire, sizeof wire);
}

static void test_bad_version_dropped(void) {
  uint8_t wire[ONE_POINT_BYTES] = {0};
  (void)raw_profile(wire, sizeof wire, NEWER_PROFILE_ID);
  wire[0] = HEADER_BAD_VERSION;
  seal_crc(wire, sizeof wire);
  check_dropped(wire, sizeof wire);
}

/* over 390 B there is no CRC check, so the test builds the header and ID only */
static void long_frame(uint8_t* wire, size_t len, uint8_t header, uint16_t id) {
  (void)memset(wire, 0, len);
  wire[0] = header;
  wire[1] = (uint8_t)(id & BYTE_MASK);
  wire[2] = (uint8_t)(id >> BYTE_BITS);
}

static void test_profile_over_128_points_rejected(void) {
  static uint8_t wire[TOO_MANY_POINTS_BYTES];
  long_frame(wire, sizeof wire, HEADER_SET_PROFILE, NEWER_PROFILE_ID);
  check_rejected_at_once(wire, sizeof wire);
}

static void test_long_frame_of_other_type_dropped(void) {
  static uint8_t wire[TOO_MANY_POINTS_BYTES];
  long_frame(wire, sizeof wire, HEADER_RESET, NEWER_PROFILE_ID);
  check_dropped(wire, sizeof wire);
}

static void test_too_short_dropped(void) {
  const uint8_t wire[1] = {HEADER_SET_PROFILE};
  check_dropped(wire, sizeof wire);
}

static void test_downlink_frame_dropped(void) {
  const frame_t f = {.type = FRAME_DIAG, .body.diag.reason = 1U};
  uint8_t wire[PROTO_MAX_FRAME] = {0};
  check_dropped(wire, encode(&f, wire));
}

static size_t result(uint16_t id, bool accepted, uint8_t points) {
  const profile_result_t r = {.id = id, .accepted = accepted, .points = points};
  return link_logic_on_result(&logic, &r, out, OUT_CAP);
}

static void test_result_accepted_new_kept_then_acks(void) {
  TEST_ASSERT_EQUAL_size_t(1U, result(NEWER_PROFILE_ID, true, POINTS_SENT));
  TEST_ASSERT_EQUAL(FRAME_PROFILE_ACK, out[0].type);
  TEST_ASSERT_EQUAL_UINT16(NEWER_PROFILE_ID, out[0].body.profile_ack.id);
  TEST_ASSERT_TRUE(out[0].body.profile_ack.accepted);
  TEST_ASSERT_EQUAL_UINT8(POINTS_SENT - 1U, out[0].body.profile_ack.points_minus_1);
  TEST_ASSERT_EQUAL_UINT16(NEWER_PROFILE_ID, ids.last_profile_id);
  TEST_ASSERT_EQUAL_UINT8(SAVED_RESET_ID, ids.last_reset_id);
  TEST_ASSERT_EQUAL_UINT32(0U, fake_store_save_count());
}

static void test_result_wrapped_id_is_new(void) {
  ids.last_profile_id = UINT16_MAX;
  TEST_ASSERT_EQUAL_size_t(1U, result(WRAPPED_PROFILE_ID, true, 1U));
  TEST_ASSERT_EQUAL_UINT16(WRAPPED_PROFILE_ID, ids.last_profile_id);
}

static void test_result_without_last_id_is_new(void) {
  ids.has_profile_id = false;
  TEST_ASSERT_EQUAL_size_t(1U, result(OLDER_PROFILE_ID, true, 1U));
  TEST_ASSERT_TRUE(ids.has_profile_id);
  TEST_ASSERT_EQUAL_UINT16(OLDER_PROFILE_ID, ids.last_profile_id);
}

static void test_result_abort_points_field_zero(void) {
  TEST_ASSERT_EQUAL_size_t(1U, result(NEWER_PROFILE_ID, true, 0U));
  TEST_ASSERT_TRUE(out[0].body.profile_ack.accepted);
  TEST_ASSERT_EQUAL_UINT8(0U, out[0].body.profile_ack.points_minus_1);
}

static void check_acked_keeps_id(uint16_t id, bool accepted) {
  TEST_ASSERT_EQUAL_size_t(1U, result(id, accepted, POINTS_SENT));
  TEST_ASSERT_EQUAL(FRAME_PROFILE_ACK, out[0].type);
  TEST_ASSERT_EQUAL_UINT16(id, out[0].body.profile_ack.id);
  TEST_ASSERT_EQUAL(accepted, out[0].body.profile_ack.accepted);
  TEST_ASSERT_EQUAL_UINT16(SAVED_PROFILE_ID, ids.last_profile_id);
}

static void test_result_rejected_keeps_id(void) { check_acked_keeps_id(NEWER_PROFILE_ID, false); }
static void test_result_repeat_keeps_id(void) { check_acked_keeps_id(SAVED_PROFILE_ID, true); }

static void test_result_older_after_new_keeps_new(void) {
  TEST_ASSERT_EQUAL_size_t(1U, result(NEWER_PROFILE_ID, true, POINTS_SENT));
  TEST_ASSERT_EQUAL_size_t(1U, result(SAVED_PROFILE_ID, true, POINTS_SENT));
  TEST_ASSERT_EQUAL_UINT16(NEWER_PROFILE_ID, ids.last_profile_id);
}

static void push_stats(uint16_t time_4s) {
  frame_t f = {.type = FRAME_STATS};
  f.body.stats.time_4s = time_4s;
  down_frame_t d;
  TEST_ASSERT_TRUE(down_frame_encode(&f, &d));
  (void)ring_push(&frame_q, &d);
}

static uint16_t sent_time(uint32_t n) {
  uint8_t wire[WIRE_CAP] = {0};
  const size_t len = fake_link_sent_nth(n, wire, sizeof wire);
  frame_t f;
  TEST_ASSERT_EQUAL(PROTO_OK, frame_decode(wire, len, &f));
  TEST_ASSERT_EQUAL(FRAME_STATS, f.type);
  return f.body.stats.time_4s;
}

static void test_outage_frames_sent_oldest_first_on_reconnect(void) {
  fake_link_set_up(false);
  push_stats(1U);
  push_stats(2U);
  link_logic_pump_tx(&logic, &frame_q);
  push_stats(3U);
  TEST_ASSERT_EQUAL_UINT32(0U, fake_link_sent_count());
  fake_link_set_up(true);
  link_logic_pump_tx(&logic, &frame_q);
  TEST_ASSERT_EQUAL_UINT32(3U, fake_link_sent_count());
  for (uint32_t i = 0U; i < 3U; i++) {
    TEST_ASSERT_EQUAL_UINT16(i + 1U, sent_time(i));
  }
}

static void test_overfilled_queue_sends_newest_64(void) {
  for (uint32_t t = 0U; t < OVERFILL; t++) {
    push_stats((uint16_t)t);
  }
  link_logic_pump_tx(&logic, &frame_q);
  TEST_ASSERT_EQUAL_UINT32(FRAME_DEPTH, fake_link_sent_count());
  for (uint32_t i = 0U; i < FRAME_DEPTH; i++) {
    TEST_ASSERT_EQUAL_UINT16(OVERFILL - FRAME_DEPTH + i, sent_time(i));
  }
}

static void test_empty_queue_sends_nothing(void) {
  link_logic_pump_tx(&logic, &frame_q);
  TEST_ASSERT_EQUAL_UINT32(0U, fake_link_sent_count());
}

static void test_down_frame_holds_stats(void) {
  const frame_t f = {.type = FRAME_STATS};
  down_frame_t d;
  TEST_ASSERT_TRUE(down_frame_encode(&f, &d));
  TEST_ASSERT_EQUAL_UINT8(DOWN_FRAME_MAX, d.len);
}

static void test_down_frame_refuses_set_profile(void) {
  frame_t f = {.type = FRAME_SET_PROFILE};
  f.body.set_profile.count = POINTS_SENT;
  for (uint32_t i = 0U; i < POINTS_SENT; i++) {
    f.body.set_profile.time[i] = i * GAP_DS;
  }
  down_frame_t d;
  TEST_ASSERT_FALSE(down_frame_encode(&f, &d));
}

static void test_frame_queue_is_small(void) {
  TEST_ASSERT_LESS_OR_EQUAL_size_t(FRAME_QUEUE_MAX_BYTES, sizeof frame_storage);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_reset_new_is_queued_kept_and_acked);
  RUN_TEST(test_reset_repeat_acks_only);
  RUN_TEST(test_reset_older_acks_only);
  RUN_TEST(test_reset_repeat_after_new_acks_only);
  RUN_TEST(test_reset_queue_full_gets_no_ack_and_keeps_old_id);
  RUN_TEST(test_reset_resent_after_full_queue_is_new);
  RUN_TEST(test_reset_keeps_profile_id);
  RUN_TEST(test_reset_without_last_id_is_new);
  RUN_TEST(test_reset_wraps_as_newer);
  RUN_TEST(test_valid_profile_is_queued_without_ack);
  RUN_TEST(test_profile_older_id_still_goes_to_control);
  RUN_TEST(test_profile_queue_full_gets_no_ack);
  RUN_TEST(test_profile_thrust_over_100_rejected);
  RUN_TEST(test_profile_zero_gap_rejected);
  RUN_TEST(test_profile_leftover_bytes_rejected);
  RUN_TEST(test_bad_crc_dropped);
  RUN_TEST(test_bad_version_dropped);
  RUN_TEST(test_profile_over_128_points_rejected);
  RUN_TEST(test_long_frame_of_other_type_dropped);
  RUN_TEST(test_too_short_dropped);
  RUN_TEST(test_downlink_frame_dropped);
  RUN_TEST(test_result_accepted_new_kept_then_acks);
  RUN_TEST(test_result_wrapped_id_is_new);
  RUN_TEST(test_result_without_last_id_is_new);
  RUN_TEST(test_result_abort_points_field_zero);
  RUN_TEST(test_result_rejected_keeps_id);
  RUN_TEST(test_result_repeat_keeps_id);
  RUN_TEST(test_result_older_after_new_keeps_new);
  RUN_TEST(test_outage_frames_sent_oldest_first_on_reconnect);
  RUN_TEST(test_overfilled_queue_sends_newest_64);
  RUN_TEST(test_empty_queue_sends_nothing);
  RUN_TEST(test_down_frame_holds_stats);
  RUN_TEST(test_down_frame_refuses_set_profile);
  RUN_TEST(test_frame_queue_is_small);
  return UNITY_END();
}
