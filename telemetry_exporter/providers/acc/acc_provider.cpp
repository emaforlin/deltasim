#include "acc_provider.h"

#include <string.h>

#include <climits>
#include <cstdlib>
#include <cwchar>
#include <cwctype>

#include "acc_shmem.h"

namespace {

/* ACC's session enum is wider than the contract's. 0-3 match one to one, and a
 * hot stint's superpole is a qualifying lap. Time attack, drift, drag and the
 * hot stint itself have no contract value. */
session_type_t MapSessionType(ACC_SESSION_TYPE session) {
    switch (session) {
        case ACC_PRACTICE:
            return SESSION_PRACTICE;
        case ACC_QUALIFY:
        case ACC_HOTSTINT_SUPERPOLE:
            return SESSION_QUALIFY;
        case ACC_RACE:
            return SESSION_RACE;
        case ACC_HOTLAP:
            return SESSION_HOTLAP;
        default:
            return SESSION_UNKNOWN;
    }
}

/* ACC names the fitted compound in a wide string ("dry_compound",
 * "wet_compound"), matched here by substring and case-insensitively. It is
 * copied with a bound first: nothing guarantees the game terminated it. */
template <size_t N>
tyre_compound_t MapTyreCompound(const wchar_t (&name)[N]) {
    wchar_t lower[N + 1];
    size_t n = 0;
    for (; n < N && name[n] != L'\0'; ++n) {
        lower[n] = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(name[n])));
    }
    lower[n] = L'\0';

    if (std::wcsstr(lower, L"wet") != nullptr) {
        return TYRE_WET;
    }
    if (std::wcsstr(lower, L"dry") != nullptr) {
        return TYRE_SLICKS;
    }
    return TYRE_UNKNOWN;
}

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

    stint_fuel.Reset();  // a new connection may be a new game run: no stint carries over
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
    out.session_type = MapSessionType(graphicsData->session);

    // ── Powertrain ──
    out.rpm = physicsData->rpm;
    out.gear = physicsData->gear - 1;  // 0=R, 1=N, 2=1st -> -1=R, 0=N, 1=1st
    out.speed = physicsData->speedKmh;
    out.throttle = physicsData->gas;
    out.brake = physicsData->brake;
    out.clutch = physicsData->clutch;
    out.fuel_remaining = physicsData->fuel;
    /* fuel_used is derived from the fuel level, not copied from usedFuel. ACC
     * documents usedFuel as "used fuel since last time refueling" but says nothing
     * of a new session, which the contract also resets on, and that can only be
     * checked in the game. The tracker meets the whole contract by construction,
     * the same way the iRacing provider does. A new session is a different session
     * type or sessionIndex, or a pass through the menus (ACC_OFF). */
    switch (graphicsData->status) {
        case ACC_OFF:
            stint_fuel.Reset();
            out.fuel_used = TELEM_FLOAT_NONE;
            break;
        case ACC_REPLAY:  // the replay's fuel level, not the car's: the live stint holds
            out.fuel_used = stint_fuel.Used();
            break;
        default:
            out.fuel_used = stint_fuel.Update(
                physicsData->fuel, StintFuelTracker::SessionKey(graphicsData->session, graphicsData->sessionIndex));
            break;
    }
    out.fuel_per_lap = graphicsData->fuelXLap;
    out.laps_remaining_on_fuel = graphicsData->fuelEstimatedLaps;
    out.water_temp = physicsData->waterTemp;
    out.oil_temp = TELEM_FLOAT_NONE;  // ACC's shared memory has no oil temperature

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
    out.headlights_on = graphicsData->lightsStage != 0;  // the light switch's stage, 0 for off
    memcpy(&out.brake_temp, physicsData->brakeTemp, sizeof(physicsData->brakeTemp));

    // ── Session & Timing ──
    /* Raw: before a lap exists ACC reports a time far longer than any lap, and
     * the packer sends that, like any time over TELEM_TIME_MAX_MS, as none. */
    out.current_lap_time_ms = graphicsData->iCurrentTime;
    out.best_lap_time_ms = graphicsData->iBestTime;
    out.last_lap_time_ms = graphicsData->iLastTime;
    out.predicted_lap_time_ms = graphicsData->iEstimatedLapTime;

    out.current_sector_time_ms = graphicsData->iSplitTime;
    out.last_sector_time_ms = graphicsData->lastSectorTime;
    /* ACC's own delta to its reference lap, with the sign in a separate flag:
     * the magnitude is taken whatever sign iDeltaLapTime itself carries.
     * INT_MIN has no int magnitude, so it counts as INT_MAX; the packer clamps
     * the delta to the wire's int16 anyway. */
    const int raw_delta = graphicsData->iDeltaLapTime;
    const int delta = raw_delta == INT_MIN ? INT_MAX : std::abs(raw_delta);
    out.delta_time_ms = graphicsData->isDeltaPositive != 0 ? delta : -delta;

    out.current_lap = graphicsData->completedLaps;
    out.total_laps = TELEM_COUNT_NONE;  // numberOfLaps is "not used" by ACC
    out.position = graphicsData->position;
    out.total_cars = staticData->numCars;  // grid size; activeCars counts only the cars on track

    out.tyre_compound = MapTyreCompound(graphicsData->tyreCompound);
    memcpy(&out.tyre_pressure, physicsData->wheelPressure, sizeof(physicsData->wheelPressure));
    memcpy(&out.tyre_temp, physicsData->tyreCoreTemperature, sizeof(physicsData->tyreCoreTemperature));

    return true;
}

const char* ACCProvider::Name() const { return "ACC"; }

const char* ACCProvider::Key() const { return "acc"; }