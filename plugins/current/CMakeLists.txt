qt_add_library(plugin_current MODULE
    current.cpp
    current.json
)

target_link_libraries(plugin_current PRIVATE prot_core Qt6::Core)

set_target_properties(plugin_current PROPERTIES
    PREFIX ""
    OUTPUT_NAME "current"
    RUNTIME_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    LIBRARY_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    BUILD_RPATH "$ORIGIN/.."
    INSTALL_RPATH "$ORIGIN/.."
)