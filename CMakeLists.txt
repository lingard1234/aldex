cmake_minimum_required(VERSION 3.24)
project(aldex LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ALDEX_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)
option(ALDEX_SANITIZE "Build with ASan + UBSan" OFF)

add_library(aldex_warnings INTERFACE)
target_compile_options(aldex_warnings INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow
  $<$<BOOL:${ALDEX_WARNINGS_AS_ERRORS}>:-Werror>)

if(ALDEX_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(yaml-cpp
  URL https://github.com/jbeder/yaml-cpp/archive/refs/tags/yaml-cpp-0.9.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest yaml-cpp)

enable_testing()
include(GoogleTest)

add_subdirectory(common)
add_subdirectory(field)
add_subdirectory(module/pmc)
add_subdirectory(module/tmc)
add_subdirectory(module/ipc)
add_subdirectory(module/app)
