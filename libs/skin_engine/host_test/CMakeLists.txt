cmake_minimum_required(VERSION 3.16)
# Prevents auto-including ALL IDF components (ESP-IDF host-apps docs requirement)
set(COMPONENTS main)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../../render_engine" "${CMAKE_CURRENT_LIST_DIR}/../../telemetry" "${CMAKE_CURRENT_LIST_DIR}/../../protocol")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(test_skin_engine)