# The test "source files stay small": no source or test file has more than MAX_LINES lines (AGENTS.md, "Keep source files
# small"). Run by ctest: cmake -DROOT=<repo>/cpp -P file_sizes.cmake
cmake_minimum_required(VERSION 3.28)
set(MAX_LINES 1000)

# Bigger from before the rule: they may shrink, never grow. Lower a number when its file shrinks; don't add files.
set(KNOWN
    src/core/iwork.cpp=1371
    src/core/java_code.cpp=3521
    src/core/java_decompiler.cpp=2164
    src/core/syntax.cpp=1013
    src/core/text_check.cpp=1782
    src/ops/archives.cpp=1323
    src/ops/file_operation.cpp=1178
    tests/fixtures/fixtures.cpp=1035
    tests/unit/file_operation_test.cpp=1178
    tests/unit/ui_tabs_test.cpp=1151)

set(problems "")
set(seen "")
file(GLOB_RECURSE files RELATIVE "${ROOT}" "${ROOT}/src/*.cpp" "${ROOT}/src/*.h" "${ROOT}/src/*.mm"
    "${ROOT}/tests/*.cpp" "${ROOT}/tests/*.h")
list(LENGTH files count)
if(count LESS 100)
    message(FATAL_ERROR "Only ${count} source files found below ${ROOT}: the check looks in the wrong place")
endif()
foreach(f IN LISTS files)
    file(READ "${ROOT}/${f}" text)
    string(REGEX REPLACE "[^\n]" "" text "${text}")
    string(LENGTH "${text}" lines)
    set(limit ${MAX_LINES})
    foreach(k IN LISTS KNOWN)
        if(k MATCHES "^(.*)=([0-9]+)$" AND CMAKE_MATCH_1 STREQUAL f)
            set(limit ${CMAKE_MATCH_2})
            list(APPEND seen "${k}")
            if(lines LESS_EQUAL MAX_LINES)
                string(APPEND problems "  ${f}: ${lines} lines now: remove it from the list in file_sizes.cmake\n")
            endif()
        endif()
    endforeach()
    if(lines GREATER limit)
        string(APPEND problems "  ${f}: ${lines} lines, at most ${limit}: split it by subject\n")
    endif()
endforeach()
foreach(k IN LISTS KNOWN)
    if(NOT k IN_LIST seen)
        string(APPEND problems "  ${k}: no such file: remove it from the list in file_sizes.cmake\n")
    endif()
endforeach()
if(problems)
    message(FATAL_ERROR "Source files that are too big (see AGENTS.md, \"Keep source files small\"):\n${problems}")
endif()
