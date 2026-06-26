add_library(utils STATIC shmem_reader.cpp)
target_include_directories(utils PUBLIC ${EXPORTER_ROOT})
