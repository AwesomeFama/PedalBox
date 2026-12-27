cmake_minimum_required(VERSION 3.22)
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()

# Read the version from src/plugin.cpp so CMake, build.py and the binary stay in sync.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp" _pedalbox_plugin_src)
string(REGEX MATCH "ABOUT = [^\n]*\"([0-9]+\\.[0-9]+\\.[0-9]+)(-[0-9A-Za-z.-]+)?\"" _ "${_pedalbox_plugin_src}")
set(PEDALBOX_VERSION "${CMAKE_MATCH_1}")
if(NOT PEDALBOX_VERSION)
    set(PEDALBOX_VERSION "1.0.0")
endif()

if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()
if(WIN32 AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "MSVC runtime library")
endif()
if(WIN32 AND NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>" CACHE STRING "MSVC debug info format")
endif()

project(PedalBox VERSION ${PEDALBOX_VERSION} LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_OBJC_VISIBILITY_PRESET hidden)
set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

option(PEDALBOX_BUILD_VST3 "Build VST3 plugin via clap-wrapper" ON)
option(PEDALBOX_BUILD_AUV2 "Build AUv2 plugin on macOS via clap-wrapper" OFF)
option(PEDALBOX_COPY_AFTER_BUILD "Copy built plugins to system/user plugin directories" OFF)

# Reuse locally vendored SDKs in out/deps/ when present; otherwise let FetchContent / CPM download them.
set(CLAP_WRAPPER_ROOT "" CACHE PATH "Path to an existing clap-wrapper checkout")
if(NOT CLAP_WRAPPER_ROOT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/clap-wrapper/CMakeLists.txt")
    set(CLAP_WRAPPER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/clap-wrapper")
endif()
if(NOT CLAP_SDK_ROOT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/clap/include/clap/clap.h")
    set(CLAP_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/clap" CACHE PATH "Path to CLAP SDK" FORCE)
endif()
if(NOT VST3_SDK_ROOT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/vst3sdk/public.sdk/source/main/pluginfactory.cpp")
    set(VST3_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/out/deps/vst3sdk" CACHE PATH "Path to VST3 SDK" FORCE)
endif()

set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES ON CACHE BOOL "Download CLAP/VST3 SDKs if not provided")
set(CLAP_WRAPPER_BUILD_TESTS OFF CACHE BOOL "Skip clap-wrapper's own tests")

if(CLAP_WRAPPER_ROOT)
    add_subdirectory("${CLAP_WRAPPER_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/clap-wrapper" EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(
        clap-wrapper
        GIT_REPOSITORY https://github.com/free-audio/clap-wrapper.git
        GIT_TAG v0.18.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(clap-wrapper)
endif()

# CPU guard compiled WITHOUT AVX2 so it can reject pre-AVX2 CPUs safely before any AVX2 code runs.
add_library(pedal-box-guard OBJECT src/guard.cpp)
if(MSVC)
    target_compile_options(pedal-box-guard PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:/O2 /Oi>
        /EHsc /W3 /utf-8
    )
else()
    target_compile_options(pedal-box-guard PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:-O3>
        -Wall
    )
endif()

# Core DSP + CLAP plugin implementation (compiled with AVX2 on x86-64).
add_library(pedal-box-core OBJECT src/plugin.cpp)
target_compile_definitions(pedal-box-core PRIVATE PEDALBOX_SPLIT_ENTRY=1)
if(MSVC)
    target_compile_options(pedal-box-core PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:/O2 /Oi /fp:fast>
        /EHsc /W3 /utf-8
    )
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        target_compile_options(pedal-box-core PRIVATE /arch:AVX2)
    endif()
elseif(APPLE)
    target_compile_options(pedal-box-core PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:-O3 -ffast-math -fno-finite-math-only>
        -Wall
        "SHELL:-Xarch_x86_64 -mavx2"
        "SHELL:-Xarch_x86_64 -mfma"
        "SHELL:-Xarch_x86_64 -mbmi"
        "SHELL:-Xarch_x86_64 -mbmi2"
    )
else()
    target_compile_options(pedal-box-core PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:-O3 -ffast-math -fno-finite-math-only>
        -Wall
    )
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
        target_compile_options(pedal-box-core PRIVATE -mavx2 -mfma -mbmi -mbmi2)
    endif()
endif()

# Static implementation library consumed by make_clapfirst_plugins.
add_library(pedal-box-impl STATIC $<TARGET_OBJECTS:pedal-box-core>)
if(WIN32)
    target_link_libraries(pedal-box-impl PUBLIC gdiplus ole32 user32 gdi32 shell32)
elseif(APPLE)
    target_sources(pedal-box-impl PRIVATE
        $<TARGET_OBJECTS:pedal-box-guard>
        src/ui_mac.mm
    )
    set_source_files_properties(src/ui_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_compile_options(pedal-box-impl PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3> -Wall)
    target_link_libraries(pedal-box-impl PUBLIC
        "-framework Cocoa"
        "-framework CoreGraphics"
        "-framework ImageIO"
    )
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PEDALBOX_LINUX REQUIRED IMPORTED_TARGET x11 cairo pangocairo)
    target_sources(pedal-box-impl PRIVATE
        $<TARGET_OBJECTS:pedal-box-guard>
        src/ui_linux.cpp
    )
    target_compile_options(pedal-box-impl PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3> -Wall)
    target_link_libraries(pedal-box-impl PUBLIC PkgConfig::PEDALBOX_LINUX pthread rt)
endif()

set(PEDALBOX_FORMATS CLAP)
if(PEDALBOX_BUILD_VST3)
    list(APPEND PEDALBOX_FORMATS VST3)
endif()
if(APPLE AND PEDALBOX_BUILD_AUV2)
    list(APPEND PEDALBOX_FORMATS AUV2)
endif()

make_clapfirst_plugins(
    TARGET_NAME pedal-box
    IMPL_TARGET pedal-box-impl
    OUTPUT_NAME "Pedal Box"
    ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/clap_entry.cpp"
    BUNDLE_IDENTIFIER "pcbstuff.pedal-box"
    BUNDLE_VERSION "${PROJECT_VERSION}"
    COPY_AFTER_BUILD ${PEDALBOX_COPY_AFTER_BUILD}
    WINDOWS_FOLDER_VST3 TRUE
    PLUGIN_FORMATS ${PEDALBOX_FORMATS}
    ASSET_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/artifacts"
)

# On Windows x86-64, run guard() before CRT startup so pre-AVX2 CPUs fail cleanly without crashing.
if(MSVC AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
    foreach(_target pedal-box_clap pedal-box_vst3)
        if(TARGET ${_target})
            target_sources(${_target} PRIVATE $<TARGET_OBJECTS:pedal-box-guard>)
            target_link_options(${_target} PRIVATE /ENTRY:guard)
        endif()
    endforeach()
endif()
