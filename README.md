# SimRacing dash

This mono-repo will host all the sub-projects like the firmware, simulation software, data gathering, etc.

## Estructura del Proyecto

- `libs/` - Bibliotecas compartidas (telemetry, common_ui)
- `simulation/` - Aplicación de simulación de escritorio
- `fw/` - Firmware ESP-IDF para el hardware
- `cmake/` - Módulos CMake y configuración
- `build/` - Archivos de compilación generados

## Quick Start

### Simulación

#### Prerequisitos

Instala SDL2 y herramientas de compilación:

- **Linux (Debian/Ubuntu):** `sudo apt install build-essential cmake libsdl2-dev`
- **Linux (Arch):** `sudo pacman -S base-devel cmake sdl2`
- **Linux (Fedora):** `sudo dnf install @development-tools cmake SDL2-devel`
- **macOS:** `brew install sdl2 cmake make`
- **Windows:** Instala SDL2 via vcpkg: `vcpkg install sdl2`

#### Comandos Make

```bash
# Configuración (una vez o cuando cambie la toolchain)
make config
make config-debug
make config-release

# Compilar
make build
make rebuild
make clean

# Ejecutar simulación
make run
make simulation
```

#### Comandos Manuales CMake

```bash
# Configurar
cmake -B build -DCMAKE_BUILD_TYPE=Debug

# Compilar
cmake --build build

# Ejecutar
./build/bin/simulation_main
```

### Firmware ESP-IDF

El proyecto de firmware se encuentra en `fw/` y utiliza el sistema de compilación de ESP-IDF.

#### Prerequisitos

1. Instala ESP-IDF siguiendo la [guía oficial](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/)
2. Configura el entorno: `. $HOME/esp/esp-idf/export.sh`

#### Compilar Firmware

```bash
# Navegar al directorio del firmware
cd fw/

# Configurar el proyecto (primera vez)
idf.py menuconfig

# Compilar
idf.py build

# Flashear a la placa
idf.py -p /dev/ttyUSB0 flash

# Monitorear salida serial
idf.py -p /dev/ttyUSB0 monitor

# Compilar, flashear y monitorear en un solo comando
idf.py -p /dev/ttyUSB0 flash monitor
```

## Recursos Adicionales

- [Documentación ESP-IDF](https://docs.espressif.com/projects/esp-idf/)
- [LVGL Documentation](https://docs.lvgl.io/)
- [FreeRTOS Documentation](https://www.freertos.org/)
