qt_add_library(plugin_voltage MODULE
    voltage.cpp
    voltage.json
)

target_link_libraries(plugin_voltage PRIVATE prot_core Qt6::Core)

set_target_properties(plugin_voltage PROPERTIES
    PREFIX ""
    OUTPUT_NAME "voltage"
    RUNTIME_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    LIBRARY_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    BUILD_RPATH "$ORIGIN/.."
    INSTALL_RPATH "$ORIGIN/.."
)