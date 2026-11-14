# ac1_provider_add_library(<name>): the Assetto Corsa (AC1) provider as a library
# called <name>. Like ACC, AC1 publishes three fixed structs, mapped through
# providers/common/shmem_reader.h, which includes <windows.h>, so the exporter
# builds it (as ac1_provider) on Windows only. tests/ builds its own copy on any
# host, against a tests/stubs/windows.h that hands each block's name the struct
# the test owns.
function(ac1_provider_add_library name)
    add_library(${name}
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ac1_provider.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ac1_shmem.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ac1_provider.cpp"
    )
    target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    # game_provider brings common, which puts EXPORTER_ROOT on the include path for
    # "providers/common/shmem_reader.h" and "providers/common/wide_string.h", both
    # header-only, so there is no separate library to link.
    target_link_libraries(${name} PUBLIC game_provider)
    simracing_set_cxx20(${name})
endfunction()

if(EXPORTER_BUILD_APPS)
    ac1_provider_add_library(ac1_provider)
endif()
