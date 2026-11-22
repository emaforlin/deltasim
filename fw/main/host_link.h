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
 */

#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stdint.h>

#include "driver/uart.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOST_LINK_UART UART_NUM_0
#define HOST_LINK_BAUD 115200

/**
 * @brief Install the UART0 driver and route ESP_LOG through the TX mutex.
 *        Call once, first thing in app_main. The RX side is read by the caller
 *        with uart_read_bytes(HOST_LINK_UART, ...).
 */
esp_err_t host_link_init(void);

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
