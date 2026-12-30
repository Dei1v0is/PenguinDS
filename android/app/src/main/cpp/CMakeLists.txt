cmake_minimum_required(VERSION 3.22.1)

# Forzar compilacion nativa en Release (-O2/-O3, NDEBUG, LTO) incluso en la variante debug de Gradle.
set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)

project(PenguinDSNative LANGUAGES C CXX)

# Ocultar simbolos internos del motor y de la capa nativa: solo las funciones JNIEXPORT
# quedan visibles en libpenguinds_android.so. Ademas de reducir la tabla dinamica, esto
# permite al compilador/LTO resolver llamadas internas sin interposicion (mas directas).
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Release sin DWARF: reduce el .so y el APK sin cambiar el codigo generado.
add_compile_options($<$<CONFIG:Release>:-g0>)

# Raiz del proyecto: android/app/src/main/cpp -> 5 niveles arriba = PenguinDS/
get_filename_component(PENGUINDS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

set(PENGUINDS_ENABLE_JIT ON CACHE BOOL "" FORCE)

add_subdirectory("${PENGUINDS_ROOT}/core" "${CMAKE_BINARY_DIR}/penguinds_core")

find_package(oboe REQUIRED CONFIG)

cmake_policy(SET CMP0069 NEW)
set(CMAKE_C_LINK_OPTIONS_IPO "")
set(CMAKE_CXX_LINK_OPTIONS_IPO "")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

add_library(penguinds_android SHARED
    jni_bridge.cpp
    audio_oboe.cpp
    gl_renderer.cpp
    vk_renderer.cpp
    ScreenLayout.cpp
    diagnostics_native.cpp
)

set_property(TARGET penguinds_android PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

target_link_libraries(penguinds_android PRIVATE
    penguinds_core
    oboe::oboe
    EGL
    GLESv3
    android
    dl
    log
)
