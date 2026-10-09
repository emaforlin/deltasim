# Thin wrapper over CMakePresets.json: every target is a `cmake --preset`,
# `cmake --build --preset`, `ctest --preset` or `cmake --workflow --preset`
# call, which works the same from PowerShell and bash without make. What the
# presets can't express — arguments to the simulation — lives here.

.PHONY: config config-release build rebuild clean distclean sim install test test-all all \
       config-exporter build-exporter rebuild-exporter distclean-exporter run-exporter-gui

# WARNINGS_AS_ERRORS=ON adds -Werror to our own targets (not LVGL, cJSON, Unity)
# in config, test and config-exporter. Unset leaves the preset's value (the
# WARNINGS_AS_ERRORS environment variable, off when that is unset too).
WERROR_FLAG = $(if $(WARNINGS_AS_ERRORS),-DWARNINGS_AS_ERRORS=$(WARNINGS_AS_ERRORS))

# SDL2 for the simulation and the exporter GUI. CMake also reads an SDL2_DIR
# environment variable, and caches what it found: pass it once per build tree.
#   make config SDL2_DIR=<vcpkg>/installed/x64-mingw-static/share/sdl2
SDL2_FLAG = $(if $(SDL2_DIR),-DSDL2_DIR="$(SDL2_DIR)")

# Configure the simulation (preset sim, Debug, build/sim)
#   make config                       — default
#   make config DEBUG_RENDER=1        — with render engine binding instrumentation
config:
	cmake --preset sim $(if $(DEBUG_RENDER),-DRENDER_ENGINE_DEBUG=ON,-DRENDER_ENGINE_DEBUG=OFF) $(SDL2_FLAG) $(WERROR_FLAG)

config-release:
	cmake --preset sim -DCMAKE_BUILD_TYPE=Release $(SDL2_FLAG) $(WERROR_FLAG)

build:
	cmake --build --preset sim

rebuild: clean config build

clean:
	cmake --build --preset sim --target clean

# Remove the simulation's build tree, cache included
distclean:
	cmake -E rm -rf build/sim

# Run the simulation
#   make sim                          — boot skin from simulation/assets (.active, else test_skin)
#   make sim SKIN=path/to/skin        — boot this skin directory (its parent is the skins root)
#   make sim SKINS_ROOT=path/to/skins — use another skins root
#   make sim SERIAL=/dev/pts/3        — serial telemetry mode
#   make sim TRACE=1                  — log every binding update (needs DEBUG_RENDER build)
#   make sim OVERLAY=1                — show the on-screen binding overlay
#   F5 in the window reloads the current skin from disk.
SKINS_ROOT ?= simulation/assets

sim:
	./build/sim/bin/simulation_main $(if $(SKIN),--skin $(SKIN),--skins-root $(SKINS_ROOT)) \
		$(if $(SERIAL),--serial $(SERIAL)) $(if $(TRACE),--trace) $(if $(OVERLAY),--overlay)

install:
	cmake --build --preset sim --target install

# Host unit tests: configure, build and run (no SDL2 or LVGL needed)
test:
	cmake --preset host-tests $(WERROR_FLAG)
	cmake --build --preset host-tests
	ctest --preset host-tests

# Every test: the host tests plus the simulation's LVGL test_skin_switch
test-all:
	cmake --preset sim-test $(SDL2_FLAG) $(WERROR_FLAG)
	cmake --build --preset sim-test
	ctest --preset sim-test

# ── Telemetry Exporter (CLI and GUI on Windows) ──

# The GUI (telemetry_exporter_gui) needs static SDL2 from vcpkg, from the
# SDL2_DIR environment variable or:
#   make config-exporter SDL2_DIR=<vcpkg>/installed/x64-mingw-static/share/sdl2
# Without it only the CLI is built (CMake warns).
config-exporter:
	cmake --preset exporter $(SDL2_FLAG) $(WERROR_FLAG)

build-exporter:
	cmake --build --preset exporter

rebuild-exporter: distclean-exporter config-exporter build-exporter

distclean-exporter:
	cmake -E rm -rf build/exporter

run-exporter-gui: build-exporter
	./build/exporter/bin/telemetry_exporter_gui.exe

# Full workflow: configure and build
all: config build
