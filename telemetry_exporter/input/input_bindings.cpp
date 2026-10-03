#include "input_bindings.h"

// clang-format off
#include <windows.h>
#include <mmsystem.h>
// clang-format on

#include <string>
#include <utility>

static_assert(vk::kTab == VK_TAB && vk::kSpace == VK_SPACE);
static_assert(vk::kPageUp == VK_PRIOR && vk::kPageDown == VK_NEXT);
static_assert(vk::kEnd == VK_END && vk::kHome == VK_HOME);
static_assert(vk::kLeft == VK_LEFT && vk::kUp == VK_UP && vk::kRight == VK_RIGHT && vk::kDown == VK_DOWN);
static_assert(vk::kInsert == VK_INSERT && vk::kDelete == VK_DELETE);
static_assert(vk::kNumpad0 == VK_NUMPAD0 && vk::kNumpad9 == VK_NUMPAD9);
static_assert(vk::kF1 == VK_F1 && vk::kF24 == VK_F24);

namespace {

/* How often a missing joystick is looked for, in poll ticks (~1 s at 60 Hz).
 * Probing every id is cheap but not free, and nothing needs it faster. */
constexpr int kJoystickSearchTicks = 60;

bool ReadButtons(int joystick, DWORD* buttons) {
    JOYINFOEX info{};
    info.dwSize = sizeof(info);
    info.dwFlags = JOY_RETURNBUTTONS;
    if (joyGetPosEx(static_cast<UINT>(joystick), &info) != JOYERR_NOERROR) {
        return false;
    }
    *buttons = info.dwButtons;
    return true;
}

std::string JoystickName(int joystick) {
    JOYCAPSA caps{};
    if (joyGetDevCapsA(static_cast<UINT_PTR>(joystick), &caps, sizeof(caps)) != JOYERR_NOERROR) {
        return "unknown device";
    }
    return caps.szPname;
}

}  // namespace

InputBindings::InputBindings(int joystick_id, LogSink log)
    : m_log(std::move(log)), m_requested_joystick(joystick_id) {}

void InputBindings::BindKey(int vk, const std::string& key_name, PendingCommand command) {
    m_keys.push_back({vk, "key " + key_name, std::move(command), {}});
}

void InputBindings::BindButton(int button, PendingCommand command) {
    m_buttons.push_back({button, "button " + std::to_string(button), std::move(command), {}});
}

std::string InputBindings::Describe() const {
    std::string text;
    for (const Binding& binding : m_keys) {
        text += "  " + binding.name + " -> " + DescribeCommand(binding.command) + "\n";
    }
    for (const Binding& binding : m_buttons) {
        text += "  " + binding.name + " -> " + DescribeCommand(binding.command) + "\n";
    }
    if (!m_buttons.empty()) {
        text += m_requested_joystick < 0 ? "  (buttons of the first joystick/wheel connected)\n"
                                         : "  (buttons of joystick " + std::to_string(m_requested_joystick) + ")\n";
    }
    return text;
}

void InputBindings::FindJoystick() {
    if (m_requested_joystick >= 0) {
        DWORD buttons = 0;
        if (ReadButtons(m_requested_joystick, &buttons)) {
            m_joystick = m_requested_joystick;
        }
    } else {
        const UINT count = joyGetNumDevs();
        for (UINT id = 0; id < count; id++) {
            DWORD buttons = 0;
            if (ReadButtons(static_cast<int>(id), &buttons)) {
                m_joystick = static_cast<int>(id);
                break;
            }
        }
    }

    if (m_joystick >= 0) {
        m_log(LogLevel::kInfo,
              "input: using joystick " + std::to_string(m_joystick) + " (" + JoystickName(m_joystick) + ")");
        m_reported_missing = false;
    } else if (!m_reported_missing) {
        m_log(LogLevel::kInfo, "input: no joystick/wheel connected yet; button bindings wait for one.");
        m_reported_missing = true;
    }
}

std::vector<TriggeredCommand> InputBindings::Poll() {
    std::vector<TriggeredCommand> triggered;

    for (Binding& binding : m_keys) {
        /* The high bit is "down now". The low bit ("pressed since the last
         * call") is shared with every other caller in the system, so it is not
         * used; the edge comes from our own previous sample instead. */
        const bool down = (GetAsyncKeyState(binding.code) & 0x8000) != 0;
        if (binding.detector.Update(down)) {
            triggered.push_back({binding.command, binding.name});
        }
    }

    if (m_buttons.empty()) {
        return triggered;
    }

    if (m_joystick < 0) {
        if (m_ticks_until_search-- > 0) {
            return triggered;
        }
        m_ticks_until_search = kJoystickSearchTicks;
        FindJoystick();
        if (m_joystick < 0) {
            return triggered;
        }
    }

    DWORD buttons = 0;
    if (!ReadButtons(m_joystick, &buttons)) {
        m_log(LogLevel::kInfo, "input: joystick " + std::to_string(m_joystick) + " disconnected.");
        m_joystick = -1;
        m_ticks_until_search = kJoystickSearchTicks;
        /* Re-prime, so a button held while it comes back does not fire. */
        for (Binding& binding : m_buttons) binding.detector = PressDetector{};
        return triggered;
    }

    for (Binding& binding : m_buttons) {
        const bool down = (buttons & (1u << (binding.code - 1))) != 0;
        if (binding.detector.Update(down)) {
            triggered.push_back({binding.command, binding.name});
        }
    }
    return triggered;
}
