/**
 * @file firmware_policy.h
 * @brief What to do about the published firmware for the connected dash (#128).
 *
 * Platform-free; tested in tests/exporter/test_firmware_policy.cpp.
 */

#ifndef FIRMWARE_POLICY_H
#define FIRMWARE_POLICY_H

#include <cstdint>
#include <optional>
#include <string>

#include "app/dash/dash_info.h"
#include "telemetry_protocol.h"

struct ProtocolVersion {
    uint8_t proto_major = 0;
    uint8_t proto_minor = 0;
};

inline constexpr ProtocolVersion kExporterProtocol{TELEM_PROTOCOL_MAJOR, TELEM_PROTOCOL_MINOR};

/** @brief The published firmware, as firmware/stable.json describes it. */
struct FirmwareManifest {
    std::string version;  // release X.Y.Z
    uint8_t proto_major = 0;
    uint8_t proto_minor = 0;
    uint8_t layout = 0;
    std::string path;    // "firmware/<version>/fw.bin"
    std::string sha256;  // 64 lower-case hex digits
    uint32_t size = 0;
};

enum class FirmwareAction { kNone, kOfferUpdate, kNeedsNewerExporter, kCableUpdateNeeded, kUnknownDash };

struct FirmwareDecision {
    FirmwareAction action = FirmwareAction::kNone;
    std::string version;  // the manifest's; empty without one
    std::string reason;   // what the Dash panel shows; empty for nothing to say
};

/**
 * @brief The first rule that applies wins.
 * @param dash    the dash's DEVICE_INFO; empty when it never answered.
 * @param latest  the published firmware; empty without a usable manifest.
 */
FirmwareDecision DecideFirmwareAction(const std::optional<DashDeviceInfo>& dash, ProtocolVersion exporter,
                                      const std::optional<FirmwareManifest>& latest);

#endif /* FIRMWARE_POLICY_H */
