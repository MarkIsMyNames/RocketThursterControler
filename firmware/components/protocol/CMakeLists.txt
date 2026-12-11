idf_component_register(
  SRCS frame.c
  INCLUDE_DIRS include
  REQUIRES markcom_c
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PROTOCOL_VERSION=${CONFIG_ROCKET_PROTOCOL_VERSION})
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
