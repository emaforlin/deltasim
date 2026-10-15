add_library(acc_provider
    acc_provider.h
    acc_shmem.h
    acc_provider.cpp
)

target_include_directories(acc_provider PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# game_provider brings common, which puts EXPORTER_ROOT on the include path for
# "providers/common/shmem_reader.h" — a header-only SharedMemReader<T>, so there
# is no separate library to link.
target_link_libraries(acc_provider PRIVATE game_provider)
