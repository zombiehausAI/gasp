cmake_minimum_required(VERSION 3.22)
# VERSION at the repository root is the one place the version is written.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" GASP_VERSION_TEXT LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION")
project(gasp VERSION ${GASP_VERSION_TEXT} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
add_compile_options(-Wall -Wextra)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network DBus Test)
find_package(Qt6 6.8 COMPONENTS Gui Widgets Qml Quick QuickControls2) # the UI; optional
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(LIBS REQUIRED IMPORTED_TARGET sqlite3 taglib)

add_library(gaspcore STATIC
    daemon/art.cpp
    daemon/automation.cpp
    daemon/ingest.cpp
    daemon/relays.cpp
    daemon/virtual_sink.cpp
    daemon/network.cpp
    daemon/rotation.cpp
    daemon/voice_tracks.cpp
    daemon/plugins.cpp
    daemon/voicefx.cpp
    daemon/audio_source.cpp
    daemon/broadcast_hub.cpp
    daemon/control_server.cpp
    daemon/http.cpp
    daemon/store.cpp
    daemon/http_server.cpp
    daemon/instance_lock.cpp
    daemon/encoder.cpp
    daemon/formats.cpp
    daemon/audio_targets.cpp
    daemon/station_manager.cpp
    daemon/pipewire_source.cpp
    daemon/station.cpp
    daemon/library.cpp
    daemon/player.cpp
    daemon/output.cpp
    daemon/microphone.cpp
    daemon/sound.cpp
    daemon/social.cpp
    daemon/themes.cpp
    daemon/mpris.cpp
    daemon/soundboard.cpp
    daemon/playlists.cpp
    daemon/track.cpp)
target_include_directories(gaspcore PUBLIC daemon)
target_link_libraries(gaspcore PUBLIC Qt6::Core Qt6::Network Qt6::DBus PRIVATE PkgConfig::PIPEWIRE PkgConfig::LIBS)
target_compile_definitions(gaspcore PUBLIC GASP_VERSION="${PROJECT_VERSION}")

# The listener page is shared with the 1.x server and served unchanged.
set(WEB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src/Gasp.Core/Web/Assets")
file(GLOB WEB_FILES "${WEB_DIR}/*")
foreach(f ${WEB_FILES})
    get_filename_component(name "${f}" NAME)
    set_source_files_properties("${f}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
qt_add_resources(gaspcore web PREFIX /web FILES ${WEB_FILES})
set_source_files_properties(daemon/gasp.py PROPERTIES QT_RESOURCE_ALIAS gasp.py)
qt_add_resources(gaspcore sdk PREFIX /sdk FILES daemon/gasp.py)

add_executable(gaspd daemon/main.cpp)
target_link_libraries(gaspd PRIVATE gaspcore)

enable_testing()
add_executable(test_daemon tests/test_daemon.cpp)
target_link_libraries(test_daemon PRIVATE gaspcore Qt6::Test)
add_test(NAME daemon COMMAND test_daemon)

if(Qt6Quick_FOUND)
    qt_policy(SET QTP0001 NEW)
    qt_add_library(gaspui STATIC)
    set_source_files_properties(ui/qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
    file(GLOB QML_SOURCES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" ui/qml/*.qml)
    foreach(f ${QML_SOURCES})
        get_filename_component(name "${f}" NAME)
        set_source_files_properties("${f}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
    endforeach()
    qt_add_qml_module(gaspui URI Gasp.Ui VERSION 1.0
        SOURCES ui/daemon_client.h ui/daemon_client.cpp ui/remotes.h ui/remotes.cpp
        QML_FILES ui/qml/Theme.qml ui/qml/Main.qml ui/qml/Header.qml ui/qml/Board.qml ui/qml/Card.qml
                  ui/qml/VuCard.qml ui/qml/VuDial.qml ui/qml/StreamBar.qml ui/qml/SettingsCard.qml
                  ui/qml/GButton.qml ui/qml/GField.qml
                  ui/qml/GCombo.qml ui/qml/StationBar.qml ui/qml/StationCard.qml ui/qml/PlayerCard.qml
                  ui/qml/LibraryCard.qml ui/qml/PagedList.qml ui/qml/FolderPicker.qml ui/qml/MixerCard.qml
                  ui/qml/ParamSlider.qml ui/qml/EqCard.qml ui/qml/ProcessorCard.qml
                  ui/qml/SoundCard.qml ui/qml/PlainText.qml ui/qml/ChatCard.qml ui/qml/RequestsCard.qml
                  ui/qml/MediaCard.qml
                  ui/qml/AuditionStrip.qml ui/qml/ProfileMenu.qml ui/qml/RemotesDialog.qml ui/qml/PollCard.qml ui/qml/BrandingCard.qml ui/qml/ColumnsMenu.qml
                  ui/qml/ListenersCard.qml ui/qml/WatchdogCard.qml ui/qml/SchedulerCard.qml ui/qml/RelayCard.qml
                  ui/qml/VoiceCard.qml ui/qml/PluginsCard.qml
                  ui/qml/Clipboard.qml ui/qml/StationsCard.qml ui/qml/NetworkCard.qml ui/qml/RotationCard.qml
                  ui/qml/VoiceTrackCard.qml ui/qml/VirtualSinkPanel.qml
                  ui/qml/FormatFields.qml ui/qml/FormatCard.qml ui/qml/CoverColours.qml)
    target_include_directories(gaspui PUBLIC ui)
    target_link_libraries(gaspui PUBLIC Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2)

    qt_add_executable(gasp ui/main.cpp)
    target_link_libraries(gasp PRIVATE gaspuiplugin gaspui)

    add_executable(test_ui tests/test_ui.cpp)
    target_link_libraries(test_ui PRIVATE gaspcore gaspuiplugin gaspui Qt6::Test)
    add_test(NAME ui COMMAND test_ui)
    set_tests_properties(ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endif()
