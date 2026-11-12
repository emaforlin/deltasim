#pragma once

#include <chrono>
#include <iosfwd>

#include "irsdk_client.h"
#include "providers/common/game_provider.h"
#include "providers/common/stint_fuel_tracker.h"

/**
 * Indices into the iRacing variable table, resolved once per table change.
 *
 * The table only changes on connect and when the driven car changes, so keeping
 * the indices here means Poll() never hashes a string — it runs inline with
 * packing and serial writes on the 60 Hz loop.
 *
 * -1 means the current car does not publish that variable, which is normal:
 * dcABS and dcTractionControl exist on a GT3 but not on a Skip Barber. The
 * IrsdkClient getters return the caller's default for -1.
 */
struct IRacingVarIds {
    // Powertrain
    int rpm = -1;
    int gear = -1;
    int speed = -1;
    int throttle = -1;
    int brake = -1;
    int clutch = -1;
    int fuel_level = -1;
    int water_temp = -1;
    int oil_temp = -1;

    // Electronics
    int engine_warnings = -1;
    int is_on_track = -1;
    int abs_active = -1;
    int dc_abs = -1;
    int dc_tc = -1;
    int dc_tccut = -1;
    int engine_map = -1;
    int headlight_flash = -1;

    // Tyres (FL, FR, RL, RR)
    int tyre_temp[4] = {-1, -1, -1, -1};
    int tyre_pressure[4] = {-1, -1, -1, -1};

    // Session & timing
    int lap_completed = -1;
    int lap_current_time = -1;
    int lap_best_time = -1;
    int lap_last_time = -1;
    int lap_delta_to_best = -1;
    int position = -1;
    int session_num = -1;
    int session_laps_remain = -1;
    int player_car_idx = -1;
    int lap_delta_to_best_ok = -1;
};

/**
 * IGameProvider for iRacing, reading the SDK's shared-memory region.
 *
 * See iracing_provider.cpp for the field-by-field mapping and its unit
 * conversions, and providers/README.md for the NormalizedTelemetry contract
 * those conversions target.
 */
class IRacingProvider : public IGameProvider {
   public:
    IRacingProvider();

    bool Connect() override;
    bool Poll(NormalizedTelemetry& out) override;
    const char* Name() const override;
    const char* Key() const override;

    /** Prints the resolved variable table (for --dump-vars). */
    void DumpVars(std::ostream& os) const;

   private:
    void ResolveVarIds();
    void UpdateSessionIdentity(NormalizedTelemetry& out);
    void UpdateFuelPerLap(NormalizedTelemetry& out);

    IrsdkClient m_client;
    IRacingVarIds m_ids;

    std::chrono::steady_clock::time_point m_last_connect_attempt;

    int m_last_session_num;
    /* WeekendInfo's SubSessionID: with SessionNum, what tells one session from the
     * next. 0 offline and until the YAML has it. */
    int m_sub_session_id;

    /* Fuel-per-lap is derived, not published: iRacing has no such variable. */
    int m_last_lap_completed;
    float m_fuel_at_lap_start;
    float m_fuel_per_lap;

    /* So is the stint's fuel used: iRacing only has the level. */
    StintFuelTracker m_stint_fuel;
};
