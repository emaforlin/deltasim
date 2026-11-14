#pragma once
#include "common/normalized_telemetry.h"

class IGameProvider {
 public:
  virtual ~IGameProvider() = default;

  // Tries to connect to the game datasource, returns true if successful
  virtual bool Connect() = 0;

  // Reads the latest sample of game data and writes it to the normalized
  // telemetry Returns true if there are new data available
  virtual bool Poll(NormalizedTelemetry& out) = 0;

  // Returns the name of the game (logging purposes)
  virtual const char* Name() const = 0;

  // Returns the game's short key, the prefix of a car_skins entry ("acc",
  // "ac1", "ir"). Not the exporter.json `game` value ("iracing").. Used to identify the game in the car_skins map
  virtual const char* Key() const = 0;
};