#include "acc_provider.h"

#include <string.h>

#include "acc_shmem.h"

namespace {
// Convert a wide ACC shared-memory string into a fixed-size narrow buffer,
// always null-terminated. Windows-only (WideCharToMultiByte); this provider
// depends on <windows.h> anyway, so no portability concern here.
void CopyWideToNarrow(char* dst, size_t dst_size, const wchar_t* src) {
    if (dst_size == 0) {
        return;
    }
    int written = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, static_cast<int>(dst_size), nullptr, nullptr);
    if (written <= 0) {
        // Conversion failed or the source did not fit; yield an empty string.
        dst[0] = '\0';
    }
    dst[dst_size - 1] = '\0';
}
}  // namespace

ACCProvider::ACCProvider() : physics_reader(ACC_PHYSICS), graphics_reader(ACC_GRAPHICS), static_reader(ACC_STATIC) {}

bool ACCProvider::Connect() {
    if (!physics_reader.init()) {
        return false;
    }
    if (!graphics_reader.init()) {
        return false;
    }
    if (!static_reader.init()) {
        return false;
    }

    return true;
}

bool ACCProvider::Poll(NormalizedTelemetry& out) {
    auto physicsData = physics_reader.data();
    auto graphicsData = graphics_reader.data();
    auto staticData = static_reader.data();

    if (!physicsData || !graphicsData || !staticData) {
        return false;
    }

    // ── Session ID ──
    CopyWideToNarrow(out.track_name, sizeof(out.track_name), staticData->track);
    CopyWideToNarrow(out.car_model, sizeof(out.car_model), staticData->carModel);
    CopyWideToNarrow(out.car_id, sizeof(out.car_id), staticData->carModel);
    out.session_type = static_cast<session_type_t>(graphicsData->session);

    // ── Powertrain ──
    out.rpm = physicsData->rpm;
    out.gear = physicsData->gear - 1;  // 0=R, 1=N, 2=1st -> -1=R, 0=N, 1=1st
    out.speed = physicsData->speedKmh;
    out.throttle = physicsData->gas;
    out.brake = physicsData->brake;
    out.clutch = physicsData->clutch;
    out.fuel_remaining = physicsData->fuel;
    out.fuel_per_lap = graphicsData->fuelXLap;
    out.laps_remaining_on_fuel = graphicsData->fuelEstimatedLaps;
    out.water_temp = physicsData->waterTemp;
    out.oil_temp = 999;

    // ── Electronics & Setup ──
    out.ignition = physicsData->ignitionOn != 0;
    out.starter_engaged = physicsData->starterEngineOn != 0;
    out.pit_limiter = physicsData->pitLimiterOn != 0;
    out.abs_working = physicsData->abs > 0.0f;
    out.tc_working = physicsData->tc > 0.0f;
    out.abs_level = graphicsData->ABS;
    out.tc_level = graphicsData->TC;
    out.tc_cut = graphicsData->TCCUT;
    out.engine_map = graphicsData->EngineMap;
    out.flashing_headlights = graphicsData->flashingLights;
    memcpy(&out.brake_temp, physicsData->brakeTemp, sizeof(physicsData->brakeTemp));

    // ── Session & Timing ──
    out.current_lap_time_ms = graphicsData->iCurrentTime;
    out.best_lap_time_ms = graphicsData->iBestTime;
    out.last_lap_time_ms = graphicsData->iLastTime;
    out.predicted_lap_time_ms = graphicsData->iEstimatedLapTime;

    out.current_sector_time_ms = graphicsData->iSplitTime;
    out.last_sector_time_ms = graphicsData->lastSectorTime;
    out.delta_time_ms = out.current_sector_time_ms - out.last_sector_time_ms;

    out.current_lap = graphicsData->completedLaps;
    out.total_laps = graphicsData->numberOfLaps;
    out.position = graphicsData->position;
    out.total_cars = graphicsData->activeCars;

    out.tyre_compound = TYRE_UNKNOWN;
    memcpy(&out.tyre_pressure, physicsData->wheelPressure, sizeof(physicsData->wheelPressure));
    memcpy(&out.tyre_temp, physicsData->tyreCoreTemperature, sizeof(physicsData->tyreCoreTemperature));

    return true;
}

const char* ACCProvider::Name() const { return "ACC"; }

const char* ACCProvider::Key() const { return "acc"; }