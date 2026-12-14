/**
 * @file config_file.h
 * @brief The exporter's settings, saved as JSON between runs (#56).
 *
 * The GUI keeps everything the user picked here: the ExporterConfig it starts
 * sessions with, plus what only the window needs (recent skins, autostart,
 * window placement, whether to record). The CLI does not read it; flags stay
 * its only input.
 *
 * Loading never fails. A field that is missing takes its default; one that is
 * there but unusable takes its default and adds a warning, so a hand-edited or
 * half-written file costs that field, not the whole configuration.
 *
 * Everything except DefaultConfigPath() is platform-free and tested on the
 * host (tests/exporter/test_config_file.cpp).
 */

#ifndef CONFIG_FILE_H
#define CONFIG_FILE_H

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/exporter_config.h"

/* How many skins the GUI's skin box remembers. */
constexpr size_t kMaxRecentSkins = 8;

/* The format written by this build. A file with a different version is ignored
 * (with a warning) rather than half-understood. */
constexpr int kConfigVersion = 1;

/* Smallest window size accepted from the file, so a bad value can't make the
 * window vanish. */
constexpr int kMinWindowWidth = 320;
constexpr int kMinWindowHeight = 240;

struct WindowPlacement {
    bool has_position = false;  // false: let the OS place the window
    int x = 0, y = 0;           // may be negative on a monitor left of the primary one
    int width = 760, height = 640;
};

struct SavedConfig {
    ExporterConfig exporter;
    std::vector<std::string> recent_skins;  // newest first, at most kMaxRecentSkins
    bool record_enabled = false;  // exporter.record_path is kept while off, so it is there to switch back on
    bool autostart_streaming = false;
    bool check_updates = true;  // the GUI's firmware check (#128)
    WindowPlacement window;
};

struct ConfigLoad {
    SavedConfig config;
    std::vector<std::string> warnings;  // one line per field that was ignored
};

/** @brief Serialise to the on-disk JSON, indented. */
std::string ConfigToJson(const SavedConfig& config);

/** @brief Parse the on-disk JSON. Never fails; see the file comment. */
ConfigLoad ConfigFromJson(std::string_view json);

/**
 * @brief Put `name` at the front of the recent skins: moved there if it is
 *        already in the list, and the oldest dropped past kMaxRecentSkins.
 * @return false (list unchanged) for an empty name or one longer than the
 *         SET_SKIN argument can carry.
 */
bool AddRecentSkin(SavedConfig& config, std::string_view name);

/** @brief Read and parse `path`. A missing file is a first run: defaults, no warning. */
ConfigLoad LoadConfigFile(const std::filesystem::path& path);

/**
 * @brief Write `config` to `path`, creating its directory.
 *
 * Writes `<path>.tmp` and renames it over `path`, so a crash mid-write leaves
 * the previous file, never a truncated one.
 */
bool SaveConfigFile(const std::filesystem::path& path, const SavedConfig& config);

/** @brief %APPDATA%\SimRacingDash\exporter.json (the current directory if APPDATA is unset). */
std::filesystem::path DefaultConfigPath();

#endif /* CONFIG_FILE_H */
