#include <signal.h>
#include <stdbool.h>
#include <sys/wait.h>
#include <unistd.h>

#include "fakes.h"
#include "safe_assert.h"
#include "unity.h"

enum { FAIL_SAFE_CALLED = 0, FAIL_SAFE_MISSED = 1 };

void setUp(void) { fakes_reset(); }
void tearDown(void) {}

/* abort is the end of check_failed, so the child reports from its SIGABRT handler */
static void report_fail_safe(int signal_number) {
  (void)signal_number;
  _exit(fake_valve_fail_safe_calls == 1 ? FAIL_SAFE_CALLED : FAIL_SAFE_MISSED);
}

static int failed_check_exit_status(void) {
  const pid_t child = fork();
  TEST_ASSERT_TRUE(child >= 0);
  if (child == 0) {
    (void)signal(SIGABRT, report_fail_safe);
    const bool never = false;
    CHECK(never);
  }
  int status = 0;
  TEST_ASSERT_EQUAL_INT(child, waitpid(child, &status, 0));
  TEST_ASSERT_TRUE(WIFEXITED(status));
  return WEXITSTATUS(status);
}

static void test_failed_check_closes_valve_before_abort(void) {
  TEST_ASSERT_EQUAL_INT(FAIL_SAFE_CALLED, failed_check_exit_status());
}

static void test_passing_check_leaves_valve_alone(void) {
  const bool always = true;
  CHECK(always);
  TEST_ASSERT_EQUAL_UINT32(0U, fake_valve_fail_safe_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_failed_check_closes_valve_before_abort);
  RUN_TEST(test_passing_check_leaves_valve_alone);
  return UNITY_END();
}
