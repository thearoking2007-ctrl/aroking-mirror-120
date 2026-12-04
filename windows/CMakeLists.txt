cmake_minimum_required(VERSION 3.20)
project(ArokingMirror120 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

set(SOURCES
    src/main.cpp
    src/Window.h
    src/Window.cpp
    src/D3D11Renderer.h
    src/D3D11Renderer.cpp
    src/VideoDecoder.h
    src/VideoDecoder.cpp
    src/AudioDecoder.h
    src/AudioDecoder.cpp
    src/AudioRenderer.h
    src/AudioRenderer.cpp
    src/UsbReceiver.h
    src/UsbReceiver.cpp
    src/StatsOverlay.h
    src/StatsOverlay.cpp
    src/PacketParser.h
    src/PacketParser.cpp
)

add_executable(ArokingMirror120 WIN32 ${SOURCES})

target_include_directories(ArokingMirror120 PRIVATE src)

target_link_libraries(ArokingMirror120 PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwrite
    dwmapi
    mfplat
    mfuuid
    mf
    wmcodecdspuuid
    ole32
    oleaut32
    ws2_32
    comctl32
    avrt
    user32
    gdi32
)

# Output directory config
set_target_properties(ArokingMirror120 PROPERTIES
    OUTPUT_NAME "ArokingMirror120"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Copy helper script to binary directory on build
add_custom_command(TARGET ArokingMirror120 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/src/adb_helper.bat"
    "$<TARGET_FILE_DIR:ArokingMirror120>/adb_helper.bat"
    COMMENT "Copying adb_helper.bat to output directory..."
)

