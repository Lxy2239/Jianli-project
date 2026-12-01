qt_add_executable(prot_app
    main.cpp
    MainWindow.cpp
    MainWindow.h
    Models.h
    Models.cpp
)

target_link_libraries(prot_app
    PRIVATE
        prot_core
        Qt6::Widgets
        Qt6::Gui
        Qt6::Network
        Qt6::Core
        Qt6::Sql
)

target_compile_definitions(prot_app PRIVATE PROTEST_APP_VERSION="${PROJECT_VERSION}")

set_target_properties(prot_app PROPERTIES WIN32_EXECUTABLE TRUE)

# 开发期把 config/ 拷到可执行目录，做到"配置跟着程序走"，开箱即可运行。
# 发布时 packaging/package.ps1 会再拷一次到 dist/。
add_custom_command(TARGET prot_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/config
            $<TARGET_FILE_DIR:prot_app>/config
    COMMENT "复制 config/ 到输出目录"
)
