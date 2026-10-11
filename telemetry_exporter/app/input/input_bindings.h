/**
 * @file input_bindings.h
 * @brief Keyboard keys and wheel/joystick buttons bound to dash commands.
 *
 * Polled from the main loop once per tick. Both sources read the physical
 * state, so they work while the sim has focus and never take the key away
 * from it:
 *   - keys through GetAsyncKeyState();
 *   - buttons through winmm's joyGetPosEx(), which covers any wheel, button
 *     box or pad Windows lists in joy.cpl, for its first 32 buttons.
 */

#ifndef INPUT_BINDINGS_H
#define INPUT_BINDINGS_H

#include <string>
#include <vector>

#include "app/console/console_commands.h"
#include "common/log_sink.h"
#include "input_names.h"

/** A command produced by a binding, with what triggered it, for the log. */
struct TriggeredCommand {
    PendingCommand command;
    std::string source;  // e.g. "key F9", "button 5"
};

class InputBindings {
 public:
    /**
     * @param joystick_id  winmm joystick id (0..15), or -1 for the first one connected.
     * @param log          where joystick found / lost messages go.
     */
    explicit InputBindings(int joystick_id = -1, LogSink log = ConsoleLogSink());

    /** @param vk  Windows virtual-key code, from ParseKeyName(). */
    void BindKey(int vk, const std::string& key_name, PendingCommand command);

    /** @param button  1-based, as joy.cpl numbers them, from ParseButtonNumber(). */
    void BindButton(int button, PendingCommand command);

    bool Empty() const { return m_keys.empty() && m_buttons.empty(); }

    /** @brief One line per binding, for the start-up banner. */
    std::string Describe() const;

    /**
     * @brief Sample every bound key and button; return the ones newly pressed.
     *
     * A joystick that is missing or unplugged is looked for again about once a
     * second, so the wheel can be connected after the exporter starts.
     */
    std::vector<TriggeredCommand> Poll();

 private:
    struct Binding {
        int code;  // virtual-key code, or 1-based button number
        std::string name;
        PendingCommand command;
        PressDetector detector;
    };

    void FindJoystick();

    std::vector<Binding> m_keys;
    std::vector<Binding> m_buttons;

    LogSink m_log;
    int m_requested_joystick;
    int m_joystick = -1;  // the one in use, -1 while none is connected
    int m_ticks_until_search = 0;
    bool m_reported_missing = false;
};

#endif /* INPUT_BINDINGS_H */
