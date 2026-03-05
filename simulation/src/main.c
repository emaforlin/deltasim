#include "hal/hal.h"
#include "lvgl/lvgl.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "ui.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

pthread_mutex_t data_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Serial reader thread — simulates the UART task running on Core 0 of the
 * ESP32. Reads raw bytes from a virtual serial port and feeds them to the
 * telemetry parser. Use 'socat' to create a virtual port pair and point
 * serial_port to one end. */
void *serial_thread(void *arg) {
  /* Change this to match the port provided by socat (e.g. /dev/pts/3) */
  const char *serial_port = "/dev/pts/3";

  printf("Opening serial port: %s\n", serial_port);

  int fd = open(serial_port, O_RDWR | O_NOCTTY);
  if (fd < 0) {
    printf("Error: failed to open serial port %s\n", serial_port);
    return NULL;
  }

  printf("Serial port open\n");
  telemetry_consumer_init();
  printf("Waiting for telemetry data...\n\n");

  uint8_t buffer[256];

  while (1) {
    int n = read(fd, buffer, sizeof(buffer));
    if (n > 0) {
      pthread_mutex_lock(&data_mutex);

      for (int i = 0; i < n; i++) {
        telemetry_status_t status = telemetry_consumer_feed_byte(buffer[i]);
        if (status == TELEM_PACKET_READY) {
          /* Packet decoded — main loop will pick it up via get_snapshot() */
        } else if (status == TELEM_ERR_CRC) {
          printf("CRC error\n");
        } else if (status == TELEM_ERR_UNKNOWN_TYPE) {
          printf("Unknown packet type\n");
        }
      }

      pthread_mutex_unlock(&data_mutex);
    }

    usleep(2000);
  }

  return NULL;
}

/* Main entry point — simulates the rendering task running on Core 1 of the
 * ESP32. */
int main(int argc, char **argv) {
  printf("Starting simulation\n");
  lv_init();

  /* Initialize the display via SDL */
  sdl_hal_init(800, 480);

  /* Initialize the SquareLine Studio UI */
  ui_init();

  /* Launch the serial reader thread (mirrors Core 0 on the ESP32) */
  pthread_t thread_id;
  pthread_create(&thread_id, NULL, serial_thread, NULL);

  while (1) {
    /* Update LVGL widgets with the latest telemetry snapshot */
    pthread_mutex_lock(&data_mutex);
    const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();

    if (snap->dashboard_valid) {
      char speed_kph[32];
      char gear_text[8];

      snprintf(speed_kph, sizeof(speed_kph), "%u RPM",
               snap->dashboard.speed_kph);

      if (snap->dashboard.gear == -1)
        snprintf(gear_text, sizeof(gear_text), "R");
      else if (snap->dashboard.gear == 0)
        snprintf(gear_text, sizeof(gear_text), "N");
      else
        snprintf(gear_text, sizeof(gear_text), "%d", snap->dashboard.gear);

      lv_label_set_text(uic_SpeedValue, speed_kph);
      lv_label_set_text(uic_GearValue, gear_text);
    }

    pthread_mutex_unlock(&data_mutex);

    /* Drive the LVGL timer engine */
    lv_timer_handler();
    usleep(10000);
  }
}