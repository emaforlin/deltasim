#include "config_patch.h"

#include <memory>
#include <utility>

#include "cJSON.h"

namespace {

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

/* How ConfigFromJson()'s warnings end; a refused patch uses no default. */
constexpr std::string_view kUsingDefault = "; using the default";

/**
 * Put each member of `changes` in place of the one of `target` with its name;
 * "bindings" member by member. @return "" or what names no member of `target`.
 */
std::string Merge(cJSON* target, const cJSON* changes, const std::string& prefix) {
    const cJSON* change = nullptr;
    cJSON_ArrayForEach(change, changes) {
        const std::string name = change->string;
        cJSON* old = cJSON_GetObjectItemCaseSensitive(target, name.c_str());
        if (!old || (prefix.empty() && name == "version")) return "unknown setting '" + prefix + name + "'";
        if (prefix.empty() && name == "bindings" && cJSON_IsObject(change)) {
            if (std::string error = Merge(old, change, "bindings."); !error.empty()) return error;
            continue;
        }
        cJSON_ReplaceItemInObjectCaseSensitive(target, name.c_str(), cJSON_Duplicate(change, 1));
    }
    return {};
}

}  // namespace

ConfigPatch PatchConfig(const SavedConfig& current, std::string_view patch) {
    const auto fail = [&current](std::string error) { return ConfigPatch{current, std::move(error)}; };

    const JsonPtr changes(cJSON_ParseWithLength(patch.data(), patch.size()));
    if (!cJSON_IsObject(changes.get())) return fail("the settings must be an object");

    const JsonPtr merged(cJSON_Parse(ConfigToJson(current).c_str()));
    if (std::string error = Merge(merged.get(), changes.get(), ""); !error.empty()) return fail(std::move(error));

    char* text = cJSON_PrintUnformatted(merged.get());
    ConfigLoad load = ConfigFromJson(text ? text : "");
    cJSON_free(text);
    if (!load.warnings.empty()) {
        std::string error = load.warnings.front();
        if (error.ends_with(kUsingDefault)) error.resize(error.size() - kUsingDefault.size());
        return fail(std::move(error));
    }
    return {std::move(load.config), ""};
}
