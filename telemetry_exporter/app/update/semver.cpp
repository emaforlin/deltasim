#include "semver.h"

#include <algorithm>

namespace {

constexpr size_t kMaxNumberDigits = 9;

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsIdentifierChar(char c) { return IsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-'; }

bool IsNumeric(std::string_view text) { return std::all_of(text.begin(), text.end(), IsDigit); }

std::optional<uint64_t> ParseNumber(std::string_view text) {
    if (text.empty() || text.size() > kMaxNumberDigits || !IsNumeric(text) || (text.size() > 1 && text[0] == '0')) {
        return std::nullopt;
    }
    uint64_t value = 0;
    for (const char c : text) value = value * 10 + static_cast<uint64_t>(c - '0');
    return value;
}

int Sign(int value) { return value < 0 ? -1 : value > 0 ? 1 : 0; }

/* Numbers of any length, as numbers: without leading zeros, the longer one is larger. */
int CompareNumeric(std::string_view a, std::string_view b) {
    a.remove_prefix(std::min(a.find_first_not_of('0'), a.size()));
    b.remove_prefix(std::min(b.find_first_not_of('0'), b.size()));
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return Sign(a.compare(b));
}

int CompareIdentifier(const std::string& a, const std::string& b) {
    const bool a_numeric = IsNumeric(a);
    const bool b_numeric = IsNumeric(b);
    if (a_numeric && b_numeric) return CompareNumeric(a, b);
    if (a_numeric != b_numeric) return a_numeric ? -1 : 1;
    return Sign(a.compare(b));
}

}  // namespace

std::optional<SemVer> ParseSemVer(std::string_view text) {
    text = text.substr(0, text.find('+'));

    const size_t dash = text.find('-');
    std::string_view core = text.substr(0, dash);

    SemVer version;
    for (size_t i = 0; i < version.core.size(); i++) {
        const bool last = i + 1 == version.core.size();
        const size_t dot = core.find('.');
        if (last != (dot == std::string_view::npos)) return std::nullopt;
        const std::optional<uint64_t> number = ParseNumber(core.substr(0, dot));
        if (!number) return std::nullopt;
        version.core[i] = *number;
        if (!last) core.remove_prefix(dot + 1);
    }

    if (dash == std::string_view::npos) return version;

    std::string_view rest = text.substr(dash + 1);
    while (true) {
        const size_t dot = rest.find('.');
        const std::string_view identifier = rest.substr(0, dot);
        if (identifier.empty() || !std::all_of(identifier.begin(), identifier.end(), IsIdentifierChar)) {
            return std::nullopt;
        }
        version.prerelease.emplace_back(identifier);
        if (dot == std::string_view::npos) return version;
        rest.remove_prefix(dot + 1);
    }
}

int CompareSemVer(const SemVer& a, const SemVer& b) {
    for (size_t i = 0; i < a.core.size(); i++) {
        if (a.core[i] != b.core[i]) return a.core[i] < b.core[i] ? -1 : 1;
    }
    /* A pre-release sorts below its release. */
    if (IsRelease(a) || IsRelease(b)) return IsRelease(a) == IsRelease(b) ? 0 : IsRelease(a) ? 1 : -1;

    const size_t common = std::min(a.prerelease.size(), b.prerelease.size());
    for (size_t i = 0; i < common; i++) {
        if (const int order = CompareIdentifier(a.prerelease[i], b.prerelease[i])) return order;
    }
    if (a.prerelease.size() == b.prerelease.size()) return 0;
    return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
}
