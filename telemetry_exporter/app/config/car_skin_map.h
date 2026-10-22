/**
 * @file car_skin_map.h
 * @brief Picks the dash skin for the car in the sim (`car_skins` in exporter.json).
 *
 * The table maps "<game>:<car id>" to a skin name, e.g. "acc:ferrari_488_gt3" ->
 * "gt3_red". Keys compare case-insensitively. An unmapped car resolves to
 * "default", which the dash does not find on the card and so falls back to its
 * boot default (libs/dash_app). With an empty table nothing is ever switched.
 */

#ifndef CAR_SKIN_MAP_H
#define CAR_SKIN_MAP_H

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "app/console/console_commands.h"

class CarSkinSwitcher {
 public:
    explicit CarSkinSwitcher(const std::map<std::string, std::string>& table);

    /** @brief "<game_key>:<car_id>", lower-cased. */
    static std::string MakeKey(std::string_view game_key, std::string_view car_id);

    /** @brief The skin mapped to `key`, or "default" when there is none. */
    std::string Resolve(std::string_view key) const;

    /** @brief True when no car is mapped, so Observe() never returns a command. */
    bool Empty() const { return m_table.empty(); }

    /**
     * @brief Feed the car id the provider reports this tick.
     * @return SET_SKIN for the first non-empty id and for each change after it;
     *         nothing for an empty id, a repeat, or an empty table.
     */
    std::optional<PendingCommand> Observe(std::string_view game_key, std::string_view car_id);

    /** @brief Forget the last car, so the next non-empty id is sent again. */
    void Reset() { m_last_key.clear(); }

 private:
    std::map<std::string, std::string> m_table;  // keys lower-cased
    std::string m_last_key;
};

#endif /* CAR_SKIN_MAP_H */
