#include "lvgl_port.h"

#include "esp_attr.h"

IRAM_ATTR bool lvgl_port_notify_rgb_vsync(void)
{
	return false;
}
