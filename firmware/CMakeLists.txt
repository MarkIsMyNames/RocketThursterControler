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

# Treat ESP-IDF's headers as system headers, so -pedantic -Werror checks this
# project's code but not IDF's (its libc wrappers use #include_next)
idf_build_get_property(build_components BUILD_COMPONENTS)
foreach(component ${build_components})
  idf_component_get_property(component_dir ${component} COMPONENT_DIR)
  idf_component_get_property(component_lib ${component} COMPONENT_LIB)
  cmake_path(IS_PREFIX CMAKE_CURRENT_LIST_DIR "${component_dir}" is_project_component)
  if(NOT is_project_component AND TARGET ${component_lib})
    get_target_property(include_dirs ${component_lib} INTERFACE_INCLUDE_DIRECTORIES)
    if(include_dirs)
      set_property(TARGET ${component_lib} APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES ${include_dirs})
    endif()
  endif()
endforeach()
