#pragma once

typedef enum {
  SESSION_UNKNOWN = -1,
  SESSION_PRACTICE,
  SESSION_QUALIFY,
  SESSION_RACE,
  SESSION_HOTLAP,
} session_type_t;

typedef enum {
  FL, FR, RL, RR,
} tyre_position_t;

typedef enum {
  TYRE_UNKNOWN = -1,
  TYRE_SLICKS,
  TYRE_WET,
  TYRE_INTERMEDIATE,
} tyre_compound_t;

struct NormalizedTelemetry {
  /** Session Identity ── PKT_SESSION_ID */ 
  char track_name[24];
  char car_mode[24];
  session_type_t session_type;


  /** Session & Timing ── PKT_SESSION */  
  int delta_time_ms;

  // lap times
  int current_lap_time_ms;
  int best_lap_time_ms;
  int last_lap_time_ms;

  // sector times
  int current_sector_time_ms;
  int last_sector_time_ms;
  
  // miscellaneous
  int current_lap;
  int total_laps;
  int position;
  int total_cars;

  /** Tyres ── PKT_TYRES */
  /* the tyres positions indexes are FL=0, FR=1, RL=2, RR=3 */
  float tyre_pressure[4];
  float tyre_temp[4];
  tyre_compound_t tyre_compound[4];


  /** Powertrain ── PKT_POWERTRAIN */
  int rpm;
  float speed;
  int gear;       // -1=R, 0=N, 1..G-1=forward, G=number of gears
  float throttle_pct; // 0.0 – 1.0
  float brake_pct;    // 0.0 – 1.0
  float clutch_pct;   // 0.0 – 1.0
  float fuel_remaining;
  float fuel_per_lap;
  float laps_remaining_on_fuel;
  float water_temp;
  float oil_temp;

  /** Electronics & Setup ── PKT_ELECTRONICS */
  bool ignition;
  bool pit_limiter;
  bool abs_working;
  bool tc_working;
  bool starter;
  int abs_level;      // 0=off, 1..N=level
  int tc_level;       // 0=off, 1..N=level
  int engine_map;
  float brake_temp[4];
};