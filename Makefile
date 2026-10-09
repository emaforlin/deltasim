.PHONY: config build rebuild clean sim install test all \
       config-exporter build-exporter rebuild-exporter distclean-exporter run-exporter-gui

# WARNINGS_AS_ERRORS=ON adds -Werror to our own targets (not LVGL, cJSON, Unity)
# in config, test and config-exporter. Unset keeps the cached value (off by default).
WERROR_FLAG = $(if $(WARNINGS_AS_ERRORS),-DWARNINGS_AS_ERRORS=$(WARNINGS_AS_ERRORS))

# Configure CMake (default: Debug build)
#   make config                       — default
#   make config DEBUG_RENDER=1        — with render engine binding instrumentation
config:
	@echo "Configuring CMake..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=ON \
		$(if $(DEBUG_RENDER),-DRENDER_ENGINE_DEBUG=ON,-DRENDER_ENGINE_DEBUG=OFF) $(WERROR_FLAG)

config-bench:
	@echo "Configuring CMake (Debug)..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=ON

config-fw:
	@echo "Configuring CMake (Firmware)..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=OFF -DBUILD_FIRMWARE=ON

config-release:
	@echo "Configuring CMake (Release)..."
	cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SIMULATION=ON -DBUILD_FIRMWARE=ON

# Build all targets
build:
	@echo "Building project..."
	cmake --build build -j$(shell nproc)

# Clean and rebuild
rebuild: clean config build

# Clean build artifacts
clean:
	@echo "Cleaning build artifacts..."
	@if [ -d build ]; then cmake --build build --target clean; fi

# Clean everything (including CMake cache)
distclean:
	@echo "Removing build directory..."
	rm -rf build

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
	@echo "Running simulation..."
	./build/bin/simulation_main $(if $(SKIN),--skin $(SKIN),--skins-root $(SKINS_ROOT)) \
		$(if $(SERIAL),--serial $(SERIAL)) $(if $(TRACE),--trace) $(if $(OVERLAY),--overlay)

# Install binaries
install:
	@echo "Installing..."
	cmake --build build --target install

# Run host unit tests (standalone build — does not require SDL2 or LVGL)
test:
	@echo "Configuring and running host unit tests..."
	cmake -B build-test -S tests -DCMAKE_BUILD_TYPE=Debug $(WERROR_FLAG)
	cmake --build build-test --parallel
	ctest --test-dir build-test --output-on-failure

# ── Telemetry Exporter (Windows-only, standalone build) ──

# The GUI (telemetry_exporter_gui) needs static SDL2 from vcpkg:
#   make config-exporter SDL2_DIR=<vcpkg>/installed/x64-mingw-static/share/sdl2
# Without SDL2_DIR only the CLI is built (CMake warns).
config-exporter:
	@echo "Configuring telemetry exporter..."
	cmake -S telemetry_exporter -B build-exporter -DCMAKE_BUILD_TYPE=Debug \
		$(if $(SDL2_DIR),-DSDL2_DIR="$(SDL2_DIR)") $(WERROR_FLAG)

build-exporter:
	@echo "Building telemetry exporter..."
	cmake --build build-exporter -j$(shell nproc)

rebuild-exporter: distclean-exporter config-exporter build-exporter

distclean-exporter:
	@echo "Removing exporter build directory..."
	rm -rf build-exporter

run-exporter-gui: build-exporter
	./build-exporter/gui/telemetry_exporter_gui.exe

# Full workflow: configure and build
all: config build

