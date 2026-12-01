# 7 个测试套件。每个套件是一个独立可执行文件，ctest 只关心它的退出码。
qt_add_executable(test_plan test_plan.cpp)
qt_add_executable(test_devices test_devices.cpp)
qt_add_executable(test_engine test_engine.cpp)
qt_add_executable(test_storage test_storage.cpp)
qt_add_executable(test_uplink test_uplink.cpp)
qt_add_executable(test_plugins test_plugins.cpp)
qt_add_executable(test_integration test_integration.cpp)

set(TEST_TARGETS
    test_plan
    test_devices
    test_engine
    test_storage
    test_uplink
    test_plugins
    test_integration
)

foreach(t IN LISTS TEST_TARGETS)
    target_link_libraries(${t} PRIVATE prot_core Qt6::Test Qt6::Core)
    # TestSupport.h 就在本目录，必须把它加进 include 路径
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # 把插件目录和配置目录编进去，测试不依赖当前工作目录（ctest 的 cwd 不可控）
    target_compile_definitions(${t} PRIVATE
        PROTEST_PLUGIN_DIR="${PROTEST_PLUGIN_OUTPUT_DIR}"
        PROTEST_CONFIG_DIR="${CMAKE_SOURCE_DIR}/config"
    )
    add_test(NAME ${t} COMMAND ${t})
endforeach()
