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
  ROCKET_CONTROL_PERIOD_MS=${CONFIG_ROCKET_CONTROL_PERIOD_MS}
  ROCKET_TANK_G=${CONFIG_ROCKET_TANK_G}
  ROCKET_FLOW_G_PER_S_FULL=${CONFIG_ROCKET_FLOW_G_PER_S_FULL}
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
# FreeRTOS and newlib headers use braced groups and #include_next, which -pedantic rejects
set_source_files_properties(control_task.c fuel_task.c isr.c link_task.c safety_task.c stats_task.c supervisor_task.c
  TARGET_DIRECTORY ${COMPONENT_LIB} PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
