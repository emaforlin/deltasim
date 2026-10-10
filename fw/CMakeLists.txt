# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# The portable libraries (telemetry, render_engine, skin_engine) live outside
# the firmware tree, in libs/; fw/components/ holds the board drivers only.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../libs")

# lv_conf.h, shared with the simulation's wrapper (simulation/lv_conf.h).
include_directories("${CMAKE_CURRENT_LIST_DIR}/../libs/lv_conf")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(fw)
