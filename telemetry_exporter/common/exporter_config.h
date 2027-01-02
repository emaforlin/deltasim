/**
 * @file exporter_config.h
 * @brief Everything that decides how an exporter session runs.
 *
 * The CLI fills it from flags (main.cpp); the GUI (#56) edits it and saves it.
 * Plain data, no validation: ExporterSession reports what it cannot use.
 */

#ifndef EXPORTER_CONFIG_H
#define EXPORTER_CONFIG_H

#include <map>
#include <string>

enum class GameChoice {
    kAuto,  // whichever simulator is already running
    kAcc,
    kIRacing,
};

/** Keys and wheel buttons that send CYCLE_SCREEN +1 / -1. */
struct ScreenBindings {
    std::string key_next, key_prev;        // names ParseKeyName() accepts, e.g. "F9"; empty: unbound
    int button_next = 0, button_prev = 0;  // 1-based as joy.cpl numbers them; 0: unbound
    int joystick = -1;                     // winmm id 0..15; -1: the first one connected
};

/** ExporterConfig::port: look for the dash on the serial ports (#229). */
inline constexpr const char* kAutoPort = "auto";

struct ExporterConfig {
    std::string port;         // as the user names it, e.g. "COM5"; kAutoPort: find the dash; empty: send nothing
    GameChoice game = GameChoice::kAuto;
    std::string record_path;  // empty: don't record
    ScreenBindings bindings;
    std::map<std::string, std::string> car_skins;  // <game>:<car id>; empty: off
};

#endif /* EXPORTER_CONFIG_H */
