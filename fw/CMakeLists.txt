# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# telemetry and common_ui live in components/ — no EXTRA_COMPONENT_DIRS needed.

# Add lv_conf.h path for LVGL configuration
include_directories("${CMAKE_CURRENT_SOURCE_DIR}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(fw)
