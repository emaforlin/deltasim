add_library(console
    console_commands.h
    console_commands.cpp
)

target_include_directories(console PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# Threads for the stdin reader's std::thread.
target_link_libraries(console PUBLIC SimRacing::Protocol PRIVATE Threads::Threads)

# std::from_chars and structured bindings; the other libraries here get away
# with the compiler's default standard, this one does not.
simracing_set_cxx20(console)
