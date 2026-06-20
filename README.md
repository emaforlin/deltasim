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

## Skin Format (`skin.json`)

The skin engine uses a JSON file (`skin.json`) to define the structure, appearance, and behavior of the graphical interface. This section details the structure and supported properties.

### Main Structure (Root Level)

Every skin file must contain the following attributes at the root level:

```json
{
  "schema_version": 1,
  "name": "Skin Name",
  "resolution": [800, 480],
  "screens": [
    ...
  ]
}
```

| Property | Type | Description |
| :--- | :--- | :--- |
| `schema_version` | **Number** | **Required**. Must be exactly `1`. |
| `name` | **String** | Optional. Descriptive name of the skin (max 64 characters). |
| `resolution` | **Number Array** | Optional. Screen resolution in pixels. Format: `[width, height]`. |
| `screens` | **Object Array** | **Required**. Contains the definitions of the screens. Maximum of 4 screens. |

### Screens (`screens`)

Each object within the `screens` array represents a screen (view) in the GUI.

```json
{
  "name": "Main Screen",
  "bg_color": "#FF000000",
  "widgets": [
    ...
  ]
}
```

| Property | Type | Description |
| :--- | :--- | :--- |
| `name` | **String** | Optional. Internal name of the screen (max 64 characters). |
| `bg_color` | **String (Color)** | Optional. Background color of the screen. See **Colors** section. |
| `widgets` | **Object Array** | List of graphical elements to render. Maximum 64 widgets per screen. |

### Widgets (`widgets`)

Each widget represents a visual component. All widgets share basic geometry and opacity properties, but specific attributes depend on their `type` property.

#### Common Properties

| Property | Type | Description |
| :--- | :--- | :--- |
| `type` | **String** | **Required**. Widget type: `"label"`, `"rect"`, or `"image"`. |
| `x` | **Number** | X-axis position (default `0`). |
| `y` | **Number** | Y-axis position (default `0`). |
| `w` | **Number** | Width in pixels (default `0`). |
| `h` | **Number** | Height in pixels (default `0`). |
| `opacity` | **Number** | Opacity level, from `0` (transparent) to `255` (fully opaque). (Default `255`). |

#### Type: Label (`"label"`)

Used to display text, either static or bound to dynamic telemetry variables.

| Specific Property | Type | Description |
| :--- | :--- | :--- |
| `font` | **String** | Relative path to the font `.bin` file. |
| `text_color` | **String (Color)** | Text color. |
| `align` | **String** | Text alignment: `"left"` (default), `"center"`, or `"right"`. |
| `binding` | **String** | Data binding key for telemetry (max 64 chars). |
| `format` | **String** | `printf` style format (e.g., `%03d`, `%.2f`) (max 32 chars). |
| `static_text` | **String** | Text shown if binding data is missing (default `"---"`, max 64 chars). |

#### Type: Rectangle (`"rect"`)

Used to create backgrounds, containers, lines, or simple rectangular shapes.

| Specific Property | Type | Description |
| :--- | :--- | :--- |
| `bg_color` | **String (Color)** | Fill color of the rectangle. |
| `border_color`| **String (Color)** | Border color of the rectangle. |
| `border_width`| **Number** | Border width in pixels (default `0`). |
| `radius` | **Number** | Border radius (default `0`). |

#### Type: Image (`"image"`)

Renders an image loaded from storage in `.bin` format.

| Specific Property | Type | Description |
| :--- | :--- | :--- |
| `src` | **String** | Relative path to the image `.bin` file (max 64 chars). |

### Color Format

Colors in the skin file are specified using hexadecimal strings, supporting Alpha, Red, Green, and Blue (**ARGB**) values.

The expected standard format is: **`#AARRGGBB`**
- `AA`: Alpha channel (Opacity). `FF` is fully opaque, `00` is fully transparent.
- `RR`: Red channel.
- `GG`: Green channel.
- `BB`: Blue channel.

*Example:* `#FF000000` (Fully opaque black), `#80FF0000` (50% semi-transparent red).

> **Note:** Any omitted property will be initialized with safe default values (0, empty strings, etc.), except `schema_version` and the `screens` array which are strictly required.


## Additional Resources

- [ESP-IDF Documentation](https://docs.espressif.com/projects/esp-idf/)
- [LVGL Documentation](https://docs.lvgl.io/)
- [FreeRTOS Documentation](https://www.freertos.org/)