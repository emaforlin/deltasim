cmake_minimum_required(VERSION 3.16)
# The product's board drivers, one by one: not fw/components as a whole, whose lvgl_port
# needs LVGL. components/lvgl_port here stands in for it.
set(_drivers "${CMAKE_CURRENT_LIST_DIR}/../components")
set(EXTRA_COMPONENT_DIRS "${_drivers}/gpio" "${_drivers}/i2c" "${_drivers}/io_extension" "${_drivers}/rgb_lcd_port")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(preflight)
include("${CMAKE_CURRENT_LIST_DIR}/cmake/no_efuse_guard.cmake")
