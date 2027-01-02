/**
 * @file devices.h
 * @brief What is plugged in, and what the user is pressing: the Windows calls
 *        behind the GUI's pickers (#56) and the screen bindings.
 *
 * No <windows.h> in this header; devices.cpp has it. Strings are UTF-8.
 */

#ifndef DEVICES_H
#define DEVICES_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "app/input/capture_detector.h"

/* winmm numbers joysticks 0..15. */
constexpr int kMaxJoysticks = 16;

struct ComPortInfo {
    std::string port;         // what --port and ExporterConfig::port take, e.g. "COM3"
    std::string description;  // Device Manager's name, e.g. "USB-SERIAL CH340 (COM3)"
    bool bluetooth = false;  // a Bluetooth serial port: opening it can block for seconds
};

/** @brief The serial ports present now, in numeric order (COM3 before COM10). */
std::vector<ComPortInfo> ListComPorts();

struct JoystickInfo {
    int id;            // winmm id, what ScreenBindings::joystick takes
    std::string name;  // e.g. "FANATEC CSL DD"
};

/** @brief The joysticks / wheels / button boxes connected now. */
std::vector<JoystickInfo> ListJoysticks();

/** @brief Read a joystick's button mask (bit n = button n + 1). False if it isn't connected. */
bool ReadJoystickButtons(int joystick, uint32_t* buttons);

/** @brief The name Windows gives a joystick, or "unknown device". */
std::string JoystickName(int joystick);

/**
 * @brief Waits for the user to press a key. Poll() once per frame; it never blocks.
 *
 * Reads the physical keyboard state, so it sees keys whichever window has the
 * focus, the same way the bindings will.
 */
class KeyCapture {
 public:
    void Start();
    void Cancel() { m_active = false; }
    bool Active() const { return m_active; }

    /**
     * @return the virtual-key code pressed, or kCaptureCancelled for Esc; the
     *         capture ends with either. Nothing while still waiting.
     */
    std::optional<int> Poll();

 private:
    KeyCaptureDetector m_detector;
    bool m_active = false;
};

struct CapturedButton {
    int joystick;  // which device it came from
    int button;    // 1-based, as joy.cpl numbers them
};

/**
 * @brief Waits for the user to press a button on any connected joystick, so
 *        the capture picks the device as well as the button.
 *
 * Has no cancel key of its own (Esc is not a joystick button): the GUI offers
 * one and calls Cancel(). A device plugged in mid-capture is primed on its
 * first read, like everything else.
 */
class ButtonCapture {
 public:
    void Start();
    void Cancel() { m_active = false; }
    bool Active() const { return m_active; }

    /** @return the button pressed, which ends the capture; nothing while waiting. */
    std::optional<CapturedButton> Poll();

 private:
    ButtonCaptureDetector m_detectors[kMaxJoysticks];
    bool m_active = false;
};

#endif /* DEVICES_H */
