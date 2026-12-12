#pragma once

#include "cert_store.h"

/**
 * The NVS backend of the certificate store (#161).
 *
 * NVS namespaces on the `nvs` partition:
 *   - `license`: key `cert`, one 108-byte blob, the device certificate. Written
 *     by this file only; read once at boot.
 *   - `espnow`: reserved for the ESP-NOW PMK and LMK keys. Nothing writes it.
 *
 * Plain NVS on the bench profile; encrypted when CONFIG_NVS_ENCRYPTION is on (the
 * secure profile), with the same code. The firmware never erases NVS.
 */
const cert_store_ops_t *cert_store_nvs_ops(void);
