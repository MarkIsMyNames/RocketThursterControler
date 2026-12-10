# Each interface's implementation is picked here from its Kconfig choice; C code has no #if
set(srcs check_esp.c rtc_state.c)
if(CONFIG_ROCKET_LINK_RADIO)
  message(FATAL_ERROR "link_radio.c is a placeholder for a real deployment and is not built")
endif()
if(CONFIG_ROCKET_LINK_MQTT)
  list(APPEND srcs link_mqtt.c wifi.c)
endif()
if(CONFIG_ROCKET_TEMP_THERMISTOR)
  list(APPEND srcs temp_thermistor.c)
endif()
if(CONFIG_ROCKET_VALVE_SG90)
  list(APPEND srcs valve_sg90.c)
endif()
if(CONFIG_ROCKET_FUEL_LEVEL_GPIO)
  list(APPEND srcs fuel_level_gpio.c)
endif()
if(CONFIG_ROCKET_STORE_NVS)
  list(APPEND srcs store_nvs.c)
endif()
if(CONFIG_ROCKET_TIMING_OFF)
  list(APPEND srcs timing_off.c)
endif()
if(CONFIG_ROCKET_TIMING_BENCH)
  list(APPEND srcs timing_bench.c)
endif()

idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS include
  REQUIRES interfaces core protocol
  PRIV_REQUIRES coremqtt esp_wifi esp_netif esp_event esp_timer lwip esp_driver_ledc esp_driver_gpio esp_adc nvs_flash esp_hw_support esp_system esp_rom freertos
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
# ESP-IDF Wi-Fi and lwIP headers use zero-size arrays and #include_next, which -pedantic rejects
set_source_files_properties(link_mqtt.c wifi.c TARGET_DIRECTORY ${COMPONENT_LIB} PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
# FreeRTOS headers use braced groups, which -pedantic rejects
set_source_files_properties(store_nvs.c TARGET_DIRECTORY ${COMPONENT_LIB} PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
