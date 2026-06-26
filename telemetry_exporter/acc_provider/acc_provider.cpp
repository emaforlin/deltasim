#include "acc_provider.h"
#include "acc_shmem.h"

ACCProvider::ACCProvider()
    : physics_reader(ACC_PHYSICS), graphics_reader(ACC_GRAPHICS) {}

bool ACCProvider::Connect() {
  if (!physics_reader.init()) {
    return false;
  }
  if (!graphics_reader.init()) {
    return false;
  }
  return true;
}

bool ACCProvider::Poll(NormalizedTelemetry &out) {
  auto physicsData = physics_reader.data();
  auto graphicsData = graphics_reader.data();

  if (!physicsData || !graphicsData) {
    return false;
  }

  // ── Powertrain ──
  out.rpm = physicsData->rpm;
  out.speed = physicsData->speedKmh;
  out.gear = physicsData->gear - 1; // 0=R, 1=N, 2=1st -> -1=R, 0=N, 1=1st
  out.throttle = physicsData->gas;
  out.brake = physicsData->brake;
  out.clutch = physicsData->clutch;
  out.fuel = physicsData->fuel;
  out.water_temp = physicsData->waterTemp;

  // ── Electronics & Setup ──
  out.pit_limiter = physicsData->pitLimiterOn != 0;
  out.abs_active = physicsData->abs > 0.0f;
  out.tc_active = physicsData->tc > 0.0f;
  out.ignition = physicsData->ignitionOn != 0;
  out.starter = physicsData->starterEngineOn != 0;
  out.abs_level = graphicsData->ABS;
  out.tc_level = graphicsData->TC;
  out.engine_map = graphicsData->EngineMap;

  // ── Session & Timing ──
  out.current_lap_time_ms = graphicsData->iCurrentTime;
  out.best_lap_time_ms = graphicsData->iBestTime;
  out.last_lap_time_ms = graphicsData->iLastTime;
  out.current_lap = graphicsData->completedLaps;
  out.total_laps = graphicsData->numberOfLaps;
  out.position = graphicsData->position;
  out.total_cars = graphicsData->activeCars;

  // // Convert trackStatus string to int enum
  // out.track_status = 0; // fallback
  // if (wcsncmp(graphicsData->trackStatus, L"Green", 5) == 0) out.track_status
  // = 1; else if (wcsncmp(graphicsData->trackStatus, L"Yellow", 6) == 0)
  // out.track_status = 2; else if (wcsncmp(graphicsData->trackStatus, L"Red",
  // 3) == 0) out.track_status = 3;

  return true;
}

const char *ACCProvider::Name() const { return "ACC"; }
