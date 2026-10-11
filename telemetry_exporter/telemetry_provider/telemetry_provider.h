#pragma once

#include <cstdint>

#include "providers/common/game_provider.h"
#include "recorder/recorder.h"
#include "serial/serial.h"

class TelemetryProvider {
 public:
  TelemetryProvider(IGameProvider* game_provider, Serial* serial = nullptr,
                    Recorder* recorder = nullptr);

  // Runs a ciycle: poll -> normalize -> pack -> send
  bool Tick();

  // gets the latest normalized telemetry
  const NormalizedTelemetry Latest() const;

 private:
  IGameProvider* m_provider;
  NormalizedTelemetry m_telemetry;
  Serial* m_serial;
  Recorder* m_recorder;
  uint32_t m_tick; /**< paces the packets that don't need to go out every frame */
};
