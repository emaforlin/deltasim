# SimRacing dash

This mono-repo will host all the sub-projects like the firmware, simulation software, data gathering, etc.

## Project Structure

- `libs/` - Shared libraries (telemetry, common_ui)
- `simulation/` - Desktop simulation application
- `fw/` - ESP-IDF firmware for the hardware
- `cmake/` - CMake modules and configuration
- `build/` - Generated build files

## Quick Start

### Simulation (outdated)

> This is an outdated version of the simulation software. It is not recommended to use it.

#### Prerequisites

Install SDL2 and build tools:

- **Linux (Debian/Ubuntu):** `sudo apt install build-essential cmake libsdl2-dev`
- **Linux (Arch):** `sudo pacman -S base-devel cmake sdl2`
- **Linux (Fedora):** `sudo dnf install @development-tools cmake SDL2-devel`
- **macOS:** `brew install sdl2 cmake make`
- **Windows:** Install SDL2 via vcpkg: `vcpkg install sdl2`

#### Make Commands

```bash
# Configuration (once or when the toolchain changes)
make config
make config-debug
make config-release

# Compile
make build
make rebuild
make clean

# Run simulation
make run
make simulation
```

#### Manual CMake Commands

```bash
# Configure
cmake -B build -DCMAKE_BUILD_TYPE=Debug

# Compile
cmake --build build

# Run
./build/bin/simulation_main
```

### ESP-IDF Firmware

> IMPORTANT: The telemetry protocol signatures (`fw/component/telemetry/telemetry_protocol.h`) must be synced with their corresponding part in the Telemtry Exporter software. This may need to be moved to an standalone library in the future. 

The firmware project is located in `fw/` and uses the ESP-IDF build system.

#### Prerequisites

1. Install ESP-IDF following the [official guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/)
2. Configure the environment: `. $HOME/esp/esp-idf/export.sh`

#### Compile Firmware

```bash
# Navigate to the firmware directory
cd fw/

# Configure the project (first time)
idf.py menuconfig

# Compile
idf.py build

# Flash to the board
idf.py -p /dev/ttyUSB0 flash
```

## Host Unit Testing

The host test must be written as a separate component under `<component>/host-test`.

Use `skin_engine` as example

## Additional Resources

- [ESP-IDF Documentation](https://docs.espressif.com/projects/esp-idf/)
- [LVGL Documentation](https://docs.lvgl.io/)
- [FreeRTOS Documentation](https://www.freertos.org/)