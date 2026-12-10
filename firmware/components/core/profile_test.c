#include "profile.h"

#include <stdint.h>
#include <string.h>

#include "unity.h"

enum {
  T_BASE = 100,
  T_STEP = 10,
  EXISTING = 5,
  FITS_ON_FIVE = 123,
  THRUST_A = 40,
  THRUST_B = 70,
  NOW_LATE = 1000,
  BITS16 = 16,
  BITS8 = 8,
  GARBAGE_BYTE = 0xA5,
  OVER_FULL = 101
};

static profile_t live;
static profile_t spare;
static set_profile_t sp;

void setUp(void) {
  profile_init_empty(&live);
  profile_init_empty(&spare);
  (void)memset(&sp, 0, sizeof sp);
}
void tearDown(void) {}

static void fill_upload(uint8_t count, uint32_t start, uint8_t thrust) {
  sp.count = count;
  for (uint32_t i = 0U; i < count; i++) {
    sp.time[i] = start + (i * T_STEP);
    sp.thrust[i] = thrust;
  }
}

static void load_existing(uint8_t count) {
  fill_upload(count, T_BASE, THRUST_A);
  (void)profile_merge(&live, &spare, &sp);
}

static void test_merge_keeps_earlier_points(void) {
  load_existing(EXISTING);
  fill_upload(2U, T_BASE + (2U * T_STEP), THRUST_B);
  const merge_result_t r = profile_merge(&live, &spare, &sp);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(2U, r.accepted_points);
  TEST_ASSERT_EQUAL_UINT8(4U, live.count);
  TEST_ASSERT_EQUAL_UINT8(THRUST_A, live.thrust[1]);
  TEST_ASSERT_EQUAL_UINT8(THRUST_B, live.thrust[2]);
}

static void test_first_point_in_past_active_at_once(void) {
  fill_upload(1U, T_BASE, THRUST_B);
  (void)profile_merge(&live, &spare, &sp);
  bool has = false;
  TEST_ASSERT_EQUAL_UINT8(THRUST_B, profile_target_at(&live, NOW_LATE, &has));
  TEST_ASSERT_TRUE(has);
}

static void test_big_upload_takes_what_fits(void) {
  load_existing(EXISTING);
  fill_upload(PROFILE_MAX, T_BASE * T_STEP, THRUST_B);
  const merge_result_t r = profile_merge(&live, &spare, &sp);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(FITS_ON_FIVE, r.accepted_points);
  TEST_ASSERT_EQUAL_UINT8(PROFILE_MAX, live.count);
}

static void test_none_fit_rejected_unchanged(void) {
  load_existing(PROFILE_MAX);
  profile_t before = live;
  fill_upload(1U, T_BASE * T_BASE, THRUST_B);
  const merge_result_t r = profile_merge(&live, &spare, &sp);
  TEST_ASSERT_FALSE(r.accepted);
  TEST_ASSERT_EQUAL_MEMORY(&before, &live, sizeof live);
}

static void test_abort_clears(void) {
  load_existing(EXISTING);
  sp.count = 0U;
  TEST_ASSERT_TRUE(profile_is_abort(&sp));
  TEST_ASSERT_TRUE(profile_merge(&live, &spare, &sp).accepted);
  bool has = true;
  TEST_ASSERT_EQUAL_UINT8(0U, profile_target_at(&live, NOW_LATE, &has));
  TEST_ASSERT_FALSE(has);
}

static void test_passed_points_removed_except_active(void) {
  load_existing(EXISTING);
  bool has = false;
  (void)profile_target_at(&live, T_BASE + (2U * T_STEP) + 1U, &has);
  TEST_ASSERT_TRUE(has);
  TEST_ASSERT_EQUAL_UINT8(EXISTING - 2U, live.count);
  TEST_ASSERT_EQUAL_UINT32(T_BASE + (2U * T_STEP), live.time[0]);
}

static void test_before_first_point_no_target(void) {
  load_existing(EXISTING);
  bool has = true;
  TEST_ASSERT_EQUAL_UINT8(0U, profile_target_at(&live, 0U, &has));
  TEST_ASSERT_FALSE(has);
  TEST_ASSERT_EQUAL_UINT8(EXISTING, live.count);
}

static void test_layout_valid_only_with_version(void) {
  TEST_ASSERT_TRUE(profile_layout_valid(&live));
  (void)memset(&live, GARBAGE_BYTE, sizeof live);
  TEST_ASSERT_FALSE(profile_layout_valid(&live));
}

static void test_layout_invalid_with_thrust_over_100(void) {
  load_existing(EXISTING);
  live.thrust[EXISTING - 1U] = OVER_FULL;
  TEST_ASSERT_FALSE(profile_layout_valid(&live));
}

static void test_layout_invalid_with_times_out_of_order(void) {
  load_existing(EXISTING);
  live.time[EXISTING - 1U] = live.time[0];
  TEST_ASSERT_FALSE(profile_layout_valid(&live));
}

static void test_layout_invalid_with_count_over_max(void) {
  live.count = (uint8_t)(PROFILE_MAX + 1);
  TEST_ASSERT_FALSE(profile_layout_valid(&live));
}

static void test_layout_valid_after_merge(void) {
  load_existing(EXISTING);
  TEST_ASSERT_TRUE(profile_layout_valid(&live));
}

static void test_id_newer_16(void) {
  TEST_ASSERT_TRUE(id_is_newer(1U, 0U, BITS16));
  TEST_ASSERT_TRUE(id_is_newer(0U, 0xFFFFU, BITS16));
  TEST_ASSERT_TRUE(id_is_newer(0x7FFFU, 0U, BITS16));
  TEST_ASSERT_FALSE(id_is_newer(0x8000U, 0U, BITS16));
  TEST_ASSERT_FALSE(id_is_newer(5U, 5U, BITS16));
  TEST_ASSERT_FALSE(id_is_newer(4U, 5U, BITS16));
}

static void test_id_newer_8(void) {
  TEST_ASSERT_TRUE(id_is_newer(0U, 0xFFU, BITS8));
  TEST_ASSERT_TRUE(id_is_newer(0x7FU, 0U, BITS8));
  TEST_ASSERT_FALSE(id_is_newer(0x80U, 0U, BITS8));
  TEST_ASSERT_FALSE(id_is_newer(0xFFU, 0U, BITS8));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_merge_keeps_earlier_points);
  RUN_TEST(test_first_point_in_past_active_at_once);
  RUN_TEST(test_big_upload_takes_what_fits);
  RUN_TEST(test_none_fit_rejected_unchanged);
  RUN_TEST(test_abort_clears);
  RUN_TEST(test_passed_points_removed_except_active);
  RUN_TEST(test_before_first_point_no_target);
  RUN_TEST(test_layout_valid_only_with_version);
  RUN_TEST(test_layout_invalid_with_thrust_over_100);
  RUN_TEST(test_layout_invalid_with_times_out_of_order);
  RUN_TEST(test_layout_invalid_with_count_over_max);
  RUN_TEST(test_layout_valid_after_merge);
  RUN_TEST(test_id_newer_16);
  RUN_TEST(test_id_newer_8);
  return UNITY_END();
}
