cmake_minimum_required(VERSION 3.22)

# ---------------------------------------------------------------------------
# penguinds_core: capa propia (C++17) encima del motor de melonDS.
# El motor vive en core/engine (GPLv3, ver core/engine/LICENSE).
# No depende de Android: se puede compilar y probar en PC.
# ---------------------------------------------------------------------------

set(MELONDS_DIR "${CMAKE_CURRENT_LIST_DIR}/engine")
if(NOT EXISTS "${MELONDS_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "No se encontro el motor en ${MELONDS_DIR}.\n"
        "El arbol del repo debe incluir core/engine/ completo.")
endif()

# --- Configuracion que el motor esperaba del CMakeLists raiz de melonDS -----
# Al importar solo src/, replicamos aqui lo necesario para el target 'core'.
include(CheckSymbolExists)
include(CheckLibraryExists)
include(CMakeDependentOption)
include(CheckIPOSupported)

set(CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake" ${CMAKE_MODULE_PATH})
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

function(detect_architecture symbol arch)
    if (NOT DEFINED ARCHITECTURE)
        set(CMAKE_REQUIRED_QUIET 1)
        check_symbol_exists("${symbol}" "" ARCHITECTURE_${arch})
        unset(CMAKE_REQUIRED_QUIET)

        if (ARCHITECTURE_${arch})
            set(ARCHITECTURE "${arch}" PARENT_SCOPE)
            set(ARCHITECTURE_${arch} 1 PARENT_SCOPE)
            add_definitions(-DARCHITECTURE_${arch}=1)
        endif()
    endif()
endfunction()

detect_architecture("__x86_64__" x86_64)
detect_architecture("__i386__" x86)
detect_architecture("__arm__" ARM)
detect_architecture("__aarch64__" ARM64)

# --- Opciones del motor ------------------------------------------------------
# Solo queremos la libreria 'core' (sin Qt/SDL). En Android habilitamos GPU3D por OpenGL ES 3.0
# con respaldo automatico a SoftRenderer3D si EGL/GLES3 no esta disponible.
set(ENABLE_JIT_PROFILING OFF CACHE BOOL "" FORCE)
if(ANDROID)
    set(ENABLE_GLES3_3D ON CACHE BOOL "" FORCE)
else()
    set(ENABLE_GLES3_3D OFF CACHE BOOL "" FORCE)
endif()

cmake_policy(SET CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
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
# En armeabi-v7a (32 bits) no hay backend JIT, asi que se desactiva para compilar el interprete.
option(PENGUINDS_ENABLE_JIT "Compilar el JIT de melonDS (arm64/x86_64)" ON)
if(ANDROID)
    if(PENGUINDS_ENABLE_JIT AND (ANDROID_ABI STREQUAL "arm64-v8a" OR ANDROID_ABI STREQUAL "x86_64"))
        set(ENABLE_JIT ON CACHE BOOL "" FORCE)
    else()
        set(ENABLE_JIT OFF CACHE BOOL "" FORCE)
        message(NOTICE "Disabling JIT for ANDROID_ABI=${ANDROID_ABI}; using portable interpreter.")
    endif()
else()
    if(PENGUINDS_ENABLE_JIT AND (ARCHITECTURE STREQUAL "ARM64" OR ARCHITECTURE STREQUAL "x86_64"))
        set(ENABLE_JIT ON CACHE BOOL "" FORCE)
    else()
        set(ENABLE_JIT OFF CACHE BOOL "" FORCE)
        message(NOTICE "Disabling JIT for ARCHITECTURE=${ARCHITECTURE}; using portable interpreter.")
    endif()
endif()

add_subdirectory("${MELONDS_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/engine" EXCLUDE_FROM_ALL)

# Version y commit del nucleo para invalidar calibraciones cuando cambia el motor/codigo.
set(PENGUINDS_CORE_VERSION "0.1.7" CACHE STRING "PenguinDS core version")
set(PENGUINDS_CORE_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/.."
        OUTPUT_VARIABLE _PENGUINDS_GIT_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(_PENGUINDS_GIT_COMMIT)
        set(PENGUINDS_CORE_COMMIT "${_PENGUINDS_GIT_COMMIT}")
    endif()
endif()

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/third_party/enet" "${CMAKE_CURRENT_BINARY_DIR}/enet" EXCLUDE_FROM_ALL)

# --- Nuestra libreria -------------------------------------------------------
add_library(penguinds_core STATIC
    src/Emulator.cpp
    src/Platform.cpp
    src/HardwareProfile.cpp
    src/P2PMultiplayer.cpp
    third_party/p2p_wifi/LAN.cpp
    third_party/p2p_wifi/WMService.cpp
    third_party/p2p_wifi/infra_stack.cpp
)
target_compile_definitions(penguinds_core PUBLIC
    PENGUINDS_CORE_VERSION="${PENGUINDS_CORE_VERSION}"
    PENGUINDS_CORE_COMMIT="${PENGUINDS_CORE_COMMIT}"
    SEEDLESS_APP_BUILD=1
    SEEDLESS_INFRA_USE_PLATFORM_LOG=1
)
if(ANDROID)
    if(ANDROID_ABI STREQUAL "arm64-v8a")
        target_compile_definitions(penguinds_core PUBLIC PENGUINDS_ARCH_ARM64=1)
    elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
        target_compile_definitions(penguinds_core PUBLIC PENGUINDS_ARCH_ARM32=1)
    endif()
endif()
target_include_directories(penguinds_core PUBLIC include PRIVATE third_party/p2p_wifi engine)
target_compile_features(penguinds_core PUBLIC cxx_std_17)
target_link_libraries(penguinds_core PUBLIC core seedless_enet)   # 'core' = motor en core/engine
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
