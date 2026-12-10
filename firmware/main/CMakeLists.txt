idf_component_register(
  SRCS main.c
  REQUIRES core drivers interfaces protocol tasks
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -pedantic -Wswitch-enum -Werror=unused-result)
# FreeRTOS headers (via rocket_tasks.h) use braced groups, which -pedantic rejects
set_source_files_properties(main.c TARGET_DIRECTORY ${COMPONENT_LIB} PROPERTIES COMPILE_OPTIONS -Wno-pedantic)
