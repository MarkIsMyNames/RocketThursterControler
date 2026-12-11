idf_component_register(
  SRCS control_logic.c control_task.c fuel_debounce.c fuel_task.c isr.c link_task.c safety_recheck.c safety_task.c
       stats_task.c supervisor_mask.c supervisor_task.c
  INCLUDE_DIRS include
  PRIV_INCLUDE_DIRS .
  REQUIRES freertos core interfaces protocol
  PRIV_REQUIRES drivers esp_driver_gpio esp_system
  LDFRAGMENTS linker.lf
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
  ROCKET_TIMING_CONTROL_PERIOD_MS=${CONFIG_ROCKET_TIMING_CONTROL_PERIOD_MS}
  ROCKET_FUEL_TANK_G=${CONFIG_ROCKET_FUEL_TANK_G}
  ROCKET_FUEL_FLOW_G_PER_S_FULL=${CONFIG_ROCKET_FUEL_FLOW_G_PER_S_FULL}
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
