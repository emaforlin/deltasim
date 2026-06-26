add_library(acc_provider
    acc_provider.h    
    acc_shmem.h
)

target_sources(acc_provider PRIVATE acc_provider.cpp)
target_include_directories(acc_provider PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(acc_provider PRIVATE game_provider utils)

set_target_properties(acc_provider PROPERTIES LINKER_LANGUAGE CXX)