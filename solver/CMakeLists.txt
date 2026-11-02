cmake_minimum_required(VERSION 3.21)
project(msolver VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Release is for benchmarks. Debug adds AddressSanitizer,
# UndefinedBehaviorSanitizer and the invariant checks of src/check.hpp.
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
set(CMAKE_CXX_FLAGS_DEBUG "-O1 -g -fno-omit-frame-pointer")
add_compile_options(-Wall -Wextra -Wpedantic)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_compile_options(-fsanitize=address,undefined)
  add_link_options(-fsanitize=address,undefined)
  add_compile_definitions(MSOLVER_CHECK_INVARIANTS)
endif()

set(MSOLVER_BUILD_TYPE ${CMAKE_BUILD_TYPE})
configure_file(src/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp @ONLY)

add_library(msolver_core STATIC src/options.cpp)
target_include_directories(msolver_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)

add_executable(msolver src/main.cpp)
target_link_libraries(msolver PRIVATE msolver_core)

enable_testing()
add_executable(msolver_tests tests/test_main.cpp tests/test_options.cpp)
target_include_directories(msolver_tests PRIVATE tests)
target_link_libraries(msolver_tests PRIVATE msolver_core)
add_test(NAME unit COMMAND msolver_tests)
add_test(NAME cli_version COMMAND msolver --version)
add_test(NAME cli_help COMMAND msolver --help)
add_test(NAME cli_unknown_option COMMAND msolver --no-such-option)
set_tests_properties(cli_unknown_option PROPERTIES WILL_FAIL TRUE)
