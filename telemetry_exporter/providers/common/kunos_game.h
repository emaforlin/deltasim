#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

/**
 * Which Kunos title is running, from the names of the running executables.
 *
 * Assetto Corsa (AC1) and Assetto Corsa Competizione publish their shared memory
 * under the same three names (Local\acpmf_physics, _graphics and _static) with
 * different layouts, so opening the mapping says only that one of them is up.
 * The process says which. Platform-free: the names come from ListProcessNames()
 * (app/platform/processes.h) on Windows, and from the test on the host.
 */
enum class KunosGame {
    kNone,  // neither is running
    kAc1,   // acs.exe, or acs_x86.exe for the 32-bit build
    kAcc,   // AC2-Win64-Shipping.exe
    kBoth,  // both: either one may be writing the blocks, so neither can be trusted
};

namespace kunos_detail {

inline bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

}  // namespace kunos_detail

/** Executable file names as the process snapshot lists them ("acs.exe"), compared without regard to case. */
inline KunosGame ClassifyKunosProcesses(const std::vector<std::string>& exe_names) {
    bool ac1 = false;
    bool acc = false;
    for (const std::string& name : exe_names) {
        if (kunos_detail::EqualsIgnoreCase(name, "acs.exe") || kunos_detail::EqualsIgnoreCase(name, "acs_x86.exe")) {
            ac1 = true;
        } else if (kunos_detail::EqualsIgnoreCase(name, "AC2-Win64-Shipping.exe")) {
            acc = true;
        }
    }
    if (ac1 && acc) {
        return KunosGame::kBoth;
    }
    if (ac1) {
        return KunosGame::kAc1;
    }
    return acc ? KunosGame::kAcc : KunosGame::kNone;
}

/** The name each title's provider logs under: "Assetto Corsa", "ACC"; "" for kNone and kBoth. */
inline const char* KunosGameName(KunosGame game) {
    switch (game) {
        case KunosGame::kAc1:
            return "Assetto Corsa";
        case KunosGame::kAcc:
            return "ACC";
        default:
            return "";
    }
}

/**
 * The other Kunos title, when it is running and so a provider for `chosen` (kAc1
 * or kAcc) must not open the blocks: it would read that game's layout as its own.
 * kNone when there is no conflict, or `chosen` is not a Kunos title.
 */
inline KunosGame OtherKunosGameRunning(KunosGame chosen, KunosGame running) {
    const bool ac1_running = running == KunosGame::kAc1 || running == KunosGame::kBoth;
    const bool acc_running = running == KunosGame::kAcc || running == KunosGame::kBoth;
    if (chosen == KunosGame::kAcc && ac1_running) {
        return KunosGame::kAc1;
    }
    if (chosen == KunosGame::kAc1 && acc_running) {
        return KunosGame::kAcc;
    }
    return KunosGame::kNone;
}
