/**
 * @file update_args.h
 * @brief The GUI's command line: --update-url <base>, for a test server (#128).
 *
 * Platform-free; tested in tests/exporter/test_firmware_manifest.cpp.
 */

#ifndef UPDATE_ARGS_H
#define UPDATE_ARGS_H

#include <optional>
#include <string>
#include <vector>

struct UpdateArgs {
    std::optional<std::string> base_url;  // normalized; empty keeps the default
    std::vector<std::string> warnings;    // what was not understood, one line each
};

/** @param args argv without argv[0]. */
UpdateArgs ParseUpdateArgs(const std::vector<std::string>& args);

#endif /* UPDATE_ARGS_H */
