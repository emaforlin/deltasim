#pragma once

#include <cstddef>

/**
 * @file iracing_yaml.h
 * @brief Minimal line scanner for iRacing's session info string.
 *
 * This is NOT a YAML parser. iRacing publishes a ~30 KB YAML document in shared
 * memory and we need exactly five values out of it (track name, car name,
 * session type, session laps, car count). Pulling in a YAML library for that
 * would be far more dependency than the job deserves, so this scans lines and
 * understands only the subset of YAML iRacing actually emits:
 *
 *   WeekendInfo:
 *    TrackDisplayName: Circuit de Spa-Francorchamps
 *   DriverInfo:
 *    Drivers:
 *    - CarIdx: 0
 *      CarScreenName: Mercedes-AMG GT3
 *      CarIsPaceCar: 0
 *
 * No anchors, no flow collections, no multi-line scalars, no nested lists.
 * Don't reuse it as a general-purpose parser.
 *
 * Deliberately free of <windows.h> and of any exporter type so it can be unit
 * tested on Linux without the game or the SDK.
 *
 * All functions take (yaml, len) rather than a NUL-terminated string: the
 * session info in shared memory is length-delimited by irsdk_header.sessionInfoLen.
 * `out` is always NUL-terminated on success.
 */

/** Finds the first `key: value` line anywhere in the document. */
bool YamlFindValue(const char* yaml, size_t len, const char* key, char* out, size_t out_size);

/**
 * Finds `key` inside the item of the block sequence `list_key` whose
 * `index_key` equals `index_value`.
 *
 * e.g. FindInListItem(..., "Drivers", "CarIdx", 7, "CarScreenName", ...) returns
 * the car name of the driver at car index 7.
 */
bool YamlFindInListItem(const char* yaml, size_t len, const char* list_key, const char* index_key, int index_value,
                        const char* key, char* out, size_t out_size);

/** Number of items in the block sequence `list_key`; 0 if the list is absent. */
int YamlCountListItems(const char* yaml, size_t len, const char* list_key);

/**
 * Like YamlCountListItems, but skips items where `key` equals `value`.
 * Used to count real entries in Drivers while ignoring `CarIsPaceCar: 1`.
 */
int YamlCountListItemsExcluding(const char* yaml, size_t len, const char* list_key, const char* key,
                                const char* value);
