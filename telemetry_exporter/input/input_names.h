/**
 * @file input_names.h
 * @brief The platform-free half of the input bindings: key names, button
 *        numbers and press detection.
 *
 * No <windows.h> here, so it builds and is tested on the host
 * (tests/exporter/test_input_names.cpp). Key names resolve to Windows
 * virtual-key codes; input_bindings.cpp checks the table against the real
 * VK_* constants at compile time.
 */

#ifndef INPUT_NAMES_H
#define INPUT_NAMES_H

#include <optional>
#include <string>
#include <string_view>

/* winmm's JOYINFOEX reports buttons as a 32-bit mask. */
constexpr int kMaxJoystickButton = 32;

/* The Windows virtual-key codes ParseKeyName() produces. Spelled out because
 * this header cannot include <windows.h>; input_bindings.cpp static_asserts
 * each one against the real VK_* constant. */
namespace vk {
constexpr int kTab = 0x09;
constexpr int kSpace = 0x20;
constexpr int kPageUp = 0x21;
constexpr int kPageDown = 0x22;
constexpr int kEnd = 0x23;
constexpr int kHome = 0x24;
constexpr int kLeft = 0x25;
constexpr int kUp = 0x26;
constexpr int kRight = 0x27;
constexpr int kDown = 0x28;
constexpr int kInsert = 0x2D;
constexpr int kDelete = 0x2E;
constexpr int kNumpad0 = 0x60;
constexpr int kNumpad9 = 0x69;
constexpr int kF1 = 0x70;
constexpr int kF24 = 0x87;

/* Not bindable, but the key capture (capture_detector.h) has to recognise them. */
constexpr int kXButton2 = 0x06;  // the last mouse button code (0x01..0x06)
constexpr int kShift = 0x10;     // VK_SHIFT, VK_CONTROL, VK_MENU are 0x10..0x12
constexpr int kMenu = 0x12;
constexpr int kEscape = 0x1B;
constexpr int kLWin = 0x5B;
constexpr int kRWin = 0x5C;
constexpr int kLShift = 0xA0;  // left/right Shift, Ctrl, Alt are 0xA0..0xA5
constexpr int kRMenu = 0xA5;
}  // namespace vk

/**
 * @brief Resolve a key name to a Windows virtual-key code.
 *
 * Case-insensitive. Accepts F1..F24, A..Z, 0..9, NUMPAD0..NUMPAD9,
 * PAGEUP/PGUP, PAGEDOWN/PGDN, UP, DOWN, LEFT, RIGHT, HOME, END, INSERT,
 * DELETE, TAB, SPACE, and a raw code in hex ("0x70") for anything else.
 */
std::optional<int> ParseKeyName(std::string_view name);

/**
 * @brief The inverse of ParseKeyName(): the name to show and save for a
 *        Windows virtual-key code, e.g. 0x78 → "F9".
 *
 * Upper-case, and the canonical spelling where there are aliases ("PAGEUP",
 * not "PGUP"). A code with no name comes back as two-digit hex ("0x0D").
 * ParseKeyName() accepts every name returned here and maps it back to the
 * same code.
 *
 * @return nothing for a code outside 0x01..0xFE.
 */
std::optional<std::string> KeyName(int vk_code);

/**
 * @brief Parse a joystick button number, 1-based as Windows' "Game
 *        Controllers" panel (joy.cpl) shows it: 1..kMaxJoystickButton.
 */
std::optional<int> ParseButtonNumber(std::string_view text);

/**
 * @brief Turns a sampled up/down state into single press events.
 *
 * A press fires once on the up-to-down edge, however long it is held. The
 * first sample only primes the detector: a key or button already held when
 * the exporter starts (or when the wheel is plugged in) does not fire.
 */
class PressDetector {
 public:
    /** @return true when this sample is a new press. */
    bool Update(bool down) {
        const bool pressed = m_primed && down && !m_down;
        m_down = down;
        m_primed = true;
        return pressed;
    }

 private:
    bool m_down = false;
    bool m_primed = false;
};

#endif /* INPUT_NAMES_H */
