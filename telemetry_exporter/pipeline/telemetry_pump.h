#pragma once

#include <cstdint>

#include "providers/common/game_provider.h"
#include "io/recorder/recorder.h"
#include "io/serial/serial.h"

class TelemetryPump {
 public:
  TelemetryPump(IGameProvider* game_provider, Serial* serial = nullptr,
                Recorder* recorder = nullptr);

  // Runs a ciycle: poll -> normalize -> pack -> send
  bool Tick();

  // For a session that finds the dash on another port. `serial` must outlive
  // the pump or the next SetSerial().
  void SetSerial(Serial* serial) { m_serial = serial; }

  // gets the latest normalized telemetry
  const NormalizedTelemetry Latest() const;

 private:
  IGameProvider* m_provider;
  NormalizedTelemetry m_telemetry;
  Serial* m_serial;
  Recorder* m_recorder;
  uint32_t m_tick; /**< paces the packets that don't need to go out every frame */
};
