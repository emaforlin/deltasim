# Skin widgets

What each widget in `skin.json` accepts and how the dash shows it: `label`, `rect`,
`image`, `bar`, `indicator` and `led_strip`. How a skin is found, switched and rolled back
is in [skin-switch.md](skin-switch.md); how to add a new widget type is in
[adding-a-widget-type.md](../guides/adding-a-widget-type.md).

## The skin file

```jsonc
{
  "schema_version": 1, // required, must be 1
  "name": "my_skin",
  "resolution": [1024, 600],
  "pages": [
    {
      "name": "Race",
      "bg_color": "#000000FF",
      "widgets": [
        /* … */
      ],
    },
  ],
}
```

| Key                | Meaning                                                                                                 |
| ------------------ | ------------------------------------------------------------------------------------------------------- |
| `schema_version`   | Must be `1`, or the skin is rejected (`SKIN_PARSE_ERR_VERSION`).                                        |
| `name`             | Free text, up to 63 characters. The skin is addressed by its directory name, not by this.               |
| `resolution`       | `[w, h]`. Every page is built at this size.                                                             |
| `pages`            | Required, at least one (`SKIN_PARSE_ERR_NO_PAGE`). Up to 4 (`SKIN_MAX_PAGES_DESC`); extras are dropped. |
| `pages[].name`     | Shown in debug output. Up to 63 characters.                                                             |
| `pages[].bg_color` | Page background; its alpha is honoured.                                                                 |
| `pages[].widgets`  | Up to 64 per page (`SKIN_MAX_WIDGETS_DESC`); extras are dropped. A page without the list is empty.      |

### Limits across the skin

- **Bindings:** the render engine holds 64 (`RENDER_MAX_BINDINGS`) for the whole skin, all
  pages together. Each `label`, `bar`, `indicator` and `led_strip` with a known `binding`
  takes one. Past 64 the binding is dropped and that widget never updates; only a
  `RENDER_ENGINE_DEBUG` build logs it.
- **Assets:** up to 16 distinct font and image files (`SKIN_MAX_ASSETS`), each up to 2 MiB
  (`SKIN_ASSET_MAX_SIZE`). The same path used twice is loaded once.

## Keys every widget takes

| Key       | Default | Meaning                                                                                                         |
| --------- | ------- | --------------------------------------------------------------------------------------------------------------- |
| `type`    | none    | `label`, `rect`, `image`, `bar`, `indicator` or `led_strip`. Any other value creates nothing, without an error. |
| `x`, `y`  | 0       | Top-left corner in pixels, relative to the page.                                                                |
| `w`, `h`  | 0       | Size in pixels. 0 or less sizes the widget to its content (`LV_SIZE_CONTENT`).                                  |
| `opacity` | 255     | 0 (invisible) to 255 (opaque), applied to the whole widget on top of its colors' alpha.                         |

## Colors

Colors are **`#RRGGBBAA`** strings: `#000000FF` is opaque black, `#FF000080` is red at 50 %.

- The alpha is honoured by `rect` (fill and border), the `indicator` border, `label`
  (text), the `bar` background and the page background. The `indicator` fill colors, the
  `bar` fill and every `led_strip` color are drawn opaque: their alpha is ignored. Use
  `opacity` to fade those.
- **A missing or invalid color** in the keys below is not an error. It decodes to
  `#FF000000`, red with alpha 0: invisible where the alpha is honoured, solid red where it
  is not (`indicator` colors, `bar` thresholds, `led_strip` `bg_color_off` and
  `thresholds`). Before #100 the same fallback was opaque black; write every color
  explicitly.
- The `led_strip` keys `leds` and `blink.blink_color` are strict: a bad color there
  rejects the skin (see [led_strip validation](#validation)).

## Bindings

A `binding` names one telemetry field. The table is `binding_table[]` in
`libs/render_engine/render_formatters.c`. An unknown key logs `Unknown binding key` and
leaves the widget static.

The widget receives the field as text, formatted as below. `bar`, `indicator` and
`led_strip` read that text back as a number, so a binding whose text is not a number
(`powertrain.gear` shows `R` and `N`, the lap times show `m:ss.mmm`) reads as 0 there, or
as the leading digits only.

| Key                                                                                                 | Packet      | Text                                               | No value   |
| --------------------------------------------------------------------------------------------------- | ----------- | -------------------------------------------------- | ---------- |
| `powertrain.rpm`                                                                                    | powertrain  | integer                                            |            |
| `powertrain.gear`                                                                                   | powertrain  | `R`, `N`, `1`…                                     |            |
| `powertrain.speed_kph`                                                                              | powertrain  | integer (truncated)                                | `--`       |
| `powertrain.fuel_remaining`, `fuel_per_lap`, `laps_remaining_on_fuel`, `water_temp_c`, `oil_temp_c` | powertrain  | one decimal                                        | `--`       |
| `powertrain.fuel_used`                                                                              | powertrain  | one decimal, liters: see [below](#fuel-used)       | `--`       |
| `powertrain.throttle_pct`, `brake_pct`, `clutch_pct`                                                | powertrain  | integer 0–100                                      |            |
| `session.current_lap_time`, `best_lap_time`, `last_lap_time`, `predicted_lap_time`                  | session     | `m:ss.mmm`                                         | `-:--.---` |
| `session.current_sector_time`, `last_sector_time`                                                   | session     | `m:ss.mmm`                                         | `-:--.---` |
| `session.delta_time`                                                                                | session     | `+s.mmm` / `-s.mmm`, always signed                 |            |
| `session.current_lap`, `position`, `total_cars`                                                     | session     | integer                                            |            |
| `session.total_laps`                                                                                | session     | integer                                            | `--`       |
| `electronics.abs_level`, `tc_level`, `tc_cut`, `engine_map`                                         | electronics | integer                                            |            |
| `electronics.flags`                                                                                 | electronics | integer, a bitmask: see [below](#electronicsflags) |            |
| `electronics.brake_temp_fl`, `brake_temp_fr`, `brake_temp_rl`, `brake_temp_rr`                      | electronics | one decimal, °C                                    | `--`       |
| `tyres.temp_fl`, `temp_fr`, `temp_rl`, `temp_rr`, `pressure_fl`…`pressure_rr`                       | tyres       | one decimal                                        | `--`       |
| `tyres.compound`                                                                                    | tyres       | integer                                            | `--`       |
| `session_id.track_name`, `car_model`                                                                | session_id  | text                                               |            |
| `session_id.session_type`                                                                           | session_id  | integer                                            | `--`       |

The engine caches each binding's text in 16 bytes (`RENDER_MAX_TEXT_LEN`), so a value is
cut at 15 characters: a long `track_name` or `car_model` shows truncated.

Only widgets on the page that is shown are updated. A page that comes back is refreshed
with the latest value of every packet.

### No value

A field the game does not have, or has not set yet, shows the text in the last column
instead of a number:

- A time shows `-:--.---` when it is 0, or longer than 24 h (`TELEM_TIME_MAX_MS`).
- A decimal value, and `speed_kph`, show `--` when they are not a finite number.
- `session.total_laps` shows `--` when it is 0: a timed session, or a game with no lap count.
- `tyres.compound` and `session_id.session_type` show `--` when they are 255.

A key with an empty cell has no such text: `session.current_lap` shows `0` before the first
lap is done. A `bar`, `indicator` or `led_strip` reads `--` and `-:--.---` as 0. The text
is fixed: a skin cannot change it.

What has no value depends on the game:

- **ACC:** `oil_temp_c` and `total_laps` always, `fuel_used` in the menus, a lap time until
  that lap exists, `tyres.compound` when its name says neither wet nor dry, and
  `session_type` in a time attack, drift, drag or hot stint session.
- **iRacing:** the sector times, the brake temperatures and `tyres.compound` always, a lap
  time until that lap exists, and `session.predicted_lap_time` until there is a best lap in
  the session and a valid delta.
- **Assetto Corsa (AC1):** `water_temp_c`, `oil_temp_c`, `fuel_per_lap`,
  `laps_remaining_on_fuel`, `session.current_sector_time` and `session.predicted_lap_time`
  always, `total_laps` in a timed session, `fuel_used` in the menus, a lap time until that
  lap exists, `tyres.compound` when the game names no tyre, and `session_type` in a time
  attack, drift or drag session. `session.delta_time` has no placeholder and reads `+0.000`:
  AC1 publishes no delta.

`abs_level`, `tc_level`, `tc_cut` and `engine_map` show `0` on a car without that control,
and always from AC1, which publishes none of them.

### Fuel used

`powertrain.fuel_used` is the fuel the current stint has used, in liters, the unit of
`fuel_remaining`. It shows `0.0` when the stint starts and grows as the tank drains.

- A refuel starts a new stint at `0.0`: the fuel level rising by more than 0.1 liters
  (`StintFuelTracker::kRefuelThreshold`). A smaller rise is ignored.
- A new session starts a new stint at `0.0`, whatever the tank holds.
- A stop without fuel keeps the stint: the value holds until the car drives on.
- It shows `--` when the game has no fuel level, in ACC's menus, and with an exporter or
  recording older than this field.

The exporter derives it from the fuel level for every game, so they all count the stint
the same way. A new session is a new `SessionNum` or `SubSessionID` in iRacing, a new
session type or session index in ACC, and a new session type in AC1, which has no session
index; in ACC and AC1 a pass through the menus is one too. During an ACC or AC1 replay it
holds the live stint's value.

### `electronics.flags`

One byte; each bit is one state. The bits are the `TELEM_FLAG_*` macros in
`libs/protocol/telemetry_protocol.h`, set by the exporter in
`telemetry_exporter/io/packer/telemetry_packer.cpp`.

| Bit | `bitmask` | Macro                         | On when                        |
| --- | --------- | ----------------------------- | ------------------------------ |
| 0   | 1         | `TELEM_FLAG_IGNITION`         | ignition is on                 |
| 1   | 2         | `TELEM_FLAG_STARTER`          | the starter is engaged         |
| 2   | 4         | `TELEM_FLAG_PIT_LIMITER`      | the pit limiter is on          |
| 3   | 8         | `TELEM_FLAG_ABS_ACTIVE`       | ABS is working                 |
| 4   | 16        | `TELEM_FLAG_TC_ACTIVE`        | traction control is working    |
| 5   | 32        | `TELEM_FLAG_HEADLIGHTS`       | the headlights are on          |
| 6   | 64        | `TELEM_FLAG_FLASH_HEADLIGHTS` | the headlights flash is active |

A flash with the headlights off sets bit 6 alone. Bit 7 is unused. Read one with an
[`indicator`](#indicator) and its `bitmask`.

From iRacing, bits 1, 4 and 5 are always 0: iRacing publishes no starter, traction control
intervention or headlights state. From ACC, bit 5 is on at every light switch position but
off. From AC1, bits 0, 1, 5 and 6 are always 0: AC1 publishes no ignition, starter or
lights.

## `label`

Text: fixed, or a telemetry value.

```jsonc
{
  "type": "label",
  "x": 440,
  "y": 240,
  "w": 144,
  "h": 120,
  "font": "fonts/gear_96.bin",
  "text_color": "#FFFFFFFF",
  "align": "center",
  "binding": "powertrain.gear",
  "static_text": "-",
}
```

| Key           | Default               | Meaning                                                                                                                                     |
| ------------- | --------------------- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| `font`        | none                  | Path of an LVGL binary font (`.bin`), relative to the skin's directory, up to 63 characters. Without it the label uses LVGL's default font. |
| `text_color`  | see [Colors](#colors) | Text color; its alpha is honoured.                                                                                                          |
| `align`       | `"left"`              | `"left"`, `"center"` or `"right"`. Any other value is left. It aligns inside `w`, so it needs a `w`.                                        |
| `binding`     | none                  | Telemetry key. The label then shows the formatted value.                                                                                    |
| `static_text` | `"---"`               | The text without a `binding`, or until the first value arrives. Up to 63 characters.                                                        |
| `format`      | none                  | Read and stored, but not used: the text format comes from the binding.                                                                      |

A `font` file that is missing or is not an LVGL binary font fails the skin's asset load:
at boot the error screen shows, on a `SET_SKIN` the current skin stays up.

## `rect`

A filled rectangle with an optional border. Static.

```jsonc
{
  "type": "rect",
  "x": 20,
  "y": 20,
  "w": 300,
  "h": 120,
  "bg_color": "#1A1A1AFF",
  "border_color": "#3B82F6FF",
  "border_width": 2,
  "radius": 8,
}
```

| Key            | Default               | Meaning                            |
| -------------- | --------------------- | ---------------------------------- |
| `bg_color`     | see [Colors](#colors) | Fill; its alpha is honoured.       |
| `border_color` | see [Colors](#colors) | Border; its alpha is honoured.     |
| `border_width` | 0                     | Border width in pixels, 0 to 255.  |
| `radius`       | 0                     | Corner radius in pixels, 0 to 255. |

## `image`

An image from the skin's directory. Static.

```jsonc
{ "type": "image", "x": 0, "y": 0, "src": "img/background.bin" }
```

| Key   | Default | Meaning                                                                                       |
| ----- | ------- | --------------------------------------------------------------------------------------------- |
| `src` | none    | Path of an LVGL binary image (`.bin`), relative to the skin's directory, up to 63 characters. |

With `w` and `h` at 0 the widget takes the image's size. A `src` that is missing, or a file
the dash can't draw (see [Image files](#image-files)), fails the skin's asset load, as a bad
`font` does: at boot the error screen shows, and on `SET_SKIN` / `RELOAD_SKIN` the previous
skin comes back. An `image` without `src` is an empty widget.

### Image files

An LVGL v9 binary image: a 12-byte header (magic `0x19`, color format, flags, width, height,
stride), then the pixels. The dash takes two color formats, uncompressed:

| `cf`   | Format   | Pixel data after the header                                             | The editor writes it for     |
| ------ | -------- | ----------------------------------------------------------------------- | ---------------------------- |
| `0x12` | RGB565   | `stride × h` bytes of little-endian RGB565                              | an image with every pixel opaque |
| `0x14` | RGB565A8 | the same RGB565 plane, then `(stride / 2) × h` bytes of 8-bit alpha     | an image with any transparency |

In an RGB565A8 image the transparent pixels show what is under the image: the page
background, a `rect`, an earlier widget.

The limit is 2 MiB per file (`SKIN_ASSET_MAX_SIZE`). A full-screen 1024×600 RGB565A8 image is
12 + 1 228 800 + 614 400 = 1 843 212 bytes.

Any other file is refused at asset load, with an error logged under the `SKIN_ASSETS` tag
that names the file:

| The file                                                                    | Log                                                          | Error screen                   |
| --------------------------------------------------------------------------- | ------------------------------------------------------------ | ------------------------------ |
| has a bad magic, is shorter than the header, or has a stride under `2 × w`  | `Invalid image header in '<path>'`                           | `corrupt asset`                |
| uses another color format: RGB888, ARGB8888, A8, …                          | `Unsupported image color format 0x10 in '<path>' (allowed: …)` | `unsupported image format`   |
| is compressed (RLE or LZ4: the dash builds neither decoder)                 | `Compressed image '<path>' (flags 0x0008): …`                | `unsupported image format`     |
| has less pixel data than its header declares                               | `Truncated image '<path>': … bytes of pixel data, header needs …` | `asset too small or too large` |

An accepted image logs `Loaded image '<src>' <w>x<h> <format> (<bytes> bytes)`.

An image converted by hand, for example with LVGL's `LVGLImage.py`, loads only in these two
formats and uncompressed. Otherwise, re-export it through the editor.

## `bar`

A bar filled in proportion to a telemetry value, its fill colored by bands.

```jsonc
{
  "type": "bar",
  "x": 40,
  "y": 520,
  "w": 300,
  "h": 24,
  "binding": "powertrain.throttle_pct",
  "min_val": 0,
  "max_val": 100,
  "bg_color": "#222222FF",
  "thresholds": [
    { "value": 0, "color": "#00FF00FF" },
    { "value": 90, "color": "#FF0000FF" },
  ],
}
```

| Key                  | Default               | Meaning                                                                                                                                                                                                                 |
| -------------------- | --------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `binding`            | none                  | Telemetry key. Without it the bar stays at `min_val`.                                                                                                                                                                   |
| `min_val`, `max_val` | 0, 100                | Range. Both are truncated to integers, and so is the value: a bar over 0..1 cannot show fractions. Not checked against each other.                                                                                      |
| `bg_color`           | see [Colors](#colors) | Background (the empty part); its alpha is honoured.                                                                                                                                                                     |
| `thresholds`         | none                  | Up to 8 `{value, color}` bands, in ascending order; extras are dropped. The fill takes the color of the last band whose `value` the current value reaches, or the first band below all of them. Their alpha is ignored. |
| `direction`          | 0                     | Read and stored, but not used.                                                                                                                                                                                          |

The bar is horizontal when `w` is at least `h` and fills from the left; otherwise it is
vertical and fills from the bottom (LVGL's automatic orientation). Without `thresholds`
the fill keeps the LVGL theme's color.

## `indicator`

A [`rect`](#rect) whose fill switches between two colors: on a bit of a bitmask, or on a
threshold.

```jsonc
{
  "type": "indicator",
  "x": 900,
  "y": 20,
  "w": 80,
  "h": 40,
  "binding": "electronics.flags",
  "bitmask": 4, // TELEM_FLAG_PIT_LIMITER
  "color_on": "#3B82F6FF",
  "color_off": "#222222FF",
  "border_color": "#FFFFFFFF",
  "border_width": 2,
  "radius": 8,
}
```

| Key            | Default               | Meaning                                                                                                                          |
| -------------- | --------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| `binding`      | none                  | Telemetry key. Without it the indicator stays at `color_off`.                                                                    |
| `bitmask`      | 0                     | 1 to 255: **bitmask mode**, on when `value & bitmask` is not 0. For `electronics.flags`, see the [bit table](#electronicsflags). |
| `threshold_on` | 0                     | With `bitmask` 0 or absent: **threshold mode**, on when `value >= threshold_on`. Ignored in bitmask mode.                        |
| `color_on`     | see [Colors](#colors) | Color when on. Its alpha is ignored.                                                                                             |
| `color_off`    | see [Colors](#colors) | Color when off, and before the first value. Its alpha is ignored.                                                                |
| `border_color` | see [Colors](#colors) | Border, as in `rect`; its alpha is honoured.                                                                                     |
| `border_width` | 0                     | Border width in pixels, 0 to 255, as in `rect`.                                                                                  |
| `radius`       | 0                     | Corner radius in pixels, 0 to 255, as in `rect`. Half of `w` and `h` on a square gives a round light.                            |

- A `bitmask` with several bits set is on when **any** of them is set: `24` (8 + 16) is on
  while ABS or TC is working.
- In bitmask mode the value is cut to its low byte. `bitmask` is too: 256 becomes 0, and
  the indicator then is always on (threshold mode at 0).
- In threshold mode with no `threshold_on`, any value of 0 or more is on.
- The shape is the `rect`'s: without `border_width` and `radius` it is a plain, square
  block. Only the fill color changes with the value.
- Before these keys existed the block showed the LVGL theme's border and rounded
  corners; an older skin now shows a square block without a border.

## `led_strip`

A row of round LEDs bound to one telemetry value, typically `powertrain.rpm`.

```jsonc
{
  "type": "led_strip",
  "x": 40,
  "y": 170,
  "w": 944,
  "h": 36,
  "binding": "powertrain.rpm",
  "min_val": 1000,
  "max_val": 8000,
  "led_count": 20,
  "gap": 8,
  "bg_color_off": "#222222FF",
  "fill_mode": "outside_in",
  "thresholds": [
    { "value": 1000, "color": "#00FF00FF" },
    { "value": 5000, "color": "#FFFF00FF" },
    { "value": 7000, "color": "#FF0000FF" },
  ],
  "leds": ["#00FF00FF", "...one per LED..."],
  "blink": {
    "blink_above": 7500,
    "blink_color": "#3399FFFF",
    "on_time": 200,
    "off_time": 225,
  },
}
```

### Keys

| Key                  | Default               | Meaning                                                                                                                                                                                  |
| -------------------- | --------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `binding`            | none                  | Telemetry key. Without it the strip never lights.                                                                                                                                        |
| `min_val`, `max_val` | 0, 100                | Value range. At or below `min_val` nothing is lit; at `max_val` and above every LED is lit. `min_val` must be below `max_val`.                                                           |
| `led_count`          | 0                     | Number of LEDs, 1 to 20 (`LED_STRIP_MAX_LEDS`); above 20 it is clamped. If it is absent, the strip has no LEDs and the parser logs a warning.                                            |
| `gap`                | 0                     | Pixels between LEDs. The LED diameter is the widget's `h`.                                                                                                                               |
| `bg_color_off`       | see [Colors](#colors) | Color of an unlit LED.                                                                                                                                                                   |
| `fill_mode`          | `"outside_in"`        | `"outside_in"`: LEDs light in pairs from both ends toward the center, and for an odd count the center LED lights last, at `max_val`. `"left_to_right"`: one LED at a time from the left. |
| `thresholds`         | none                  | Up to 8 `{value, color}` bands, in ascending order. They color the lit LEDs when there is no `leds` list. A bad color takes the [fallback](#colors).                                     |
| `leds`               | none                  | One color per LED, from left to right, whatever the fill order. A list shorter than `led_count` repeats its last entry. It takes precedence over `thresholds`.                           |
| `blink`              | see below             | An object that sets the blink, or `false` for a strip that never blinks. Without it the strip still blinks once full: at `max_val`, 200 ms on, 225 ms off, in the LEDs' own colors.      |

A strip with neither `thresholds` nor `leds` is built, but it never lights. Every color of
a strip is drawn opaque.

#### The `blink` object

All its keys are optional; `"blink": {}` is the same as no `blink` key.

| Key           | Default   | Meaning                                                                              |
| ------------- | --------- | ------------------------------------------------------------------------------------ |
| `blink_above` | `max_val` | At or above this value the lit LEDs blink. Must lie between `min_val` and `max_val`. |
| `blink_color` | none      | Color of the lit LEDs during the on phase. Without it they blink in their own color. |
| `on_time`     | 200       | Milliseconds of the on phase, 50 to 5000.                                            |
| `off_time`    | 225       | Milliseconds of the off phase, 50 to 5000.                                           |

The limits are `LED_STRIP_BLINK_MS_MIN` and `LED_STRIP_BLINK_MS_MAX` in `render_led_strip.h`.
The board's render loop ticks about every 30 ms and the panel draws a frame about every
46 ms. The 50 ms floor keeps every phase longer than a tick, but phases under about 100 ms
still look uneven on the panel.

### Colors from `thresholds`

Each LED takes the band of the value at the middle of its fill step. That value is
`min_val + (max_val - min_val) * (rank + 0.5) / steps`. The rank is the LED's place in
the fill order. `steps` is `led_count` for `left_to_right` and `ceil(led_count / 2)` for
`outside_in`. A value below every band takes the first band.

- With `left_to_right`, the rank is the LED's index, so the colors run low to high from
  the left. This is how strips worked before `fill_mode` existed.
- With `outside_in`, both LEDs of a pair share a rank. Both ends take the lowest band and
  the center takes the highest.

For example, with 8 LEDs over 1000..8000 and the bands 1000 green / 5000 yellow / 7000 red,
`outside_in` shows G G Y R R Y G G and `left_to_right` shows G G G G G Y Y R.

### Blink

- Only lit LEDs blink. Unlit LEDs stay at `bg_color_off`.
- The blink is driven by `render_engine_tick()`, which both render loops call after every
  telemetry poll. A strip whose last value is above `blink_above` therefore keeps blinking
  when packets stop.
- A strip on a page that is not shown is not updated. It picks the blink up again when its
  page comes back.

### Validation

`skin_json_parse()` rejects the whole skin with `SKIN_PARSE_ERR_INVALID_WIDGET`, and logs
the page index, the widget index and the field, when a strip has:

- an unknown `fill_mode`;
- a `leds` value that is not a list, or an entry in it that is not a `#RRGGBBAA` color;
- `min_val >= max_val`;
- an explicit `led_count` of 0 or less, or one that is not a number;
- a `blink` that is neither an object nor `false`;
- a `blink.blink_above` that is not a number, or lies outside `min_val`..`max_val`;
- a `blink.on_time` or `blink.off_time` that is not a number from 50 to 5000;
- a `blink.blink_color` that is not a `#RRGGBBAA` color.

On a `SET_SKIN` this fails at stage, so the current skin stays up (see
[skin-switch.md](skin-switch.md)). Bad colors in the older keys (`bg_color_off`,
`thresholds`) take the [fallback](#colors), so skins that loaded before still load.

`led_strip` is the only widget with this validation. The other widgets never reject a
skin: a bad or missing value takes its default.

### Compatibility

- **Existing skins fill outside-in.** A skin written before `fill_mode` existed now fills
  outside-in and takes its band colors by fill rank. Add `"fill_mode": "left_to_right"` to
  restore the old order and colors.
- **The top-level `blink_above` still works.** Skins written before the `blink` object may
  have `"blink_above": 7500` at the strip's top level. When there is no `blink` object it is
  still read, with a warning, and it is not range-checked. Its old meanings hold: 0 or less,
  or a value above `max_val`, means the strip never blinks. With a `blink` object present, it is ignored with a warning.
- **A top-level `blink_color` is ignored** with a warning. It belongs inside `blink`.
- **`leds` needs this firmware.** Older firmware ignores `fill_mode`, `leds` and `blink`,
  and never lights a strip that has `leds` but no `thresholds`. To keep a skin working on
  older firmware, keep `thresholds` next to `leds`.

When a value changes, the callback writes only the LEDs whose shown color changes: two per
pair that lights up, one for an odd center. A value change that keeps the same LEDs lit
writes nothing. Neither the callback nor the tick allocates.

## Code

| Piece                                           | Where                                                                                                                            |
| ----------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| Descriptor of every widget                      | `skin_widget_desc_t` in `libs/skin_engine/include/skin_types.h`                                                                  |
| Parsing, defaults and validation                | `parse_widget()`, `parse_led_strip()`, `parse_led_strip_blink()` in `libs/skin_engine/src/skin_parser.c`                         |
| Color strings                                   | `skin_color_parse()` in `libs/skin_engine/src/skin_color.c`                                                                      |
| Building the LVGL objects                       | `build_widget()` and `build_*_widget()` in `libs/skin_engine/src/skin_builder.c`                                                 |
| Binding keys and their text                     | `binding_table[]` and the `fmt_*` formatters in `libs/render_engine/render_formatters.c`                                         |
| No-value text and the values that trigger it    | `FMT_TEXT_NONE`, `FMT_TIME_NONE` in `render_formatters.h`; `TELEM_*_NONE` in `libs/protocol/telemetry_protocol.h`                |
| Runtime configs, callbacks, tick                | `bar_thresholds_t`, `indicator_config_t`, `led_strip_config_t`, `render_cb_*()`, `render_engine_tick()` in `libs/render_engine/` |
| LED strip fill order, colors, blink (LVGL-free) | `libs/render_engine/render_led_strip.c`, `include/render_led_strip.h`                                                            |
| Asset loading                                   | `load_assets_from_desc()` in `libs/skin_engine/src/skin_engine.c`, `skin_asset_load()` in `libs/skin_engine/src/skin_assets.c`  |
| Image file check, allowed color formats         | `skin_image_header_check()`, `k_allowed_image_cf[]` in `libs/skin_engine/src/skin_assets.c`; `SKIN_IMAGE_CF_*` in `skin_assets.h` |

Keep this page in step with that code: the `widget-docs` skill
(`.claude/skills/widget-docs/`) does it after a widget change.
