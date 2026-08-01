
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>

#include "acc_provider.h"
#include "recorder/recorder.h"
#include "telemetry_provider.h"

int main(int argc, char** argv) {
  // Usage: telemetry_exporter [--record <path.trec>]
  // Captures every packet the exporter builds to a file, independent of
  // whether a dashboard is connected over serial, so a real driving session
  // can be replayed later (tools/telemetry_replay.c) for E2E tests without
  // needing ACC running every time. See docs/e2e-test-plan.md.
  const char* record_path = nullptr;
  for (int i = 1; i < argc - 1; i++) {
    if (std::strcmp(argv[i], "--record") == 0) {
      record_path = argv[i + 1];
    }
  }

  ACCProvider acc;

  if (!acc.Connect()) {
    std::cerr << "Could not connect to ACC. Is the game running?" << std::endl;
    // We can continue running without game to let it connect later if supported
  } else {
    std::cout << "Connected to " << acc.Name() << "!" << std::endl;
  }

  std::unique_ptr<Recorder> recorder;
  if (record_path) {
    recorder = std::make_unique<Recorder>(record_path);
    if (!recorder->isOpen()) {
      std::cerr << "Failed to open recording file: " << record_path << std::endl;
      recorder.reset();
    } else {
      std::cout << "Recording telemetry to " << record_path << std::endl;
    }
  }

  // Serial serial("\\\\.\\COM5", 115200);
  // if (!serial.isOpen()) {
  //   std::cerr << "Failed to open serial port" << std::endl;
  // }
  // TelemetryProvider telemetry(&acc, &serial, recorder.get());

  TelemetryProvider telemetry(&acc, nullptr, recorder.get());  // Use &serial when ready

  std::cout << "Reading telemetry..." << std::endl;

  while (telemetry.Tick()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }

  return 0;
}