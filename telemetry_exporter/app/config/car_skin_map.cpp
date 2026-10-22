#include "car_skin_map.h"

#include <cctype>

namespace {

std::string ToLower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

constexpr const char* kUnmappedSkin = "default";

}  // namespace

CarSkinSwitcher::CarSkinSwitcher(const std::map<std::string, std::string>& table) {
    for (const auto& [key, skin] : table) {
        m_table[ToLower(key)] = skin;
    }
}

std::string CarSkinSwitcher::MakeKey(std::string_view game_key, std::string_view car_id) {
    return ToLower(game_key) + ":" + ToLower(car_id);
}

std::string CarSkinSwitcher::Resolve(std::string_view key) const {
    const auto it = m_table.find(ToLower(key));
    return it != m_table.end() ? it->second : kUnmappedSkin;
}

std::optional<PendingCommand> CarSkinSwitcher::Observe(std::string_view game_key, std::string_view car_id) {
    if (m_table.empty() || car_id.empty()) {
        return std::nullopt;
    }
    std::string key = MakeKey(game_key, car_id);
    if (key == m_last_key) {
        return std::nullopt;
    }
    PendingCommand command = MakeSetSkin(Resolve(key));
    m_last_key = std::move(key);
    return command;
}
