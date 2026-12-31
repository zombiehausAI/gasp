cmake_minimum_required(VERSION 3.22)
project(gasp VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
add_compile_options(-Wall -Wextra)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)

add_library(gaspcore STATIC
    daemon/audio_source.cpp
    daemon/broadcast_hub.cpp
    daemon/control_server.cpp
    daemon/http.cpp
    daemon/store.cpp
    daemon/http_server.cpp
    daemon/instance_lock.cpp
    daemon/mp3_encoder.cpp
    daemon/pipewire_source.cpp
    daemon/station.cpp)
target_include_directories(gaspcore PUBLIC daemon)
target_link_libraries(gaspcore PUBLIC Qt6::Core Qt6::Network PRIVATE PkgConfig::PIPEWIRE)
target_compile_definitions(gaspcore PUBLIC GASP_VERSION="${PROJECT_VERSION}")

# The listener page is shared with the 1.x server and served unchanged.
set(WEB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/Gasp.Core/Web/Assets")
file(GLOB WEB_FILES "${WEB_DIR}/*")
foreach(f ${WEB_FILES})
    get_filename_component(name "${f}" NAME)
    set_source_files_properties("${f}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
qt_add_resources(gaspcore web PREFIX /web FILES ${WEB_FILES})

add_executable(gaspd daemon/main.cpp)
target_link_libraries(gaspd PRIVATE gaspcore)

enable_testing()
add_executable(test_daemon tests/test_daemon.cpp)
target_link_libraries(test_daemon PRIVATE gaspcore Qt6::Test)
add_test(NAME daemon COMMAND test_daemon)
