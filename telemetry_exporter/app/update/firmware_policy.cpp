#include "firmware_policy.h"

#include "semver.h"

FirmwareDecision DecideFirmwareAction(const std::optional<DashDeviceInfo>& dash, ProtocolVersion exporter,
                                      const std::optional<FirmwareManifest>& latest) {
    if (!latest) {
        return {};
    }
    const std::string& version = latest->version;
    const auto decide = [&version](FirmwareAction action, std::string reason) {
        return FirmwareDecision{action, version, std::move(reason)};
    };
    const std::string available = "Firmware " + version + " is available";

    if (!dash) {
        return decide(FirmwareAction::kUnknownDash,
                      available + ", but this dash does not say which firmware it runs: update it by cable.");
    }

    const std::optional<SemVer> running = ParseSemVer(dash->fw_version);
    const std::optional<SemVer> published = ParseSemVer(version);
    if (!running || !published) {
        return decide(FirmwareAction::kNone, "");
    }
    if (CompareSemVer(*published, *running) <= 0) {
        return decide(FirmwareAction::kNone, "Firmware " + dash->fw_version + " is up to date.");
    }

    if (latest->proto_major > exporter.proto_major) {
        return decide(FirmwareAction::kNeedsNewerExporter,
                      "Firmware " + version + " needs a newer exporter: it speaks protocol " +
                          std::to_string(latest->proto_major) + ", this exporter " +
                          std::to_string(exporter.proto_major) + "." + std::to_string(exporter.proto_minor) + ".");
    }
    if (latest->proto_major < exporter.proto_major) {
        return decide(FirmwareAction::kNone, "");
    }

    /* XFER, the only way in over the link, came with protocol 1.1. */
    if (dash->proto_major != exporter.proto_major || (dash->proto_major == 1 && dash->proto_minor < 1)) {
        return decide(FirmwareAction::kCableUpdateNeeded,
                      available + ", but this dash runs protocol " + std::to_string(dash->proto_major) + "." +
                          std::to_string(dash->proto_minor) +
                          ", which cannot be updated from the exporter: update it by cable.");
    }
    if (dash->layout != latest->layout) {
        return decide(FirmwareAction::kCableUpdateNeeded,
                      available + ", but it is built for partition layout " + std::to_string(latest->layout) +
                          " and this dash has layout " + std::to_string(dash->layout) + ": update it by cable.");
    }
    return decide(FirmwareAction::kOfferUpdate, available + "; the dash runs " + dash->fw_version + ".");
}
