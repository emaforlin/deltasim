#include <pthread.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include "lvgl/lvgl.h"
#include "hal/hal.h"
#include "ui.h"
#include "telemetry_protocol.h"
#include "telemetry_consumer.h"
#include <stdio.h>
#include "rgb_lcd_port.h" // Header for Waveshare RGB LCD driver

// telemetry_packet_type_t global_data;
pthread_mutex_t data_mutex = PTHREAD_MUTEX_INITIALIZER;

// --- HILO SIMULADOR DE NÚCLEO 0 (Comunicación Serial) ---
void *serial_thread(void *arg)
{
  // CAMBIA ESTO por el puerto que te de 'socat' (ej. /dev/pts/3)
  const char *serial_port = "/dev/pts/3";

  printf("Opening serial port: %s\n", serial_port);

  int fd = open(serial_port, O_RDWR | O_NOCTTY);
  if (fd < 0)
  {
    printf("Error: failed to open serial port %s\n", serial_port);
    return NULL;
  }

  printf("✅ Serial port open\n");
  telemetry_consumer_init();
  printf("🚀 Waiting for telemtry data...\n\n");

  uint8_t buffer[256];
  uint32_t last_dashboard_count = 0;
  uint32_t last_timing_count = 0;
  uint32_t last_packets_received = 0;
  uint32_t last_packets_errors = 0;

  while (1)
  {
    // Leemos bytes del puerto serial
    int n = read(fd, buffer, sizeof(buffer));
    if (n > 0)
    {
      pthread_mutex_lock(&data_mutex);
      // Alimentamos cada byte al consumidor
      for (int i = 0; i < n; i++)
      {
        telemetry_status_t status = telemetry_consumer_feed_byte(buffer[i]);
        printf("Recv: %d bytes\n", n);
        if (status == TELEM_PACKET_READY)
        {
          const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
        }
        else if (status == TELEM_ERR_CRC)
        {
          printf("❌ Error de CRC\n");
        }
        else if (status == TELEM_ERR_UNKNOWN_TYPE)
        {
          printf("⚠️  Tipo de paquete desconocido\n");
        }
      }
    }

    // Mostrar estadísticas periódicamente
    const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();

    pthread_mutex_unlock(&data_mutex);
  }
  usleep(2000);
}

// --- HILO PRINCIPAL (Núcleo 1 - Renderizado) ---
int main(int argc, char **argv)
{
  printf("iniciando simulacion");
  lv_init();

  // Inicialización del simulador de pantalla (SDL)
  sdl_hal_init(800, 480);

  // Inicializamos tu UI de SquareLine
  ui_init();

  // Lanzamos el hilo de comunicación (Core 0)
  pthread_t thread_id;
  pthread_create(&thread_id, NULL, serial_thread, NULL);

  while (1)
  {
    // Actualizamos los widgets de LVGL con los datos recibidos
    pthread_mutex_lock(&data_mutex);
    const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();

    if (snap->dashboard_valid)
    {
      char speed_kph[32];
      char gear_text[8];

      snprintf(speed_kph, sizeof(speed_kph), "%u RPM", snap->dashboard.speed_kph);

      if (snap->dashboard.gear == -1)
        snprintf(gear_text, sizeof(gear_text), "R");
      else if (snap->dashboard.gear == 0)
        snprintf(gear_text, sizeof(gear_text), "N");
      else
        snprintf(gear_text, sizeof(gear_text), "%d", snap->dashboard.gear);

      // lv_label_set_text(uic_, rpm_text);
      lv_label_set_text(uic_SpeedValue, speed_kph);
      lv_label_set_text(uic_GearValue, gear_text);
    }

    pthread_mutex_unlock(&data_mutex);

    // Motor de LVGL
    lv_timer_handler();
    usleep(10000);
  }
}