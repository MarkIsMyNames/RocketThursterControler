#include "ring.h"

#include <stdint.h>

#include "unity.h"

enum { STATUS_DEPTH = 4, FRAME_DEPTH = 64, COMMAND_DEPTH = 8, EXTRA = 3 };

void setUp(void) {}
void tearDown(void) {}

static void check_drop_oldest_keeps_newest(uint32_t* storage, size_t depth) {
  ring_t r;
  ring_init(&r, storage, sizeof(uint32_t), depth);
  uint32_t dropped = 0U;
  for (uint32_t i = 0U; i < depth + EXTRA; i++) {
    if (ring_push_drop_oldest(&r, &i)) {
      dropped++;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(EXTRA, dropped);
  uint32_t out = 0U;
  for (uint32_t i = EXTRA; i < depth + EXTRA; i++) {
    TEST_ASSERT_TRUE(ring_pop(&r, &out));
    TEST_ASSERT_EQUAL_UINT32(i, out);
  }
  TEST_ASSERT_FALSE(ring_pop(&r, &out));
}

static void test_drop_oldest_depth_4(void) {
  static uint32_t storage[STATUS_DEPTH];
  check_drop_oldest_keeps_newest(storage, STATUS_DEPTH);
}

static void test_drop_oldest_depth_64(void) {
  static uint32_t storage[FRAME_DEPTH];
  check_drop_oldest_keeps_newest(storage, FRAME_DEPTH);
}

static void test_reject_depth_8_when_full(void) {
  static uint32_t storage[COMMAND_DEPTH];
  ring_t r;
  ring_init(&r, storage, sizeof(uint32_t), COMMAND_DEPTH);
  for (uint32_t i = 0U; i < COMMAND_DEPTH; i++) {
    TEST_ASSERT_TRUE(ring_push_reject(&r, &i));
  }
  const uint32_t late = COMMAND_DEPTH;
  TEST_ASSERT_FALSE(ring_push_reject(&r, &late));
  uint32_t out = 1U;
  TEST_ASSERT_TRUE(ring_pop(&r, &out));
  TEST_ASSERT_EQUAL_UINT32(0U, out);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_drop_oldest_depth_4);
  RUN_TEST(test_drop_oldest_depth_64);
  RUN_TEST(test_reject_depth_8_when_full);
  return UNITY_END();
}
