cmake_minimum_required(VERSION 3.21)
project(accusolver VERSION 0.1.0 LANGUAGES CXX)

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
  add_compile_definitions(ACCUSOLVER_CHECK_INVARIANTS)
endif()

set(ACCUSOLVER_BUILD_TYPE ${CMAKE_BUILD_TYPE})
configure_file(src/version.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp @ONLY)

add_library(accusolver_core STATIC
  src/instance.cpp
  src/json.cpp
  src/local_search.cpp
  src/options.cpp
  src/output.cpp
  src/preprocess.cpp
  src/reader.cpp
  src/search.cpp
  src/state.cpp)
target_include_directories(accusolver_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)

# The git commit, recorded at every build in generated/git_commit.hpp.
add_custom_target(git_commit
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
          -DOUT=${CMAKE_CURRENT_BINARY_DIR}/generated/git_commit.hpp
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/git_commit.cmake
  BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/generated/git_commit.hpp)

add_executable(accusolver src/main.cpp)
target_link_libraries(accusolver PRIVATE accusolver_core)
add_dependencies(accusolver git_commit)

enable_testing()
set(TEST_DATA ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)
add_executable(accusolver_tests
  tests/test_main.cpp
  tests/test_constraints.cpp
  tests/test_instance.cpp
  tests/test_local_search.cpp
  tests/test_options.cpp
  tests/test_output.cpp
  tests/test_preprocess.cpp
  tests/test_prune.cpp
  tests/test_reader.cpp
  tests/test_search.cpp
  tests/test_state.cpp
  tests/test_stats.cpp
  tests/test_ub.cpp)
target_include_directories(accusolver_tests PRIVATE tests)
target_compile_definitions(accusolver_tests PRIVATE ACCUSOLVER_TEST_DATA_DIR="${TEST_DATA}")
target_link_libraries(accusolver_tests PRIVATE accusolver_core)
add_test(NAME unit COMMAND accusolver_tests)

add_test(NAME cli_version COMMAND accusolver --version)
add_test(NAME cli_help COMMAND accusolver --help)
add_test(NAME cli_unknown_option COMMAND accusolver --no-such-option)
set_tests_properties(cli_unknown_option PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_unknown_format COMMAND accusolver --format=xml ${TEST_DATA}/example.wcnf)
set_tests_properties(cli_unknown_format PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_parse_wcnf COMMAND accusolver --parse-only ${TEST_DATA}/example.wcnf)
set_tests_properties(cli_parse_wcnf PROPERTIES PASS_REGULAR_EXPRESSION
  "c instance: 4 variables, 4 clauses \\(1 hard, 3 soft\\), soft weight 6")
add_test(NAME cli_parse_maxcut COMMAND accusolver --parse-only --format=maxcut ${TEST_DATA}/triangle.mc)
set_tests_properties(cli_parse_maxcut PROPERTIES PASS_REGULAR_EXPRESSION
  "c Max-Cut input: cut value = score - 9")
add_test(NAME cli_empty_hard_clause COMMAND accusolver ${TEST_DATA}/empty_hard.wcnf)
set_tests_properties(cli_empty_hard_clause PROPERTIES PASS_REGULAR_EXPRESSION "s UNSATISFIABLE")
add_test(NAME cli_missing_file COMMAND accusolver ${TEST_DATA}/no_such_file.wcnf)
set_tests_properties(cli_missing_file PROPERTIES WILL_FAIL TRUE)

# The Python tools (generators, brute force, checker, harness) and their tests.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME tools_python
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests)
  # The JSON statistics line, as the experiment runner (T16) will read it.
  add_test(NAME cli_stats_json
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/check_stats_line.py
            $<TARGET_FILE:accusolver> ${TEST_DATA}/example.wcnf --ls --ub=failed)
  add_test(NAME cli_stats_json_maxcut
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/check_stats_line.py
            $<TARGET_FILE:accusolver> ${TEST_DATA}/triangle.mc --format=maxcut)
  add_test(NAME cli_stats_json_prune
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/check_stats_line.py
            $<TARGET_FILE:accusolver> ${TEST_DATA}/triangle.mc --format=maxcut --prune --value=jw --sum-check
            --propagate)
  # A time limit that has passed before the search starts: status UNKNOWN,
  # with the statistics (T18).
  add_test(NAME cli_stats_json_time_limit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/check_stats_line.py
            $<TARGET_FILE:accusolver> ${TEST_DATA}/example.wcnf --ls --time-limit=0.000001)
  # The experiment runner on a small grid, end to end (T16).
  add_test(NAME tools_run_smoke
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/run.py
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/grids/smoke.toml --solver $<TARGET_FILE:accusolver> --any-build
            --quiet --out ${CMAKE_CURRENT_BINARY_DIR}/smoke.csv --raw ${CMAKE_CURRENT_BINARY_DIR}/smoke_raw)
  # The exactness harness on this build's accusolver, without saving failures.
  add_test(NAME fuzz
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/fuzz.py
            --solver $<TARGET_FILE:accusolver> --count 200 --no-save)
endif()
