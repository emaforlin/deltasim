#include "update_args.h"

#include "firmware_manifest.h"

UpdateArgs ParseUpdateArgs(const std::vector<std::string>& args) {
    UpdateArgs parsed;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] != "--update-url") {
            parsed.warnings.push_back("Unknown argument: " + args[i]);
            continue;
        }
        if (i + 1 == args.size()) {
            parsed.warnings.push_back("--update-url needs a base address, e.g. --update-url http://127.0.0.1:8000/");
            continue;
        }
        const std::string& value = args[++i];
        if (!value.starts_with("http://") && !value.starts_with("https://")) {
            parsed.warnings.push_back("--update-url must start with http:// or https://: " + value);
            continue;
        }
        parsed.base_url = NormalizeBaseUrl(value);
    }
    return parsed;
}
