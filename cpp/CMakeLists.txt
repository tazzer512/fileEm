cmake_minimum_required(VERSION 3.28)

# One version number for the whole project: pom.xml's app.version (see cmake/Version.cmake).
include(cmake/Version.cmake)
fileem_read_pom_version(FILEEM_VERSION)

project(fileEm VERSION ${FILEEM_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)  # the Trash (ops/trash_mac.mm) speaks to NSFileManager
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
    # Apple's libc++ keeps std::jthread and std::stop_token (used by every job) behind its experimental switch
    add_compile_options($<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-fexperimental-library>)
    add_link_options(-fexperimental-library)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)

include(cmake/Warnings.cmake)
include(cmake/FindFileemQt.cmake)

option(FILEEM_FUZZ "Build the libFuzzer targets (clang; see the linux-fuzz preset)" OFF)
option(FILEEM_BUILD_TESTS "Build the unit tests and the BDD runner" ON)
set(FILEEM_BDD_MILESTONE 16 CACHE STRING
    "Scenarios whose highest @M tag is <= this run in the blocking 'bdd' test; the rest in 'bdd-pending'")

# Git-independent repository root (the spec/ folder, pom.xml and Cargo.toml live there).
get_filename_component(FILEEM_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

include(GNUInstallDirs)
# Our install rules name their component (fileem); fetched projects' rules (OpenJPEG's headers and static library) land
# in this one, which the packages leave out.
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME thirdparty)
add_subdirectory(src)
include(cmake/Packaging.cmake)

if(FILEEM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
