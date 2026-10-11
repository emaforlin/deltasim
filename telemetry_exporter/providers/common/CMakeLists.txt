# What every game provider shares: the IGameProvider interface and the two
# shared-memory views the providers map their game's blocks through
# (shmem_reader.h for fixed structs, shmem_region.h for a region sized at
# runtime). All header-only, so this stays an INTERFACE target and nothing here
# is compiled — which is why the two <windows.h>-including headers can sit next
# to the portable game_provider.h without making this target Windows-only.
add_library(game_provider INTERFACE)
target_include_directories(game_provider INTERFACE ${EXPORTER_ROOT})
target_link_libraries(game_provider INTERFACE common)
