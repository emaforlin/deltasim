/**
 * @file host_link.h
 * @brief UART0, the one wire to the host: telemetry in, frames and ESP_LOG text out (#122).
 *
 * Telemetry arrives on UART0, and the ESP_LOG console leaves on it. Since the dash
 * also sends frames to the host (DEVICE_INFO), every byte it sends goes through one
 * mutex: host_link_init() routes ESP_LOG through it with esp_log_set_vprintf(), and
 * host_link_send_frame() takes it for a whole frame. A log line then never splits a
 * frame, and with log v1 (one vprintf call per line) a frame always sits between two
 * lines, which is what the exporter's DashStreamReader relies on.
 *
 * ESP_LOG leaves through the UART driver only: the secondary console
 * (USB-Serial-JTAG) no longer gets it. printf() and ESP_EARLY_LOG still write the
 * FIFO directly, past the mutex; this firmware logs with ESP_LOGx only.
 *
 * The driver, and with it the UART ISR, is always installed on Core 1, whichever
 * task calls: Core 0 has the RGB panel's bounce-buffer refill ISR, which holds the
 * core long enough to overflow the RX FIFO at 921600 baud (host_link.c).
 */

#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "driver/uart.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOST_LINK_UART UART_NUM_0
#define HOST_LINK_BAUD 115200
#define HOST_LINK_RX_BUF_SIZE 512 /* ~44 ms of 115200 baud; uart_task drains it every 5 ms */
/* Update mode (#124): two 4 KB blocks in flight wait here while the update task
 * writes flash, at up to 921600 baud. */
#define HOST_LINK_UPDATE_RX_BUF_SIZE 8192

/**
 * @brief Install the UART0 driver at HOST_LINK_BAUD and route ESP_LOG through
 *        the TX mutex. Call once, first thing in app_main.
 */
esp_err_t host_link_init(void);

/**
 * @brief Read what UART0 received: waits up to @p timeout for the first byte,
 *        then returns it with whatever else is already buffered, up to @p len.
 *        It does not wait for @p len bytes, so a steady stream never holds it
 *        past one timeout. Never runs while host_link_reconfigure() reinstalls
 *        the driver.
 * @return Bytes read (0 on timeout), or -1 before host_link_init() or on a
 *         driver error.
 */
int host_link_read(uint8_t *buf, size_t len, TickType_t timeout);

/** What UART0 lost since boot, from the driver's events. A lower bound: an
 *  event that finds the driver's queue full is not counted. */
typedef struct {
	uint32_t fifo_overflows; /* UART_FIFO_OVF: the 128-byte RX FIFO filled before the ISR emptied it, and was reset */
	uint32_t buffer_full;	 /* UART_BUFFER_FULL: the RX buffer was full, so the ISR stopped emptying the FIFO */
} host_link_rx_errors_t;

/**
 * @brief Copy the RX loss counts into @p out (all zero before host_link_init()).
 */
void host_link_rx_errors(host_link_rx_errors_t *out);

/**
 * @brief Reinstall UART0 at @p baud with an RX buffer of @p rx_buf_size bytes
 *        (update mode and back). Waits for every byte already queued to leave
 *        at the old rate first, so a frame sent just before (RESULT READY) is
 *        not cut. Received bytes not yet read are dropped.
 * @return ESP_OK, or the driver's error, in which case UART0 is back at
 *         HOST_LINK_BAUD with HOST_LINK_RX_BUF_SIZE (and the dash restarts if
 *         even that fails: without UART0 the host cannot reach it).
 */
esp_err_t host_link_reconfigure(uint32_t baud, int rx_buf_size);

/**
 * @brief Frame @p payload (telemetry_frame_build()) and send it whole, between log lines.
 * @return ESP_ERR_INVALID_STATE before host_link_init(), ESP_ERR_INVALID_SIZE for a
 *         payload over TELEMETRY_MAX_PAYLOAD, ESP_FAIL if the driver refused the bytes.
 */
esp_err_t host_link_send_frame(uint8_t type, const void *payload, uint8_t len);

#ifdef __cplusplus
}
#endif

#endif /* HOST_LINK_H */
