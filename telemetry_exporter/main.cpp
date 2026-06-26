
#include <iostream>
#include <thread>

#include "acc_provider.h"
#include "telemetry_provider.h"

int main() {
  ACCProvider acc;

  if (!acc.Connect()) {
    std::cerr << "Could not connect to ACC. Is the game running?" << std::endl;
    // We can continue running without game to let it connect later if supported
  } else {
    std::cout << "Connected to " << acc.Name() << "!" << std::endl;
  }

  // Serial serial("\\\\.\\COM5", 115200);
  // if (!serial.isOpen()) {
  //   std::cerr << "Failed to open serial port" << std::endl;
  // }
  // TelemetryProvider telemetry(&acc, &serial);

  TelemetryProvider telemetry(&acc, nullptr);  // Use &serial when ready

  std::cout << "Reading telemetry..." << std::endl;

  while (telemetry.Tick()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }

  return 0;
}