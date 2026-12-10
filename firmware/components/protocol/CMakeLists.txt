idf_component_register(
  SRCS bitpack.c crc16.c frame.c
  INCLUDE_DIRS include
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PROTOCOL_VERSION=${CONFIG_ROCKET_PROTOCOL_VERSION})
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
