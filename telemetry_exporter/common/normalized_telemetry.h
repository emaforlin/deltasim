#pragma once

#include "telemetry_protocol.h"

/* The two enums a provider maps a game's own values onto have a fixed int
 * underlying type, so a value it did not map (a session type a game adds) is
 * still a valid value of the enum: without one, casting it in is undefined
 * behaviour. The packer sends any value outside the enumerators as
 * TELEM_ENUM_NONE. */
typedef enum : int {
    SESSION_UNKNOWN = -1,
    SESSION_PRACTICE,
    SESSION_QUALIFY,
    SESSION_RACE,
    SESSION_HOTLAP,
} session_type_t;

typedef enum {
    FL,
    FR,
    RL,
    RR,
} tyre_position_t;

typedef enum : int {
    TYRE_UNKNOWN = -1,
    TYRE_SLICKS,
    TYRE_WET,
    TYRE_INTERMEDIATE,
} tyre_compound_t;

/**
 * What a provider writes for a value its game does not have (see "No value" in
 * telemetry_protocol.h): TELEM_FLOAT_NONE for a float reading, a time <= 0,
 * TELEM_COUNT_NONE for total_laps, and SESSION_UNKNOWN / TYRE_UNKNOWN for the
 * enums. The packer turns each into the wire's sentinel.
 */
struct NormalizedTelemetry {
    /** Exporter-only, never on the wire: the game's stable car id, the car_skins key. */
    char car_id[64];

    /** Session Identity ── PKT_SESSION_ID */
    char track_name[24];
    char car_model[24];
    session_type_t session_type;  // SESSION_UNKNOWN: no value

    /** Session & Timing ── PKT_SESSION */
    int delta_time_ms;

    // lap times: <= 0 means no value, and so does anything over TELEM_TIME_MAX_MS
    int current_lap_time_ms;
    int best_lap_time_ms;
    int last_lap_time_ms;
    int predicted_lap_time_ms;

    // sector times, same rule
    int current_sector_time_ms;
    int last_sector_time_ms;

    // miscellaneous
    int current_lap;
    int total_laps;  // <= 0 (TELEM_COUNT_NONE): no lap count, a timed session
    int position;
    int total_cars;

    /** Tyres ── PKT_TYRES */
    /* the tyres positions indexes are FL=0, FR=1, RL=2, RR=3 */
    float tyre_pressure[4];
    float tyre_temp[4];
    tyre_compound_t tyre_compound;  // TYRE_UNKNOWN: no value

    /** Powertrain ── PKT_POWERTRAIN */
    int rpm;
    int gear;
    float speed;
    float throttle;  // 0.0 – 1.0
    float brake;     // 0.0 – 1.0
    float clutch;    // 0.0 – 1.0
    float fuel_remaining;
    float fuel_used;  // liters used since the last refuel or session change (StintFuelTracker)
    float fuel_per_lap;
    float laps_remaining_on_fuel;
    float water_temp;
    float oil_temp;

    /** Electronics & Setup ── PKT_ELECTRONICS */
    bool ignition;
    bool starter_engaged;
    bool pit_limiter;
    bool abs_working;
    bool tc_working;
    bool headlights_on;
    bool flashing_headlights;
    int abs_level;  // 0=off, 1..N=level
    int tc_level;   // 0=off, 1..N=level
    int tc_cut;     // 0=off or unavailable, 1..N=level
    int engine_map;
    float brake_temp[4];
};