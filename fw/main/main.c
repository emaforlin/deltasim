#include "cert_store.h"
#include "cert_store_nvs.h"
#include "cert_store_test.h"
#include "dash_app.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_log_level.h"
#include "esp_ota_ops.h"
#include "esp_private/esp_clk.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "host_link.h"
#include "i2c.h"
#include "io_extension.h"
#include "license_port.h"
#include "lvgl_port.h"
#include "nvs_flash.h"
#include "render_debug.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "rgb_lcd_port.h"
#include "sd.h"
#include "skin_engine.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "update_mode.h"
#include <dirent.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Test-only (#121), set by fw/main/CMakeLists.txt from -DFW_SELFTEST_FORCE_FAIL=ON. */
#ifdef FW_SELFTEST_FORCE_FAIL
#warning "self-test forced to fail: test image"
#endif

/* Bench-only (#162), set by fw/main/CMakeLists.txt from -DFW_LICENSE_SELFTEST=ON. */
#ifdef FW_LICENSE_SELFTEST
#warning "licence self-test: bench image"
#endif

static const char *TAG = "MAIN";
static const char *UART_TASK_TAG = "UART_READ";

#define UART_TASK_STACK_SIZE 4096
#define SERIAL_BUF_SIZE 256
/* In update mode a read goes ahead only while this many XFER frames still fit:
 * 255 bytes complete at most 4 DATA frames (69 B each) and an END. */
#define UART_READ_XFER_FRAMES_MAX 5

/* The render loop runs a whole skin switch inline: command dispatch -> skin
 * commit -> asset load through FatFS -> LVGL widget build, with logging on
 * top. That overflowed app_main's 3584-byte main task on real hardware, so the
 * loop gets its own task with an explicit stack instead of depending on
 * CONFIG_ESP_MAIN_TASK_STACK_SIZE in whatever sdkconfig is in use. Each switch
 * logs the remaining headroom ("stack min free"). */
#define RENDER_TASK_STACK_SIZE 8192
#define RENDER_TASK_PRIORITY 1 /* same as the app_main task it replaces */
#define RENDER_TASK_CORE 0

/* Every this many render iterations (~15 s at 30 ms), log the slowest
 * poll-plus-tick of the window: where the led_strip 1 ms budget is read. */
#define RENDER_TIMING_WINDOW 500

void uart_task(void *pvParameters) {
	// Configure a temporary buffer for the incoming data
	uint8_t *buffer = (uint8_t *)malloc(SERIAL_BUF_SIZE);
	if (buffer == NULL) {
		ESP_LOGE(UART_TASK_TAG, "Failed to allocate buffer");
		vTaskDelete(NULL);
		return;
	}

	/* The driver is host_link's, installed first thing in app_main. */
	ESP_LOGI(UART_TASK_TAG, "UART task started");

	uint32_t packets_ok = 0;
	uint32_t packets_crc_fail = 0;
	uint32_t last_stats_time = 0;

	while (1) {
		/* Update mode (#124): feed the parser only while a read's worth of XFER
		 * frames fits in the consumer's ring. Otherwise the bytes wait in the
		 * 8 KB driver buffer while the update task writes flash, instead of
		 * being dropped as a full ring. */
		const bool updating = update_mode_active();
		if (updating && telemetry_consumer_xfer_space() < UART_READ_XFER_FRAMES_MAX) {
			vTaskDelay(pdMS_TO_TICKS(1));
			continue;
		}

		// Read data from the UART
		int n = host_link_read(buffer, (SERIAL_BUF_SIZE - 1), pdMS_TO_TICKS(20));

		if (n > 0) {
			for (int i = 0; i < n; i++) {
				telemetry_status_t status = telemetry_consumer_feed_byte(buffer[i]);
				if (status == TELEM_PACKET_READY) {
					packets_ok++;
					// telemetry_dashboard_t dash;
					// if (telemetry_consumer_get_dashboard(&dash)) {
					// 	// Only log if data has changed (to reduce spam)
					// 	static uint16_t last_rpm = 0;
					// 	static uint16_t last_speed = 0;
					// 	if (dash.rpm != last_rpm ||
					// 		dash.speed_kph != last_speed) {
					// 		ESP_LOGI(
					// 			UART_TASK_TAG,
					// 			"Dashboard: RPM=%d, Speed=%d km/h, Gear=%d",
					// 			dash.rpm, dash.speed_kph, dash.gear);
					// 		last_rpm = dash.rpm;
					// 		last_speed = dash.speed_kph;
					// 	}
					// }
				} else if (status == TELEM_ERR_CRC) {
					packets_crc_fail++;
				} else if (status == TELEM_ERR_UNKNOWN_TYPE) {
					ESP_LOGW(UART_TASK_TAG, "unknown packet type");
				}
			}
		}

		// Print statistics every 5 seconds
		uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
		if (now - last_stats_time >= 5000) {
			host_link_rx_errors_t rx;
			host_link_rx_errors(&rx);
			ESP_LOGI(UART_TASK_TAG, "Stats: OK=%lu, CRC_FAIL=%lu (%.1f%% success), RX_OVF=%lu, RX_FULL=%lu", packets_ok,
					 packets_crc_fail,
					 packets_ok > 0 ? (100.0f * packets_ok / (packets_ok + packets_crc_fail)) : 0.0f,
					 (unsigned long)rx.fifo_overflows, (unsigned long)rx.buffer_full);
			last_stats_time = now;
		}

		/* Yield to allow IDLE task to run and reset watchdog. 5 ms rather than 1
		 * cuts wake-ups 5x while staying far inside the RX buffer's headroom:
		 * 115200 baud is ~11.5 B/ms, so ~58 bytes accumulate per period against
		 * a 512-byte driver buffer. Not in update mode: at 921600 baud 5 ms is
		 * ~460 bytes, more than a read takes, and the read itself blocks while
		 * the line is quiet. */
		if (!updating || n < 0) {
			vTaskDelay(pdMS_TO_TICKS(5));
		}
	}
	// Free the buffer and uninstall driver if the task ends (e.g., via a
	// condition)
	free(buffer);
}

static void sd_print_directory(const char *path) {
	DIR *dir = opendir(path);
	if (!dir) {
		ESP_LOGE(TAG, "Failed to open directory %s", path);
		return;
	}

	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		// Ignore '.' and '..'
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}

		size_t path_len = strlen(path);
		size_t name_len = strlen(entry->d_name);
		size_t full_len = path_len + name_len + 2;
		char *full_path = malloc(full_len);
		if (!full_path) {
			ESP_LOGE(TAG, "Failed to allocate memory for path");
			continue;
		}

		sprintf(full_path, "%s/%s", path, entry->d_name);

		struct stat entry_stat;
		if (stat(full_path, &entry_stat) == 0) {
			if (S_ISDIR(entry_stat.st_mode)) {
				ESP_LOGI(TAG, "DIR : %s", full_path);
				sd_print_directory(full_path);
			} else {
				ESP_LOGI(TAG, "FILE: %s (%ld bytes)", full_path, entry_stat.st_size);
			}
		} else {
			ESP_LOGE(TAG, "Failed to stat %s", full_path);
		}

		free(full_path);
	}
	closedir(dir);
}

static void set_backlight(bool on) {
	if (on) {
		wavesahre_rgb_lcd_bl_on();
	} else {
		wavesahre_rgb_lcd_bl_off();
	}
}

/* System-command dispatch (dash_app) plus the board's side of it. Owned by
 * app_main; the hooks below get it as their user pointer. */
typedef struct {
	dash_app_t app;
	bool resync_pending;   /* a switch touched the display; resync after unlock */
	bool selftest_pending; /* this image is still to be judged (selftest_armed()) */
	/* What GET_INFO answers. device_info_init() builds it and
	 * device_identity_init() sets license_state and mac, once, both before the
	 * panel streams; afterwards only the self-test changes flags, on the render
	 * task. */
	telemetry_device_info_t device_info;
	/* The device certificate (#161). cert_boot_load() fills these once at boot,
	 * before the panel streams; #163, #164 and #165 read them. */
	cert_store_t cert_store;
	cert_store_status_t cert_status;
	uint8_t cert[CERT_STORE_SIZE]; /* all zeros unless cert_status == CERT_STORE_OK */
	size_t psram_before;   /* heap at before_commit, for the switch log */
	size_t internal_before;
	bool update_pending;  /* ENTER_UPDATE accepted; the render loop runs it after the unlock */
	uint32_t update_baud; /* its baud, 0 = stay at 115200 */
} fw_dash_t;

/* SET_BACKLIGHT. dash_app has already recorded the host's choice in
 * app.backlight_on, which is what the render loop restores after a resync. */
static void hook_set_backlight(void *user, bool on) {
	fw_dash_t *fw = user;
	/* Mid-resync the render loop owns the backlight and applies backlight_on
	 * when it is done; switching it on here would expose the not-yet-resynced
	 * panel. */
	if (!fw->resync_pending) {
		set_backlight(on);
	}
}

static void hook_reboot(void *user) {
	(void)user;
	esp_restart(); /* does not return */
}

/* GET_INFO, and once at boot. Sends the copy built at boot: reading otadata
 * again here would suspend the cache under the streaming panel. */
static void hook_send_device_info(void *user) {
	fw_dash_t *fw = user;
	esp_err_t err = host_link_send_frame(TELEM_PKT_DEVICE_INFO, &fw->device_info, sizeof(fw->device_info));
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "DEVICE_INFO not sent: %s", esp_err_to_name(err));
	}
}

/* GET_CERT (#164). Sends the copy cert_boot_load() read at boot: reading NVS
 * here would suspend the cache under the streaming panel. */
static void hook_send_device_cert(void *user) {
	fw_dash_t *fw = user;
	const size_t len = fw->cert_status == CERT_STORE_OK ? CERT_STORE_SIZE : 0;
	const uint8_t frames = dash_app_device_cert_frames(len);
	for (uint8_t part = 0; part < frames; part++) {
		telemetry_device_cert_t payload;
		const size_t n = dash_app_fill_device_cert(&payload, fw->cert, len, part);
		esp_err_t err = host_link_send_frame(TELEM_PKT_DEVICE_CERT, &payload, (uint8_t)n);
		if (err != ESP_OK) {
			ESP_LOGW(TAG, "DEVICE_CERT part %u not sent: %s", (unsigned)part, esp_err_to_name(err));
			return;
		}
	}
	ESP_LOGI(TAG, "DEVICE_CERT sent: %u part(s), %u bytes", (unsigned)(len ? frames : 0), (unsigned)len);
}

/* ENTER_UPDATE (#124). Runs inside dash_app_dispatch(), under the LVGL lock, so
 * it only checks the request and records it: the render loop runs the update
 * once the lock is released. A refused request is answered right away and the
 * dash keeps rendering. */
static void hook_enter_update(void *user, uint32_t baud) {
	fw_dash_t *fw = user;
	if (!update_mode_accepts(baud)) {
		update_mode_refuse(baud);
		return;
	}
	/* With rollback on, esp_ota_begin() refuses while this image is still
	 * PENDING_VERIFY. Say so now, before the backlight goes off and the baud
	 * changes, not at BEGIN. The flag clears only once the image is marked
	 * valid (selftest_run()). */
	if (fw->device_info.flags & TELEM_DEVINFO_FLAG_PENDING_VERIFY) {
		update_mode_refuse_unconfirmed();
		return;
	}
	fw->update_baud = baud;
	fw->update_pending = true;
}

/* SET_SKIN / RELOAD_SKIN, the new skin staged and about to replace the old.
 *
 * Tearing the old skin down means SD reads into PSRAM while the RGB DMA
 * streams from it — the contention behind the boot-time tearing
 * (docs/investigations/lcd-boot-investigation.md). So this mirrors boot: backlight off now,
 * and the render loop does the 200 ms settle + waveshare_rgb_lcd_restart() +
 * backlight restore once it has released the LVGL lock.
 *
 * The LVGL lock is held throughout, deliberately: the LVGL task then writes no
 * frames, so the CPU adds no PSRAM traffic of its own while the SD DMA runs,
 * and the frozen frame is dark anyway. */
static void hook_before_commit(void *user) {
	fw_dash_t *fw = user;
	fw->psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
	fw->internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
	set_backlight(false);
}

/* After the commit and any .active write, which dash_app does first so that
 * it, too, happens with the backlight off. */
static void hook_after_commit(void *user, skin_switch_result_t result) {
	fw_dash_t *fw = user;
	fw->resync_pending = true;
	ESP_LOGI(TAG,
			 "skin switch %s | PSRAM free %zu -> %zu (largest block %zu) | internal free %zu -> %zu | "
			 "stack min free %u",
			 skin_switch_result_str(result), fw->psram_before, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
			 heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), fw->internal_before,
			 heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static void render_task(void *arg);

/* "none" when esp_ota_get_state_partition() finds no otadata entry for the slot. Not after
 * idf.py flash: with no factory app, the bootloader writes ota_0 as VALID on the first boot
 * that finds otadata blank (bootloader_utility.c, set_actual_ota_seq()). */
static const char *ota_state_name(esp_err_t err, esp_ota_img_states_t state) {
	if (err != ESP_OK)
		return "none";

	switch (state) {
	case ESP_OTA_IMG_NEW:
		return "NEW";
	case ESP_OTA_IMG_PENDING_VERIFY:
		return "PENDING_VERIFY";
	case ESP_OTA_IMG_VALID:
		return "VALID";
	case ESP_OTA_IMG_INVALID:
		return "INVALID";
	case ESP_OTA_IMG_ABORTED:
		return "ABORTED";
	case ESP_OTA_IMG_UNDEFINED:
		return "UNDEFINED";
	}
	return "STATE_NOT_HANDLED";
}

static void log_ota_boot(void) {
	const esp_partition_t *running = esp_ota_get_running_partition();
	esp_ota_img_states_t state;
	esp_err_t err = esp_ota_get_state_partition(running, &state);
	const esp_partition_t *invalid = esp_ota_get_last_invalid_partition();
	ESP_LOGI(TAG, "ota: running %s, state %s, last invalid %s", running->label, ota_state_name(err, state),
			 invalid ? invalid->label : "none");
}

/* The partition layout this image is built for (fw/partitions.csv). An image finds
 * the table only at the offset it was built with, so it runs on no other layout, and
 * DEVICE_INFO can report the same constant. An fw/sdkconfig from before layout 2
 * keeps the old offset: stop the build instead of mislabelling the image. */
#if CONFIG_PARTITION_TABLE_OFFSET != 0x10000
#error "partition layout 2 needs CONFIG_PARTITION_TABLE_OFFSET=0x10000: delete fw/sdkconfig and run idf.py fullclean"
#endif
#define FW_LAYOUT TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS

/* #163: lock the dash when the licence is not valid. Off in the bench profile. */
#ifdef CONFIG_LICENSE_REQUIRED
#define FW_LICENSE_REQUIRED true
#else
#define FW_LICENSE_REQUIRED false
#endif

/* Read by the hosts out of fw.bin, never by the firmware: fw/main/CMakeLists.txt
 * keeps it in the link. */
const __attribute__((section(".rodata_custom_desc"))) telemetry_image_desc_t fw_image_desc = {
	.magic = TELEM_IMAGE_DESC_MAGIC,
	.layout = FW_LAYOUT,
};

/* DEVICE_INFO's platform half: firmware version, running slot, rollback state.
 * Reads otadata, so app_main calls it before the RGB panel streams from PSRAM.
 * ROLLED_BACK is set exactly when a slot was marked invalid
 * (esp_ota_get_last_invalid_partition()); PENDING_VERIFY while this image waits
 * for its self-test, cleared by selftest_run() on a pass. */
static void device_info_init(fw_dash_t *fw) {
	const esp_partition_t *running = esp_ota_get_running_partition();
	uint8_t flags = 0;
	esp_ota_img_states_t state;
	if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
		flags |= TELEM_DEVINFO_FLAG_PENDING_VERIFY;
	}
	if (esp_ota_get_last_invalid_partition() != NULL) {
		flags |= TELEM_DEVINFO_FLAG_ROLLED_BACK;
	}
	uint8_t slot = 0;
	if (running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN && running->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX) {
		slot = (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN);
	}
	dash_app_fill_device_info(&fw->device_info, esp_app_get_description()->version, FW_LAYOUT, slot, flags);
	ESP_LOGI(TAG, "device info: fw %s, protocol %d.%d, skin schema %u, layout %u, slot %u, flags 0x%02X",
			 fw->device_info.fw_version, TELEM_PROTOCOL_MAJOR, TELEM_PROTOCOL_MINOR, fw->device_info.skin_schema,
			 fw->device_info.layout, slot, flags);
}

/* DEVICE_INFO's identity: the licence state (#164) from the boot load and the
 * boot check, and the factory MAC. */
static void device_identity_init(fw_dash_t *fw, license_result_t check) {
	uint8_t mac[LICENSE_MAC_SIZE] = {0};
	esp_err_t err = license_port_device_mac(mac);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "license: factory MAC unreadable (%s), reporting zeros", esp_err_to_name(err));
		memset(mac, 0, sizeof(mac));
	}
	fw->device_info.license_state = dash_app_license_state(fw->cert_status, check);
	memcpy(fw->device_info.mac, mac, TELEM_DEVINFO_MAC_LEN);
	ESP_LOGI(TAG, "license: %s, mac %02x:%02x:%02x:%02x:%02x:%02x",
			 dash_app_license_state_name(fw->device_info.license_state), mac[0], mac[1], mac[2], mac[3], mac[4],
			 mac[5]);
}

/* ── Self-test of a new OTA image ──
 *
 * An image installed with esp_ota_set_boot_partition() boots PENDING_VERIFY,
 * and any reset before it is marked valid sends the bootloader back to the
 * other slot. The render task judges it once, on its first iteration at least
 * SELFTEST_DELAY_US after boot. LCD and LVGL are up by then, since the render
 * task starts after them; telemetry is not waited for, so a dash with no
 * exporter attached still validates. */
#define SELFTEST_DELAY_US (10LL * 1000 * 1000) /* since boot (esp_timer), not since the task started */

/* Set by the task watchdog ISR. The TWDT stays a warning, with no panic and no
 * reset: this flag is how a starved idle task fails the self-test. */
static volatile bool s_twdt_fired;

/* Overrides the weak hook task_wdt_isr() calls on a timeout. ISR context: no
 * ESP_LOGx. It stays in main.c: task_wdt.c only references it weakly, which
 * does not pull an object out of a .a, while main.c is linked in for
 * app_main. */
void esp_task_wdt_isr_user_handler(void) { s_twdt_fired = true; }

/* Only a PENDING_VERIFY image is judged, as in ESP-IDF's native_ota_example.
 * One that is VALID (ota_0 after idf.py flash, marked by the bootloader on the
 * first boot), UNDEFINED (a slot picked with otatool) or has no otadata entry
 * never is, so a later watchdog event cannot roll back a validated image. FW_SELFTEST_FORCE_FAIL judges, and fails, any
 * image.
 *
 * Reading otadata maps flash, which suspends the cache: app_main calls this
 * before the RGB panel starts streaming from PSRAM. */
static bool selftest_armed(void) {
#ifdef FW_SELFTEST_FORCE_FAIL
	return true;
#else
	esp_ota_img_states_t state;
	return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
		   state == ESP_OTA_IMG_PENDING_VERIFY;
#endif
}

/* One result line either way. Fail: mark the image invalid and reboot into the
 * other slot. Pass: mark it valid, which rewrites an otadata sector. While the
 * flash is written the cache is off and the RGB panel loses sync, so the
 * backlight goes off first and the render loop's settle-and-resync brings the
 * panel back, as after a skin switch. Runs outside the LVGL lock. */
/* Brings NVS up and loads the device certificate once. Reading flash suspends the
 * cache, so app_main calls this before the RGB panel streams from PSRAM, like
 * device_info_init(). If NVS does not come up, the boot goes on with no
 * certificate. Never use the ESP-IDF example that erases NVS when the init
 * returns NO_FREE_PAGES: that would delete the licence, and on a hardened dash
 * an erase of nvs_keys is permanent. */
static void cert_boot_load(fw_dash_t *fw) {
	esp_err_t err = nvs_flash_init();
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "nvs: init failed (%s), continuing with no certificate; the partition is left as it is",
		         esp_err_to_name(err));
	}
	cert_store_init(&fw->cert_store, cert_store_nvs_ops(), err);
	esp_err_t why = ESP_OK;
	fw->cert_status = cert_store_load(&fw->cert_store, fw->cert, &why);
	switch (fw->cert_status) {
	case CERT_STORE_OK:
		ESP_LOGI(TAG, "cert: ok, %u bytes, crc32 %08" PRIx32, (unsigned)CERT_STORE_SIZE,
		         telemetry_crc32(fw->cert, CERT_STORE_SIZE));
		break;
	case CERT_STORE_EMPTY:
		ESP_LOGI(TAG, "cert: empty");
		break;
	default:
		ESP_LOGW(TAG, "cert: %s (%s)", cert_store_status_name(fw->cert_status), esp_err_to_name(why));
		break;
	}
}

static void selftest_run(fw_dash_t *fw) {
#ifdef FW_SELFTEST_FORCE_FAIL
	const char *fail = "forced by FW_SELFTEST_FORCE_FAIL";
#else
	const char *fail = s_twdt_fired ? "task watchdog fired since boot" : NULL;
#endif

	if (fail != NULL) {
		ESP_LOGE(TAG, "self-test: FAIL (%s), rolling back", fail);
		/* Returns only when no other slot holds a bootable image. */
		esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
		ESP_LOGE(TAG, "self-test: no slot to roll back to (%s), keeping this image", esp_err_to_name(err));
		return;
	}

	set_backlight(false);
	esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
	fw->resync_pending = true;
	if (err == ESP_OK) {
		fw->device_info.flags &= (uint8_t)~TELEM_DEVINFO_FLAG_PENDING_VERIFY;
		ESP_LOGI(TAG, "self-test: PASS, image marked valid");
	} else {
		/* Still PENDING_VERIFY, so the next reset rolls it back. */
		ESP_LOGE(TAG, "self-test: PASS, but marking the image valid failed (%s)", esp_err_to_name(err));
	}
}

void app_main(void) {
	/* First: from here on every byte to the host, log or frame, goes through
	 * host_link's mutex. */
	ESP_ERROR_CHECK(host_link_init());
	esp_log_level_set("*", ESP_LOG_DEBUG);
	log_ota_boot();

	/* Owned by app_main for the life of the program; the hooks and the render
	 * task get it as their argument. */
	static fw_dash_t fw;
	device_info_init(&fw);
	cert_boot_load(&fw);
#ifdef FW_CERT_STORE_TEST
	cert_store_test_run(&fw.cert_store, fw.cert_status, fw.cert);
#endif

#ifdef FW_LICENSE_SELFTEST
	/* Bench image only (#162). CPU work, before the panel streams from PSRAM. */
	license_selftest_run();
#endif

	/* The licence check (#164): ~0.2 s of ECDSA on core 1 while this task
	 * brings up I2C and reads the SD card; joined before the skin is chosen (#163). */
	const bool have_cert = fw.cert_status == CERT_STORE_OK;
	license_port_boot_start(have_cert ? fw.cert : NULL, have_cert ? CERT_STORE_SIZE : 0);

	// 0. Telemetry parser state + ctx mutex. Must run before any task or the
	//    render loop touches the consumer API.
	telemetry_consumer_init();

	// 1. Initialize hardware peripherals
	ESP_LOGI(TAG, "Initializing I2C and IO expander...");
	DEV_I2C_Init();
	IO_EXTENSION_Init();

	// 2. Reset LCD and touch via IO expander before panel init
	ESP_LOGI(TAG, "Resetting LCD and touch controller...");
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 0);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 0);
	vTaskDelay(pdMS_TO_TICKS(20));
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 1);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 1);
	vTaskDelay(pdMS_TO_TICKS(100));

	// 3. SD card I/O — all reads before RGB LCD starts DMA from PSRAM
	ESP_LOGI(TAG, "Initializing SD card...");
	bool sd_ok = (sd_mmc_init() == ESP_OK);
	if (!sd_ok) {
		ESP_LOGW(TAG, "SD card not available; will use fallback skin");
	} else {
		ESP_LOGI(TAG, "SD card initialized");
		sd_print_directory("/sdcard");
	}

	static render_engine_t render;
	render_engine_init(&render);

	/* Choose the boot skin and load its assets while still in the SD-safe
	 * window: .active (the last SET_SKIN), then CONFIG_SKIN_ENGINE_DEFAULT_SKIN,
	 * then the first skin on the card. A failure leaves its text in the app for
	 * dash_app_boot_finish(), which needs LVGL and so runs after step 5. */
	static skin_engine_t skin;
	/* The board's LVGL port lock, for the library's own skin_engine_load(). This
	 * file takes the same lock itself around the boot build and the render loop. */
	static const skin_engine_lock_ops_t lvgl_lock = {.lock = lvgl_port_lock, .unlock = lvgl_port_unlock};
	ESP_ERROR_CHECK(skin_engine_init(&skin, &render, "", &lvgl_lock));

	const dash_app_hooks_t hooks = {
		.set_backlight = hook_set_backlight,
		.reboot = hook_reboot,
		.send_device_info = hook_send_device_info,
		.send_device_cert = hook_send_device_cert,
		.enter_update = hook_enter_update,
		.before_commit = hook_before_commit,
		.after_commit = hook_after_commit,
		.user = &fw,
	};
	dash_app_init(&fw.app, &skin, &render, CONFIG_SKIN_ENGINE_ROOT, &hooks);

	/* The licence (#163) before the skin: a locked dash reads no skin. Joining here
	 * rather than after the skin load costs at most what is left of the check (the
	 * "waited" line). Still before the panel streams. */
	const int64_t wait_start_us = esp_timer_get_time();
	device_identity_init(&fw, license_port_boot_wait());
	ESP_LOGI(TAG, "license: waited %lld ms for the boot check, %s by this build",
			 (long long)((esp_timer_get_time() - wait_start_us) / 1000),
			 FW_LICENSE_REQUIRED ? "required" : "not required");

	dash_app_boot_opts_t boot = {
		.storage_ok = sd_ok,
		.default_skin = CONFIG_SKIN_ENGINE_DEFAULT_SKIN,
		.license = {.required = FW_LICENSE_REQUIRED, .state = fw.device_info.license_state},
	};
	memcpy(boot.license.mac, fw.device_info.mac, sizeof(boot.license.mac));
	dash_app_boot_prepare(&fw.app, &boot);

	/* Still before the panel streams: reading otadata and the partition table
	 * suspends the cache. */
	fw.selftest_pending = selftest_armed();
	update_mode_init(&fw.cert_store);

	// 4. Start display and turn off backlight
	ESP_LOGI(TAG, "Initializing RGB LCD...");
	esp_lcd_panel_handle_t panel_handle = waveshare_esp32_s3_rgb_lcd_init();
	wavesahre_rgb_lcd_bl_off();

	// 5. Initialize LVGL
	ESP_LOGI(TAG, "Initializing LVGL...");
	ESP_ERROR_CHECK(lvgl_port_init(panel_handle, NULL));

	// 6. Hold lock so the LVGL task can't flush empty frames while we build
	lvgl_port_lock(-1);

	dash_app_boot_finish(&fw.app);

	/* Binding/screen debug overlay — no-op unless CONFIG_RENDER_ENGINE_DEBUG
	 * is enabled (menuconfig → Component config → Render engine). Created
	 * here because it must run on the UI thread, under the LVGL lock. */
	render_debug_overlay_create(&render);

	// 7. Release lock — LVGL task starts rendering the skin UI
	lvgl_port_unlock();

	// 8. Let LVGL render 2+ full frames so both buffers are in sync,
	//    then resync DMA (clears any desync from PSRAM contention
	//    during the heavy first render) and turn on backlight.
	vTaskDelay(pdMS_TO_TICKS(200));
	waveshare_rgb_lcd_restart();
	set_backlight(fw.app.backlight_on);

	ESP_LOGI(TAG, "Render engine: %zu binding(s) registered", render.count);
	render_engine_dump_bindings(&render);
	ESP_LOGI(TAG, "Initialization complete — entering render loop");

	/* The boot DEVICE_INFO, for an exporter already listening. Before the render
	 * task exists, so nothing else touches fw.device_info yet. */
	hook_send_device_info(&fw);

	/* Pinned to Core 1, alongside the LVGL task. app_main runs on Core 0, so the
	 * RGB panel's bounce-buffer refill ISR is registered there too; that ISR has
	 * a hard per-block deadline and starving it produces torn scanlines. Keeping
	 * the UART parser off Core 0 leaves that core to the refill and the render
	 * loop. The UART ISR is on Core 1 too: host_link installs the driver there,
	 * since a refill on Core 0 outlasts the RX FIFO at 921600 baud. */
	xTaskCreatePinnedToCore(uart_task, "uart_rx", UART_TASK_STACK_SIZE, NULL, 5, NULL, 1);

	/* Core 0, where the loop always ran (see the uart_task comment above).
	 * app_main returns right after, and its task — small stack — is deleted. */
	if (xTaskCreatePinnedToCore(render_task, "render", RENDER_TASK_STACK_SIZE, &fw, RENDER_TASK_PRIORITY, NULL,
								RENDER_TASK_CORE) != pdPASS) {
		ESP_LOGE(TAG, "Failed to create render task");
		abort();
	}
}

/* Drain system commands, push telemetry into the bindings, and resync the
 * panel after a skin switch — forever. @p arg is app_main's static fw_dash_t. */
static void render_task(void *arg) {
	fw_dash_t *fw = (fw_dash_t *)arg;
	int64_t poll_tick_max_us = 0;
	uint32_t iterations = 0;

	while (1) {
		lvgl_port_lock(-1);
		/* Drain before the poll so a SET_SCREEN in this window is reflected by
		 * the same frame. `while`, not `if`: the FIFO exists precisely so two
		 * commands arriving inside one 30 ms window both execute, in order. */
		telemetry_command_t cmd;
		while (telemetry_consumer_take_command(&cmd)) {
			dash_app_dispatch(&fw->app, &cmd);
		}
		int64_t poll_start_us = esp_timer_get_time();
		render_engine_poll_telemetry(fw->app.render);
		render_engine_tick(fw->app.render, lv_tick_get());
		int64_t poll_tick_us = esp_timer_get_time() - poll_start_us;
		lvgl_port_unlock();

		if (poll_tick_us > poll_tick_max_us) {
			poll_tick_max_us = poll_tick_us;
		}
		if (++iterations >= RENDER_TIMING_WINDOW) {
			ESP_LOGI(TAG, "poll+tick max %lld us over %d iterations", (long long)poll_tick_max_us,
					 RENDER_TIMING_WINDOW);
			poll_tick_max_us = 0;
			iterations = 0;
		}

		/* Once, outside the lock. A pass sets resync_pending, handled by the
		 * block below in this same iteration. */
		if (fw->selftest_pending && esp_timer_get_time() >= SELFTEST_DELAY_US) {
			fw->selftest_pending = false;
			selftest_run(fw);
		}

		/* ENTER_UPDATE, recorded by its hook during the dispatch above. The
		 * update writes flash, which suspends the cache the RGB panel streams
		 * from: the backlight goes off, and the LVGL lock is held so LVGL draws
		 * nothing meanwhile, as during a skin commit. update_mode_run() returns
		 * only after a failed transfer (success reboots), and the resync below
		 * then brings the panel and the host's backlight back. */
		if (fw->update_pending) {
			fw->update_pending = false;
			set_backlight(false);
			lvgl_port_lock(-1);
			update_mode_run(fw->update_baud);
			lvgl_port_unlock();
			fw->resync_pending = true;
		}

		/* After a skin switch or a self-test pass: the same settle-and-resync
		 * as boot step 8, and only now, with the lock released, can LVGL render
		 * the new skin into both buffers. Once per iteration however many
		 * switches were drained.
		 * The backlight comes back only if the host had not turned it off. */
		if (fw->resync_pending) {
			vTaskDelay(pdMS_TO_TICKS(200));
			waveshare_rgb_lcd_restart();
			fw->resync_pending = false;
			set_backlight(fw->app.backlight_on);
		}

		/* Chosen when the panel refreshed at ~33.7 Hz (~29.7 ms): polling faster
		 * than the panel only burns PSRAM bandwidth the LCD DMA needs, with no
		 * visible gain. The pixel clock is now 20 MHz (~21.8 Hz, ~46 ms per
		 * frame, see rgb_lcd_port.h); 30 ms is kept so a value never waits more
		 * than one poll before it can reach the next frame. */
		vTaskDelay(pdMS_TO_TICKS(30));
	}
}
