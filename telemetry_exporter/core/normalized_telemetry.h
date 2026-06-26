#pragma once

struct NormalizedTelemetry {
  // ── Powertrain ──
  int rpm;
  float speed;
  int gear;       // -1=R, 0=N, 1..N=forward
  float throttle; // 0.0 – 1.0
  float brake;    // 0.0 – 1.0
  float clutch;   // 0.0 – 1.0
  float fuel;
  float water_temp;

  // ── Electronics & Setup ──
  bool pit_limiter;
  bool abs_active;
  bool tc_active;
  bool ignition;
  bool starter;
  int abs_level;
  int tc_level;
  int engine_map;

  // ── Session & Timing ──
  int current_lap_time_ms;
  int best_lap_time_ms;
  int last_lap_time_ms;
  int current_lap;
  int total_laps;
  int position;
  int total_cars;
  int track_status; 
};