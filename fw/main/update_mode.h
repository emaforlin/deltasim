/**
 * @file update_mode.h
 * @brief The board's side of a firmware update over XFER (#124): the esp_ota_*
 *        sink and the certificate sink (#165), the update task and the baud
 *        switch around libs/fw_update.
 *
 * ENTER_UPDATE reaches the enter_update hook inside dash_app_dispatch(), under
 * the LVGL lock, so the hook only checks the request (update_mode_accepts(),
 * and that the running image is not PENDING_VERIFY) and records it. The render task runs update_mode_run() after the unlock: it
 * starts the update task on Core 0 and waits for it, so rendering is parked
 * for the whole update. The task sends RESULT READY at 115200, switches UART0 to
 * the requested baud with an 8 KB RX buffer, and feeds the XFER frames the
 * consumer queued into libs/fw_update. On RESULT OK it reboots 500 ms later;
 * on any failure UART0 goes back to 115200 and update_mode_run() returns.
 *
 * Only this file calls esp_ota_begin/write/end/abort/set_boot_partition.
 * Design: docs/architecture/firmware-update.md.
 */

#ifndef UPDATE_MODE_H
#define UPDATE_MODE_H

#include <stdbool.h>
#include <stdint.h>

#include "cert_store.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Find the slot an update would go to and set up the state machine.
 *        Reads the partition table, so app_main calls it before the RGB panel
 *        streams from PSRAM.
 * @param store app_main's certificate store, already loaded: a certificate
 *        install saves into it. It must outlive update mode.
 */
void update_mode_init(const cert_store_t *store);

/** @brief ENTER_UPDATE's baud is one the dash switches to: 0 (stay at 115200),
 *         115200, 230400, 460800 or 921600. */
bool update_mode_accepts(uint32_t baud);

/** @brief Answer an ENTER_UPDATE whose baud update_mode_accepts() refused:
 *         RESULT XFER_ERR_PROTOCOL at 115200. The dash keeps rendering. */
void update_mode_refuse(uint32_t baud);

/** @brief Answer an ENTER_UPDATE that arrives while the running image is still
 *         PENDING_VERIFY (its first ~10 s after an update): RESULT
 *         XFER_ERR_FLASH with ESP_ERR_OTA_ROLLBACK_INVALID_STATE at 115200,
 *         which is what esp_ota_begin() would return at BEGIN. The dash keeps
 *         rendering. */
void update_mode_refuse_unconfirmed(void);

/**
 * @brief Run one update from the render task, outside the LVGL lock. Blocks
 *        until the transfer fails, with UART0 back at 115200; on success the
 *        dash reboots and this never returns.
 * @param baud An accepted ENTER_UPDATE baud; 0 is 115200.
 */
void update_mode_run(uint32_t baud);

/** @brief The update task is running: uart_task then applies backpressure. */
bool update_mode_active(void);

#ifdef __cplusplus
}
#endif

#endif /* UPDATE_MODE_H */
