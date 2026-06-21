#include "hal/hal.h"
#include "lvgl/lvgl.h"
#include "render_engine.h"
#include "skin_engine.h"
#include "telemetry_injector.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char *skin_dir = (argc > 1) ? argv[1] : "./assets/test_skin";
	const char *serial_port = NULL;

	for (int i = 1; i < argc - 1; i++)
	{
		if (strcmp(argv[i], "--serial") == 0)
			serial_port = argv[i + 1];
		if (strcmp(argv[i], "--skin") == 0)
			skin_dir = argv[i + 1];
	}

	lv_init();
	sdl_hal_init(1024, 600);

	static render_engine_t render;
	render_engine_init(&render);

	static skin_engine_t skin;
	skin_engine_init(&skin, &render, skin_dir);
	skin_engine_load_assets(&skin);
	skin_engine_build_ui(&skin);

	injector_args_t args = {.serial_port = serial_port, .render = &render};
	pthread_t tid;
	pthread_create(&tid, NULL, telemetry_thread, &args);

	while (1)
	{
		lv_timer_handler();
		usleep(10 * 1000);
	}
}
