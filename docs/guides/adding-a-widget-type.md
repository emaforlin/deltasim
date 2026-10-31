# Adding a New Widget Type

This guide walks through the full process of adding a widget type to the skin engine. Every widget — from a static rectangle to a data-driven LED strip — follows the same four-layer pipeline:

```
skin.json  ──parse──▸  skin_widget_desc_t  ──build──▸  LVGL objects  ──bind──▸  render_engine
```

| Layer | File | Responsibility |
|-------|------|----------------|
| **Descriptor** | `skin_types.h` | Platform-independent C struct that holds the parsed JSON fields |
| **Parser** | `skin_parser.c` | Reads JSON into the descriptor |
| **Builder** | `skin_builder.c` | Creates LVGL objects, attaches config, registers bindings |
| **Render callback** | `render_engine.c` / `.h` | Called when telemetry changes; updates the LVGL object |

Static widgets (rect, image) only need the first three layers. Dynamic widgets add the fourth.

---

## 1. Define the descriptor (`skin_types.h`)

Add an enum value and a union member to `skin_widget_desc_t`:

```c
// Enum
typedef enum {
    ...
    SKIN_WIDGET_TYPE_GAUGE = 6,   // <-- new
} skin_widget_type_t;

// Union member inside skin_widget_desc_t
struct {
    char binding[64];
    float min_val, max_val;
    skin_color_t needle_color;
} gauge;
```

Keep this struct free of LVGL types — it must compile on the host for unit tests.

---

## 2. Parse from JSON (`skin_parser.c`)

In `parse_widget()`, add an `else if` branch for the new type string:

```c
} else if (strcmp(tstr, "gauge") == 0) {
    w->type = SKIN_WIDGET_TYPE_GAUGE;

    const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
    safe_strncpy(w->gauge.binding,
                 cJSON_IsString(jbind) ? jbind->valuestring : "",
                 sizeof(w->gauge.binding));

    w->gauge.min_val     = parse_field_float(jw, "min_val", 0.0f);
    w->gauge.max_val     = parse_field_float(jw, "max_val", 100.0f);
    w->gauge.needle_color = parse_color_field(jw, "needle_color");
}
```

Use the existing helpers: `parse_field_int`, `parse_field_float`, `parse_color_field`, `safe_strncpy`.

---

## 3. Build the LVGL object (`skin_builder.c`)

### 3a. Write a `build_*` function

```c
void build_gauge_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *obj) {
    // Style the LVGL object
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    // ... more LVGL setup ...

    // If this is a dynamic widget, register a telemetry binding (see step 4)
    if (desc->gauge.binding[0] != '\0' && engine->render) {
        const render_binding_entry_t *entry = render_binding_lookup(desc->gauge.binding);
        if (entry) {
            render_engine_bind(engine->render, (render_target_t)obj,
                               entry->packet_type, entry->formatter,
                               (const void *)(size_t)entry->field_offset,
                               render_cb_gauge);
        }
    }
}
```

### 3b. Add a `case` in `build_widget()`

```c
case SKIN_WIDGET_TYPE_GAUGE:
    widget = lv_obj_create(parent);   // or lv_bar_create, lv_image_create, etc.
    build_gauge_widget(engine, desc, widget);
    break;
```

The caller (`build_widget`) handles position, size, and opacity for you — just focus on widget-specific setup.

### Static widgets stop here

For a widget like `rect` that has no telemetry binding, you're done. No render callback, no config struct, no `render_engine_bind` call. Just parse, create the LVGL object, apply styles.

---

## 4. Render callback — making it dynamic (`render_engine.h` / `.c`)

Dynamic widgets need a callback that fires when new telemetry arrives. The render engine calls it with:

```c
void my_callback(render_target_t target, const char *text);
//                ^^^^^^^^^^^^^^          ^^^^^^^^^^^^
//                the lv_obj_t* you       the telemetry value
//                passed to bind()        as a formatted string (e.g. "7423")
```

### How the data flows

```
telemetry packet arrives
    │
    ▼
render_engine_update() iterates all bindings matching the packet type
    │
    ▼
formatter(data, ctx, buf)  ──▸  reads the field at `ctx` offset,
                                writes a string to buf (e.g. "7423")
    │
    ▼
if buf != cached value:
    update_cb(target, buf)  ──▸  YOUR callback, with the LVGL object and the text
```

The **formatter** converts a raw struct field into a string. The `ctx` pointer carries the `offsetof` into the telemetry struct, so a single `fmt_uint16` works for any `uint16_t` field. The **render engine caches** the last formatted string per binding and only calls your callback when the value actually changes.

### 4a. (Optional) Config struct for complex state

If your callback needs more than just the LVGL object — thresholds, ranges, colors — define a config struct and attach it via `lv_obj_set_user_data()`:

```c
// render_engine.h
typedef struct {
    float min_val, max_val;
    uint8_t needle_r, needle_g, needle_b;
} gauge_config_t;
```

Allocate and populate it in your `build_*` function:

```c
// skin_builder.c, inside build_gauge_widget()
gauge_config_t *cfg = malloc(sizeof(gauge_config_t));
if (cfg) {
    cfg->min_val   = desc->gauge.min_val;
    cfg->max_val   = desc->gauge.max_val;
    cfg->needle_r  = desc->gauge.needle_color.r;
    cfg->needle_g  = desc->gauge.needle_color.g;
    cfg->needle_b  = desc->gauge.needle_color.b;
    lv_obj_set_user_data(obj, cfg);
}
```

Then retrieve it in the callback:

```c
gauge_config_t *cfg = (gauge_config_t *)lv_obj_get_user_data(obj);
```

### 4b. Implement the callback

```c
// render_engine.c
void render_cb_gauge(render_target_t target, const char *text) {
    lv_obj_t *obj = (lv_obj_t *)target;
    gauge_config_t *cfg = (gauge_config_t *)lv_obj_get_user_data(obj);
    if (!cfg) return;

    float fval = strtof(text, NULL);

    // Map value to angle, update needle, change colors, etc.
    float ratio = (fval - cfg->min_val) / (cfg->max_val - cfg->min_val);
    int angle = (int)(ratio * 270.0f);  // 270-degree sweep
    // ... apply to LVGL arc, line, or canvas ...
}
```

Declare it in `render_engine.h`:

```c
void render_cb_gauge(render_target_t target, const char *text);
```

---

## 5. Add the JSON to the skin

```json
{
    "type": "gauge",
    "x": 100, "y": 200,
    "w": 150, "h": 150,
    "binding": "powertrain.rpm",
    "min_val": 0,
    "max_val": 8000,
    "needle_color": "#FFFF0000"
}
```

Available binding keys are defined in the `binding_table[]` array in `render_formatters.c` (e.g. `powertrain.rpm`, `electronics.tc_level`, `session.position`).

---

## Checklist

| Step | File(s) | Static | Dynamic |
|------|---------|:------:|:-------:|
| Add enum value | `skin_types.h` | x | x |
| Add union member | `skin_types.h` | x | x |
| Parse JSON fields | `skin_parser.c` | x | x |
| Write `build_*` function | `skin_builder.c` | x | x |
| Add `case` in `build_widget()` | `skin_builder.c` | x | x |
| Define config struct | `render_engine.h` | | x |
| Implement render callback | `render_engine.c` | | x |
| Call `render_engine_bind()` | `skin_builder.c` | | x |
| Add JSON to skin file | `skin.json` | x | x |

---

## Reference: existing widget types

The keys each type accepts are in [skin-widgets.md](../architecture/skin-widgets.md). A new type gets its section there too.

| Type | Static/Dynamic | Config struct | Callback | Key features |
|------|:-:|---|---|---|
| `rect` | Static | none | none | Background + border styling |
| `image` | Static | none | none | Loads `.bin` asset by path |
| `label` | Dynamic | none | `render_cb_label` | Direct `lv_label_set_text` — simplest dynamic widget |
| `bar` | Dynamic | `bar_thresholds_t` | `render_cb_bar` | Value + threshold-based indicator color |
| `indicator` | Dynamic | `indicator_config_t` | `render_cb_indicator` | Bitmask or threshold → on/off color |
| `led_strip` | Dynamic | `led_strip_config_t` | `render_cb_led_strip` (+ `render_engine_tick`) | Outside-in (default) or left-to-right fill, up to 20 LEDs; colors per LED (`leds`) or by threshold band; blink above a value, with optional `blink_color`, that runs without packets. Keys: [skin-widgets.md](../architecture/skin-widgets.md#led_strip) |
