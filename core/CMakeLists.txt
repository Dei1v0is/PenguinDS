cmake_minimum_required(VERSION 3.22)

# ---------------------------------------------------------------------------
# penguinds_core: capa propia (C++17) encima del nucleo de melonDS.
# No depende de Android: se puede compilar y probar en PC.
# ---------------------------------------------------------------------------

set(MELONDS_DIR "${CMAKE_CURRENT_LIST_DIR}/../third_party/melonDS")
if(NOT EXISTS "${MELONDS_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "No se encontro melonDS en ${MELONDS_DIR}.\n"
        "Ejecuta scripts/setup.ps1 (Windows) o: git submodule update --init --recursive")
endif()

# --- Opciones de melonDS que nos interesan -----------------------------------
# Solo queremos la libreria 'core' (sin Qt/SDL). Android usa el backend GLES de melonDS.
set(BUILD_QT_SDL        OFF CACHE BOOL "" FORCE)
if(ANDROID)
    set(ENABLE_OGLRENDERER ON CACHE BOOL "" FORCE)
else()
    set(ENABLE_OGLRENDERER OFF CACHE BOOL "" FORCE)
endif()
set(ENABLE_GDBSTUB      OFF CACHE BOOL "" FORCE)

cmake_policy(SET CMP0069 NEW)
if(ANDROID)
    # NDK r22+ usa ld.lld; CMake 3.22 CheckIPOSupported falla intentando -fuse-ld=gold.
    set(CMAKE_C_LINK_OPTIONS_IPO "")
    set(CMAKE_CXX_LINK_OPTIONS_IPO "")
    set(ENABLE_LTO_RELEASE ON CACHE BOOL "" FORCE)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
else()
    include(CheckIPOSupported)
    check_ipo_supported(RESULT PENGUINDS_IPO_SUPPORTED)
    if(PENGUINDS_IPO_SUPPORTED)
        set(ENABLE_LTO_RELEASE ON CACHE BOOL "" FORCE)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        set(ENABLE_LTO_RELEASE OFF CACHE BOOL "" FORCE)
    endif()
endif()

# JIT: activo por defecto en builds compatibles (arm64-v8a en Android, x86_64/ARM64 en PC).
option(PENGUINDS_ENABLE_JIT "Compilar el JIT de melonDS (arm64)" ON)
set(ENABLE_JIT ${PENGUINDS_ENABLE_JIT} CACHE BOOL "" FORCE)

add_subdirectory("${MELONDS_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/melonDS" EXCLUDE_FROM_ALL)

if(ANDROID)
    target_compile_definitions(core PUBLIC MELONDS_GL_HEADER=<GLES3/gl32.h>)
endif()

# --- Nuestra libreria -------------------------------------------------------
add_library(penguinds_core STATIC
    src/Emulator.cpp
    src/Platform.cpp
)
target_include_directories(penguinds_core PUBLIC include)
target_compile_features(penguinds_core PUBLIC cxx_std_17)
target_link_libraries(penguinds_core PUBLIC core)   # 'core' = libreria de melonDS
set_target_properties(penguinds_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(ANDROID)
    target_link_libraries(penguinds_core PUBLIC log dl)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(penguinds_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

# --- Runner headless para probar en PC (Linux / WSL) ------------------------
if(NOT ANDROID AND PENGUINDS_BUILD_TESTS)
    add_executable(penguinds_headless tests/headless_main.cpp)
    target_link_libraries(penguinds_headless PRIVATE penguinds_core)
endif()
