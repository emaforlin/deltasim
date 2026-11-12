#pragma once

#include <cmath>
#include <cstdint>

#include "telemetry_protocol.h"

/**
 * The fuel_used contract (providers/README.md), derived from the fuel level
 * alone: liters used since the last refuel or the last session change.
 *
 * - **Refuel.** A rise of more than kRefuelThreshold over the lowest level of
 *   the stint starts a new one, at 0. A smaller rise is fuel sloshing or float
 *   noise and is ignored: the stint counts down to its lowest level, so a level
 *   that rises and falls back is counted once.
 * - **Filling.** While the stint has used nothing, any rise moves its start, so
 *   a refuel that a game adds gradually ends with the stint at 0 on a full tank.
 * - **Session change.** A `session` different from the previous sample's starts
 *   a new stint. The key is whatever the provider can tell sessions apart by.
 * - **A stop without fuel** keeps the level, so the stint holds.
 *
 * Header-only and free of any game type, so both providers and the host tests
 * share one copy.
 */
class StintFuelTracker {
   public:
    /** Liters. Above a sensor's noise, well below what a refuel adds in a tick. */
    static constexpr float kRefuelThreshold = 0.1f;

    /**
     * Feeds one sample and returns the stint's fuel used, in liters. A level
     * that is not a number (TELEM_FLOAT_NONE, a missing variable) returns
     * TELEM_FLOAT_NONE and leaves the stint as it was.
     */
    float Update(float fuel_level, std::int64_t session) {
        if (!std::isfinite(fuel_level)) {
            return TELEM_FLOAT_NONE;
        }
        if (!m_started || session != m_session) {
            m_started = true;
            m_session = session;
            m_start = m_lowest = fuel_level;
        } else if (fuel_level < m_lowest) {
            m_lowest = fuel_level;
        } else if (fuel_level - m_lowest > kRefuelThreshold || (fuel_level > m_lowest && m_lowest == m_start)) {
            m_start = m_lowest = fuel_level;
        }
        return m_start - m_lowest;
    }

    /** The last value Update() returned for a number, TELEM_FLOAT_NONE before any. */
    float Used() const { return m_started ? m_start - m_lowest : TELEM_FLOAT_NONE; }

    /** Forgets the stint: the next sample starts a new one. */
    void Reset() { m_started = false; }

    /** Two ints a game tells sessions apart by, as one key: a different pair is a different session. */
    static std::int64_t SessionKey(int high, int low) {
        const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(high)) << 32) |
                                  static_cast<std::uint32_t>(low);
        return static_cast<std::int64_t>(key);
    }

   private:
    bool m_started = false;
    std::int64_t m_session = 0;
    float m_start = 0.0f;
    float m_lowest = 0.0f;
};
