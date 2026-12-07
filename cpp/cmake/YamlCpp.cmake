# yaml-cpp (YAML 1.2 reading, for the preview's YAML check, C++ only), fetched and built as a static library.
# Third-party code: built without our warning flags. Provides the target yaml-cpp::yaml-cpp.
include_guard(GLOBAL)
include(FetchContent)

set(BUILD_SHARED_LIBS_SAVED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(YAML_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)      # never installed: the app links it statically
set(YAML_CPP_FORMAT_SOURCE OFF CACHE BOOL "" FORCE)
# 0.8.0 asks for CMake 3.4, which CMake 4 no longer accepts
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

FetchContent_Declare(yaml_cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG 0.8.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(yaml_cpp)
unset(CMAKE_POLICY_VERSION_MINIMUM)
set(BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS_SAVED} CACHE BOOL "" FORCE)
if(NOT TARGET yaml-cpp::yaml-cpp)
    add_library(yaml-cpp::yaml-cpp ALIAS yaml-cpp)
endif()
