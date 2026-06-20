/**
 * @file lvgl_port.c
 * @brief LVGL v9.x port for ESP32-S3 RGB LCD (direct mode, double frame buffer, no rotation).
 *
 * Active configuration (from lvgl_port.h):
 *   LVGL_PORT_AVOID_TEAR_ENABLE = 1
 *   LVGL_PORT_AVOID_TEAR_MODE   = 3  →  2× RGB frame buffers + LVGL direct mode
 *   EXAMPLE_LVGL_PORT_ROTATION_DEGREE = 0
 */

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "lvgl_port.h"

static const char *TAG = "lv_port";
static SemaphoreHandle_t lvgl_mux      = NULL;
static TaskHandle_t      lvgl_task_handle = NULL;

/* ─── Flush callback (LVGL v9, direct mode, rotation 0) ─────────────────── */

/**
 * Called by LVGL each time it finishes rendering a dirty region.
 * In direct mode LVGL operates directly on the frame buffers, so we only
 * need to kick the RGB controller to swap on the last flush of a frame and
 * then wait for the VSYNC notification so the swap is tear-free.
 */
static void flush_callback(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    esp_lcd_panel_handle_t panel_handle =
        (esp_lcd_panel_handle_t)lv_display_get_user_data(disp);

    if (lv_display_flush_is_last(disp)) {
        /* Swap the RGB frame buffer that is now fully rendered */
        esp_lcd_panel_draw_bitmap(panel_handle,
                                  area->x1, area->y1,
                                  area->x2 + 1, area->y2 + 1,
                                  px_map);

        /* Drain any stale bounce-frame-finish notification, then wait for
           the one that follows the buffer swap we just requested. */
        xTaskNotifyStateClear(NULL);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }

    lv_display_flush_ready(disp);
}

/* ─── Touch input read callback (LVGL v9) ───────────────────────────────── */

static void touchpad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    esp_lcd_touch_handle_t tp =
        (esp_lcd_touch_handle_t)lv_indev_get_user_data(indev);
    assert(tp);

    uint16_t touchpad_x   = 0;
    uint16_t touchpad_y   = 0;
    uint8_t  touchpad_cnt = 0;

    esp_lcd_touch_read_data(tp);

    bool pressed = esp_lcd_touch_get_coordinates(tp,
                       &touchpad_x, &touchpad_y, NULL, &touchpad_cnt, 1);
    if (pressed && touchpad_cnt > 0) {
        data->point.x = touchpad_x;
        data->point.y = touchpad_y;
        data->state   = LV_INDEV_STATE_PRESSED;
        ESP_LOGD(TAG, "Touch position: %" PRIu16 ",%" PRIu16, touchpad_x, touchpad_y);
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

/* ─── Internal init helpers ─────────────────────────────────────────────── */

static lv_display_t *display_init(esp_lcd_panel_handle_t panel_handle)
{
    assert(panel_handle);

    /* Retrieve the two hardware frame buffers allocated in PSRAM by the
       RGB panel driver.  They will be used directly by LVGL (direct mode). */
    void *buf1 = NULL, *buf2 = NULL;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(panel_handle, 2, &buf1, &buf2));

    /* Buffer size in bytes: width × height × 2 (RGB565 = 16 bpp) */
    size_t buf_size = (size_t)LVGL_PORT_H_RES * LVGL_PORT_V_RES * 2;
    ESP_LOGI(TAG, "LVGL frame buffer size: %u KB", (unsigned)(buf_size / 1024));

    lv_display_t *disp = lv_display_create(LVGL_PORT_H_RES, LVGL_PORT_V_RES);
    assert(disp);

    /* Override color format to RGB565 so LVGL's pixel size matches the
       hardware frame buffers regardless of LV_COLOR_DEPTH in lv_conf.h. */
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);

    lv_display_set_flush_cb(disp, flush_callback);
    lv_display_set_buffers(disp, buf1, buf2, buf_size,
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_user_data(disp, panel_handle);

    return disp;
}

static lv_indev_t *indev_init(esp_lcd_touch_handle_t tp)
{
    assert(tp);

    lv_indev_t *indev = lv_indev_create();
    assert(indev);

    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touchpad_read);
    lv_indev_set_user_data(indev, tp);

    return indev;
}

static void tick_increment(void *arg)
{
    lv_tick_inc(LVGL_PORT_TICK_PERIOD_MS);
}

static esp_err_t tick_init(void)
{
    const esp_timer_create_args_t args = {
        .callback = tick_increment,
        .name     = "LVGL tick",
    };
    esp_timer_handle_t timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    return esp_timer_start_periodic(timer, LVGL_PORT_TICK_PERIOD_MS * 1000);
}

static void lvgl_port_task(void *arg)
{
    ESP_LOGD(TAG, "Starting LVGL task");
    uint32_t delay_ms = LVGL_PORT_TASK_MAX_DELAY_MS;
    while (1) {
        if (lvgl_port_lock(-1)) {
            delay_ms = lv_timer_handler();
            lvgl_port_unlock();
        }
        if (delay_ms > LVGL_PORT_TASK_MAX_DELAY_MS) {
            delay_ms = LVGL_PORT_TASK_MAX_DELAY_MS;
        } else if (delay_ms < LVGL_PORT_TASK_MIN_DELAY_MS) {
            delay_ms = LVGL_PORT_TASK_MIN_DELAY_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

/* ─── Public API ─────────────────────────────────────────────────────────── */

esp_err_t lvgl_port_init(esp_lcd_panel_handle_t lcd_handle,
                         esp_lcd_touch_handle_t tp_handle)
{
    lv_init();
    ESP_ERROR_CHECK(tick_init());

    lv_display_t *disp = display_init(lcd_handle);
    assert(disp);

    if (tp_handle) {
        lv_indev_t *indev = indev_init(tp_handle);
        assert(indev);
    }

    lvgl_mux = xSemaphoreCreateRecursiveMutex();
    assert(lvgl_mux);

    ESP_LOGI(TAG, "Create LVGL task");
    BaseType_t core_id = (LVGL_PORT_TASK_CORE < 0) ? tskNO_AFFINITY
                                                    : LVGL_PORT_TASK_CORE;
    BaseType_t ret = xTaskCreatePinnedToCore(lvgl_port_task, "lvgl",
                                             LVGL_PORT_TASK_STACK_SIZE, NULL,
                                             LVGL_PORT_TASK_PRIORITY,
                                             &lvgl_task_handle, core_id);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create LVGL task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

bool lvgl_port_lock(int timeout_ms)
{
    assert(lvgl_mux && "lvgl_port_init must be called first");
    const TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY
                                               : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(lvgl_mux, ticks) == pdTRUE;
}

void lvgl_port_unlock(void)
{
    assert(lvgl_mux && "lvgl_port_init must be called first");
    xSemaphoreGiveRecursive(lvgl_mux);
}

bool lvgl_port_notify_rgb_vsync(void)
{
    BaseType_t need_yield = pdFALSE;
    /* Wake the LVGL task so it can call lv_display_flush_ready() after the
       RGB controller has latched the new frame buffer. */
    xTaskNotifyFromISR(lvgl_task_handle, ULONG_MAX, eNoAction, &need_yield);
    return (need_yield == pdTRUE);
}
