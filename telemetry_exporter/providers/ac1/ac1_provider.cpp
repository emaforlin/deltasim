#include "ac1_provider.h"

#include <cstring>
#include <cwchar>
#include <cwctype>

#include "providers/common/wide_string.h"

namespace {

/* 0-3 match the contract one to one. Time attack, drift and drag have no
 * contract value. */
session_type_t MapSessionType(ac1::AC_SESSION_TYPE session) {
    switch (session) {
        case ac1::AC_PRACTICE:
            return SESSION_PRACTICE;
        case ac1::AC_QUALIFY:
            return SESSION_QUALIFY;
        case ac1::AC_RACE:
            return SESSION_RACE;
        case ac1::AC_HOTLAP:
            return SESSION_HOTLAP;
        default:
            return SESSION_UNKNOWN;
    }
}

/* AC1 names the fitted tyre after the car's own compounds ("Semislicks (SM)",
 * "Street (ST)", "Soft (S)", a mod's "Wet"), matched here by substring and
 * case-insensitively. Anything that is neither intermediate nor wet is a dry
 * tyre, which the contract calls slicks. Copied with a bound first: nothing
 * guarantees the game terminated the name. */
template <size_t N>
tyre_compound_t MapTyreCompound(const wchar_t (&name)[N]) {
    wchar_t lower[N + 1];
    size_t n = 0;
    for (; n < N && name[n] != L'\0'; ++n) {
        lower[n] = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(name[n])));
    }
    lower[n] = L'\0';

    if (n == 0) {
        return TYRE_UNKNOWN;
    }
    if (std::wcsstr(lower, L"inter") != nullptr) {
        return TYRE_INTERMEDIATE;
    }
    if (std::wcsstr(lower, L"wet") != nullptr) {
        return TYRE_WET;
    }
    return TYRE_SLICKS;
}

}  // namespace

AC1Provider::AC1Provider() : physics_reader(AC1_PHYSICS), graphics_reader(AC1_GRAPHICS), static_reader(AC1_STATIC) {}

bool AC1Provider::Connect() {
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

bool AC1Provider::Poll(NormalizedTelemetry& out) {
    const ac1::SPageFilePhysics* physics = physics_reader.data();
    const ac1::SPageFileGraphic* graphics = graphics_reader.data();
    const ac1::SPageFileStatic* statics = static_reader.data();

    if (!physics || !graphics || !statics) {
        return false;
    }

    // ── Session ID ──
    CopyWideToNarrow(out.track_name, sizeof(out.track_name), statics->track);
    CopyWideToNarrow(out.car_model, sizeof(out.car_model), statics->carModel);
    CopyWideToNarrow(out.car_id, sizeof(out.car_id), statics->carModel);
    out.session_type = MapSessionType(graphics->session);

    // ── Powertrain ──
    out.rpm = physics->rpms;
    out.gear = physics->gear - 1;  // 0=R, 1=N, 2=1st -> -1=R, 0=N, 1=1st
    out.speed = physics->speedKmh;
    out.throttle = physics->gas;
    out.brake = physics->brake;
    out.clutch = physics->clutch;
    out.fuel_remaining = physics->fuel;
    /* Derived from the fuel level, as for ACC. AC1 has no session index: a new
     * session is a different session type, or a pass through the menus (AC_OFF). */
    switch (graphics->status) {
        case ac1::AC_OFF:
            stint_fuel.Reset();
            out.fuel_used = TELEM_FLOAT_NONE;
            break;
        case ac1::AC_REPLAY:  // the replay's fuel level, not the car's: the live stint holds
            out.fuel_used = stint_fuel.Used();
            break;
        default:
            out.fuel_used = stint_fuel.Update(physics->fuel, StintFuelTracker::SessionKey(graphics->session, 0));
            break;
    }
    out.fuel_per_lap = TELEM_FLOAT_NONE;  // AC1 publishes no fuel per lap or range
    out.laps_remaining_on_fuel = TELEM_FLOAT_NONE;
    out.water_temp = TELEM_FLOAT_NONE;  // and no water or oil temperature
    out.oil_temp = TELEM_FLOAT_NONE;

    // ── Electronics & Setup ──
    out.ignition = false;  // AC1 publishes no ignition, starter or lights
    out.starter_engaged = false;
    out.headlights_on = false;
    out.flashing_headlights = false;
    out.pit_limiter = physics->pitLimiterOn != 0;
    out.abs_working = physics->abs > 0.0f;  // as ACC reads them; to be confirmed in game (#132)
    out.tc_working = physics->tc > 0.0f;
    out.abs_level = 0;  // AC1's graphics block has no setting indexes: "unavailable"
    out.tc_level = 0;
    out.tc_cut = 0;
    out.engine_map = 0;
    std::memcpy(&out.brake_temp, physics->brakeTemp, sizeof(physics->brakeTemp));

    // ── Session & Timing ──
    out.current_lap_time_ms = graphics->iCurrentTime;
    out.best_lap_time_ms = graphics->iBestTime;
    out.last_lap_time_ms = graphics->iLastTime;
    out.predicted_lap_time_ms = 0;   // TELEM_TIME_NONE: AC1 publishes no estimate
    out.current_sector_time_ms = 0;  // nor a running sector time (ACC's iSplitTime slot is sessionTimeLeft here)
    out.last_sector_time_ms = graphics->lastSectorTime;
    out.delta_time_ms = 0;  // nor a delta; the field has no "no value", so it reads +0.000

    out.current_lap = graphics->completedLaps;
    if (graphics->numberOfLaps > 0) {
        out.total_laps = graphics->numberOfLaps;
    } else {
        out.total_laps = TELEM_COUNT_NONE;  // a timed session
    }
    out.position = graphics->position;
    out.total_cars = statics->numCars;

    out.tyre_compound = MapTyreCompound(graphics->tyreCompound);
    std::memcpy(&out.tyre_pressure, physics->wheelsPressure, sizeof(physics->wheelsPressure));
    std::memcpy(&out.tyre_temp, physics->tyreCoreTemperature, sizeof(physics->tyreCoreTemperature));

    return true;
}

const char* AC1Provider::Name() const { return "Assetto Corsa"; }

const char* AC1Provider::Key() const { return "ac1"; }
