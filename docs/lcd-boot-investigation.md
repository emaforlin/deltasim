# LCD Boot Failure Investigation

## Symptom

The UI does not load on first boot. Rebooting and plugging/unplugging the SD card sometimes makes it work. The LCD reset pulse fix (cherry-picked from `fix/lcd-boot-reset`) did not fully resolve the issue.

## Boot Sequence Analysis

Current boot order in `app_main()` (`fw/main/main.c`):

```
1. I2C init
2. IO expander init
3. LCD/touch reset pulse (added by fix/lcd-boot-reset)
4. SD card mount (SDMMC at high-speed 40 MHz)
5. sd_print_directory() — recursive directory traversal over SD
6. RGB LCD panel init (allocates 2× frame buffers in PSRAM)
7. Backlight ON
8. LVGL port init (starts LVGL task — drives DMA from PSRAM frame buffers)
9. UI task (reads skin.json + assets from SD into PSRAM, builds LVGL widgets)
```

## Identified Issues

### 1. PSRAM bandwidth contention between SDMMC and RGB LCD

The RGB LCD panel uses bounce buffers (`EXAMPLE_RGB_BOUNCE_BUFFER_SIZE = 1024 × 10 pixels`) and double frame buffers in PSRAM. The SDMMC host operates at 40 MHz high-speed mode.

From the ESP-IDF RGB LCD documentation:
> "When both the CPU and EDMA need access to PSRAM, the bandwidth is shared between them, meaning EDMA and the CPU each get half."
>
> "If your draw buffers are in PSRAM [...] both CPUs will be accessing PSRAM via cache, sharing its bandwidth."
>
> — [ESP-IDF: RGB LCD](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/lcd/rgb_lcd.html)

The skin engine loads assets from SD card into PSRAM (`heap_caps_malloc(size, MALLOC_CAP_SPIRAM)`) while the RGB LCD DMA is actively streaming frame data from the same PSRAM. This creates a three-way bus conflict: **SDMMC DMA + RGB LCD DMA + CPU cache** all competing for PSRAM bandwidth.

### 2. `CONFIG_SPIRAM_XIP_FROM_PSRAM` is disabled

Current sdkconfig has:
```
CONFIG_SPIRAM_FETCH_INSTRUCTIONS=y
CONFIG_SPIRAM_RODATA=y
# CONFIG_SPIRAM_XIP_FROM_PSRAM is not set   ← disabled
```

The ESP-IDF docs recommend enabling `CONFIG_SPIRAM_XIP_FROM_PSRAM` when using RGB LCD with bounce buffers:
> "The LCD **CANNOT** function if the external memory cache is disabled, such as during OTA or NVS writes to the main flash."
>
> — [ESP-IDF: RGB LCD](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/lcd/rgb_lcd.html)

With XIP disabled, any flash operation (including SDMMC filesystem metadata access) can momentarily disable the PSRAM cache, starving the RGB LCD DMA and causing a desync or blank screen.

### 3. SD card directory traversal during RGB LCD init window

`sd_print_directory("/sdcard")` is called **before** the RGB LCD is initialized, but still within the critical boot window. On both the success and failure paths of `sd_mmc_init()`, the code recursively traverses the SD card directory tree. This involves sustained SDMMC DMA transfers that compete for bus bandwidth.

Additionally, `sd_print_directory()` is called even when `sd_mmc_init()` **fails** (line 200-201), which is likely a bug — calling `opendir("/sdcard")` on an unmounted filesystem will fail but still wastes time.

### 4. Skin asset loading happens concurrently with LVGL rendering

The `ui_task` runs on Core 1 at priority 5. It calls `skin_engine_load()`, which:
- Opens and reads `skin.json` from SD (SDMMC DMA + PSRAM allocation)
- Loads font/image assets from SD into PSRAM (`skin_asset_load()`)
- Locks LVGL mutex, builds widgets, calls `lv_screen_load()`

Meanwhile, the LVGL port task (priority 2, unpinned core) is already running `lv_timer_handler()` which drives the RGB LCD DMA flush. The concurrent SD reads + PSRAM allocations during active LCD rendering can cause DMA starvation.

### 5. No pixel clock reduction during SD I/O

The ESP-IDF docs suggest using `esp_lcd_rgb_panel_set_pclk()` to temporarily lower the pixel clock during heavy PSRAM/flash access:
> "A high pixel clock might cause LCD peripheral starvation, leading to display corruption."
>
> — [ESP-IDF: RGB LCD](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/lcd/rgb_lcd.html)

The current code never adjusts the pixel clock (set to 30.85 MHz in `rgb_lcd_port.h`).

### 6. LVGL task core affinity is unpinned

`LVGL_PORT_TASK_CORE` is set to `-1` (no affinity). The LVGL timer handler — which drives the RGB LCD flush — can migrate between cores. If it lands on the same core as the SD card I/O, it compounds the contention.

## Proposed Fixes (ordered by likely impact)

### A. Reorder boot: mount SD and load skin BEFORE starting RGB LCD

Move all SD card I/O (mount, directory listing, skin.json parse, asset loading into PSRAM) before `waveshare_esp32_s3_rgb_lcd_init()`. This eliminates the SDMMC-vs-RGB-LCD DMA conflict entirely during boot. The skin engine already separates file I/O from LVGL widget creation — the file I/O portion does not need LVGL.

### B. Enable `CONFIG_SPIRAM_XIP_FROM_PSRAM`

Add to `sdkconfig.defaults`:
```
CONFIG_SPIRAM_XIP_FROM_PSRAM=y
```
This keeps the PSRAM cache active during flash operations, preventing LCD DMA starvation.

### C. Lower pixel clock during SD I/O

Call `esp_lcd_rgb_panel_set_pclk()` to reduce the pixel clock before any SD card read, and restore it afterward. The function `waveahre_rgb_lcd_set_pclk()` already wraps this API but is never called.

### D. Pin LVGL task to a specific core

Change `LVGL_PORT_TASK_CORE` from `-1` to `1` to keep it on Core 1, separated from SD card I/O on Core 0.

### E. Fix `sd_print_directory()` call on mount failure

Remove or guard the `sd_print_directory()` call in the `sd_mmc_init()` failure path — traversing an unmounted filesystem is pointless.

### F. Reduce SDMMC frequency during asset loading

Use `SDMMC_FREQ_DEFAULT` (20 MHz) instead of `SDMMC_FREQ_HIGHSPEED` (40 MHz) to reduce bus contention, at the cost of slower asset load times.

## References

- [ESP-IDF RGB LCD Driver — Bounce Buffer and PSRAM](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/lcd/rgb_lcd.html)
- [ESP-IDF SDMMC Host Driver](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/sdmmc_host.html)
- [ESP-IDF PSRAM Configuration](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-guides/external-ram.html)
- Source: `fw/components/rgb_lcd_port/rgb_lcd_port.h` — pixel clock and bounce buffer config
- Source: `fw/components/lvgl_port/lvgl_port.h` — LVGL task config, tear avoidance mode
- Source: `fw/components/sd/sd.h` — SDMMC pin and frequency config
- Source: `fw/components/skin_engine/src/skin_engine.c` — asset loading flow
- Source: `fw/sdkconfig` — current SPIRAM and LCD config
