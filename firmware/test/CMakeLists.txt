# Host build: Unity tests with gcov, and libprotocol.so for the bridge's cffi.
# Run from the repo root: cmake -S firmware/test -B build-host
cmake_minimum_required(VERSION 3.25)
project(rocket_host C)

include(CTest)
include(FetchContent)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

get_filename_component(REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
set(PROTOCOL_DIR ${REPO_ROOT}/firmware/components/protocol)
set(CORE_DIR ${REPO_ROOT}/firmware/components/core)
set(FAKES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/fakes)
set(INTERFACES_DIR ${REPO_ROOT}/firmware/components/interfaces)

file(READ ${REPO_ROOT}/config.json CONFIG_JSON)
string(JSON PROTOCOL_VERSION GET ${CONFIG_JSON} protocol version)

set(STRICT_FLAGS -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)

FetchContent_Declare(unity
  GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
  GIT_TAG cbcd08fa7de711053a3deec6339ee89cad5d2697 # v2.6.1
)
FetchContent_MakeAvailable(unity)
set_target_properties(unity PROPERTIES SYSTEM TRUE)

# libprotocol.so links markcom_c in
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
include(${REPO_ROOT}/firmware/markcom_c.cmake)
add_subdirectory(${MARKCOM_C_DIR} ${CMAKE_BINARY_DIR}/markcom_c EXCLUDE_FROM_ALL)

# ROCKET_<GROUP>_<KEY>=<value> for each group/key in config.json, matching the Kconfig names
function(rocket_definitions out)
  foreach(pair ${ARGN})
    string(REPLACE "/" ";" path ${pair})
    string(JSON value GET ${CONFIG_JSON} ${path})
    string(REPLACE "/" "_" name ${pair})
    string(TOUPPER ${name} upper)
    list(APPEND definitions ROCKET_${upper}=${value})
  endforeach()
  set(${out} ${definitions} PARENT_SCOPE)
endfunction()

rocket_definitions(CORE_DEFINITIONS
  temperature/derate_start_c temperature/derate_zero_c temperature/rise_shutdown_c_per_s temperature/rise_min_c
  thrust/slew_up_pct_per_s thrust/slew_down_pct_per_s timing/control_period_ms)

set(PROTOCOL_SOURCES
  ${PROTOCOL_DIR}/frame.c
)

# check_fail_safe calls valve_fail_safe: the bridge's library gets the laptop's no-op, tests the fake valve
add_library(protocol SHARED ${PROTOCOL_SOURCES} ${CORE_DIR}/fail_safe.c ${CMAKE_CURRENT_SOURCE_DIR}/valve_none.c)
add_library(protocol_cov STATIC ${PROTOCOL_SOURCES})
foreach(lib protocol protocol_cov)
  target_include_directories(${lib} PUBLIC ${PROTOCOL_DIR}/include ${INTERFACES_DIR}/include)
  target_compile_definitions(${lib} PRIVATE PROTOCOL_VERSION=${PROTOCOL_VERSION})
  target_compile_options(${lib} PRIVATE ${STRICT_FLAGS})
  target_link_libraries(${lib} PUBLIC markcom_c)
endforeach()
target_compile_options(protocol_cov PUBLIC --coverage)
target_link_options(protocol_cov PUBLIC --coverage)

foreach(name frame)
  add_executable(${name}_test ${PROTOCOL_DIR}/${name}_test.c)
  target_link_libraries(${name}_test PRIVATE protocol_cov core_cov fakes unity)
  target_compile_options(${name}_test PRIVATE ${STRICT_FLAGS})
  add_test(NAME ${name}_test COMMAND ${name}_test)
endforeach()

add_test(NAME libprotocol_exports
  COMMAND sh -c "nm -D --defined-only \"$0\" | grep -c -w -e frame_encode -e frame_decode | grep -qx 2"
          $<TARGET_FILE:protocol>)

set(CORE_SOURCES
  ${CORE_DIR}/engine.c
  ${CORE_DIR}/fuel.c
  ${CORE_DIR}/link_logic.c
  ${CORE_DIR}/mission_clock.c
  ${CORE_DIR}/profile.c
  ${CORE_DIR}/stats_builder.c
  ${CORE_DIR}/thermistor.c
  ${CORE_DIR}/thrust.c
)

add_library(core_cov STATIC ${CORE_SOURCES})
target_include_directories(core_cov PUBLIC ${CORE_DIR}/include ${FAKES_DIR}/include ${INTERFACES_DIR}/include)
target_compile_definitions(core_cov PRIVATE ${CORE_DEFINITIONS})
target_compile_options(core_cov PRIVATE ${STRICT_FLAGS} --coverage)
target_link_libraries(core_cov PUBLIC protocol_cov m)

foreach(name engine fail_safe fuel profile stats_builder thermistor thrust)
  add_executable(${name}_test ${CORE_DIR}/${name}_test.c)
  target_link_libraries(${name}_test PRIVATE core_cov fakes unity)
  target_compile_options(${name}_test PRIVATE ${STRICT_FLAGS})
  add_test(NAME ${name}_test COMMAND ${name}_test)
endforeach()

# One fake per interface; an object library so a second definition of any interface function fails the link.
# fail_safe.c rides along because markcom_c, linked last, calls its check_fail_safe
add_library(fakes OBJECT
  ${CORE_DIR}/fail_safe.c
  ${FAKES_DIR}/fakes.c
  ${FAKES_DIR}/esp_timer_fake.c
  ${FAKES_DIR}/fuel_level_fake.c
  ${FAKES_DIR}/link_fake.c
  ${FAKES_DIR}/ring_lock_fake.c
  ${FAKES_DIR}/store_fake.c
  ${FAKES_DIR}/temp_fake.c
  ${FAKES_DIR}/timing_fake.c
  ${FAKES_DIR}/valve_fake.c
)
target_include_directories(fakes PUBLIC ${FAKES_DIR}/include ${INTERFACES_DIR}/include ${PROTOCOL_DIR}/include)
target_compile_options(fakes PRIVATE ${STRICT_FLAGS})
target_link_libraries(fakes PUBLIC markcom_c)

add_executable(mission_clock_test ${CORE_DIR}/mission_clock_test.c)
target_link_libraries(mission_clock_test PRIVATE core_cov fakes unity)
target_compile_options(mission_clock_test PRIVATE ${STRICT_FLAGS})
add_test(NAME mission_clock_test COMMAND mission_clock_test)

add_executable(link_logic_test ${CORE_DIR}/link_logic_test.c)
target_link_libraries(link_logic_test PRIVATE core_cov fakes unity)
target_compile_options(link_logic_test PRIVATE ${STRICT_FLAGS})
add_test(NAME link_logic_test COMMAND link_logic_test)

add_executable(fakes_test ${FAKES_DIR}/fakes_test.c)
target_link_libraries(fakes_test PRIVATE core_cov fakes unity)
target_compile_options(fakes_test PRIVATE ${STRICT_FLAGS})
add_test(NAME fakes_test COMMAND fakes_test)

set(TASKS_DIR ${REPO_ROOT}/firmware/components/tasks)
rocket_definitions(TASKS_DEFINITIONS fuel/tank_g fuel/flow_g_per_s_full)

add_library(tasks_cov STATIC
  ${TASKS_DIR}/control_logic.c
  ${TASKS_DIR}/fuel_debounce.c
  ${TASKS_DIR}/safety_recheck.c
  ${TASKS_DIR}/supervisor_mask.c
)
target_include_directories(tasks_cov PUBLIC ${TASKS_DIR}/include)
target_compile_definitions(tasks_cov PRIVATE ${CORE_DEFINITIONS} ${TASKS_DEFINITIONS})
target_compile_options(tasks_cov PRIVATE ${STRICT_FLAGS} --coverage)
target_link_libraries(tasks_cov PUBLIC core_cov protocol_cov)

foreach(name control_logic fuel_debounce safety_recheck supervisor_mask)
  add_executable(${name}_test ${TASKS_DIR}/${name}_test.c)
  target_link_libraries(${name}_test PRIVATE tasks_cov fakes unity)
  target_compile_options(${name}_test PRIVATE ${STRICT_FLAGS})
  add_test(NAME ${name}_test COMMAND ${name}_test)
endforeach()
