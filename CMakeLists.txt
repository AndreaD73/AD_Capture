cmake_minimum_required(VERSION 3.20)
project(AD_Capture VERSION 0.2.13 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# One small executable with no external runtime: Win32 + WIC + Media Foundation
# (all part of Windows itself), no third-party library to download or ship.
add_executable(AD_Capture WIN32
    src/main.cpp
    src/Animation.cpp
    src/Floating.cpp
    src/Config.cpp
    src/Monitors.cpp
    src/Capture.cpp
    src/Overlay.cpp
    src/HotKey.cpp
    src/Alert.cpp
    src/Tray.cpp
    src/Settings.cpp
    src/PngWriter.cpp
    src/Log.cpp
    src/ClipboardImage.cpp
    AD_Capture.rc
)

target_link_libraries(AD_Capture PRIVATE
    user32 gdi32 gdiplus shell32 ole32 windowscodecs comctl32 advapi32 delayimp
)

set_property(TARGET AD_Capture PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

target_compile_definitions(AD_Capture PRIVATE UNICODE _UNICODE AD_CAPTURE_VERSION=L"${PROJECT_VERSION}")

# Media Foundation is only needed for the launch sound. It is delay-loaded so
# that the program also starts on Windows "N" editions without the Media Feature
# Pack (in that case it simply stays silent).
target_link_options(AD_Capture PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)

# Small Release build: whole-program optimization and size-oriented code. The
# C runtime is linked statically (MultiThreaded, above): no runtime DLL to
# install. Generator expressions are used because Visual Studio is a
# multi-configuration generator (CMAKE_BUILD_TYPE is empty there).
target_compile_options(AD_Capture PRIVATE $<$<CONFIG:Release>:/O1> $<$<CONFIG:Release>:/GL>)
target_link_options(AD_Capture PRIVATE
    $<$<CONFIG:Release>:/LTCG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
