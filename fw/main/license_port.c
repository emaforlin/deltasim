#include "license_port.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "license_keys.h"
#include "license_mbedtls.h"
#include <string.h>

static const char *TAG = "LICENSE";

esp_err_t license_port_device_mac(uint8_t mac[LICENSE_MAC_SIZE])
{
	return esp_efuse_mac_get_default(mac);
}

license_result_t license_port_check(const uint8_t *cert, size_t cert_len, license_fields_t *out)
{
	uint8_t mac[LICENSE_MAC_SIZE];
	esp_err_t err = license_port_device_mac(mac);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "factory MAC unreadable: %s", esp_err_to_name(err));
		if (out != NULL) {
			memset(out, 0, sizeof *out);
		}
		return LICENSE_VERIFY_ERROR;
	}

	size_t key_count = 0;
	const license_key_t *keys = license_trusted_keys(&key_count);
	const license_trust_t trust = {.keys = keys, .key_count = key_count, .verify = license_mbedtls_verify};
	return license_check(cert, cert_len, mac, &trust, out);
}
