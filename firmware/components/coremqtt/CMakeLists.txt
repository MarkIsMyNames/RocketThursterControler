# Vendored coreMQTT v5.0.2 (latest release), unmodified source/ and LICENSE from
# https://github.com/FreeRTOS/coreMQTT/archive/refs/tags/v5.0.2.tar.gz
# sha256 498ae8e48ce1d20f041ada1acdd1d710f31c33f5b91d0de0fd98f8688d7ef260
# Third-party code: not held to the project's NASA rules, tidy or coverage
idf_component_register(
  SRCS
    source/core_mqtt.c
    source/core_mqtt_state.c
    source/core_mqtt_serializer.c
    source/core_mqtt_prop_serializer.c
    source/core_mqtt_prop_deserializer.c
    source/core_mqtt_serializer_private.c
  INCLUDE_DIRS source/include source/interface
  PRIV_INCLUDE_DIRS source/include/private
)
# defaults from core_mqtt_config_defaults.h; logging off
target_compile_definitions(${COMPONENT_LIB} PUBLIC MQTT_DO_NOT_USE_CUSTOM_CONFIG)
