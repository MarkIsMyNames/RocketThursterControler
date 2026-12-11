# IDF's requirement scan runs this in script mode, where nothing is fetched or built
if(CMAKE_BUILD_EARLY_EXPANSION)
  idf_component_register()
  return()
endif()

include(${CMAKE_CURRENT_LIST_DIR}/../../coremqtt.cmake)

# Third-party code: not held to the project's NASA rules, tidy or coverage
idf_component_register(
  SRCS
    ${COREMQTT_DIR}/core_mqtt.c
    ${COREMQTT_DIR}/core_mqtt_state.c
    ${COREMQTT_DIR}/core_mqtt_serializer.c
    ${COREMQTT_DIR}/core_mqtt_prop_serializer.c
    ${COREMQTT_DIR}/core_mqtt_prop_deserializer.c
    ${COREMQTT_DIR}/core_mqtt_serializer_private.c
  INCLUDE_DIRS ${COREMQTT_DIR}/include ${COREMQTT_DIR}/interface
  PRIV_INCLUDE_DIRS ${COREMQTT_DIR}/include/private
)
# defaults from core_mqtt_config_defaults.h; logging off
target_compile_definitions(${COMPONENT_LIB} PUBLIC MQTT_DO_NOT_USE_CUSTOM_CONFIG)
