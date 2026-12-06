cmake_minimum_required(VERSION 3.16)
project(EchoDrill VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# The sources contain UTF-8 text (★, 🔊, —). Without /utf-8, Visual Studio reads them in
# the system code page (CP949 on Korean Windows) and those strings come out garbled.
add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia MultimediaWidgets)

# Subtitle parsing has no Qt dependency, so it can be tested on its own.
add_library(subtitles STATIC src/subtitles.cpp src/subtitles.h)

add_executable(echodrill
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
)
target_link_libraries(echodrill PRIVATE subtitles Qt6::Widgets Qt6::Multimedia Qt6::MultimediaWidgets)

# App icon (window / taskbar), built into the program
qt_add_resources(echodrill "icons" PREFIX "/"
    FILES icons/echodrill-16.png icons/echodrill-32.png icons/echodrill-48.png icons/echodrill-64.png
          icons/echodrill-128.png icons/echodrill-256.png icons/echodrill-512.png)

# Optional: Qt TextToSpeech for the Read button. Without it, EchoDrill uses espeak-ng / spd-say.
find_package(Qt6 QUIET COMPONENTS TextToSpeech)
if(Qt6TextToSpeech_FOUND)
    target_link_libraries(echodrill PRIVATE Qt6::TextToSpeech)
    target_compile_definitions(echodrill PRIVATE ECHODRILL_HAVE_QTTTS)
    message(STATUS "Read button: Qt TextToSpeech")
else()
    message(STATUS "Read button: espeak-ng / spd-say (Qt TextToSpeech not found)")
endif()

if(WIN32)
    set_target_properties(echodrill PROPERTIES WIN32_EXECUTABLE ON)
    target_sources(echodrill PRIVATE icons/echodrill.rc)  # icon for echodrill.exe in Explorer
endif()

# Command-line check: ./subtitle_check video.srt video.ko.srt
add_executable(subtitle_check tests/subtitle_check.cpp)
target_link_libraries(subtitle_check PRIVATE subtitles)

install(TARGETS echodrill RUNTIME DESTINATION bin)

# Windows: `cmake --install build --config Release --prefix dist/EchoDrill` copies echodrill.exe
# together with every Qt DLL and plugin it needs (windeployqt, including FFmpeg for video and
# Qt TextToSpeech for Read), so the dist/EchoDrill folder runs on any Windows 10/11 PC.
# Needs Qt 6.5 or later.
if(WIN32)
    qt_generate_deploy_app_script(
        TARGET echodrill
        OUTPUT_SCRIPT echodrill_deploy_script
        NO_TRANSLATIONS)
    install(SCRIPT ${echodrill_deploy_script})
endif()
if(UNIX AND NOT APPLE)
    install(FILES icons/echodrill.desktop DESTINATION share/applications)
    install(FILES icons/echodrill.svg DESTINATION share/icons/hicolor/scalable/apps RENAME echodrill.svg)
    foreach(size 16 32 48 64 128 256 512)
        install(FILES icons/echodrill-${size}.png
                DESTINATION share/icons/hicolor/${size}x${size}/apps RENAME echodrill.png)
    endforeach()
endif()
