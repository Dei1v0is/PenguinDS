cmake_minimum_required(VERSION 3.22.1)

# Forzar compilacion nativa en Release (-O2/-O3, NDEBUG, LTO) incluso en la variante debug de Gradle.
set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)

project(PenguinDSNative LANGUAGES C CXX)

# Raiz del proyecto: android/app/src/main/cpp -> 5 niveles arriba = SNODS/
get_filename_component(PENGUINDS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

set(PENGUINDS_ENABLE_JIT ON CACHE BOOL "" FORCE)

add_subdirectory("${PENGUINDS_ROOT}/core" "${CMAKE_BINARY_DIR}/penguinds_core")

find_package(oboe REQUIRED CONFIG)

cmake_policy(SET CMP0069 NEW)
set(CMAKE_C_LINK_OPTIONS_IPO "")
set(CMAKE_CXX_LINK_OPTIONS_IPO "")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

add_library(snods_android SHARED
    jni_bridge.cpp
    renderer_capabilities.cpp
    audio_oboe.cpp
    gl_renderer.cpp
    ScreenLayout.cpp
)

set_property(TARGET snods_android PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

target_link_libraries(snods_android PRIVATE
    penguinds_core
    oboe::oboe
    EGL
    GLESv3
    android
    dl
    log
)
