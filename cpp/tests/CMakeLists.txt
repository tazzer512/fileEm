include(FetchContent)

# Catch2 v3, pinned. Third-party code: built without our warning flags.
set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.7.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(Catch2)
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")

# Windows has no RPATH: the test programs find Qt's DLLs through the PATH, both when Catch2 lists their tests right
# after linking and when ctest runs them.

add_subdirectory(fixtures)
add_subdirectory(unit)
add_subdirectory(bdd)

if(FILEEM_FUZZ)
    add_subdirectory(fuzz)
endif()

# No source file grows too big (AGENTS.md, "Keep source files small").
add_test(NAME "source files stay small"
    COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/file_sizes.cmake)
set_tests_properties("source files stay small" PROPERTIES LABELS unit)
