cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Badge app version comes from version.txt (not git describe) so release tags
# and the embedded firmware version stay decoupled; a dirty local build never
# turns the version string into a commit hash.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/version.txt")
    file(READ "${CMAKE_CURRENT_LIST_DIR}/version.txt" _ver)
    string(STRIP "${_ver}" _ver)
    if(NOT _ver STREQUAL "")
        set(PROJECT_VER "${_ver}")
    endif()
endif()

project(FoloToy-AI-Passport)
