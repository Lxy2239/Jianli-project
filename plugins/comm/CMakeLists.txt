qt_add_library(plugin_comm MODULE
    comm.cpp
    comm.json
)

target_link_libraries(plugin_comm PRIVATE prot_core Qt6::Core)

set_target_properties(plugin_comm PROPERTIES
    PREFIX ""
    OUTPUT_NAME "comm"
    RUNTIME_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    LIBRARY_OUTPUT_DIRECTORY ${PROTEST_PLUGIN_OUTPUT_DIR}
    BUILD_RPATH "$ORIGIN/.."
    INSTALL_RPATH "$ORIGIN/.."
)