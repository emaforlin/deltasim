#include "ipc_protocol.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

#include "app/input/input_names.h"
#include "cJSON.h"
#include "telemetry_protocol.h"

namespace {

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

constexpr double kMaxId = 2147483647.0;

constexpr std::pair<std::string_view, IpcCommand::Kind> kCommands[] = {
    {"start", IpcCommand::Kind::kStart},
    {"stop", IpcCommand::Kind::kStop},
    {"send", IpcCommand::Kind::kSend},
    {"get_settings", IpcCommand::Kind::kGetSettings},
    {"set_settings", IpcCommand::Kind::kSetSettings},
    {"list_ports", IpcCommand::Kind::kListPorts},
    {"list_joysticks", IpcCommand::Kind::kListJoysticks},
    {"capture", IpcCommand::Kind::kCapture},
    {"cancel_capture", IpcCommand::Kind::kCancelCapture},
    {"check_firmware", IpcCommand::Kind::kCheckFirmware},
    {"download_firmware", IpcCommand::Kind::kDownloadFirmware},
    {"install_firmware", IpcCommand::Kind::kInstallFirmware},
    {"cancel", IpcCommand::Kind::kCancel},
    {"quit", IpcCommand::Kind::kQuit},
};

/* The length of the well-formed UTF-8 sequence at the start of `text`; 0 if there is none. */
size_t Utf8Length(std::string_view text) {
    const auto at = [&](size_t i) { return i < text.size() ? static_cast<unsigned char>(text[i]) : 0u; };
    const unsigned lead = at(0);
    if (lead < 0x80) return 1;

    size_t length = 0;
    unsigned min = 0x80, max = 0xBF;  // of the second byte
    if (lead >= 0xC2 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
        if (lead == 0xE0) min = 0xA0;  // overlong below
        if (lead == 0xED) max = 0x9F;  // surrogates above
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4;
        if (lead == 0xF0) min = 0x90;  // overlong below
        if (lead == 0xF4) max = 0x8F;  // over U+10FFFF above
    } else {
        return 0;
    }

    if (at(1) < min || at(1) > max) return 0;
    for (size_t i = 2; i < length; i++) {
        if (at(i) < 0x80 || at(i) > 0xBF) return 0;
    }
    return length;
}

/* Every line ends here: cJSON escapes control characters, so it holds no newline. */
std::string Print(const JsonPtr& json) {
    char* text = cJSON_PrintUnformatted(json.get());
    std::string line = ToValidUtf8(text ? text : "{}");
    cJSON_free(text);
    return line;
}

JsonPtr Event(const char* name) {
    JsonPtr json(cJSON_CreateObject());
    cJSON_AddStringToObject(json.get(), "event", name);
    return json;
}

void AddString(cJSON* object, const char* name, std::string_view value) {
    cJSON_AddStringToObject(object, name, std::string(value).c_str());
}

/* An empty string is null. */
void AddStringOrNull(cJSON* object, const char* name, std::string_view value) {
    if (value.empty()) {
        cJSON_AddNullToObject(object, name);
    } else {
        AddString(object, name, value);
    }
}

/* The "event", "cmd" and "id" of an answer. */
JsonPtr Answer(const char* event, const std::string& cmd, const std::optional<int>& id) {
    JsonPtr json = Event(event);
    if (!cmd.empty()) AddString(json.get(), "cmd", cmd);
    if (id) cJSON_AddNumberToObject(json.get(), "id", *id);
    return json;
}

void AddSettings(cJSON* object, const SavedConfig& config) {
    /* Parsed, not added as text: ConfigToJson() is indented. */
    cJSON_AddItemToObject(object, "settings", cJSON_Parse(ConfigToJson(config).c_str()));
}

/* A fixed array of the telemetry, which may lack its terminator. */
template <size_t N>
std::string_view Field(const char (&text)[N]) {
    return {text, strnlen(text, N)};
}

/* cJSON prints NaN and infinity as null. Not lround(), which is undefined for them. */
void AddRounded(cJSON* object, const char* name, double value, double scale) {
    cJSON_AddNumberToObject(object, name, std::round(value * scale) / scale);
}

void AddTime(cJSON* object, const char* name, int ms) {
    if (ms <= 0 || static_cast<uint32_t>(ms) > TELEM_TIME_MAX_MS) {
        cJSON_AddNullToObject(object, name);
    } else {
        cJSON_AddNumberToObject(object, name, ms);
    }
}

void AddCount(cJSON* object, const char* name, int count) {
    if (count <= 0) {
        cJSON_AddNullToObject(object, name);
    } else {
        cJSON_AddNumberToObject(object, name, count);
    }
}

const char* OutcomeName(FirmwareReport::Outcome outcome) {
    switch (outcome) {
        case FirmwareReport::Outcome::kNotStarted:
            return "not_started";
        case FirmwareReport::Outcome::kCancelled:
            return "cancelled";
        case FirmwareReport::Outcome::kAccepted:
            return "accepted";
        case FirmwareReport::Outcome::kInstalled:
            return "installed";
        case FirmwareReport::Outcome::kNotInstalled:
            return "not_installed";
        case FirmwareReport::Outcome::kFailed:
        case FirmwareReport::Outcome::kNone:
        default:
            return "failed";
    }
}

}  // namespace

std::optional<IpcLineReader::Line> IpcLineReader::Take() {
    std::string text = std::exchange(m_text, {});
    m_pending_cr = false;
    if (text.find_first_not_of(" \t\r") == std::string::npos) return std::nullopt;
    return Line{std::move(text), false};
}

std::vector<IpcLineReader::Line> IpcLineReader::Feed(std::string_view bytes) {
    std::vector<Line> lines;
    for (const char c : bytes) {
        if (c == '\n') {
            if (std::exchange(m_dropping, false)) continue;
            if (auto line = Take()) lines.push_back(std::move(*line));
            continue;
        }
        if (m_dropping) continue;

        const size_t size = m_text.size() + (m_pending_cr ? 1 : 0) + (c == '\r' ? 0 : 1);
        if (size > kIpcMaxLine) {
            m_text.clear();
            m_pending_cr = false;
            m_dropping = true;
            lines.push_back({"", true});
            continue;
        }
        if (std::exchange(m_pending_cr, false)) m_text += '\r';
        if (c == '\r') {
            m_pending_cr = true;
        } else {
            m_text += c;
        }
    }
    return lines;
}

std::optional<IpcLineReader::Line> IpcLineReader::Finish() {
    m_dropping = false;
    return Take();
}

std::variant<IpcCommand, IpcError> ParseIpcCommand(std::string_view line) {
    /* A terminated copy, so that anything after the object is refused too. */
    const std::string text(line);
    const JsonPtr root(text.find('\0') == std::string::npos
                           ? cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, nullptr, 1)
                           : nullptr);
    if (!cJSON_IsObject(root.get())) {
        return IpcError{"", std::nullopt, "bad_json", "the line is not a JSON object"};
    }

    IpcCommand command;
    const cJSON* id = cJSON_GetObjectItemCaseSensitive(root.get(), "id");
    const bool usable_id = cJSON_IsNumber(id) && id->valuedouble >= 0 && id->valuedouble <= kMaxId &&
                           id->valuedouble == std::floor(id->valuedouble);
    if (usable_id) command.id = static_cast<int>(id->valuedouble);

    const auto refuse = [&command](const char* code, std::string message) {
        return IpcError{command.name, command.id, code, std::move(message)};
    };

    const cJSON* cmd = cJSON_GetObjectItemCaseSensitive(root.get(), "cmd");
    if (!cJSON_IsString(cmd)) return refuse("bad_command", "\"cmd\" must be a string");
    command.name = cmd->valuestring;
    if (id && !usable_id) return refuse("bad_command", "\"id\" must be a whole number from 0 to 2147483647");

    bool known = false;
    for (const auto& [name, kind] : kCommands) {
        if (command.name == name) {
            command.kind = kind;
            known = true;
        }
    }
    if (!known) return refuse("unknown_command", "there is no command '" + command.name + "'");

    if (command.kind == IpcCommand::Kind::kSend) {
        const cJSON* console = cJSON_GetObjectItemCaseSensitive(root.get(), "line");
        if (!cJSON_IsString(console)) return refuse("bad_command", "\"line\" must be a string");
        command.line = console->valuestring;
    } else if (command.kind == IpcCommand::Kind::kSetSettings) {
        const cJSON* settings = cJSON_GetObjectItemCaseSensitive(root.get(), "settings");
        if (!cJSON_IsObject(settings)) return refuse("bad_command", "\"settings\" must be an object");
        char* printed = cJSON_PrintUnformatted(settings);
        command.settings = printed ? printed : "";
        cJSON_free(printed);
    } else if (command.kind == IpcCommand::Kind::kCapture) {
        const cJSON* target = cJSON_GetObjectItemCaseSensitive(root.get(), "target");
        const std::string_view value = cJSON_IsString(target) ? target->valuestring : "";
        if (value != "key" && value != "button") {
            return refuse("bad_command", "\"target\" must be \"key\" or \"button\"");
        }
        command.target = value == "key" ? CaptureTarget::kKey : CaptureTarget::kButton;
    }
    return command;
}

std::string ToValidUtf8(std::string_view text) {
    std::string valid;
    valid.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const size_t length = Utf8Length(text.substr(i));
        if (length == 0) {
            valid += "\xEF\xBF\xBD";
            i++;
        } else {
            valid += text.substr(i, length);
            i += length;
        }
    }
    return valid;
}

std::string HelloLine() {
    const JsonPtr json = Event("hello");
    cJSON_AddNumberToObject(json.get(), "protocol", kIpcProtocolVersion);
    AddString(json.get(), "dash_protocol",
              std::to_string(TELEM_PROTOCOL_MAJOR) + "." + std::to_string(TELEM_PROTOCOL_MINOR));
    return Print(json);
}

std::string ReplyLine(const IpcCommand& command) { return Print(Answer("reply", command.name, command.id)); }

std::string SettingsReplyLine(const IpcCommand& command, const SavedConfig& config) {
    const JsonPtr json = Answer("reply", command.name, command.id);
    AddSettings(json.get(), config);
    return Print(json);
}

std::string PortsReplyLine(const IpcCommand& command, const std::vector<ComPortInfo>& ports) {
    const JsonPtr json = Answer("reply", command.name, command.id);
    cJSON* list = cJSON_AddArrayToObject(json.get(), "ports");
    for (const ComPortInfo& port : ports) {
        cJSON* item = cJSON_CreateObject();
        AddString(item, "port", port.port);
        AddString(item, "description", port.description);
        cJSON_AddItemToArray(list, item);
    }
    return Print(json);
}

std::string JoysticksReplyLine(const IpcCommand& command, const std::vector<JoystickInfo>& joysticks) {
    const JsonPtr json = Answer("reply", command.name, command.id);
    cJSON* list = cJSON_AddArrayToObject(json.get(), "joysticks");
    for (const JoystickInfo& joystick : joysticks) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", joystick.id);
        AddString(item, "name", joystick.name);
        cJSON_AddItemToArray(list, item);
    }
    return Print(json);
}

std::string ErrorLine(const IpcError& error) {
    const JsonPtr json = Answer("error", error.cmd, error.id);
    AddString(json.get(), "code", error.code);
    AddString(json.get(), "message", error.message);
    return Print(json);
}

std::string StateLine(const SessionStatus& status) {
    const JsonPtr json = Event("state");
    cJSON_AddBoolToObject(json.get(), "running", status.running);
    AddString(json.get(), "serial",
              status.serial == SerialState::kOpen        ? "open"
              : status.serial == SerialState::kLost      ? "lost"
              : status.serial == SerialState::kSearching ? "searching"
                                                         : "off");
    std::string_view port = status.port;
    if (port.starts_with("\\\\.\\")) port.remove_prefix(4);
    AddStringOrNull(json.get(), "port", port);
    AddStringOrNull(json.get(), "game", status.game);
    cJSON_AddBoolToObject(json.get(), "live", status.telemetry_live);
    cJSON_AddBoolToObject(json.get(), "recording", status.recording);

    const bool unknown = status.dash == kDashUnknownText;
    if (status.dash.empty() || (!unknown && !status.dash_info)) {
        cJSON_AddNullToObject(json.get(), "dash");
        return Print(json);
    }
    cJSON* dash = cJSON_AddObjectToObject(json.get(), "dash");
    if (unknown) {
        cJSON_AddNullToObject(dash, "fw");
        cJSON_AddNullToObject(dash, "protocol");
    } else {
        AddString(dash, "fw", status.dash_info->fw_version);
        AddString(dash, "protocol",
                  std::to_string(status.dash_info->proto_major) + "." + std::to_string(status.dash_info->proto_minor));
    }
    return Print(json);
}

std::string TelemetryLine(const NormalizedTelemetry& t, double fps) {
    const JsonPtr json = Event("telemetry");
    cJSON* object = json.get();
    AddRounded(object, "fps", fps, 1.0);
    AddStringOrNull(object, "track", Field(t.track_name));
    AddStringOrNull(object, "car", Field(t.car_model));
    AddStringOrNull(object, "car_id", Field(t.car_id));
    cJSON_AddNumberToObject(object, "gear", t.gear);
    cJSON_AddNumberToObject(object, "rpm", t.rpm);
    AddRounded(object, "speed", t.speed, 10.0);
    AddRounded(object, "fuel", t.fuel_remaining, 10.0);
    cJSON_AddNumberToObject(object, "lap", t.current_lap);
    AddCount(object, "total_laps", t.total_laps);
    AddCount(object, "position", t.position);
    cJSON_AddNumberToObject(object, "total_cars", t.total_cars);
    AddTime(object, "lap_time_ms", t.current_lap_time_ms);
    AddTime(object, "last_lap_time_ms", t.last_lap_time_ms);
    AddTime(object, "best_lap_time_ms", t.best_lap_time_ms);
    AddRounded(object, "water_temp", t.water_temp, 10.0);
    return Print(json);
}

std::string LogEventLine(const LogLine& line) {
    const JsonPtr json = Event("log");
    AddString(json.get(), "level", line.level == LogLevel::kError ? "error" : "info");
    AddString(json.get(), "text", line.text);
    return Print(json);
}

std::string SettingsLine(const SavedConfig& config) {
    const JsonPtr json = Event("settings");
    AddSettings(json.get(), config);
    return Print(json);
}

std::string CapturedLine(CaptureTarget target, const IpcCapture& capture) {
    const JsonPtr json = Event("captured");
    AddString(json.get(), "target", target == CaptureTarget::kKey ? "key" : "button");
    if (const int* key = std::get_if<int>(&capture)) {
        AddString(json.get(), "key", KeyName(*key).value_or(""));
    } else if (const CapturedButton* button = std::get_if<CapturedButton>(&capture)) {
        cJSON_AddNumberToObject(json.get(), "button", button->button);
        cJSON_AddNumberToObject(json.get(), "joystick", button->joystick);
    } else {
        cJSON_AddTrueToObject(json.get(), "cancelled");
    }
    return Print(json);
}

std::string FirmwareLine(std::string_view phase, const std::optional<IpcFirmwareOffer>& offer,
                         const std::string& error) {
    const JsonPtr json = Event("firmware");
    AddString(json.get(), "phase", phase);
    if (offer) {
        cJSON* object = cJSON_AddObjectToObject(json.get(), "offer");
        AddString(object, "version", offer->version);
        AddString(object, "action", offer->action);
        AddString(object, "message", offer->message);
    } else {
        cJSON_AddNullToObject(json.get(), "offer");
    }
    AddStringOrNull(json.get(), "error", error);
    return Print(json);
}

std::string ProgressLine(uint32_t acked, uint32_t total) {
    const JsonPtr json = Event("progress");
    cJSON_AddNumberToObject(json.get(), "acked", acked);
    cJSON_AddNumberToObject(json.get(), "total", total);
    return Print(json);
}

std::string ResultLine(const FirmwareReport& report) {
    const JsonPtr json = Event("result");
    AddString(json.get(), "outcome", OutcomeName(report.outcome));
    AddString(json.get(), "version", report.version);
    AddString(json.get(), "message", report.message);
    cJSON_AddBoolToObject(json.get(), "may_be_installed", report.may_be_installed);
    return Print(json);
}
