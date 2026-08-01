#include "telemetry_provider.h"

#include <iostream>

#include "serial/serial.h"
#include "telemetry_packer/telemetry_packer.h"

namespace {
/* Session identity (track, car, session type) is 49 bytes of essentially static
 * data. Sending it every frame would spend ~2.9 kB/s of a 115200-baud line on
 * repeating a string that changes once a session; once a second is plenty for
 * the dashboard to pick it up. */
constexpr uint32_t kSessionIdEveryNTicks = 60;
}  // namespace

TelemetryProvider::TelemetryProvider(IGameProvider* game_provider,
                                     Serial* serial, Recorder* recorder)
    : m_provider(game_provider), m_serial(serial), m_recorder(recorder),
      m_tick(0) {}

bool TelemetryProvider::Tick() {
  if (!m_provider->Poll(m_telemetry)) {
    return false;
  }

  uint8_t pkt_buf[TELEMETRY_MAX_FRAME_SIZE];
  size_t pkt_len = 0;

  bool have_serial = m_serial && m_serial->isOpen();
  bool have_recorder = m_recorder && m_recorder->isOpen();

  if (have_serial || have_recorder) {
    // Pack and send/record Powertrain
    if (BuildPowertrainPacket(m_telemetry, pkt_buf, &pkt_len)) {
      if (have_serial) m_serial->write(pkt_buf, pkt_len);
      if (have_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
    // Pack and send/record Session
    if (BuildSessionPacket(m_telemetry, pkt_buf, &pkt_len)) {
      if (have_serial) m_serial->write(pkt_buf, pkt_len);
      if (have_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
    // Pack and send/record Electronics
    if (BuildElectronicsPacket(m_telemetry, pkt_buf, &pkt_len)) {
      if (have_serial) m_serial->write(pkt_buf, pkt_len);
      if (have_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
    // Pack and send/record Tyres
    if (BuildTyresPacket(m_telemetry, pkt_buf, &pkt_len)) {
      if (have_serial) m_serial->write(pkt_buf, pkt_len);
      if (have_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
    // Pack and send/record Session ID, at a fraction of the loop rate
    if (m_tick % kSessionIdEveryNTicks == 0 &&
        BuildSessionIdPacket(m_telemetry, pkt_buf, &pkt_len)) {
      if (have_serial) m_serial->write(pkt_buf, pkt_len);
      if (have_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
  }

  m_tick++;

  if (!have_serial) {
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