#include "safety_recheck.h"

#include <stdint.h>

#include "unity.h"

enum { RECHECK_S = 30 };

void setUp(void) {}
void tearDown(void) {}

static void test_not_due_at_lock(void) { TEST_ASSERT_FALSE(safety_recheck_due(0U, RECHECK_S)); }

static void test_not_due_before_period(void) { TEST_ASSERT_FALSE(safety_recheck_due(RECHECK_S - 1U, RECHECK_S)); }

static void test_due_at_period(void) { TEST_ASSERT_TRUE(safety_recheck_due(RECHECK_S, RECHECK_S)); }

static void test_not_due_just_after_period(void) { TEST_ASSERT_FALSE(safety_recheck_due(RECHECK_S + 1U, RECHECK_S)); }

static void test_due_every_period(void) { TEST_ASSERT_TRUE(safety_recheck_due(RECHECK_S * 4U, RECHECK_S)); }

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_not_due_at_lock);
  RUN_TEST(test_not_due_before_period);
  RUN_TEST(test_due_at_period);
  RUN_TEST(test_not_due_just_after_period);
  RUN_TEST(test_due_every_period);
  return UNITY_END();
}
