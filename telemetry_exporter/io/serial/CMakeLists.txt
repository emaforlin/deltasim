add_library(serial
    serial.h
    serial.cpp
)

target_include_directories(serial PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
