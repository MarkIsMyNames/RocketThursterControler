# markcom-c (ring, bitpack, crc16, safe_assert): one pin for the firmware and host builds.
# Only fetched here; each build adds the sources its own way (an IDF component, or add_subdirectory)
include(FetchContent)
FetchContent_Declare(markcom_c
  GIT_REPOSITORY https://github.com/MarkIsMyNames/markcom.git
  GIT_TAG markcom-c-v0.1.0
)
FetchContent_MakeAvailable(markcom_c)
set(MARKCOM_C_DIR ${markcom_c_SOURCE_DIR}/markcom-c)
