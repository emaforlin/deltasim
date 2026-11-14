# What every game provider shares: the IGameProvider interface, the two
# shared-memory views the providers map their game's blocks through
# (shmem_reader.h for fixed structs, shmem_region.h for a region sized at
# runtime), the wide-string copy of the Kunos providers (wide_string.h), the
# stint fuel tracker and the Kunos process check (kunos_game.h). All
# header-only, so this stays an INTERFACE target and nothing here is compiled —
# which is why the <windows.h>-including headers can sit next to the portable
# ones without making this target Windows-only.
add_library(game_provider INTERFACE)
target_include_directories(game_provider INTERFACE ${EXPORTER_ROOT})
target_link_libraries(game_provider INTERFACE common)
