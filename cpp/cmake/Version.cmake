# Reads cpp/VERSION (the single source of the version number: one line, like "0.1.0").
set(_fileem_cmake_dir "${CMAKE_CURRENT_LIST_DIR}")
function(fileem_read_version out)
    set(file "${_fileem_cmake_dir}/../VERSION")
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "cpp/VERSION not found at ${file}")
    endif()
    # Re-run CMake when the file changes, so version.h follows.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" content)
    string(STRIP "${content}" v)
    if(v STREQUAL "")
        message(FATAL_ERROR "cpp/VERSION is empty")
    endif()
    # project(VERSION) wants numbers; the full string (maybe with a suffix) goes to version.h.
    set(FILEEM_VERSION_FULL "${v}" PARENT_SCOPE)
    string(REGEX MATCH "^[0-9]+(\\.[0-9]+)*" numeric "${v}")
    set(${out} "${numeric}" PARENT_SCOPE)
endfunction()
