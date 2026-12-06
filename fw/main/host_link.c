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

/* The UART driver allocates its ISR on the core that installs it, so every
 * install and delete runs on this core, from uart_install_task. Core 0 has the
 * RGB panel's bounce-buffer refill ISR (registered from app_main): a 60 KB copy
 * out of PSRAM per refill, about 436 a second, at the same low level as the
 * UART's, which cannot preempt it. At 921600 baud the 128-byte RX FIFO has
 * 8 bytes, about 87 us, left after its 120-byte threshold; a refill outlasts
 * that, the FIFO overflows and the driver resets it, losing up to 128 bytes. */
#define HOST_LINK_ISR_CORE 1
#define UART_INSTALL_TASK_STACK_SIZE 3072
/* Driver events between two reads: one per RX interrupt, every 120 bytes or at
 * the RX timeout. 128 cover a whole 8 KB RX buffer filling unread, so the
 * UART_BUFFER_FULL that ends it still fits. */
#define HOST_LINK_EVENT_QUEUE_LEN 128

static SemaphoreHandle_t s_tx_mutex;
/* Held by host_link_read() around each read, so a reinstall never pulls the
 * driver from under a reader. */
static SemaphoreHandle_t s_rx_mutex;
static vprintf_like_t s_prev_vprintf;
/* Guarded by s_tx_mutex: one buffer for the formatted line, one for a frame. */
static char s_line[HOST_LINK_LINE_MAX];
static uint8_t s_frame[TELEMETRY_MAX_FRAME_SIZE];
/* The driver's event queue, replaced on every install. Guarded by s_rx_mutex,
 * like the counts host_link_read() takes from it. */
static QueueHandle_t s_event_queue;
static host_link_rx_errors_t s_rx_errors;
/* The task running an install, while it does; see host_link_vprintf(). */
static TaskHandle_t volatile s_install_task;

/* ESP_LOG's output function once host_link_init() has run. One call is one whole
 * line (log v1), written under the mutex so no frame lands inside it. */
static int host_link_vprintf(const char *fmt, va_list args) {
	/* No mutex from an ISR or before the scheduler runs: write as before. */
	if (xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
		return s_prev_vprintf(fmt, args);
	}
	/* A log from inside our own critical section (the UART driver reporting an
	 * error) would deadlock on the mutex and overwrite s_line: drop it. The same
	 * for the install task, whose caller holds the mutex while it waits. */
	const TaskHandle_t self = xTaskGetCurrentTaskHandle();
	if (xSemaphoreGetMutexHolder(s_tx_mutex) == self || s_install_task == self) {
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
	s_event_queue = NULL;
	esp_err_t err = uart_driver_install(HOST_LINK_UART, rx_buf_size, HOST_LINK_TX_BUF_SIZE, HOST_LINK_EVENT_QUEUE_LEN,
										&s_event_queue, 0);
	if (err != ESP_OK) {
		s_event_queue = NULL;
		return err;
	}
	err = uart_param_config(HOST_LINK_UART, &uart_config);
	if (err == ESP_OK) {
		err = uart_set_pin(HOST_LINK_UART, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
						   UART_PIN_NO_CHANGE);
	}
	if (err != ESP_OK) {
		uart_driver_delete(HOST_LINK_UART);
		s_event_queue = NULL;
	}
	return err;
}

/* One install, or a delete and a reinstall, for uart_install_task. */
typedef struct {
	bool reinstall;	 /* delete the installed driver first; on failure fall back to HOST_LINK_BAUD */
	uint32_t baud;
	int rx_buf_size;
	esp_err_t err;		/* the install at baud */
	esp_err_t fallback; /* ESP_OK, or the HOST_LINK_BAUD install after err failed */
} uart_install_job_t;

/* Given by uart_install_task when its job is done. Static, not on the waiter's
 * stack: the give on Core 1 may still touch it after the waiter has returned.
 * One job at a time: host_link_init() runs once, host_link_reconfigure() under
 * both mutexes. */
static StaticSemaphore_t s_install_done_buf;
static SemaphoreHandle_t s_install_done;

static void uart_install_run(uart_install_job_t *job) {
	if (job->reinstall) {
		uart_driver_delete(HOST_LINK_UART);
		s_event_queue = NULL;
	}
	job->err = uart_install(job->baud, job->rx_buf_size);
	job->fallback = ESP_OK;
	if (job->err != ESP_OK && job->reinstall) {
		job->fallback = uart_install(HOST_LINK_BAUD, HOST_LINK_RX_BUF_SIZE);
	}
}

static void uart_install_task(void *arg) {
	uart_install_job_t *job = arg;
	s_install_task = xTaskGetCurrentTaskHandle();
	uart_install_run(job);
	s_install_task = NULL;
	xSemaphoreGive(s_install_done);
	vTaskDelete(NULL);
}

/* Runs the job on HOST_LINK_ISR_CORE and waits for it. Without a task to run it
 * there, it runs here: an ISR on the wrong core still beats no UART. */
static void uart_install_on_isr_core(uart_install_job_t *job) {
	if (s_install_done == NULL) {
		s_install_done = xSemaphoreCreateBinaryStatic(&s_install_done_buf);
	}
	if (xPortGetCoreID() == HOST_LINK_ISR_CORE ||
		xTaskCreatePinnedToCore(uart_install_task, "uart_install", UART_INSTALL_TASK_STACK_SIZE, job,
								uxTaskPriorityGet(NULL), NULL, HOST_LINK_ISR_CORE) != pdPASS) {
		uart_install_run(job);
		return;
	}
	xSemaphoreTake(s_install_done, portMAX_DELAY);
}

/* Counts the driver's loss events; the others (UART_DATA, ...) only fill the
 * queue. Called holding s_rx_mutex. */
static void count_rx_events(void) {
	uart_event_t ev;
	while (s_event_queue != NULL && xQueueReceive(s_event_queue, &ev, 0) == pdTRUE) {
		if (ev.type == UART_FIFO_OVF) {
			s_rx_errors.fifo_overflows++;
		} else if (ev.type == UART_BUFFER_FULL) {
			s_rx_errors.buffer_full++;
		}
	}
}

esp_err_t host_link_init(void) {
	if (s_tx_mutex != NULL) {
		return ESP_ERR_INVALID_STATE;
	}

	uart_install_job_t job = {.reinstall = false, .baud = HOST_LINK_BAUD, .rx_buf_size = HOST_LINK_RX_BUF_SIZE};
	uart_install_on_isr_core(&job);
	esp_err_t err = job.err;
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
	ESP_LOGI(TAG, "UART%d at %d baud, ISR on core %d: telemetry in, frames and logs out", HOST_LINK_UART,
			 HOST_LINK_BAUD, HOST_LINK_ISR_CORE);
	return ESP_OK;
}

int host_link_read(uint8_t *buf, size_t len, TickType_t timeout) {
	if (s_rx_mutex == NULL) {
		return -1;
	}
	if (len == 0) {
		return 0;
	}
	xSemaphoreTake(s_rx_mutex, portMAX_DELAY);
	/* Wait only for the first byte, then take what is already buffered.
	 * uart_read_bytes() for all of len keeps reading until len bytes are in,
	 * and a stream whose gaps stay under the timeout (60 Hz telemetry) would
	 * hold the mutex, and with it host_link_reconfigure(), for as long as that
	 * takes: past the host's settle time after RESULT READY. */
	int n = uart_read_bytes(HOST_LINK_UART, buf, 1, timeout);
	size_t buffered = 0;
	if (n == 1 && len > 1 && uart_get_buffered_data_len(HOST_LINK_UART, &buffered) == ESP_OK && buffered > 0) {
		const size_t more = buffered < len - 1 ? buffered : len - 1;
		const int m = uart_read_bytes(HOST_LINK_UART, buf + 1, (uint32_t)more, 0);
		if (m > 0) {
			n += m;
		}
	}
	count_rx_events();
	xSemaphoreGive(s_rx_mutex);
	return n;
}

void host_link_rx_errors(host_link_rx_errors_t *out) {
	if (s_rx_mutex == NULL) {
		*out = (host_link_rx_errors_t){0};
		return;
	}
	xSemaphoreTake(s_rx_mutex, portMAX_DELAY);
	count_rx_events();
	*out = s_rx_errors;
	xSemaphoreGive(s_rx_mutex);
}

esp_err_t host_link_reconfigure(uint32_t baud, int rx_buf_size) {
	if (s_tx_mutex == NULL) {
		return ESP_ERR_INVALID_STATE;
	}

	/* RX first: the reader holds it for at most one read timeout, since
	 * host_link_read() waits only for its first byte. Then TX, so no log line
	 * or frame is half-written when the driver goes away. */
	xSemaphoreTake(s_rx_mutex, portMAX_DELAY);
	xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
	const esp_err_t drained = uart_wait_tx_done(HOST_LINK_UART, pdMS_TO_TICKS(HOST_LINK_TX_DRAIN_MS));
	count_rx_events(); /* the old driver's queue goes with it */
	uart_install_job_t job = {.reinstall = true, .baud = baud, .rx_buf_size = rx_buf_size};
	uart_install_on_isr_core(&job);
	const esp_err_t err = job.err;
	const esp_err_t fallback = job.fallback;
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
