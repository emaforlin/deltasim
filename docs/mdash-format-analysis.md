# `.mdash` Format Analysis for Dynamic Dashboard Skins

## 1. What is the `.mdash` file?

The file `992 GT3R.mdash` is **plain JSON** exported by the **SimHub Dash Studio** app (a visual dashboard editor for sim racing). Despite the `.mdash` extension, its content is 100% valid JSON — 7985 lines and ~340 KB.

### Node Hierarchy

```mermaid
graph TD
    W["Window.qml (root)"] --> S1["Screen.qml – 'Race'"]
    W --> S2["Screen.qml – 'Qual'"]
    S1 --> R1["Rectangle.qml – gap indicator"]
    S1 --> I1["Image.qml – background"]
    S1 --> T1["Text.qml – 'bb' (brake bias)"]
    S1 --> T2["Text.qml – 'oil temp'"]
    S1 --> T3["Text.qml – 'gear'"]
    S1 --> T4["Text.qml – 'speed'"]
    S1 --> RB1["RpmBar.qml – RPM bar"]
```

### Widget Types Found

| `type` | Purpose | Key properties |
|---|---|---|
| `Window.qml` | Root container (1280×720) | `window.GUID`, `imageResources[]`, `version` |
| `Screen.qml` | Full screen / page | `name` ("Race", "Qual"), `guides[]` |
| `Text.qml` | Text label | `text.fontFamily`, `fontSize`, `fontWeight`, `fontColor`, `horizontalAlignment` |
| `Rectangle.qml` | Rectangle with background/border | `backgroundColor`, `borderColor/Width/Radius` |
| `Image.qml` | Background image / asset | `image.src` → `"MD5/xxx.png"` |
| `RpmBar.qml` | Specialized RPM bar | telemetry RPM bindings |

### Common Per-Widget Properties

Every widget contains these sections:

```json
{
    "id": 141,
    "name": "bb",
    "type": "Text.qml",
    "general": {
        "x": 978, "y": 525, "width": 140, "height": 54,
        "visible": true, "locked": false,
        "backgroundColor": { "color": "#00000000", "type": "SOLID" },
        "borderColor": { "..." }, "borderRadius": 0, "borderWidth": 0
    },
    "effect": {
        "opacity": 100, "rotation": 0,
        "blinkEnabled": false, "blinkDelay": 250,
        "outerShadow": { "..." }, "innerShadow": { "..." }
    },
    "binding": { /* data bindings */ },
    "text": { /* Text.qml only */ },
    "image": { /* Image.qml only */ },
    "children": [ /* child widgets, recursive */ ]
}
```

---

## 2. The `.mdash` Binding System

The `.mdash` format uses a sophisticated data-binding system based on **METHOD_CHAINING** with inline JavaScript expressions:

```json
"binding": {
    "text.text": {
        "methods": [
            "Telemetry.get(\"v1/gameData/BrakeBias\").value",
            "((r=Number(_result),fc=(...))=>isNaN(r)?undefined:fc(r, 1))()"
        ],
        "type": "METHOD_CHAINING"
    }
}
```

Each binding consists of:
1. **Step 1**: Retrieve a telemetry value (`Telemetry.get("path").value`)
2. **Step 2+**: Transform the result (`_result`) with inline formatters (rounding, time formatting, etc.)

### Telemetry Keys Found in the `.mdash`

| `.mdash` key | Equivalent in `telemetry_protocol.h` | Packet |
|---|---|---|
| `v1/gameData/RPM` | `telemetry_powertrain_t.rpm` | `TELEM_PKT_POWERTRAIN` |
| `v1/gameData/Speed` | `telemetry_powertrain_t.speed_kph` | `TELEM_PKT_POWERTRAIN` |
| `v1/gameData/Gear` | `telemetry_powertrain_t.gear` | `TELEM_PKT_POWERTRAIN` |
| `v1/gameData/BrakeBias` | — (not in current packets) | — |
| `v1/gameData/Fuel` | `telemetry_powertrain_t.fuel_kg` | `TELEM_PKT_POWERTRAIN` |
| `v1/gameData/FuelTemp` | — | — |
| `v1/gameData/OilPressure` | — | — |
| `v1/gameData/WaterTemp` | `telemetry_powertrain_t.water_temp_c` | `TELEM_PKT_POWERTRAIN` |
| `v1/gameData/WaterPress` | — | — |
| `v1/gameData/GAP` | — (computable from Session) | — |
| `v1/gameData/LastLapTime` | `telemetry_session_t.last_lap_time_ms` | `TELEM_PKT_SESSION` |
| `v1/gameData/TyrePressure*` | — (not in current packets) | — |
| `v1/gameData/TC` / `ABS` | `telemetry_electronics_t.tc_level` / `abs_level` | `TELEM_PKT_ELECTRONICS` |

---

## 3. Can `.mdash` Be Used Directly on the ESP32-S3?

### Critical Issues

> [!CAUTION]
> **JSON size**: 340 KB of plain text requires ~340 KB of RAM just to read, plus ~500–700 KB for the cJSON DOM tree. Total: **~1 MB of RAM** for parsing alone. Feasible with PSRAM, but tight.

> [!WARNING]
> **JavaScript expressions**: The bindings use inline JavaScript (arrow functions, closures, `_data`, `_result`). The ESP32-S3 **has no JS engine**. You would need to either:
> - Implement an embedded JS interpreter (far too complex), or
> - Ignore the expressions and map only the telemetry keys to compiled C formatters.

> [!WARNING]
> **QML types**: Types like `RpmBar.qml`, `LinearGauge.qml`, etc. are custom SimHub Dash Studio components. There are no direct 1:1 equivalents in LVGL — each one would need to be implemented.

### What Can Be Reused from the `.mdash`

| Aspect | Reusable | Notes |
|---|---|---|
| Screen/widget hierarchy | ✔ | The `Screen → children[]` structure maps well to `lv_scr_load()` and `lv_obj_create()` |
| Positions and sizes (x, y, w, h) | ✔ | Directly usable with `lv_obj_set_pos()`, `lv_obj_set_size()` |
| Colors (background, border, text) | ✔ | Parse hex → `lv_color_hex()` |
| Typography (family, size, weight) | ⚠ | Font name (`"Alibaba PuHuiTi"`) must be mapped to a pre-compiled LVGL `.bin` file |
| Text alignment | ✔ | `AlignCenter` → `LV_TEXT_ALIGN_CENTER`, etc. |
| Opacity / visibility | ✔ | `lv_obj_set_style_opa()`, `lv_obj_add/clear_flag(LV_OBJ_FLAG_HIDDEN)` |
| Image sources (`MD5/xxx.png`) | ⚠ | Images must be converted to LVGL `.bin` format; MD5 hashes need mapping to readable names |
| Bindings (telemetry key) | ⚠ | Only the first part (`Telemetry.get("path")`) — the rest (JS) is discarded |
| Effects (shadow, blur, blink) | ⚠ | LVGL supports basic shadows but not native blur or blink |

---

## 4. Recommended Approach: `.mdash` as Design Format → Transpiled to Runtime Format

Instead of parsing the `.mdash` directly on the ESP32, the best strategy is to use it as a **design-time format** with a conversion pipeline:

```mermaid
graph LR
    A["SimHub Dash Studio<br/>(visual design)"] -->|exports| B[".mdash (JSON)"]
    B -->|PC tool<br/>Python/Rust| C["skin.json (simplified)<br/>or skin.skn (binary)"]
    C -->|SD card| D["ESP32-S3<br/>skin_engine"]
    D -->|creates| E["LVGL widgets"]
    D -->|registers| F["render_engine_t"]
```

### Step 1: Conversion Tool (PC-side)

A Python script that:
1. Reads the `.mdash`
2. Extracts the widget hierarchy with geometry and styles
3. Maps binding keys (`v1/gameData/RPM`) to compact binding IDs
4. Converts PNG images → LVGL `.bin` (RGB565)
5. Outputs a simplified file (clean JSON or binary `.skn`)

### Step 2: Simplified Runtime Format

```json
{
    "name": "992 GT3R",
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
                    "name": "speed",
                    "x": 550, "y": 201, "w": 179, "h": 131,
                    "font": "fonts/puhuiti_55.bin",
                    "text_color": "#FFFFFF",
                    "align": "center",
                    "binding": "powertrain.speed_kph",
                    "format": "float0"
                },
                {
                    "type": "label",
                    "name": "gear",
                    "x": 595, "y": 320, "w": 89, "h": 89,
                    "font": "fonts/puhuiti_72.bin",
                    "text_color": "#FFFFFF",
                    "align": "center",
                    "binding": "powertrain.gear",
                    "format": "gear"
                },
                {
                    "type": "rect",
                    "x": 786, "y": 384, "w": 180, "h": 89,
                    "bg_color": "#AE0000",
                    "visible_binding": "session.gap > 0"
                }
            ]
        }
    ],
    "fonts": {
        "puhuiti_55": "fonts/puhuiti_55.bin",
        "puhuiti_72": "fonts/puhuiti_72.bin"
    }
}
```

### Binding-to-`render_engine_t` Mapping

The `"binding"` field in the simplified format uses a direct convention:

| `binding` string | `packet_type` | `formatter` | `ctx` (offset) |
|---|---|---|---|
| `powertrain.rpm` | `TELEM_PKT_POWERTRAIN` | `fmt_uint16` | `offsetof(telemetry_powertrain_t, rpm)` |
| `powertrain.speed_kph` | `TELEM_PKT_POWERTRAIN` | `fmt_float0` | `offsetof(..., speed_kph)` |
| `powertrain.gear` | `TELEM_PKT_POWERTRAIN` | `fmt_gear` | — |
| `session.last_lap_time_ms` | `TELEM_PKT_SESSION` | `fmt_uint32` | `offsetof(telemetry_session_t, last_lap_time_ms)` |
| `electronics.tc_level` | `TELEM_PKT_ELECTRONICS` | `fmt_uint8` | `offsetof(telemetry_electronics_t, tc_level)` |

---

## 5. Comparison: Direct `.mdash` vs. Transpiled Format

| Criterion | Direct `.mdash` | Transpiled format |
|---|---|---|
| RAM for parsing | ~1 MB (large JSON) | ~15–30 KB (simple JSON) or ~5 KB (.skn) |
| Parser complexity | High (JS expressions, custom QML types) | Low (flat schema, simple binding keys) |
| Compatibility with `render_engine_t` | Requires JS→C translation layer | Direct mapping to existing formatters |
| Design experience | Design in SimHub → export | Design in SimHub → convert → load |
| Assets (images) | Referenced by MD5 hash | Converted to LVGL `.bin` with readable names |
| Multi-screen support | ✔ (has `Screen.qml`) | ✔ (array of `screens`) |

---

## 6. Conclusion

> [!IMPORTANT]
> **Yes, you can use `.mdash` as a design format**, but **not directly on the ESP32**. The recommended path is:
> 1. **Design** the dashboard in SimHub Dash Studio (or a similar editor that exports `.mdash`)
> 2. **Transpile** the `.mdash` to a lightweight format with a Python/CLI tool
> 3. **Load** the simplified format on the ESP32 from the SD card
> 4. The ESP32's `skin_engine` creates LVGL widgets and registers bindings with `render_engine_t`

This gives you the best of both worlds:
- **Visual editor** for designing dashboards without writing code
- **Efficient runtime** on the ESP32 with minimal RAM usage
- **Full compatibility** with your existing stack (LVGL + render_engine + telemetry_protocol)

### Suggested Next Steps

- [ ] Define the simplified runtime format schema (JSON or binary `.skn`)
- [ ] Write the `.mdash` → runtime format conversion script (Python)
- [ ] Implement the `skin_engine` component in `fw/components/` to parse the runtime format and create LVGL widgets
- [ ] Add a binding key → formatter + offset registry to `render_engine`
- [ ] Test with both screens from `992 GT3R.mdash` ("Race" and "Qual")
