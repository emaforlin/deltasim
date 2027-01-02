#include "devices.h"

// clang-format off
#include <windows.h>
#include <mmsystem.h>
#include <setupapi.h>
#include <initguid.h>  // makes devguid.h define GUID_DEVCLASS_PORTS rather than declare it
#include <devguid.h>
// clang-format on

#include <algorithm>
#include <bitset>
#include <climits>
#include <cstdlib>
#include <cwchar>

namespace {

std::string ToUtf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    out.pop_back();  // the terminator WideCharToMultiByte counted
    return out;
}

/* "COM12" → 12; anything else sorts after every COM port. */
long ComPortNumber(const std::string& port) {
    if (port.size() > 3 && port.compare(0, 3, "COM") == 0) {
        char* end = nullptr;
        const long n = std::strtol(port.c_str() + 3, &end, 10);
        if (*end == '\0') return n;
    }
    return LONG_MAX;
}

/* The device's PortName, e.g. "COM3". Ports of this class without one (or
 * with an LPT name: printer ports share the class) are skipped. */
std::string ReadPortName(HDEVINFO set, SP_DEVINFO_DATA* info) {
    HKEY key = SetupDiOpenDevRegKey(set, info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key == INVALID_HANDLE_VALUE) {
        return {};
    }
    wchar_t name[64] = {};
    DWORD size = sizeof(name) - sizeof(wchar_t);  // keep room for a terminator the registry may not store
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(name), &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_SZ) {
        return {};
    }
    const std::string port = ToUtf8(name);
    return port.rfind("COM", 0) == 0 ? port : std::string();
}

}  // namespace

std::vector<ComPortInfo> ListComPorts() {
    std::vector<ComPortInfo> ports;

    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) {
        return ports;
    }

    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); i++) {
        const std::string port = ReadPortName(set, &info);
        if (port.empty()) {
            continue;
        }
        wchar_t friendly[256] = {};
        const bool has_name = SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_FRIENDLYNAME, nullptr,
                                                                reinterpret_cast<BYTE*>(friendly),
                                                                sizeof(friendly) - sizeof(wchar_t), nullptr);
        wchar_t enumerator[64] = {};
        const bool bluetooth =
            SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_ENUMERATOR_NAME, nullptr,
                                              reinterpret_cast<BYTE*>(enumerator),
                                              sizeof(enumerator) - sizeof(wchar_t), nullptr) &&
            _wcsicmp(enumerator, L"BTHENUM") == 0;
        ports.push_back({port, has_name ? ToUtf8(friendly) : port, bluetooth});
    }
    SetupDiDestroyDeviceInfoList(set);

    std::sort(ports.begin(), ports.end(), [](const ComPortInfo& a, const ComPortInfo& b) {
        const long na = ComPortNumber(a.port), nb = ComPortNumber(b.port);
        return na != nb ? na < nb : a.port < b.port;
    });
    return ports;
}

bool ReadJoystickButtons(int joystick, uint32_t* buttons) {
    JOYINFOEX info{};
    info.dwSize = sizeof(info);
    info.dwFlags = JOY_RETURNBUTTONS;
    if (joyGetPosEx(static_cast<UINT>(joystick), &info) != JOYERR_NOERROR) {
        return false;
    }
    *buttons = static_cast<uint32_t>(info.dwButtons);
    return true;
}

std::string JoystickName(int joystick) {
    JOYCAPSW caps{};
    if (joyGetDevCapsW(static_cast<UINT_PTR>(joystick), &caps, sizeof(caps)) != JOYERR_NOERROR) {
        return "unknown device";
    }
    return ToUtf8(caps.szPname);
}

std::vector<JoystickInfo> ListJoysticks() {
    std::vector<JoystickInfo> joysticks;
    const int count = std::min(static_cast<int>(joyGetNumDevs()), kMaxJoysticks);
    for (int id = 0; id < count; id++) {
        uint32_t buttons = 0;
        if (ReadJoystickButtons(id, &buttons)) {
            joysticks.push_back({id, JoystickName(id)});
        }
    }
    return joysticks;
}

void KeyCapture::Start() {
    m_detector = KeyCaptureDetector{};
    m_active = true;
}

std::optional<int> KeyCapture::Poll() {
    if (!m_active) {
        return std::nullopt;
    }
    std::bitset<256> down;
    for (int vk_code = 0x01; vk_code <= 0xFE; vk_code++) {
        // The high bit is "down now"; see InputBindings::Poll() for why not the low one.
        down[vk_code] = (GetAsyncKeyState(vk_code) & 0x8000) != 0;
    }
    const std::optional<int> captured = m_detector.Feed(down);
    if (captured) {
        m_active = false;
    }
    return captured;
}

void ButtonCapture::Start() {
    for (ButtonCaptureDetector& detector : m_detectors) detector = ButtonCaptureDetector{};
    m_active = true;
}

std::optional<CapturedButton> ButtonCapture::Poll() {
    if (!m_active) {
        return std::nullopt;
    }
    const int count = std::min(static_cast<int>(joyGetNumDevs()), kMaxJoysticks);
    for (int id = 0; id < count; id++) {
        uint32_t buttons = 0;
        if (!ReadJoystickButtons(id, &buttons)) {
            m_detectors[id] = ButtonCaptureDetector{};  // re-prime if it comes back
            continue;
        }
        if (const std::optional<int> button = m_detectors[id].Feed(buttons)) {
            m_active = false;
            return CapturedButton{id, *button};
        }
    }
    return std::nullopt;
}
