/**
 * @file capture_detector.h
 * @brief "Press the key / button you want": the platform-free half of the
 *        GUI's binding capture (#56).
 *
 * Fed with sampled key / button states, once per frame. Like PressDetector,
 * the first sample only primes the detector, so whatever is already held when
 * the capture starts (the mouse button that clicked "Change…", a wheel button
 * resting down) is never captured; only a fresh press is. The sampling itself
 * (GetAsyncKeyState, joyGetPosEx) is in app/platform/devices.cpp.
 *
 * Tested on the host in tests/exporter/test_capture_detector.cpp.
 */

#ifndef CAPTURE_DETECTOR_H
#define CAPTURE_DETECTOR_H

#include <bit>
#include <bitset>
#include <cstdint>
#include <optional>

#include "input_names.h"

/* What KeyCaptureDetector returns when the user presses Esc. */
constexpr int kCaptureCancelled = -1;

class KeyCaptureDetector {
 public:
    /**
     * @param down  bit n set when virtual key n is down now.
     * @return the key newly pressed since the previous sample (the lowest code
     *         if several are), kCaptureCancelled for Esc, or nothing.
     */
    std::optional<int> Feed(const std::bitset<256>& down) {
        std::optional<int> captured;
        if (m_primed) {
            for (int vk_code = 0x01; vk_code <= 0xFE; vk_code++) {
                if (down[vk_code] && !m_down[vk_code] && !IsIgnored(vk_code)) {
                    captured = (vk_code == vk::kEscape) ? kCaptureCancelled : vk_code;
                    break;
                }
            }
        }
        m_down = down;
        m_primed = true;
        return captured;
    }

    /**
     * Mouse buttons, because the click that started the capture is one.
     * Modifiers and the Windows keys, because they are pressed on their way to
     * a shortcut and are no use as a screen switch on their own.
     */
    static bool IsIgnored(int vk_code) {
        return vk_code <= vk::kXButton2 || (vk_code >= vk::kShift && vk_code <= vk::kMenu) ||
               (vk_code >= vk::kLShift && vk_code <= vk::kRMenu) || vk_code == vk::kLWin || vk_code == vk::kRWin;
    }

 private:
    std::bitset<256> m_down;
    bool m_primed = false;
};

class ButtonCaptureDetector {
 public:
    /**
     * @param buttons  winmm's button mask: bit n is button n + 1.
     * @return the button newly pressed since the previous sample, 1-based as
     *         joy.cpl numbers them (the lowest if several are), or nothing.
     */
    std::optional<int> Feed(uint32_t buttons) {
        const uint32_t pressed = m_primed ? (buttons & ~m_buttons) : 0;
        m_buttons = buttons;
        m_primed = true;
        if (pressed == 0) {
            return std::nullopt;
        }
        return std::countr_zero(pressed) + 1;
    }

 private:
    uint32_t m_buttons = 0;
    bool m_primed = false;
};

#endif /* CAPTURE_DETECTOR_H */
