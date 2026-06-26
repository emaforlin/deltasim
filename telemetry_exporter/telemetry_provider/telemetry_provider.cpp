#include "telemetry_provider.h"

#include <iostream>

#include "serial/serial.h"
#include "telemetry_packer/telemetry_packer.h"

TelemetryProvider::TelemetryProvider(IGameProvider* game_provider,
                                     Serial* serial)
    : m_provider(game_provider), m_serial(serial) {}

bool TelemetryProvider::Tick() {
  if (!m_provider->Poll(m_telemetry)) {
    return false;
  }

  uint8_t pkt_buf[TELEMETRY_MAX_FRAME_SIZE];
  size_t pkt_len = 0;

  if (m_serial && m_serial->isOpen()) {
    // Pack and send Powertrain
    if (BuildPowertrainPacket(m_telemetry, pkt_buf, &pkt_len)) {
      m_serial->write(pkt_buf, pkt_len);
    }
    // Pack and send Session
    if (BuildSessionPacket(m_telemetry, pkt_buf, &pkt_len)) {
      m_serial->write(pkt_buf, pkt_len);
    }
    // Pack and send Electronics
    if (BuildElectronicsPacket(m_telemetry, pkt_buf, &pkt_len)) {
      m_serial->write(pkt_buf, pkt_len);
    }
  } else {
    // Just for debug when serial is not connected
    system("cls");
    std::cout << "Speed: " << m_telemetry.speed << " km/h" << std::endl
              << "Lap: " << m_telemetry.current_lap << std::endl
              << "ABS: " << m_telemetry.abs_level << std::endl;
  }

  return true;
}

const NormalizedTelemetry TelemetryProvider::Latest() const {
  return m_telemetry;
}