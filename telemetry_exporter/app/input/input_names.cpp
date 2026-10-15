#include "input_names.h"

#include <cctype>
#include <charconv>
#include <string>

namespace {

struct NamedKey {
    const char* name;
    int vk;
};

constexpr NamedKey kNamedKeys[] = {
    {"PAGEUP", vk::kPageUp}, {"PGUP", vk::kPageUp}, {"PAGEDOWN", vk::kPageDown}, {"PGDN", vk::kPageDown},
    {"END", vk::kEnd},       {"HOME", vk::kHome},   {"LEFT", vk::kLeft},         {"UP", vk::kUp},
    {"RIGHT", vk::kRight},   {"DOWN", vk::kDown},   {"INSERT", vk::kInsert},     {"DELETE", vk::kDelete},
    {"TAB", vk::kTab},       {"SPACE", vk::kSpace},
};

std::string ToUpper(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

/* The whole of `text` as a number in `base`, or nothing. */
std::optional<int> ParseInt(std::string_view text, int base) {
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || ec != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

std::optional<int> ParseKeyName(std::string_view name) {
    const std::string key = ToUpper(name);
    if (key.empty()) {
        return std::nullopt;
    }

    if (key.size() == 1 && ((key[0] >= 'A' && key[0] <= 'Z') || (key[0] >= '0' && key[0] <= '9'))) {
        return key[0];  // VK codes for letters and digits are their ASCII values
    }

    if (key[0] == 'F' && key.size() <= 3) {
        const std::optional<int> n = ParseInt(std::string_view(key).substr(1), 10);
        if (n && *n >= 1 && *n <= 24) {
            return vk::kF1 + *n - 1;
        }
        return std::nullopt;
    }

    if (key.rfind("NUMPAD", 0) == 0 && key.size() == 7 && key[6] >= '0' && key[6] <= '9') {
        return vk::kNumpad0 + (key[6] - '0');
    }

    if (key.rfind("0X", 0) == 0) {
        const std::optional<int> vk = ParseInt(std::string_view(key).substr(2), 16);
        if (vk && *vk >= 0x01 && *vk <= 0xFE) {
            return vk;
        }
        return std::nullopt;
    }

    for (const NamedKey& named : kNamedKeys) {
        if (key == named.name) {
            return named.vk;
        }
    }
    return std::nullopt;
}

std::optional<std::string> KeyName(int vk_code) {
    if (vk_code >= 'A' && vk_code <= 'Z') {
        return std::string(1, static_cast<char>(vk_code));
    }
    if (vk_code >= '0' && vk_code <= '9') {
        return std::string(1, static_cast<char>(vk_code));
    }
    if (vk_code >= vk::kF1 && vk_code <= vk::kF24) {
        return "F" + std::to_string(vk_code - vk::kF1 + 1);
    }
    if (vk_code >= vk::kNumpad0 && vk_code <= vk::kNumpad9) {
        return "NUMPAD" + std::to_string(vk_code - vk::kNumpad0);
    }
    for (const NamedKey& named : kNamedKeys) {
        if (vk_code == named.vk) {
            return std::string(named.name);
        }
    }
    if (vk_code >= 0x01 && vk_code <= 0xFE) {
        // Two upper-case digits, the way the README and --help spell codes ("0x70").
        constexpr char kHexDigits[] = "0123456789ABCDEF";
        return std::string("0x") + kHexDigits[vk_code >> 4] + kHexDigits[vk_code & 0xF];
    }
    return std::nullopt;
}

std::optional<int> ParseButtonNumber(std::string_view text) {
    const std::optional<int> n = ParseInt(text, 10);
    if (n && *n >= 1 && *n <= kMaxJoystickButton) {
        return n;
    }
    return std::nullopt;
}
