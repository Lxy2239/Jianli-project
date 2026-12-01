cmake_minimum_required(VERSION 3.21)

project(MyProTest
    VERSION 0.4.0
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Sql Network Test)
find_package(Threads REQUIRED)

qt_standard_project_setup()

# 所有产物统一会合到 bin/：可执行文件、prot_core.dll、插件子目录都在这一棵下面
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

enable_testing()

add_subdirectory(core)
add_subdirectory(app)
add_subdirectory(plugins)
add_subdirectory(tests)