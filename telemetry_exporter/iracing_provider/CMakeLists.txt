add_library(iracing_provider
    iracing_provider.h
    irsdk_client.h
    irsdk_defines.h
    iracing_yaml.h
)

target_sources(iracing_provider PRIVATE
    iracing_provider.cpp
    irsdk_client.cpp
    iracing_yaml.cpp
)

target_include_directories(iracing_provider PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iracing_provider PRIVATE game_provider utils)

set_target_properties(iracing_provider PROPERTIES
    LINKER_LANGUAGE CXX
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
