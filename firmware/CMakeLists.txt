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

# Treat ESP-IDF's headers as system headers in this project's components only, so
# -pedantic -Werror checks this project's code but not IDF's (its libc wrappers use
# #include_next and FreeRTOS macros use braced groups). IDF's own components keep
# their -I order, which its #include_next wrappers depend on.
idf_build_get_property(build_components BUILD_COMPONENTS)
set(project_libs)
set(idf_include_dirs)
foreach(component ${build_components})
  idf_component_get_property(component_dir ${component} COMPONENT_DIR)
  idf_component_get_property(component_lib ${component} COMPONENT_LIB)
  cmake_path(IS_PREFIX CMAKE_CURRENT_LIST_DIR "${component_dir}" is_project_component)
  if(is_project_component)
    list(APPEND project_libs ${component_lib})
  elseif(TARGET ${component_lib})
    get_target_property(include_dirs ${component_lib} INTERFACE_INCLUDE_DIRECTORIES)
    if(include_dirs)
      list(APPEND idf_include_dirs ${include_dirs})
    endif()
  endif()
endforeach()
list(REMOVE_DUPLICATES idf_include_dirs)
foreach(project_lib ${project_libs})
  get_target_property(lib_type ${project_lib} TYPE)
  if(NOT lib_type STREQUAL "INTERFACE_LIBRARY")
    target_include_directories(${project_lib} SYSTEM PRIVATE ${idf_include_dirs})
    # IDF 6 defaults to C23; stay on C17 like IDF 5.4 (host tests use C11), where clang-tidy's
    # readability checks treat && and == on bool as the code intends
    target_compile_options(${project_lib} PRIVATE -std=gnu17)
  endif()
endforeach()
