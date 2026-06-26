.PHONY: help config build rebuild clean run run-debug simulation install test all \
       config-exporter build-exporter rebuild-exporter distclean-exporter

# Configure CMake (default: Debug build)
config:
	@echo "Configuring CMake..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=ON

config-bench:
	@echo "Configuring CMake (Debug)..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=ON -DUSE_FREERTOS=OFF

config-fw:
	@echo "Configuring CMake (Firmware)..."
	cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=OFF -DBUILD_FIRMWARE=ON -DUSE_FREERTOS=OFF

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
#   make run                          — default skin
#   make run SKIN=path/to/skin        — custom skin directory
#   make run SERIAL=/dev/pts/3        — serial telemetry mode

sim:
	@echo "Running simulation..."
	./build/bin/simulation_main $(if $(SKIN),--skin $(SKIN)) $(if $(SERIAL),--serial $(SERIAL))

# Install binaries
install:
	@echo "Installing..."
	cmake --build build --target install

# Run host unit tests (standalone build — does not require SDL2 or LVGL)
test:
	@echo "Configuring and running host unit tests..."
	cmake -B build-test -S tests -DCMAKE_BUILD_TYPE=Debug
	cmake --build build-test --parallel
	ctest --test-dir build-test --output-on-failure

# ── Telemetry Exporter (Windows-only, standalone build) ──

config-exporter:
	@echo "Configuring telemetry exporter..."
	cmake -S telemetry_exporter -B build-exporter -DCMAKE_BUILD_TYPE=Debug

build-exporter:
	@echo "Building telemetry exporter..."
	cmake --build build-exporter -j$(shell nproc)

rebuild-exporter: distclean-exporter config-exporter build-exporter

distclean-exporter:
	@echo "Removing exporter build directory..."
	rm -rf build-exporter

# Full workflow: configure and build
all: config build

