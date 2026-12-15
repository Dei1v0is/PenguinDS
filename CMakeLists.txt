# CMake de la raiz: SOLO para compilar y probar el nucleo en tu PC (Linux/WSL).
# La app de Android NO usa este archivo; usa android/app/src/main/cpp/CMakeLists.txt
cmake_minimum_required(VERSION 3.22)
project(PenguinDS LANGUAGES C CXX)

option(PENGUINDS_BUILD_TESTS "Compilar el runner headless (solo Linux/WSL)" ON)

add_subdirectory(core)
