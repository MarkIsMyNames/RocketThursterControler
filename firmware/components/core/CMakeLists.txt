idf_component_register(
  SRCS engine.c fuel.c link_logic.c mission_clock.c profile.c ring.c ring_lock_freertos.c stats_builder.c thermistor.c thrust.c
  INCLUDE_DIRS include
  REQUIRES protocol interfaces
  PRIV_REQUIRES esp_timer freertos
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
  ROCKET_DERATE_START_C=${CONFIG_ROCKET_DERATE_START_C}
  ROCKET_DERATE_ZERO_C=${CONFIG_ROCKET_DERATE_ZERO_C}
  ROCKET_SLEW_UP_PCT_PER_S=${CONFIG_ROCKET_SLEW_UP_PCT_PER_S}
  ROCKET_SLEW_DOWN_PCT_PER_S=${CONFIG_ROCKET_SLEW_DOWN_PCT_PER_S}
  ROCKET_RISE_SHUTDOWN_C_PER_S=${CONFIG_ROCKET_RISE_SHUTDOWN_C_PER_S}
  ROCKET_RISE_MIN_C=${CONFIG_ROCKET_RISE_MIN_C}
  ROCKET_CONTROL_PERIOD_MS=${CONFIG_ROCKET_CONTROL_PERIOD_MS}
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
# FreeRTOS headers use braced groups, which -pedantic rejects; firmware only (host builds use ring_lock_fake.c)
set_source_files_properties(ring_lock_freertos.c TARGET_DIRECTORY ${COMPONENT_LIB} PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
