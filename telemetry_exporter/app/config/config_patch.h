/**
 * @file config_patch.h
 * @brief A partial change of the settings, given as JSON (#230).
 *
 * Unlike loading the file, where an unusable field costs that field, a patch is
 * all or nothing: falling back to a default here would erase a good setting.
 *
 * Platform-free; tested in tests/exporter/test_config_patch.cpp.
 */

#ifndef CONFIG_PATCH_H
#define CONFIG_PATCH_H

#include <string>
#include <string_view>

#include "config_file.h"

struct ConfigPatch {
    SavedConfig config;  // the current one, unchanged, when `error` is not empty
    std::string error;   // the first thing that cannot be used, one line
};

/** @brief `current` with the members of the JSON object `patch`. All or nothing. */
ConfigPatch PatchConfig(const SavedConfig& current, std::string_view patch);

#endif /* CONFIG_PATCH_H */
