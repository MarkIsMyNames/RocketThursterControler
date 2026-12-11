# IDF's requirement scan runs this in script mode, where nothing is fetched or built
if(CMAKE_BUILD_EARLY_EXPANSION)
  idf_component_register()
  return()
endif()

include(${CMAKE_CURRENT_LIST_DIR}/../../markcom_c.cmake)

# the rocket's ring lock sits in this archive beside ring.c, so the linker finds it whatever the archive
# order; check_failed is drivers/check_esp.c, so markcom-c's stdio one is left out
idf_component_register(
  SRCS ${MARKCOM_C_DIR}/src/bitpack.c ${MARKCOM_C_DIR}/src/crc16.c ${MARKCOM_C_DIR}/src/ring.c ring_lock_freertos.c
  INCLUDE_DIRS ${MARKCOM_C_DIR}/include
  PRIV_REQUIRES freertos esp_hw_support
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
