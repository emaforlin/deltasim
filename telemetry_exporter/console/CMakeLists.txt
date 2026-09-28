add_library(console
    console_commands.h
    console_commands.cpp
)

target_include_directories(console PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(console PUBLIC telemetry_protocol)

# std::from_chars and structured bindings; the other libraries here get away
# with the compiler's default standard, this one does not.
set_target_properties(console PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
