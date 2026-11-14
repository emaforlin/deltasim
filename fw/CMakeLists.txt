# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# The portable libraries (telemetry, render_engine, skin_engine) live outside
# the firmware tree, in libs/; fw/components/ holds the board drivers only.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../libs")

# lv_conf.h, shared with the simulation's wrapper (simulation/lv_conf.h).
include_directories("${CMAKE_CURRENT_LIST_DIR}/../libs/lv_conf")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# App version (#121): fw-v1.2.3 -> 1.2.3; no fw-v* tag reachable -> 0.0.0-<hash>.
# git_describe() is IDF's helper (tools/cmake/third_party/GetGitRevisionDescription.cmake): it
# adds --always --tags --dirty and reconfigures when HEAD moves. A new tag on the same commit
# needs `idf.py reconfigure`.
git_describe(_fw_describe "${CMAKE_CURRENT_LIST_DIR}" --match "fw-v*")
if(_fw_describe MATCHES "^fw-v(.+)$")
    set(PROJECT_VER "${CMAKE_MATCH_1}")
elseif(_fw_describe MATCHES "NOTFOUND")
    set(PROJECT_VER "0.0.0-unknown")
else()
    set(PROJECT_VER "0.0.0-${_fw_describe}")
endif()

project(fw)
