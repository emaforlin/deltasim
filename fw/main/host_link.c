#include "host_link.h"

#include <stdarg.h>
#include <stdio.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "telemetry_protocol.h"

static const char *TAG = "HOST_LINK";

#define HOST_LINK_RX_BUF_SIZE 512  /* ~44 ms of 115200 baud; uart_task drains it every 5 ms */
#define HOST_LINK_TX_BUF_SIZE 1024 /* a burst of log lines queues here instead of blocking the caller */
#define HOST_LINK_LINE_MAX 512	   /* longer log lines are cut, and still end in '\n' */

static SemaphoreHandle_t s_tx_mutex;
static vprintf_like_t s_prev_vprintf;
/* Guarded by s_tx_mutex: one buffer for the formatted line, one for a frame. */
static char s_line[HOST_LINK_LINE_MAX];
static uint8_t s_frame[TELEMETRY_MAX_FRAME_SIZE];

/* ESP_LOG's output function once host_link_init() has run. One call is one whole
 * line (log v1), written under the mutex so no frame lands inside it. */
static int host_link_vprintf(const char *fmt, va_list args) {
	/* No mutex from an ISR or before the scheduler runs: write as before. */
	if (xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
		return s_prev_vprintf(fmt, args);
	}
	/* A log from inside our own critical section (the UART driver reporting an
	 * error) would deadlock on the mutex and overwrite s_line: drop it. */
	if (xSemaphoreGetMutexHolder(s_tx_mutex) == xTaskGetCurrentTaskHandle()) {
		return 0;
	}

	xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
	int n = vsnprintf(s_line, sizeof(s_line), fmt, args);
	if (n > 0) {
		size_t len = (size_t)n;
		if (len >= sizeof(s_line)) {
			/* Truncated: keep the line terminated, so the host's reader is back at a
			 * line boundary before the next frame. */
			len = sizeof(s_line) - 1;
			s_line[len - 1] = '\n';
		}
		uart_write_bytes(HOST_LINK_UART, s_line, len);
	}
	xSemaphoreGive(s_tx_mutex);
	return n;
}

esp_err_t host_link_init(void) {
	if (s_tx_mutex != NULL) {
		return ESP_ERR_INVALID_STATE;
	}

	const uart_config_t uart_config = {
		.baud_rate = HOST_LINK_BAUD,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	esp_err_t err = uart_driver_install(HOST_LINK_UART, HOST_LINK_RX_BUF_SIZE, HOST_LINK_TX_BUF_SIZE, 0, NULL, 0);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(err));
		return err;
	}
	err = uart_param_config(HOST_LINK_UART, &uart_config);
	if (err == ESP_OK) {
		err = uart_set_pin(HOST_LINK_UART, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
						   UART_PIN_NO_CHANGE);
	}
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "UART%d configuration failed: %s", HOST_LINK_UART, esp_err_to_name(err));
		uart_driver_delete(HOST_LINK_UART);
		return err;
	}

	s_tx_mutex = xSemaphoreCreateMutex();
	if (s_tx_mutex == NULL) {
		uart_driver_delete(HOST_LINK_UART);
		return ESP_ERR_NO_MEM;
	}
	s_prev_vprintf = esp_log_set_vprintf(host_link_vprintf);
	ESP_LOGI(TAG, "UART%d at %d baud: telemetry in, frames and logs out", HOST_LINK_UART, HOST_LINK_BAUD);
	return ESP_OK;
}

esp_err_t host_link_send_frame(uint8_t type, const void *payload, uint8_t len) {
	if (s_tx_mutex == NULL) {
		return ESP_ERR_INVALID_STATE;
	}
	if (len > TELEMETRY_MAX_PAYLOAD) {
		return ESP_ERR_INVALID_SIZE;
	}

	xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
	size_t n = telemetry_frame_build(type, payload, len, s_frame, sizeof(s_frame));
	int written = n > 0 ? uart_write_bytes(HOST_LINK_UART, s_frame, n) : -1;
	xSemaphoreGive(s_tx_mutex);

	if (written != (int)n || n == 0) {
		ESP_LOGE(TAG, "frame 0x%02X not sent (%d of %u bytes)", type, written, (unsigned)n);
		return ESP_FAIL;
	}
	return ESP_OK;
}
