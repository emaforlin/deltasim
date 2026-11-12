#include "iracing_provider.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ostream>

#include "iracing_yaml.h"

namespace {

/* iRacing publishes speed in m/s; NormalizedTelemetry is km/h. */
constexpr float kMsToKmh = 3.6f;

/* iRacing publishes tyre pressure in kPa. The contract is psi so the dashboard
 * reads the same scale whatever the game is (ACC already reports psi). */
constexpr float kKpaToPsi = 0.145038f;

/* Fuel-per-lap smoothing. Low enough to ride out one heavy lap, high enough to
 * follow a genuine change in pace within a couple of laps. */
constexpr float kFuelEmaAlpha = 0.3f;

/* Don't hammer OpenFileMappingW every frame while waiting for the sim. */
constexpr auto kReconnectInterval = std::chrono::seconds(1);

/**
 * The session info YAML is ISO-8859-1; the dashboard renders UTF-8 (ACC already
 * converts its wide strings with CP_UTF8). Every Latin-1 byte >= 0x80 becomes a
 * 2-byte sequence, so the copy stops on a character boundary rather than
 * truncating mid-sequence and emitting an invalid string.
 */
void CopyLatin1ToUtf8(char* dst, size_t dst_size, const char* src) {
    if (dst_size == 0) {
        return;
    }
    size_t o = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(src); *p != '\0'; ++p) {
        if (*p < 0x80) {
            if (o + 1 >= dst_size) {
                break;
            }
            dst[o++] = static_cast<char>(*p);
        } else {
            if (o + 2 >= dst_size) {
                break;
            }
            dst[o++] = static_cast<char>(0xC0 | (*p >> 6));
            dst[o++] = static_cast<char>(0x80 | (*p & 0x3F));
        }
    }
    dst[o] = '\0';
}

/* iRacing lap times are float seconds and are negative (-1) until a lap is set. */
int SecondsToMs(float seconds) {
    if (!(seconds > 0.0f)) {  // also catches NaN
        return 0;
    }
    return static_cast<int>(std::lround(seconds * 1000.0f));
}

int DeltaSecondsToMs(float seconds) {
    if (std::isnan(seconds)) {
        return 0;
    }
    return static_cast<int>(std::lround(seconds * 1000.0f));
}

session_type_t ParseSessionType(const char* s) {
    /* iRacing's SessionType is free text: "Practice", "Open Qualify",
     * "Lone Qualify", "Race", "Warmup", "Offline Testing", "Heat Race", ... */
    if (std::strstr(s, "Race") != nullptr) {
        return SESSION_RACE;
    }
    if (std::strstr(s, "Qualify") != nullptr) {
        return SESSION_QUALIFY;
    }
    if (std::strstr(s, "Testing") != nullptr) {
        return SESSION_HOTLAP;
    }
    if (std::strstr(s, "Practice") != nullptr || std::strstr(s, "Warmup") != nullptr) {
        return SESSION_PRACTICE;
    }
    return SESSION_UNKNOWN;
}

}  // namespace

IRacingProvider::IRacingProvider()
    : m_last_connect_attempt(),
      m_last_session_num(-1),
      m_sub_session_id(0),
      m_last_lap_completed(-1),
      m_fuel_at_lap_start(0.0f),
      m_fuel_per_lap(0.0f) {}

const char* IRacingProvider::Name() const { return "iRacing"; }

bool IRacingProvider::Connect() {
    m_last_connect_attempt = std::chrono::steady_clock::now();
    if (!m_client.Connect()) {
        return false;
    }
    m_stint_fuel.Reset();  // a new mapping may be a new sim run: no stint carries over
    return true;
}

const char* IRacingProvider::Key() const { return "ir"; }

void IRacingProvider::DumpVars(std::ostream& os) const { m_client.DumpVars(os); }

void IRacingProvider::ResolveVarIds() {
    IRacingVarIds ids;

    // ── Powertrain ──
    ids.rpm = m_client.Find("RPM");
    ids.gear = m_client.Find("Gear");
    ids.speed = m_client.Find("Speed");
    ids.throttle = m_client.Find("Throttle");
    ids.brake = m_client.Find("Brake");
    ids.clutch = m_client.Find("Clutch");
    ids.fuel_level = m_client.Find("FuelLevel");
    ids.water_temp = m_client.Find("WaterTemp");
    ids.oil_temp = m_client.Find("OilTemp");

    // ── Electronics ──
    ids.engine_warnings = m_client.Find("EngineWarnings");
    ids.is_on_track = m_client.Find("IsOnTrack");
    ids.abs_active = m_client.Find("BrakeABSactive");
    ids.dc_abs = m_client.Find("dcABS");
    ids.dc_tc = m_client.Find("dcTractionControl");
    ids.dc_tccut = m_client.Find("dcTractionControl2");
    ids.headlight_flash = m_client.Find("dcHeadlightFlash");

    /* No universal "engine map" variable exists — which knob a car exposes
     * depends on the car. Take the first one present; --dump-vars is how you
     * find out what a given car actually publishes. */
    ids.engine_map = m_client.Find("dcThrottleShape");
    if (ids.engine_map < 0) {
        ids.engine_map = m_client.Find("dcFuelMixture");
    }
    if (ids.engine_map < 0) {
        ids.engine_map = m_client.Find("dcEngineMap");
    }

    // ── Tyres ── iRacing names corners LF/RF/LR/RR; the contract order is FL, FR, RL, RR.
    static const char* kTempVars[4] = {"LFtempCM", "RFtempCM", "LRtempCM", "RRtempCM"};
    static const char* kPressureVars[4] = {"LFpressure", "RFpressure", "LRpressure", "RRpressure"};
    for (int i = 0; i < 4; ++i) {
        ids.tyre_temp[i] = m_client.Find(kTempVars[i]);
        ids.tyre_pressure[i] = m_client.Find(kPressureVars[i]);
    }

    // ── Session & timing ──
    ids.lap_completed = m_client.Find("LapCompleted");
    ids.lap_current_time = m_client.Find("LapCurrentLapTime");
    ids.lap_best_time = m_client.Find("LapBestLapTime");
    ids.lap_last_time = m_client.Find("LapLastLapTime");
    ids.lap_delta_to_best = m_client.Find("LapDeltaToSessionBestLap");
    ids.position = m_client.Find("PlayerCarPosition");
    ids.session_num = m_client.Find("SessionNum");
    ids.session_laps_remain = m_client.Find("SessionLapsRemain");
    ids.player_car_idx = m_client.Find("PlayerCarIdx");
    ids.lap_delta_to_best_ok = m_client.Find("LapDeltaToSessionBestLap_OK");

    m_ids = ids;
}

void IRacingProvider::UpdateSessionIdentity(NormalizedTelemetry& out) {
    const int session_num = m_client.GetInt(m_ids.session_num, 0);
    m_last_session_num = session_num;

    const std::string& yaml = m_client.SessionInfo();
    if (yaml.empty()) {
        /* No document to read yet. Write defaults rather than leave the fields
         * holding whatever the previous session — or the uninitialised struct —
         * had in them. */
        out.track_name[0] = '\0';
        out.car_model[0] = '\0';
        out.car_id[0] = '\0';
        out.session_type = SESSION_UNKNOWN;
        out.total_laps = 0;
        out.total_cars = 0;
        return;
    }
    const char* y = yaml.c_str();
    const size_t len = yaml.size();

    char value[128];

    // Session: SubSessionID tells two servers apart whose SessionNum is the same
    m_sub_session_id = YamlFindValue(y, len, "SubSessionID", value, sizeof(value)) ? std::atoi(value) : 0;

    // Track
    if (YamlFindValue(y, len, "TrackDisplayName", value, sizeof(value))) {
        CopyLatin1ToUtf8(out.track_name, sizeof(out.track_name), value);
    } else {
        out.track_name[0] = '\0';
    }

    // Car of the player, looked up by car index in the Drivers list
    int car_idx = m_client.GetInt(m_ids.player_car_idx, -1);
    if (car_idx >= 0 &&
        YamlFindInListItem(y, len, "Drivers", "CarIdx", car_idx, "CarScreenName", value, sizeof(value))) {
        CopyLatin1ToUtf8(out.car_model, sizeof(out.car_model), value);
    } else {
        out.car_model[0] = '\0';
    }
    // The path-style id ("mercedesamgevogt3"): stable, where CarScreenName is a display name
    if (car_idx >= 0 && YamlFindInListItem(y, len, "Drivers", "CarIdx", car_idx, "CarPath", value, sizeof(value))) {
        CopyLatin1ToUtf8(out.car_id, sizeof(out.car_id), value);
    } else {
        out.car_id[0] = '\0';
    }

    // Session type and length for the session currently running
    if (YamlFindInListItem(y, len, "Sessions", "SessionNum", session_num, "SessionType", value, sizeof(value))) {
        out.session_type = ParseSessionType(value);
    } else {
        out.session_type = SESSION_UNKNOWN;
    }

    if (YamlFindInListItem(y, len, "Sessions", "SessionNum", session_num, "SessionLaps", value, sizeof(value)) &&
        std::strcmp(value, "unlimited") != 0) {
        out.total_laps = std::atoi(value);
    } else {
        /* Timed session, or the key was missing: fall back to what the sim says
         * is left. IRSDK_UNLIMITED_LAPS means "no lap limit" — report 0 rather
         * than a nonsense 32767 on the dashboard. */
        int remaining = m_client.GetInt(m_ids.session_laps_remain, IRSDK_UNLIMITED_LAPS);
        out.total_laps = (remaining >= IRSDK_UNLIMITED_LAPS || remaining < 0) ? 0 : out.current_lap + remaining;
    }

    /* Grid size: iRacing has no "total cars" variable, so count the entries in
     * the Drivers list, minus the pace car which is a driver like any other there. */
    out.total_cars = YamlCountListItemsExcluding(y, len, "Drivers", "CarIsPaceCar", "1");
}

void IRacingProvider::UpdateFuelPerLap(NormalizedTelemetry& out) {
    const int lap = out.current_lap;
    const float fuel = out.fuel_remaining;

    if (m_last_lap_completed < 0 || lap < m_last_lap_completed) {
        // First sample, or the lap counter went backwards (new session / reset).
        m_last_lap_completed = lap;
        m_fuel_at_lap_start = fuel;
        m_fuel_per_lap = 0.0f;
    } else if (lap > m_last_lap_completed) {
        float used = m_fuel_at_lap_start - fuel;
        // A negative delta means the car refuelled during the lap: not a usable sample.
        if (used > 0.0f) {
            m_fuel_per_lap =
                (m_fuel_per_lap > 0.0f) ? (kFuelEmaAlpha * used + (1.0f - kFuelEmaAlpha) * m_fuel_per_lap) : used;
        }
        m_last_lap_completed = lap;
        m_fuel_at_lap_start = fuel;
    }

    out.fuel_per_lap = m_fuel_per_lap;
    out.laps_remaining_on_fuel = (m_fuel_per_lap > 0.0f) ? (fuel / m_fuel_per_lap) : 0.0f;
}

bool IRacingProvider::Poll(NormalizedTelemetry& out) {
    /* Late attach: the exporter may well be started before iRacing is. Retry the
     * mapping at a slow cadence so the user doesn't have to restart it. */
    if (!m_client.IsMapped()) {
        auto now = std::chrono::steady_clock::now();
        if (now - m_last_connect_attempt < kReconnectInterval) {
            return false;
        }
        if (!Connect()) {
            return false;
        }
    }

    /* Update() returns false in the menus, in the garage and on a torn read.
     * Nothing is written to `out` in that case: TelemetryPump reuses a single
     * NormalizedTelemetry, and half-written state would be shipped as if it were
     * a real sample. */
    if (!m_client.Update()) {
        return false;
    }

    if (m_client.VarsChanged()) {
        ResolveVarIds();
        m_client.ClearVarsChanged();
    }

    // ── Powertrain ──
    out.rpm = static_cast<int>(std::lround(m_client.GetFloat(m_ids.rpm)));
    out.gear = m_client.GetInt(m_ids.gear);  // iRacing already uses -1=R, 0=N, 1..n — no shift, unlike ACC
    out.speed = m_client.GetFloat(m_ids.speed) * kMsToKmh;
    out.throttle = m_client.GetFloat(m_ids.throttle);
    out.brake = m_client.GetFloat(m_ids.brake);
    out.clutch = m_client.GetFloat(m_ids.clutch);
    out.fuel_remaining = m_client.GetFloat(m_ids.fuel_level);
    // fuel_used is derived below, once the session it belongs to is known
    out.water_temp = m_client.GetFloat(m_ids.water_temp);
    out.oil_temp = m_client.GetFloat(m_ids.oil_temp);

    // ── Electronics & Setup ──
    const int warnings = m_client.GetInt(m_ids.engine_warnings);
    const bool on_track = m_client.GetBool(m_ids.is_on_track);

    out.pit_limiter = (warnings & irsdk_pitSpeedLimiter) != 0;
    /* iRacing exposes no ignition switch. Being in the car with the engine not
     * stalled is the closest honest equivalent. */
    out.ignition = on_track && (warnings & irsdk_engineStalled) == 0;
    out.abs_working = m_client.GetBool(m_ids.abs_active);
    out.abs_level = m_client.GetInt(m_ids.dc_abs);
    out.tc_level = m_client.GetInt(m_ids.dc_tc);
    out.tc_cut = m_client.GetInt(m_ids.dc_tccut);
    out.engine_map = m_client.GetInt(m_ids.engine_map);
    out.flashing_headlights = m_client.GetBool(m_ids.headlight_flash);

    /* Fields with no iRacing equivalent are written explicitly rather than left
     * alone: `out` is not cleared between polls and TelemetryPump's member is
     * default-initialised, so anything unassigned would go out on the wire as
     * whatever happened to be on the stack. The three flags have no "no value"
     * on the wire, so they are always 0 (providers/README.md). */
    out.starter_engaged = false;
    out.tc_working = false;  // no per-instant TC intervention flag, only the dcTractionControl setting
    out.headlights_on = false;
    for (int i = 0; i < 4; ++i) {
        out.brake_temp[i] = TELEM_FLOAT_NONE;  // not published; LFbrakeLinePress is pressure, not temperature
    }

    // ── Tyres ──
    for (int i = 0; i < 4; ++i) {
        out.tyre_temp[i] = m_client.GetFloat(m_ids.tyre_temp[i]);
        out.tyre_pressure[i] = m_client.GetFloat(m_ids.tyre_pressure[i]) * kKpaToPsi;
    }
    out.tyre_compound = TYRE_UNKNOWN;  // no verified source yet

    // ── Session & Timing ──
    out.current_lap_time_ms = SecondsToMs(m_client.GetFloat(m_ids.lap_current_time));
    out.best_lap_time_ms = SecondsToMs(m_client.GetFloat(m_ids.lap_best_time));
    out.last_lap_time_ms = SecondsToMs(m_client.GetFloat(m_ids.lap_last_time));
    /* A real delta to the session best, rather than ACC's sector subtraction. */
    out.delta_time_ms = DeltaSecondsToMs(m_client.GetFloat(m_ids.lap_delta_to_best));
    /* The predicted lap is the lap the delta is measured against plus the delta:
     * the same pair the dash shows as best_lap_time and delta_time, so the three
     * agree. The _OK flag belongs to that delta, and is false until a best lap
     * exists; 0 then, like an unset lap time. */
    out.predicted_lap_time_ms = (m_client.GetBool(m_ids.lap_delta_to_best_ok) && out.best_lap_time_ms > 0)
                                    ? out.best_lap_time_ms + out.delta_time_ms
                                    : 0;

    /* iRacing has no sector split times in the telemetry stream — only sector
     * boundaries in the session YAML. No value rather than a stale one. */
    out.current_sector_time_ms = TELEM_TIME_NONE;
    out.last_sector_time_ms = TELEM_TIME_NONE;

    out.current_lap = m_client.GetInt(m_ids.lap_completed);
    out.position = m_client.GetInt(m_ids.position);

    // ── Session Identity ──
    /* Re-derived when the YAML changes, and also when the weekend moves to the
     * next session (practice -> qualify -> race), which bumps SessionNum without
     * necessarily rewriting the document. */
    const int session_num = m_client.GetInt(m_ids.session_num, 0);
    if (m_client.SessionInfoChanged() || session_num != m_last_session_num) {
        UpdateSessionIdentity(out);
        m_client.ClearSessionInfoChanged();
    }

    UpdateFuelPerLap(out);

    /* Every drop of FuelLevel since the last refuel or session change. After the
     * identity above, so the frame a session changes on already starts the new
     * stint. A car without FuelLevel reads NaN here, and fuel_used is no value. */
    out.fuel_used = m_stint_fuel.Update(m_client.GetFloat(m_ids.fuel_level, TELEM_FLOAT_NONE),
                                        StintFuelTracker::SessionKey(m_sub_session_id, session_num));

    return true;
}
