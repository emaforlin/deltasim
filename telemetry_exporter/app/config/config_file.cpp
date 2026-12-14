#include "config_file.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <system_error>

#include "app/console/console_commands.h"
#include "app/input/input_names.h"
#include "cJSON.h"

namespace fs = std::filesystem;

namespace {

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

using Warnings = std::vector<std::string>;

/* Window coordinates beyond this are a corrupt file, not a big desktop. */
constexpr int kMaxWindowCoordinate = 100000;

const char* GameName(GameChoice game) {
    switch (game) {
        case GameChoice::kAcc:
            return "acc";
        case GameChoice::kIRacing:
            return "iracing";
        case GameChoice::kAuto:
        default:
            return "auto";
    }
}

std::optional<GameChoice> ParseGame(std::string_view name) {
    if (name == "auto") return GameChoice::kAuto;
    if (name == "acc") return GameChoice::kAcc;
    if (name == "iracing") return GameChoice::kIRacing;
    return std::nullopt;
}

/* Same bounds the console enforces: SET_SKIN carries at most this many bytes. */
bool IsUsableSkinName(std::string_view name) { return !name.empty() && name.size() <= kConsoleSkinNameMax; }

void Warn(Warnings& warnings, const std::string& field, const std::string& why) {
    warnings.push_back(field + ": " + why + "; using the default");
}

/* ── Typed readers ───────────────────────────────────────────────────────────
 * Each returns false and leaves *out alone when the member is absent (silent)
 * or unusable (with a warning). */

bool ReadString(const cJSON* item, const std::string& field, std::string* out, Warnings& warnings) {
    if (!item) return false;
    if (!cJSON_IsString(item)) {
        Warn(warnings, field, "expected a string");
        return false;
    }
    *out = item->valuestring;
    return true;
}

bool ReadBool(const cJSON* item, const std::string& field, bool* out, Warnings& warnings) {
    if (!item) return false;
    if (!cJSON_IsBool(item)) {
        Warn(warnings, field, "expected true or false");
        return false;
    }
    *out = cJSON_IsTrue(item);
    return true;
}

bool ReadInt(const cJSON* item, const std::string& field, int min, int max, int* out, Warnings& warnings) {
    if (!item) return false;
    const double value = cJSON_IsNumber(item) ? item->valuedouble : NAN;
    if (!(value >= min && value <= max) || value != std::floor(value)) {
        Warn(warnings, field, "expected a whole number from " + std::to_string(min) + " to " + std::to_string(max));
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

/* A key name, normalised to KeyName()'s spelling ("f9" → "F9"); "" is unbound. */
void ReadKey(const cJSON* item, const std::string& field, std::string* out, Warnings& warnings) {
    std::string name;
    if (!ReadString(item, field, &name, warnings)) return;
    if (name.empty()) {
        out->clear();
        return;
    }
    const std::optional<int> vk_code = ParseKeyName(name);
    if (!vk_code) {
        Warn(warnings, field, "unknown key '" + name + "'");
        return;
    }
    *out = *KeyName(*vk_code);
}

void ReadBindings(const cJSON* bindings, ScreenBindings* out, Warnings& warnings) {
    if (!bindings) return;
    if (!cJSON_IsObject(bindings)) {
        Warn(warnings, "bindings", "expected an object");
        return;
    }
    ReadKey(cJSON_GetObjectItemCaseSensitive(bindings, "key_next"), "bindings.key_next", &out->key_next, warnings);
    ReadKey(cJSON_GetObjectItemCaseSensitive(bindings, "key_prev"), "bindings.key_prev", &out->key_prev, warnings);
    ReadInt(cJSON_GetObjectItemCaseSensitive(bindings, "button_next"), "bindings.button_next", 0, kMaxJoystickButton,
            &out->button_next, warnings);
    ReadInt(cJSON_GetObjectItemCaseSensitive(bindings, "button_prev"), "bindings.button_prev", 0, kMaxJoystickButton,
            &out->button_prev, warnings);
    ReadInt(cJSON_GetObjectItemCaseSensitive(bindings, "joystick"), "bindings.joystick", -1, 15, &out->joystick,
            warnings);
}

void ReadCarSkins(const cJSON* car_skins, std::map<std::string, std::string>* out, Warnings& warnings) {
    if (!car_skins) return;
    if (!cJSON_IsObject(car_skins)) {
        Warn(warnings, "car_skins", "expected an object");
        return;
    }
    /* Keys compare case-insensitively when switching (CarSkinSwitcher), so two
     * spellings of one key would silently shadow each other: keep the first. */
    const auto lower = [](std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    std::set<std::string> seen;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, car_skins) {
        const std::string key = item->string ? item->string : "";

        if (key.empty()) {
            warnings.push_back("car_skins: skipped an entry with an empty car key");
        } else if (key.find(':') == std::string::npos) {
            warnings.push_back("car_skins." + key + ": skipped, the key is not <game>:<car id>");
        } else if (!seen.insert(lower(key)).second) {
            warnings.push_back("car_skins." + key + ": skipped, the same car is mapped earlier");
        } else if (!cJSON_IsString(item) || !item->valuestring) {
            warnings.push_back("car_skins." + key + ": skipped, the skin is not a string");
        } else if (!IsUsableSkinName(item->valuestring)) {
            warnings.push_back("car_skins." + key + ": skipped, '" + item->valuestring + "' is not a usable skin name");
        } else {
            (*out)[key] = item->valuestring;
        }
    }
}

void ReadRecentSkins(const cJSON* skins, std::vector<std::string>* out, Warnings& warnings) {
    if (!skins) return;
    if (!cJSON_IsArray(skins)) {
        Warn(warnings, "recent_skins", "expected a list of skin names");
        return;
    }
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, skins) {
        if (!cJSON_IsString(item) || !IsUsableSkinName(item->valuestring)) {
            warnings.push_back("recent_skins: skipped an entry that is not a usable skin name");
            continue;
        }
        const std::string name = item->valuestring;
        if (std::find(out->begin(), out->end(), name) != out->end()) {
            continue;  // a duplicate costs nothing to drop
        }
        if (out->size() == kMaxRecentSkins) {
            warnings.push_back("recent_skins: kept the first " + std::to_string(kMaxRecentSkins));
            break;
        }
        out->push_back(name);
    }
}

void ReadWindow(const cJSON* window, WindowPlacement* out, Warnings& warnings) {
    if (!window) return;
    if (!cJSON_IsObject(window)) {
        Warn(warnings, "window", "expected an object");
        return;
    }
    int x = 0, y = 0;
    const bool has_x = ReadInt(cJSON_GetObjectItemCaseSensitive(window, "x"), "window.x", -kMaxWindowCoordinate,
                               kMaxWindowCoordinate, &x, warnings);
    const bool has_y = ReadInt(cJSON_GetObjectItemCaseSensitive(window, "y"), "window.y", -kMaxWindowCoordinate,
                               kMaxWindowCoordinate, &y, warnings);
    if (has_x && has_y) {  // half a position is no position
        out->has_position = true;
        out->x = x;
        out->y = y;
    }
    ReadInt(cJSON_GetObjectItemCaseSensitive(window, "width"), "window.width", kMinWindowWidth, kMaxWindowCoordinate,
            &out->width, warnings);
    ReadInt(cJSON_GetObjectItemCaseSensitive(window, "height"), "window.height", kMinWindowHeight,
            kMaxWindowCoordinate, &out->height, warnings);
}

}  // namespace

std::string ConfigToJson(const SavedConfig& config) {
    JsonPtr root(cJSON_CreateObject());
    cJSON_AddNumberToObject(root.get(), "version", kConfigVersion);
    cJSON_AddStringToObject(root.get(), "port", config.exporter.port.c_str());
    cJSON_AddStringToObject(root.get(), "game", GameName(config.exporter.game));
    cJSON_AddStringToObject(root.get(), "record_path", config.exporter.record_path.c_str());

    const ScreenBindings& b = config.exporter.bindings;
    cJSON* bindings = cJSON_AddObjectToObject(root.get(), "bindings");
    cJSON_AddStringToObject(bindings, "key_next", b.key_next.c_str());
    cJSON_AddStringToObject(bindings, "key_prev", b.key_prev.c_str());
    cJSON_AddNumberToObject(bindings, "button_next", b.button_next);
    cJSON_AddNumberToObject(bindings, "button_prev", b.button_prev);
    cJSON_AddNumberToObject(bindings, "joystick", b.joystick);

    cJSON* skins = cJSON_AddArrayToObject(root.get(), "recent_skins");
    for (const std::string& name : config.recent_skins) {
        cJSON_AddItemToArray(skins, cJSON_CreateString(name.c_str()));
    }

    cJSON* car_skins = cJSON_AddObjectToObject(root.get(), "car_skins");
    for (const auto& [key, skin] : config.exporter.car_skins) {
        cJSON_AddStringToObject(car_skins, key.c_str(), skin.c_str());
    }

    cJSON_AddBoolToObject(root.get(), "record_enabled", config.record_enabled);
    cJSON_AddBoolToObject(root.get(), "autostart_streaming", config.autostart_streaming);
    cJSON_AddBoolToObject(root.get(), "check_updates", config.check_updates);

    cJSON* window = cJSON_AddObjectToObject(root.get(), "window");
    if (config.window.has_position) {
        cJSON_AddNumberToObject(window, "x", config.window.x);
        cJSON_AddNumberToObject(window, "y", config.window.y);
    }
    cJSON_AddNumberToObject(window, "width", config.window.width);
    cJSON_AddNumberToObject(window, "height", config.window.height);

    char* text = cJSON_Print(root.get());
    std::string json = text ? text : "{}";
    cJSON_free(text);
    return json;
}

ConfigLoad ConfigFromJson(std::string_view json) {
    ConfigLoad load;
    Warnings& warnings = load.warnings;

    JsonPtr root(cJSON_ParseWithLength(json.data(), json.size()));
    if (!root || !cJSON_IsObject(root.get())) {
        warnings.push_back("the settings file is not a JSON object; using the defaults for everything");
        return load;
    }

    /* A missing version is taken as this one; a different one means a format
     * this build doesn't know, so none of it is trusted. */
    const cJSON* version = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
    if (version && !(cJSON_IsNumber(version) && version->valuedouble == kConfigVersion)) {
        warnings.push_back("the settings file is not version " + std::to_string(kConfigVersion) +
                           "; using the defaults for everything");
        return load;
    }

    SavedConfig& config = load.config;
    const cJSON* object = root.get();
    ReadString(cJSON_GetObjectItemCaseSensitive(object, "port"), "port", &config.exporter.port, warnings);

    std::string game;
    if (ReadString(cJSON_GetObjectItemCaseSensitive(object, "game"), "game", &game, warnings)) {
        if (const std::optional<GameChoice> choice = ParseGame(game)) {
            config.exporter.game = *choice;
        } else {
            Warn(warnings, "game", "expected auto, acc or iracing, got '" + game + "'");
        }
    }

    ReadString(cJSON_GetObjectItemCaseSensitive(object, "record_path"), "record_path", &config.exporter.record_path,
               warnings);
    ReadBindings(cJSON_GetObjectItemCaseSensitive(object, "bindings"), &config.exporter.bindings, warnings);
    ReadCarSkins(cJSON_GetObjectItemCaseSensitive(object, "car_skins"), &config.exporter.car_skins, warnings);
    ReadRecentSkins(cJSON_GetObjectItemCaseSensitive(object, "recent_skins"), &config.recent_skins, warnings);
    ReadBool(cJSON_GetObjectItemCaseSensitive(object, "record_enabled"), "record_enabled", &config.record_enabled,
             warnings);
    ReadBool(cJSON_GetObjectItemCaseSensitive(object, "autostart_streaming"), "autostart_streaming",
             &config.autostart_streaming, warnings);
    ReadBool(cJSON_GetObjectItemCaseSensitive(object, "check_updates"), "check_updates", &config.check_updates,
             warnings);
    ReadWindow(cJSON_GetObjectItemCaseSensitive(object, "window"), &config.window, warnings);
    return load;
}

bool AddRecentSkin(SavedConfig& config, std::string_view name) {
    if (!IsUsableSkinName(name)) {
        return false;
    }
    std::vector<std::string>& skins = config.recent_skins;
    skins.erase(std::remove(skins.begin(), skins.end(), name), skins.end());
    skins.insert(skins.begin(), std::string(name));
    if (skins.size() > kMaxRecentSkins) {
        skins.resize(kMaxRecentSkins);
    }
    return true;
}

ConfigLoad LoadConfigFile(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return {};  // first run
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        ConfigLoad load;
        load.warnings.push_back("could not read the settings file; using the defaults for everything");
        return load;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return ConfigFromJson(text);
}

bool SaveConfigFile(const fs::path& path, const SavedConfig& config) {
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
        if (ec) return false;
    }

    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << ConfigToJson(config) << '\n';
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }

    // Replaces an existing file on Windows too (libstdc++ uses MoveFileExW).
    fs::rename(tmp, path, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        return false;
    }
    return true;
}

fs::path DefaultConfigPath() {
#ifdef _WIN32
    if (const wchar_t* appdata = _wgetenv(L"APPDATA"); appdata && *appdata) {
        return fs::path(appdata) / L"SimRacingDash" / L"exporter.json";
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::path(home) / ".config" / "simracing_dash" / "exporter.json";
    }
#endif
    return fs::path("exporter.json");
}
