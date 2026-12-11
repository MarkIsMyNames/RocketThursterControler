#include <stdbool.h>
#include <stddef.h>

#include "fakes.h"
#include "safe_assert.h"
#include "store.h"

static store_data_t saved;
static bool has_saved;
static uint32_t save_count;

void fake_store_reset(void) {
  has_saved = false;
  save_count = 0U;
  saved = (store_data_t){.flight = false};
  CHECK(!has_saved);
  CHECK(!saved.flight);
}

void fake_store_preload(const store_data_t* in) {
  CHECK(in != NULL);
  saved = *in;
  has_saved = true;
  CHECK(has_saved);
}

bool store_init(void) {
  CHECK(has_saved || !saved.flight);
  CHECK(save_count == 0U || has_saved);
  return true;
}

bool store_load(store_data_t* out) {
  CHECK(out != NULL);
  CHECK(has_saved || !saved.flight);
  *out = saved;
  return has_saved;
}

static bool fake_store_saved(void) {
  has_saved = true;
  save_count++;
  CHECK(has_saved);
  CHECK(save_count > 0U);
  return true;
}

bool store_set_flight(void) {
  CHECK(has_saved || !saved.flight);
  saved.flight = true;
  CHECK(saved.flight);
  return fake_store_saved();
}

uint32_t fake_store_save_count(void) {
  CHECK(has_saved || save_count == 0U);
  CHECK(has_saved || !saved.flight);
  return save_count;
}
