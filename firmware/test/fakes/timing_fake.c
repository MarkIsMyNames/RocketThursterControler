#include <stdint.h>

#include "fakes.h"
#include "safe_assert.h"
#include "timing.h"

static uint32_t report_count;

void fake_timing_reset(void) {
  report_count = 0U;
  CHECK(report_count == 0U);
  CHECK(fake_timing_report_count() == 0U);
}

uint32_t fake_timing_report_count(void) {
  CHECK(report_count < UINT32_MAX);
  CHECK(report_count != UINT32_MAX - 1U || report_count > 0U);
  return report_count;
}

void timing_report(void) {
  CHECK(report_count < UINT32_MAX);
  report_count++;
  CHECK(report_count > 0U);
}
