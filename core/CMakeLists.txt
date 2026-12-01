# 核心库：主程序和插件共用的唯一实体。
# 必须是 SHARED：插件要调用 TestResult::makePass 这类符号，而插件不能链接 exe。
#
# 注意：Qt 的 AUTOMOC 只会对**列在 sources 里的头文件**生成 moc_*.cpp。
# PluginManager.h 里有 Q_OBJECT，不列进来就会在链接期报
# undefined reference to `core::PluginManager::pluginLoaded(...)`
qt_add_library(prot_core SHARED
    include/core/Export.h
    include/core/Types.h
    include/core/IDevice.h
    include/core/SimulatedDevice.h
    include/core/ITestItem.h
    include/core/PluginManager.h
    src/Types.cpp
    src/IDevice.cpp
    src/SimulatedDevice.cpp
    src/PluginManager.cpp
    include/core/TestPlan.h
    src/TestPlan.cpp
    include/core/DeviceManager.h
    src/DeviceManager.cpp
    include/core/Trace.h
    src/Trace.cpp
    include/core/RecordingDevice.h
    src/RecordingDevice.cpp
    include/core/ReplayDevice.h
    src/ReplayDevice.cpp
    include/core/TestEngine.h
    src/TestEngine.cpp
    include/core/Storage.h
    src/Storage.cpp
    include/core/Uplink.h
    src/Uplink.cpp
    include/core/Logger.h
    src/Logger.cpp
)

target_include_directories(prot_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(prot_core
    PUBLIC
        Qt6::Core
        Qt6::Sql
        Qt6::Network
        Threads::Threads
)

# 只有编译 prot_core 自己时才定义它 → 触发 Q_DECL_EXPORT；
# app / plugins 看到的是 Q_DECL_IMPORT。
target_compile_definitions(prot_core PRIVATE PROTEST_CORE_LIBRARY)

# 插件输出目录：plugins/* 和 app 都要用它，所以放在 core 里定义（core 先被 add_subdirectory）
set(PROTEST_PLUGIN_OUTPUT_DIR ${CMAKE_BINARY_DIR}/bin/plugins CACHE INTERNAL "plugin output dir")