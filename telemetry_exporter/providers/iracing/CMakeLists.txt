# iracing_provider_add_library(<name>): the iRacing provider as a library called
# <name>. irsdk_client.h maps the sim's shared memory through
# providers/common/shmem_region.h, which includes <windows.h>, so the exporter builds it
# (as iracing_provider) on Windows only. tests/ builds its own copy on any host,
# against a tests/stubs/windows.h that hands out a synthetic region instead.
function(iracing_provider_add_library name)
    add_library(${name}
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/iracing_provider.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/irsdk_client.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/irsdk_defines.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/iracing_yaml.h"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/iracing_provider.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/irsdk_client.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/iracing_yaml.cpp"
    )
    target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    # game_provider brings common, which puts EXPORTER_ROOT on the include path
    # for "providers/common/shmem_region.h".
    target_link_libraries(${name} PUBLIC game_provider)
    simracing_set_cxx20(${name})
endfunction()

if(EXPORTER_BUILD_APPS)
    iracing_provider_add_library(iracing_provider)
endif()
