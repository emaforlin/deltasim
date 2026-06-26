add_library(game_provider INTERFACE)
target_include_directories(game_provider INTERFACE ${EXPORTER_ROOT})
target_link_libraries(game_provider INTERFACE core)
