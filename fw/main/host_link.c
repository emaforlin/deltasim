#include "host_link.h"

#include <stdarg.h>
#include <stdio.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "telemetry_protocol.h"

static const char *TAG = "HOST_LINK";

#define HOST_LINK_TX_BUF_SIZE 1024 /* a burst of log lines queues here instead of blocking the caller */
#define HOST_LINK_LINE_MAX 512	   /* longer log lines are cut, and still end in '\n' */
/* A full TX buffer plus the FIFO is ~100 ms at 115200 baud. */
#define HOST_LINK_TX_DRAIN_MS 200

static SemaphoreHandle_t s_tx_mutex;
/* Held by host_link_read() around each read, so a reinstall never pulls the
 * driver from under a reader. */
static SemaphoreHandle_t s_rx_mutex;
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

/* Install and configure the driver. Logs nothing: host_link_reconfigure() calls
 * it holding the TX mutex, where a log line would be dropped. */
static esp_err_t uart_install(uint32_t baud, int rx_buf_size) {
	const uart_config_t uart_config = {
		.baud_rate = (int)baud,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	esp_err_t err = uart_driver_install(HOST_LINK_UART, rx_buf_size, HOST_LINK_TX_BUF_SIZE, 0, NULL, 0);
	if (err != ESP_OK) {
		return err;
	}
	err = uart_param_config(HOST_LINK_UART, &uart_config);
	if (err == ESP_OK) {
		err = uart_set_pin(HOST_LINK_UART, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
						   UART_PIN_NO_CHANGE);
	}
	if (err != ESP_OK) {
		uart_driver_delete(HOST_LINK_UART);
	}
	return err;
}

esp_err_t host_link_init(void) {
	if (s_tx_mutex != NULL) {
		return ESP_ERR_INVALID_STATE;
	}

	esp_err_t err = uart_install(HOST_LINK_BAUD, HOST_LINK_RX_BUF_SIZE);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "UART%d installation failed: %s", HOST_LINK_UART, esp_err_to_name(err));
		return err;
	}

	s_tx_mutex = xSemaphoreCreateMutex();
	s_rx_mutex = xSemaphoreCreateMutex();
	if (s_tx_mutex == NULL || s_rx_mutex == NULL) {
		if (s_tx_mutex != NULL) {
			vSemaphoreDelete(s_tx_mutex);
			s_tx_mutex = NULL;
		}
		if (s_rx_mutex != NULL) {
			vSemaphoreDelete(s_rx_mutex);
			s_rx_mutex = NULL;
		}
		uart_driver_delete(HOST_LINK_UART);
		return ESP_ERR_NO_MEM;
	}
	s_prev_vprintf = esp_log_set_vprintf(host_link_vprintf);
	ESP_LOGI(TAG, "UART%d at %d baud: telemetry in, frames and logs out", HOST_LINK_UART, HOST_LINK_BAUD);
	return ESP_OK;
}

int host_link_read(uint8_t *buf, size_t len, TickType_t timeout) {
	if (s_rx_mutex == NULL) {
		return -1;
	}
	xSemaphoreTake(s_rx_mutex, portMAX_DELAY);
	int n = uart_read_bytes(HOST_LINK_UART, buf, (uint32_t)len, timeout);
	xSemaphoreGive(s_rx_mutex);
	return n;
}

esp_err_t host_link_reconfigure(uint32_t baud, int rx_buf_size) {
	if (s_tx_mutex == NULL) {
		return ESP_ERR_INVALID_STATE;
	}

	/* RX first: the reader holds it for at most one read timeout. Then TX, so
	 * no log line or frame is half-written when the driver goes away. */
	xSemaphoreTake(s_rx_mutex, portMAX_DELAY);
	xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
	const esp_err_t drained = uart_wait_tx_done(HOST_LINK_UART, pdMS_TO_TICKS(HOST_LINK_TX_DRAIN_MS));
	uart_driver_delete(HOST_LINK_UART);
	esp_err_t err = uart_install(baud, rx_buf_size);
	esp_err_t fallback = ESP_OK;
	if (err != ESP_OK) {
		fallback = uart_install(HOST_LINK_BAUD, HOST_LINK_RX_BUF_SIZE);
	}
	xSemaphoreGive(s_tx_mutex);
	xSemaphoreGive(s_rx_mutex);

	/* No UART at all: nothing can reach the dash, so start over. */
	ESP_ERROR_CHECK(fallback);
	/* Logged only now, outside the TX mutex. */
	if (drained != ESP_OK) {
		ESP_LOGW(TAG, "TX did not drain within %d ms before the switch", HOST_LINK_TX_DRAIN_MS);
	}
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "UART%d at %lu baud, RX %d B failed (%s); back at %d baud, RX %d B", HOST_LINK_UART,
				 (unsigned long)baud, rx_buf_size, esp_err_to_name(err), HOST_LINK_BAUD, HOST_LINK_RX_BUF_SIZE);
		return err;
	}
	ESP_LOGI(TAG, "UART%d at %lu baud, RX buffer %d B", HOST_LINK_UART, (unsigned long)baud, rx_buf_size);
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
