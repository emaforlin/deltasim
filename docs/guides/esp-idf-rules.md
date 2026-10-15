# ESP-IDF coding rules

The rules for C code that runs on the ESP32-S3: `fw/` and the portable libraries in
`libs/`, which build for the firmware too. This file is the single copy: `CLAUDE.md`
imports it, so a rule change is one edit here. The exporter is a Windows C++ program
with its own style (`telemetry_exporter/CLAUDE.md`).

## Language

- Write C99. The two builds compile C differently: the desktop builds use `-std=gnu99`
  (`CMAKE_C_STANDARD 99` in the root `CMakeLists.txt`), the firmware uses ESP-IDF's default,
  `-std=gnu17`. Code in `libs/` builds under both, so a C11 feature that compiles on the
  board can still fail the simulation and the host tests.
- C++: the root sets C++17 for the desktop builds, and the exporter and its tests use
  C++20 (`simracing_set_cxx20()` in `cmake/ProjectHelpers.cmake`). The firmware has no
  C++ today; ESP-IDF would compile it as `-std=gnu++2b`. Write it as C++20, with RAII
  where it fits.
- `snake_case` for functions and variables (ESP-IDF style); `kPascalCase` for C++ constants.

## Errors

- Check every ESP-IDF call that returns `esp_err_t`: `ESP_ERROR_CHECK()` where failure
  is fatal (initialization), `if (ret != ESP_OK) { ... }` where the code can recover.

## Memory

- Prefer static allocation. Allocate DMA and peripheral buffers with `heap_caps_malloc()`
  and the matching capability (`MALLOC_CAP_DMA`, `MALLOC_CAP_8BIT`).
- Task stacks are small: a local buffer over 512 bytes is `static` or allocated.
- Every allocation has its `free()` / `vPortFree()` on every path.

## FreeRTOS and the two cores

- Create tasks with `xTaskCreatePinnedToCore()`, always naming the core.
- Wait with `vTaskDelay(pdMS_TO_TICKS(ms))`: never a busy-wait, `usleep` or Arduino `delay()`.
- Guard shared state with a mutex (`SemaphoreHandle_t`); prefer queues between tasks.
- Do not hold a high-priority task or the main loop in a long computation without yielding.

## Peripherals and logging

- Log with `ESP_LOGx(TAG, ...)`, never `printf`, with one `static const char *TAG` per file.
  The desktop builds get these macros from `esp_compat`.
- Configure GPIOs with `gpio_config_t`, not bit by bit.
- Use the ESP-IDF drivers; touch registers directly only when performance demands it.
- Call `nvs_flash_init()` before Wi-Fi or Bluetooth.

## Build

- Register every source file in its component's `idf_component_register`.
- Configurable values are Kconfig options (`CONFIG_...`), not hard-coded macros.
