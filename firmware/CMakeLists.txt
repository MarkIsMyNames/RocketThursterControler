cmake_minimum_required(VERSION 3.16)

get_filename_component(REPO_ROOT ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)

# gen_config reads .env from its working directory, so it runs from the repo root
execute_process(
  COMMAND uv run --project tools python tools/gen_config.py config.json firmware/sdkconfig.defaults.local
  WORKING_DIRECTORY ${REPO_ROOT}
  RESULT_VARIABLE GEN_CONFIG_RESULT
)
if(NOT GEN_CONFIG_RESULT EQUAL 0)
  message(FATAL_ERROR "tools/gen_config.py failed: check config.json and .env")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REPO_ROOT}/config.json)

# One sdkconfig per build directory, so flight and bench builds don't share settings
set(SDKCONFIG ${CMAKE_BINARY_DIR}/sdkconfig)
if(NOT DEFINED SDKCONFIG_DEFAULTS)
  set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.local")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rocket)
