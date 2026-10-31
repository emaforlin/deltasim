# Skin widgets

What a widget in `skin.json` accepts and how the dash shows it. Today this page covers
`led_strip`. The other types are summarised in
[adding-a-widget-type.md](../guides/adding-a-widget-type.md#reference-existing-widget-types).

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
  "bg_color_off": "#FF222222",
  "fill_mode": "outside_in",
  "thresholds": [
    { "value": 1000, "color": "#FF00FF00" },
    { "value": 5000, "color": "#FFFFFF00" },
    { "value": 7000, "color": "#FFFF0000" },
  ],
  "leds": ["#FF00FF00", "...one per LED..."],
  "blink": {
    "blink_above": 7500,
    "blink_color": "#FF3399FF",
    "on_time": 200,
    "off_time": 225,
  },
}
```

### Keys

| Key                  | Default        | Meaning                                                                                                                                                                                  |
| -------------------- | -------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `binding`            | none           | Telemetry key. Without it the strip never lights.                                                                                                                                        |
| `min_val`, `max_val` | 0, 100         | Value range. At or below `min_val` nothing is lit; at `max_val` and above every LED is lit. `min_val` must be below `max_val`.                                                           |
| `led_count`          | 0              | Number of LEDs, 1 to 20 (`LED_STRIP_MAX_LEDS`); above 20 it is clamped. If it is absent, the strip has no LEDs and the parser logs a warning.                                            |
| `gap`                | 0              | Pixels between LEDs. The LED diameter is the widget's `h`.                                                                                                                               |
| `bg_color_off`       | `#FF000000`    | Color of an unlit LED. A bad color falls back to black.                                                                                                                                  |
| `fill_mode`          | `"outside_in"` | `"outside_in"`: LEDs light in pairs from both ends toward the center, and for an odd count the center LED lights last, at `max_val`. `"left_to_right"`: one LED at a time from the left. |
| `thresholds`         | none           | Up to 8 `{value, color}` bands, in ascending order. They color the lit LEDs when there is no `leds` list. A bad color falls back to black.                                               |
| `leds`               | none           | One color per LED, from left to right, whatever the fill order. A list shorter than `led_count` repeats its last entry. It takes precedence over `thresholds`.                           |
| `blink`              | see below      | An object that sets the blink, or `false` for a strip that never blinks. Without it the strip still blinks once full: at `max_val`, 200 ms on, 225 ms off, in the LEDs' own colors.      |

A strip with neither `thresholds` nor `leds` is built, but it never lights.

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
`thresholds`) still fall back to black, so skins that loaded before still load.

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

### Code

| Piece                                             | Where                                                                                          |
| ------------------------------------------------- | ---------------------------------------------------------------------------------------------- |
| Fill order, rank, colors, blink phase (LVGL-free) | `libs/render_engine/render_led_strip.c`, `include/render_led_strip.h`                          |
| Runtime config, callback, tick                    | `led_strip_config_t`, `render_cb_led_strip()`, `render_engine_tick()` in `libs/render_engine/` |
| Parsing and validation                            | `parse_led_strip()` and `parse_led_strip_blink()` in `libs/skin_engine/src/skin_parser.c`      |
| Building the LEDs and resolving their colors      | `build_led_strip_widget()` in `libs/skin_engine/src/skin_builder.c`                            |

When a value changes, the callback writes only the LEDs whose shown color changes: two per
pair that lights up, one for an odd center. A value change that keeps the same LEDs lit
writes nothing. Neither the callback nor the tick allocates.
