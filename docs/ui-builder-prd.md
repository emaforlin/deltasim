# PRD — SimRacing Dash UI Builder

**Document type:** Product Requirements Document  
**Status:** Draft v1.0  
**Related documents:** `docs/skin-system-alternatives.md`, `docs/mdash-format-analysis.md`  
**Target audience:** Developers working on the `simracing_dash` firmware and tooling  

---

## 1. Overview

### 1.1 Purpose

The **UI Builder** is a PC-side command-line (and optionally GUI) tool that converts a `.mdash` file exported by SimHub Dash Studio into a self-contained **skin package** consumable by the `skin_engine` firmware component running on the ESP32-S3.

A skin package consists of:
- One `skin.json` file describing the widget hierarchy, styles, and telemetry bindings.
- A `fonts/` directory of pre-compiled LVGL font binaries (`.bin`).
- An `images/` directory of pre-compiled LVGL image binaries (RGB565 `.bin`).

The package is placed on the SD card under `/sdcard/skins/<skin_name>/` and loaded at runtime without any firmware recompilation.

### 1.2 Problem Statement

Currently, the only way to change the dashboard layout is to:
1. Edit a SquareLine Studio project.
2. Regenerate C source files.
3. Recompile and reflash the ESP32-S3.

SimHub Dash Studio provides a capable visual editor that exports `.mdash` files. These files are valid JSON but contain JavaScript expressions, custom QML types (~340 KB raw), and MD5-hashed image paths that cannot be parsed directly by the resource-constrained ESP32-S3.

The UI Builder bridges the gap: it acts as an **offline transpiler** that post-processes the `.mdash` into an efficient, ESP32-ready format, handling all heavy lifting on the PC.

### 1.3 Goals

| # | Goal |
|---|---|
| G1 | Accept any valid `.mdash` file as input and produce a deployable skin package. |
| G2 | The output `skin.json` must be parseable by the firmware's `skin_engine` using cJSON with ≤ 30 KB of internal RAM. |
| G3 | Support all widget types currently reusable from the `.mdash` format (see §4.1). |
| G4 | Map SimHub telemetry keys (`v1/gameData/*`) to the firmware's binding convention (`packet.field`). |
| G5 | Convert PNG image assets to LVGL RGB565 binary format. |
| G6 | Provide deterministic, idempotent output so the same `.mdash` always produces the same skin package. |
| G7 | Emit clear, actionable error messages for unsupported widget types, missing fonts, or unmapped telemetry keys. |

### 1.4 Non-Goals

- This tool does **not** implement a graphical visual editor; it is a conversion pipeline.
- This tool does **not** parse or execute the JavaScript expressions inside `.mdash` bindings; only the telemetry key is extracted.
- This tool does **not** flash or transfer files to the ESP32-S3 directly (a separate `deploy` subcommand may be added in a future version).
- This tool does **not** support the full SimHub `.mdash` feature set (animations, conditional visibility expressions, custom gauge components).

---

## 2. Background and Context

### 2.1 The `.mdash` Format

A `.mdash` file is plain JSON exported by SimHub Dash Studio. Its top-level structure is:

```json
{
    "version": "...",
    "window": {
        "GUID": "...",
        "imageResources": [ { "md5": "abc123", "name": "bg.png" } ]
    },
    "screens": [
        {
            "name": "Race",
            "children": [
                {
                    "id": 141,
                    "type": "Text.qml",
                    "general": { "x": 978, "y": 525, "width": 140, "height": 54 },
                    "effect": { "opacity": 100, "rotation": 0 },
                    "binding": {
                        "text.text": {
                            "methods": [ "Telemetry.get(\"v1/gameData/RPM\").value", "..." ],
                            "type": "METHOD_CHAINING"
                        }
                    },
                    "text": { "fontFamily": "Orbitron", "fontSize": 40, "fontColor": "#FF4500" },
                    "children": []
                }
            ]
        }
    ]
}
```

Key observations:
- Widget tree is fully recursive via `children[]`.
- Bindings use `METHOD_CHAINING` with JavaScript that cannot run on the ESP32.
- Image assets are referenced by MD5 hash, resolvable via the `imageResources[]` table.
- Custom QML types (`RpmBar.qml`, `LinearGauge.qml`, etc.) have no direct LVGL equivalent.

### 2.2 The Target Runtime Format (`skin.json`)

The firmware `skin_engine` consumes a simplified JSON format (full schema in §5):

```json
{
    "name": "992 GT3R",
    "schema_version": 1,
    "resolution": [1280, 720],
    "screens": [
        {
            "name": "Race",
            "bg_color": "#FF000000",
            "widgets": [
                {
                    "type": "image",
                    "x": 0, "y": 0, "w": 1280, "h": 720,
                    "src": "images/race_bg.bin"
                },
                {
                    "type": "label",
                    "name": "rpm",
                    "x": 600, "y": 100, "w": 200, "h": 80,
                    "font": "fonts/orbitron_40.bin",
                    "text_color": "#FF4500",
                    "align": "center",
                    "binding": "powertrain.rpm",
                    "format": "uint16"
                }
            ]
        }
    ],
    "fonts": {
        "orbitron_40": "fonts/orbitron_40.bin"
    }
}
```

### 2.3 Existing Firmware Constraints

| Constraint | Value |
|---|---|
| LVGL internal heap | 64 KB (`LV_MEM_SIZE`) |
| PSRAM available for assets | ~4–6 MB after draw buffers |
| SD card mount | `/sdcard` via `esp_vfs_fat` |
| Max skin JSON size parseable | ~30 KB in internal RAM |
| Telemetry formatters | `fmt_uint8`, `fmt_uint16`, `fmt_int16`, `fmt_float0`, `fmt_float1`, `fmt_gear` |
| Display resolution | 800×480 (hardware), 1280×720 scales via LVGL |

---

## 3. Users and Stakeholders

| Role | Description | Primary interaction |
|---|---|---|
| **Skin Author** | Designs dashboards in SimHub Dash Studio; may not know C/ESP-IDF | Runs `mdash-builder convert` on the exported `.mdash`; copies output to SD card |
| **Firmware Developer** | Implements `skin_engine` in ESP-IDF | Defines the JSON schema version; updates the binding key registry |
| **Integrator** | Deploys skins to the hardware for testing | Uses the tool's `--validate` and `--preview` flags |

---

## 4. Functional Requirements

### 4.1 Input Processing

#### FR-1 — `.mdash` File Ingestion
The tool **MUST** accept a path to a `.mdash` file as its primary input.

```
mdash-builder convert --input 992_GT3R.mdash --output ./output/
```

#### FR-2 — Asset Directory Resolution
The tool **MUST** accept an `--assets` directory containing the original PNG images referenced in `window.imageResources[]`. The PNG files **MUST** be matched to their MD5 hash entries in the `.mdash`.

```
mdash-builder convert --input 992_GT3R.mdash --assets ./mdash_assets/ --output ./output/
```

#### FR-3 — Widget Type Support

The tool **MUST** convert the following `.mdash` widget types to `skin.json` equivalents:

| `.mdash` type | `skin.json` type | Notes |
|---|---|---|
| `Text.qml` | `label` | Text color, font size/family, alignment |
| `Rectangle.qml` | `rect` | Background color, border color/width/radius |
| `Image.qml` | `image` | Asset converted to LVGL `.bin` |
| `Screen.qml` | Entry in `screens[]` | Background color |

The tool **MUST** emit a `[WARN]` log and skip (not fail) widget types it does not recognize (e.g., `RpmBar.qml`, `LinearGauge.qml`), listing them in a summary at the end.

#### FR-4 — Widget Geometry Extraction
For every supported widget, the tool **MUST** extract and pass through:
- `x`, `y`, `w` (width), `h` (height) from `general.x/y/width/height`.
- `opacity` from `effect.opacity` (0–100, maps to LVGL's 0–255).
- `rotation` from `effect.rotation` (degrees; emit `[WARN]` if non-zero since LVGL rotation is limited).
- `visible` from `general.visible`.

#### FR-5 — Binding Extraction and Mapping
The tool **MUST** extract the first method in `binding.<prop>.methods[]` that matches the pattern `Telemetry.get("<key>").value` and map it to the firmware's binding convention.

The mapping table (initially hardcoded, extensible via a YAML config file):

| SimHub key | `binding` string | `format` string |
|---|---|---|
| `v1/gameData/RPM` | `powertrain.rpm` | `uint16` |
| `v1/gameData/Speed` | `powertrain.speed_kph` | `float0` |
| `v1/gameData/Gear` | `powertrain.gear` | `gear` |
| `v1/gameData/Fuel` | `powertrain.fuel_kg` | `float1` |
| `v1/gameData/WaterTemp` | `powertrain.water_temp_c` | `float1` |
| `v1/gameData/TC` | `electronics.tc_level` | `uint8` |
| `v1/gameData/ABS` | `electronics.abs_level` | `uint8` |
| `v1/gameData/LastLapTime` | `session.last_lap_time_ms` | `uint32` |
| `v1/gameData/BestLapTime` | `session.best_lap_time_ms` | `uint32` |
| `v1/gameData/CurrentLapTime` | `session.current_lap_time_ms` | `uint32` |

If a binding key is not in the mapping table, the tool **MUST** emit a `[WARN]` and omit the `binding` field from the widget (it renders as a static label).

#### FR-6 — Font Resolution
The tool **MUST** accept a font mapping configuration file (`--font-map fonts.yaml`) that maps `fontFamily + fontSize + fontWeight` tuples to pre-compiled LVGL `.bin` file paths.

```yaml
# fonts.yaml
fonts:
  - family: "Orbitron"
    size: 40
    weight: 700
    bin: "fonts/orbitron_40.bin"
  - family: "Orbitron"
    size: 72
    weight: 700
    bin: "fonts/orbitron_72.bin"
  - family: "Alibaba PuHuiTi"
    size: 55
    weight: 400
    bin: "fonts/puhuiti_55.bin"
```

If a font tuple is not found in the map, the tool **MUST** emit a `[WARN]` and use a configurable fallback font (default: `fonts/default.bin`).

#### FR-7 — Image Conversion
For each `Image.qml` widget referencing `image.src = "MD5/<hash>.png"`, the tool **MUST**:
1. Resolve the MD5 hash to a filename via `window.imageResources[]`.
2. Locate the PNG file in the `--assets` directory.
3. Convert the PNG to LVGL RGB565 binary format (using the `lv_img_conv` utility or the `Pillow` library with a custom encoder).
4. Write the output to `<output>/images/<readable_name>.bin`.
5. Reference the file as `"images/<readable_name>.bin"` in `skin.json`.

Large images (> 500 KB output) **MUST** emit a `[WARN]` noting PSRAM consumption.

#### FR-8 — Multi-Screen Support
The tool **MUST** convert all `Screen.qml` entries in the `.mdash` to entries in the `screens[]` array of `skin.json`. Each screen is independently loadable at runtime.

#### FR-9 — Schema Version Tagging
Every output `skin.json` **MUST** include `"schema_version": 1` (or the current version). The firmware `skin_engine` **MUST** reject files with an unsupported schema version.

#### FR-10 — Validation Mode
The tool **MUST** support a `--validate` flag that checks an existing `skin.json` against the schema without converting anything.

```
mdash-builder validate --input ./output/skin.json
```

---

### 4.2 Output

#### FR-11 — Output Directory Layout

The tool **MUST** produce the following directory tree:

```
<output>/
  skin.json                  # Simplified runtime format
  fonts/
    orbitron_40.bin          # Pre-compiled LVGL font binaries
    orbitron_72.bin
  images/
    race_bg.bin              # RGB565 LVGL image binaries
    qual_bg.bin
```

This directory is intended to be copied as-is to `/sdcard/skins/<skin_name>/` on the SD card.

#### FR-12 — Deterministic Output
Given identical inputs, the tool **MUST** produce bit-identical `skin.json` output. Image conversion output **MUST** be bit-identical for the same input PNG.

---

### 4.3 CLI Interface

```
Usage:
  mdash-builder convert  --input <file.mdash>
                         --output <dir>
                        [--assets <dir>]
                        [--font-map <fonts.yaml>]
                        [--fallback-font <path.bin>]
                        [--schema-version <N>]
                        [--verbose]
                        [--dry-run]

  mdash-builder validate --input <skin.json>

  mdash-builder info     --input <file.mdash>
                         # Prints widget counts, telemetry keys, font tuples, image assets

Options:
  --dry-run    Run all steps but do not write output files; print what would be generated.
  --verbose    Print per-widget conversion details and skipped widgets.
```

---

## 5. `skin.json` Schema Specification (v1)

### 5.1 Root Object

```json
{
    "name":           "<string>",            // Human-readable skin name
    "schema_version": 1,                     // Integer; firmware rejects unknown versions
    "resolution":     [<width>, <height>],   // Logical canvas size in pixels
    "screens":        [ <Screen> ],          // At least 1 screen required
    "fonts":          { "<id>": "<path>" }   // Optional named font registry
}
```

### 5.2 Screen Object

```json
{
    "name":     "<string>",     // Screen identifier (e.g., "Race", "Qual")
    "bg_color": "<#AARRGGBB>",  // Background fill color (optional; default "#FF000000")
    "widgets":  [ <Widget> ]    // Ordered list of widgets (painter's order: first drawn first)
}
```

### 5.3 Widget Object

All widgets share these base fields:

| Field | Type | Required | Description |
|---|---|---|---|
| `type` | string | ✔ | One of: `label`, `rect`, `image` |
| `x` | integer | ✔ | Left edge, pixels from screen origin |
| `y` | integer | ✔ | Top edge, pixels from screen origin |
| `w` | integer | ✔ | Width in pixels |
| `h` | integer | ✔ | Height in pixels |
| `name` | string | — | Logical name for debugging and binding |
| `visible` | boolean | — | Default: `true` |
| `opacity` | integer | — | 0–255 (default: 255) |

#### 5.3.1 `label` Widget

```json
{
    "type":       "label",
    "name":       "rpm",
    "x": 600, "y": 100, "w": 200, "h": 80,
    "font":       "fonts/orbitron_40.bin",  // Path relative to skin root
    "text_color": "#FFFF4500",              // ARGB hex
    "align":      "center",                 // "left" | "center" | "right"
    "binding":    "powertrain.rpm",         // Optional; omit for static text
    "format":     "uint16",                 // Formatter name (see §5.4)
    "static_text": "---"                    // Shown when binding has no data yet
}
```

#### 5.3.2 `rect` Widget

```json
{
    "type":         "rect",
    "x": 0, "y": 0, "w": 1280, "h": 10,
    "bg_color":     "#FFAE0000",   // ARGB hex
    "border_color": "#FF000000",
    "border_width": 0,
    "radius":       0
}
```

#### 5.3.3 `image` Widget

```json
{
    "type": "image",
    "x": 0, "y": 0, "w": 1280, "h": 720,
    "src":  "images/race_bg.bin"   // Path relative to skin root
}
```

### 5.4 Supported Format Identifiers

| `format` string | Firmware formatter | Output example |
|---|---|---|
| `uint8` | `fmt_uint8` | `"85"` |
| `uint16` | `fmt_uint16` | `"6500"` |
| `int16` | `fmt_int16` | `"-12"` |
| `float0` | `fmt_float0` | `"243"` |
| `float1` | `fmt_float1` | `"45.3"` |
| `gear` | `fmt_gear` | `"R"`, `"N"`, `"1"`..`"9"` |

### 5.5 Binding Key Convention

Binding keys use a two-part `packet.field` notation matching the firmware's `telemetry_protocol.h` structs:

| Prefix | Firmware struct | Packet type constant |
|---|---|---|
| `powertrain.*` | `telemetry_powertrain_t` | `TELEM_PKT_POWERTRAIN` |
| `session.*` | `telemetry_session_t` | `TELEM_PKT_SESSION` |
| `electronics.*` | `telemetry_electronics_t` | `TELEM_PKT_ELECTRONICS` |

Examples: `powertrain.rpm`, `powertrain.gear`, `session.current_lap_time_ms`, `electronics.abs_level`.

---

## 6. Non-Functional Requirements

| ID | Requirement |
|---|---|
| NFR-1 | **Performance**: A `.mdash` file with 100 widgets and 5 images must complete conversion in ≤ 30 seconds on a modern laptop. |
| NFR-2 | **Output size**: The output `skin.json` must be ≤ 30 KB for any `.mdash` with ≤ 200 widgets. |
| NFR-3 | **Portability**: The tool must run on macOS, Linux, and Windows. |
| NFR-4 | **Dependencies**: Runtime dependencies must be installable via `pip install` (Python 3.10+) with no native compilation required. |
| NFR-5 | **Exit codes**: `0` = success, `1` = conversion errors (some widgets skipped), `2` = fatal error (output not written). |
| NFR-6 | **Logging**: All `[INFO]`, `[WARN]`, and `[ERROR]` messages must be written to stderr; only the output file paths go to stdout (for scripting). |

---

## 7. Implementation Plan

### 7.1 Technology Stack

| Component | Technology | Rationale |
|---|---|---|
| CLI framework | Python `argparse` or `click` | Zero native deps; cross-platform |
| JSON parsing | Python `json` stdlib | No extra deps |
| Font config | `PyYAML` | Readable font mapping file |
| Image conversion | `Pillow` (PIL) | PNG decode + RGB565 encode without native tools |
| Testing | `pytest` | Standard Python test runner |
| Packaging | `pyproject.toml` + `setuptools` | `pip install` deployable |

### 7.2 Module Structure

```
tools/mdash-builder/
  README.md
  pyproject.toml
  src/
    mdash_builder/
      __init__.py
      cli.py               # Entry point; argument parsing
      loader.py            # .mdash file reader and validator
      converter.py         # Main conversion pipeline orchestrator
      widgets/
        __init__.py
        base.py            # Shared widget field extraction
        label.py           # Text.qml → label
        rect.py            # Rectangle.qml → rect
        image.py           # Image.qml → image
      binding.py           # Telemetry key mapper; font-map loader
      assets/
        image_conv.py      # PNG → LVGL RGB565 .bin encoder
        font_res.py        # Font tuple resolution
      schema.py            # skin.json schema definition and validation
      writer.py            # Output directory builder
  tests/
    fixtures/
      sample.mdash         # Minimal .mdash for unit tests
      sample_assets/
        abc123.png
    test_loader.py
    test_converter.py
    test_binding.py
    test_image_conv.py
    test_schema.py
  fonts.yaml.example       # Example font mapping file
```

### 7.3 Conversion Pipeline

```
   ┌─────────────┐
   │  .mdash     │ (input)
   └──────┬──────┘
          │ loader.load()
          ▼
   ┌─────────────────────────┐
   │  ParsedDash              │
   │  - screens[]             │
   │  - imageResources{}      │
   └──────┬──────────────────┘
          │ converter.convert()
          ▼
   ┌──────────────────────────────────────────────────┐
   │  For each Screen:                                │
   │    For each widget (DFS on children[]):           │
   │      dispatch to widgets/<type>.py               │
   │      → WidgetNode (type, geometry, style, bind)  │
   │    Collect asset references (fonts, images)      │
   └────────────┬─────────────────────────────────────┘
                │
       ┌────────┴────────────────┐
       │                         │
       ▼                         ▼
  assets/image_conv.py     assets/font_res.py
  PNG → RGB565 .bin         resolve tuple → .bin path
       │                         │
       └────────────┬────────────┘
                    │ writer.write()
                    ▼
          ┌─────────────────┐
          │  <output>/       │
          │    skin.json     │
          │    fonts/*.bin   │
          │    images/*.bin  │
          └─────────────────┘
```

### 7.4 Milestones

| Milestone | Deliverable | Acceptance criteria |
|---|---|---|
| **M1 — Core pipeline** | `loader.py`, `converter.py`, `widgets/label.py`, `writer.py`, `schema.py` | `convert` command produces valid `skin.json` for a `.mdash` containing only `Text.qml` widgets; `validate` passes |
| **M2 — Full widget support** | `widgets/rect.py`, `widgets/image.py`, `assets/image_conv.py` | All widget types in `992 GT3R.mdash` are either converted or produce `[WARN]` |
| **M3 — Binding & font mapping** | `binding.py`, `assets/font_res.py`, `--font-map` option | All telemetry keys from `mdash-format-analysis.md §2` are correctly mapped; unmapped keys produce `[WARN]` |
| **M4 — Firmware validation** | Firmware `skin_engine` loads output `skin.json` | Two skins from `992 GT3R.mdash` (Race + Qual screens) render correctly on device and switch without memory leaks |
| **M5 — Packaging & docs** | `pyproject.toml`, `README.md`, `fonts.yaml.example` | `pip install ./tools/mdash-builder` installs tool; `mdash-builder --help` works on Linux, macOS, Windows |

---

## 8. Acceptance Criteria

| # | Criterion |
|---|---|
| AC-1 | `mdash-builder convert --input 992_GT3R.mdash --output ./out` completes without error on the reference file. |
| AC-2 | Output `skin.json` is ≤ 30 KB and passes `mdash-builder validate --input ./out/skin.json`. |
| AC-3 | At least 2 screens (e.g., Race and Qual) are present in `skin.json`. |
| AC-4 | All telemetry bindings listed in `mdash-format-analysis.md §2` that have a firmware equivalent are present in the output with the correct `binding` and `format` fields. |
| AC-5 | All referenced PNG images are converted to valid LVGL RGB565 `.bin` files in `out/images/`. |
| AC-6 | Firmware `skin_engine` loads the output package without errors; no heap leak after iterative skin switches (measured via `heap_caps_get_free_size` before and after). |
| AC-7 | Running the tool twice on the same input produces bit-identical `skin.json`. |
| AC-8 | An unsupported widget type (e.g., `RpmBar.qml`) produces a `[WARN]` message but does not abort the conversion. |
| AC-9 | An unresolvable telemetry key produces a `[WARN]` message and renders as a static label in the output. |
| AC-10 | All unit tests pass on Python 3.10, 3.11, and 3.12. |

---

## 9. Open Questions

| # | Question | Owner |
|---|---|---|
| OQ-1 | Should the tool support `.mdash` files with nested child widgets (widgets inside panels)? The current format analysis found a flat first level per screen — needs verification with a wider sample. | Skin Author |
| OQ-2 | What is the target display resolution? `lv_conf.h` references 800×480; the `.mdash` uses 1280×720. Should the tool apply a scale factor (`--scale 0.625`) automatically? | Firmware Developer |
| OQ-3 | Should `schema_version` be bumped automatically or manually? Who owns the version registry? | Firmware Developer |
| OQ-4 | Are font `.bin` files expected to be pre-generated by the user (via `lv_font_conv`) and supplied in `--assets`, or should the tool shell out to `lv_font_conv` automatically? | Skin Author |
| OQ-5 | Is `blink` (from `effect.blinkEnabled`) a required feature for any current skins? If yes, the firmware needs a blink timer per widget, which is non-trivial. | Skin Author |

---

## 10. Glossary

| Term | Definition |
|---|---|
| `.mdash` | JSON file exported by SimHub Dash Studio; describes a complete dashboard with all screens, widgets, and telemetry bindings. |
| `skin.json` | Simplified runtime JSON format consumed by the ESP32-S3 `skin_engine`; output of the UI Builder. |
| Skin package | A directory containing `skin.json`, compiled fonts, and compiled images; deployed to the SD card. |
| `skin_engine` | ESP-IDF firmware component that reads a skin package from the SD card and creates LVGL widgets at runtime. |
| `render_engine_t` | Existing firmware component that maps telemetry data to LVGL widget text via registered bindings. |
| Transpile | The process of converting `.mdash` to `skin.json`, including JS expression discarding, asset conversion, and binding key remapping. |
| LVGL `.bin` | Pre-compiled binary format for LVGL fonts and images; generated offline by `lv_font_conv` (fonts) or custom RGB565 encoder (images). |
| Binding key | A `packet.field` string (e.g., `powertrain.rpm`) that uniquely identifies a telemetry value for the firmware's `render_engine_t`. |
