# coreMQTT (FreeRTOS's MQTT client, no heap), pinned by release tarball and SHA-256
include(FetchContent)
FetchContent_Declare(coremqtt
  URL https://github.com/FreeRTOS/coreMQTT/archive/refs/tags/v5.0.2.tar.gz
  URL_HASH SHA256=498ae8e48ce1d20f041ada1acdd1d710f31c33f5b91d0de0fd98f8688d7ef260
  # only the sources are needed; its own CMake project is not added
  SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(coremqtt)
set(COREMQTT_DIR ${coremqtt_SOURCE_DIR}/source)
