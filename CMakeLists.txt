cmake_minimum_required(VERSION 3.20)
project(VtsTextureGradientStudio VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8 /MP /W3)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
elseif(MINGW)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()

# Locate Live2D Cubism SDK for Native (Core) — proprietary SDK not committed to this repository.
# Developers should download Cubism SDK for Native from https://www.live2d.com/en/sdk/download/native/
# and either place it under third_party/CubismSdkForNative/Core or pass -DCUBISM_CORE_DIR=<path>.
set(CUBISM_CORE_DIR "" CACHE PATH "Path to Live2D CubismSdkForNative/Core directory")
if(NOT CUBISM_CORE_DIR AND DEFINED ENV{CUBISM_CORE_DIR})
    set(CUBISM_CORE_DIR "$ENV{CUBISM_CORE_DIR}")
endif()
if(NOT CUBISM_CORE_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/Core/include/Live2DCubismCore.h")
        set(CUBISM_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/Core")
    endif()
endif()

if(NOT EXISTS "${CUBISM_CORE_DIR}/include/Live2DCubismCore.h")
    message(FATAL_ERROR
        "Live2D Cubism Core SDK not found!\n"
        "Please download the official Live2D Cubism SDK for Native from:\n"
        "  https://www.live2d.com/en/sdk/download/native/\n"
        "and either extract it to:\n"
        "  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/\n"
        "or pass -DCUBISM_CORE_DIR=/path/to/CubismSdkForNative/Core to CMake."
    )
endif()

set(CUBISM_CORE_LIB_DIR "${CUBISM_CORE_DIR}/lib/windows/x86_64/143")
if(NOT EXISTS "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MD.lib")
    set(CUBISM_CORE_LIB_DIR "${CUBISM_CORE_DIR}/lib/windows/x86_64/142")
endif()

add_library(Live2DCubismCore STATIC IMPORTED)
set_target_properties(Live2DCubismCore PROPERTIES
    IMPORTED_LOCATION_DEBUG          "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MDd.lib"
    IMPORTED_LOCATION_RELEASE        "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MD.lib"
    IMPORTED_LOCATION_RELWITHDEBINFO "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MD.lib"
    IMPORTED_LOCATION_MINSIZEREL     "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MD.lib"
    IMPORTED_LOCATION                "${CUBISM_CORE_LIB_DIR}/Live2DCubismCore_MD.lib"
    INTERFACE_INCLUDE_DIRECTORIES    "${CUBISM_CORE_DIR}/include"
)

set(APP_SOURCES
    src/main.cpp
    src/AtlasEngine.cpp
    src/VtsWsClient.cpp
    src/HotkeyUtils.cpp
    src/PresetManager.cpp
    src/AppController.cpp
    src/DesktopGui.cpp
)
if(MSVC)
    list(APPEND APP_SOURCES src/app.manifest)
endif()

add_executable(VtsTextureGradientStudio ${APP_SOURCES})

if(MSVC)
    target_link_options(VtsTextureGradientStudio PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
elseif(MINGW)
    target_link_options(VtsTextureGradientStudio PRIVATE -mwindows)
endif()

# Locate optional Microsoft Edge WebView2 SDK (enables unified embedded WebUI desktop window).
# If omitted, falls back cleanly to classic Win32 desktop console + system browser.
set(WEBVIEW2_SDK_DIR "" CACHE PATH "Path to WebView2 SDK directory containing include/WebView2.h")
if(NOT WEBVIEW2_SDK_DIR AND DEFINED ENV{WEBVIEW2_SDK_DIR})
    set(WEBVIEW2_SDK_DIR "$ENV{WEBVIEW2_SDK_DIR}")
endif()
if(NOT WEBVIEW2_SDK_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/include/WebView2.h")
        set(WEBVIEW2_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/build/native/include/WebView2.h")
        set(WEBVIEW2_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/build/native")
    endif()
endif()

set(HAS_WEBVIEW2 FALSE)
set(WEBVIEW2_LOADER_DLL "")
if(WEBVIEW2_SDK_DIR AND EXISTS "${WEBVIEW2_SDK_DIR}/include/WebView2.h")
    set(HAS_WEBVIEW2 TRUE)
    if(EXISTS "${WEBVIEW2_SDK_DIR}/x64/WebView2Loader.dll")
        set(WEBVIEW2_LOADER_DLL "${WEBVIEW2_SDK_DIR}/x64/WebView2Loader.dll")
    endif()
    message(STATUS "WebView2 SDK found: ${WEBVIEW2_SDK_DIR} (Unified desktop WebView2 mode enabled)")
else()
    message(STATUS "WebView2 SDK not found; building with classic Win32 console fallback.")
endif()

target_include_directories(VtsTextureGradientStudio PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb"
    "${CUBISM_CORE_DIR}/include"
)

target_link_libraries(VtsTextureGradientStudio PRIVATE
    Live2DCubismCore
    ws2_32
    winhttp
    comdlg32
    comctl32
    shell32
    user32
    gdi32
    dwmapi
    ole32
)

if(HAS_WEBVIEW2)
    target_compile_definitions(VtsTextureGradientStudio PRIVATE VTS_GRAD_HAS_WEBVIEW2=1)
    target_include_directories(VtsTextureGradientStudio PRIVATE "${WEBVIEW2_SDK_DIR}/include")
endif()

add_custom_command(TARGET VtsTextureGradientStudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/web"
        "$<TARGET_FILE_DIR:VtsTextureGradientStudio>/web"
)

if(HAS_WEBVIEW2 AND WEBVIEW2_LOADER_DLL)
    add_custom_command(TARGET VtsTextureGradientStudio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${WEBVIEW2_LOADER_DLL}"
            "$<TARGET_FILE_DIR:VtsTextureGradientStudio>/WebView2Loader.dll"
    )
endif()
