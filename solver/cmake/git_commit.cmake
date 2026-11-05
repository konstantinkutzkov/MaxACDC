# Writes the header OUT with the git commit of the directory SRC, and
# rewrites it only when the content changes, so that an unchanged commit
# triggers no recompilation. The commit gets the suffix "-dirty" if SRC has
# changes that are not committed. Run with: cmake -DSRC=... -DOUT=... -P this.

execute_process(
  COMMAND git rev-parse --short=7 HEAD
  WORKING_DIRECTORY ${SRC}
  OUTPUT_VARIABLE commit
  OUTPUT_STRIP_TRAILING_WHITESPACE
  RESULT_VARIABLE status
  ERROR_QUIET)
if(NOT status EQUAL 0 OR commit STREQUAL "")
  set(commit "unknown")
else()
  execute_process(
    COMMAND git status --porcelain -- .
    WORKING_DIRECTORY ${SRC}
    OUTPUT_VARIABLE changes
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if(NOT changes STREQUAL "")
    set(commit "${commit}-dirty")
  endif()
endif()

set(content "#pragma once

// Generated at build time by cmake/git_commit.cmake.

namespace accusolver {

inline constexpr const char* kGitCommit = \"${commit}\";

}  // namespace accusolver
")
set(old "")
if(EXISTS ${OUT})
  file(READ ${OUT} old)
endif()
if(NOT old STREQUAL content)
  file(WRITE ${OUT} "${content}")
endif()
