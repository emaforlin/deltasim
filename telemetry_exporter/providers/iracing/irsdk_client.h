#pragma once

#include <cstdint>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

#include "irsdk_defines.h"
#include "providers/common/shmem_region.h"

/**
 * @file irsdk_client.h
 * @brief All of the iRacing shared-memory mechanics, with none of the telemetry
 *        semantics.
 *
 * ACC hands you three fixed structs you can dereference directly. iRacing hands
 * you a self-describing region: a variable table that says where each named
 * field lives, and up to four telemetry buffers the sim rotates through while
 * writing. This class hides both.
 *
 * Two things drive its design:
 *
 * 1. **The variable set depends on the car.** `dcABS` exists on a GT3 and not on
 *    a Skip Barber. Fields are therefore resolved by name into an index once
 *    (Find), and read by index every tick — never by name in the hot path.
 *    A missing field yields index -1 and the getters return the caller's default.
 *
 * 2. **The sim writes while we read.** Reads take the buffer with the highest
 *    tickCount, copy it out, then re-check tickCount; a change means the copy is
 *    torn and the read is retried.
 */
class IrsdkClient {
   public:
    IrsdkClient();

    /** Maps the region and validates the header. Idempotent — safe to retry every
     *  tick while waiting for the sim to launch. */
    bool Connect();

    /** True once the region is mapped; says nothing about the sim being in a session. */
    bool IsMapped() const { return m_region.isMapped(); }

    /** True when the sim reports irsdk_stConnected, i.e. telemetry is actually flowing. */
    bool IsConnected() const;

    /**
     * Refreshes the variable table if it changed, flags a session-info change,
     * and copies the newest telemetry buffer.
     *
     * @return true when a *new* consistent buffer is available this tick.
     *         false when the region is gone, the sim is not connected (menus,
     *         garage, replay exit), the sim is paused, or every read attempt came
     *         back torn.
     *
     * Note it returns false when the tick counter has not advanced. A mapped view
     * outlives the process that created it, so after iRacing exits the region is
     * still readable and still says "connected" — a frozen tick counter is the
     * only reliable evidence that nothing is producing data any more. After
     * kStaleResetPolls of that, the mapping is dropped so a relaunched sim (which
     * creates a fresh section) can be picked up by calling Connect() again.
     */
    bool Update();

    /** Index of a variable in the table, or -1 if this car does not publish it. */
    int Find(const char* name) const;

    /** True when the variable table changed since the last ClearVarsChanged().
     *  Happens on connect and whenever the driven car changes. */
    bool VarsChanged() const { return m_vars_changed; }
    void ClearVarsChanged() { m_vars_changed = false; }

    /** True when the session info YAML changed since the last ClearSessionInfoChanged(). */
    bool SessionInfoChanged() const { return m_session_info_changed; }
    void ClearSessionInfoChanged() { m_session_info_changed = false; }

    /** Latest session info YAML. Empty until the first successful Update(). */
    const std::string& SessionInfo() const { return m_session_info; }

    /* Typed accessors. `idx` comes from Find(); passing -1 (or an index whose
     * data would fall outside the buffer) returns `def`. Integer and float types
     * are converted for each other so callers don't have to care whether a given
     * car publishes e.g. dcABS as a float or an int. */
    float GetFloat(int idx, float def = 0.0f) const;
    int GetInt(int idx, int def = 0) const;
    bool GetBool(int idx, bool def = false) const;

    int TickRate() const;

    /** Human-readable dump of the variable table (for --dump-vars). */
    void DumpVars(std::ostream& os) const;

   private:
    const irsdk_header* Header() const;
    bool RefreshVarTable(const irsdk_header* h);
    bool RefreshSessionInfo(const irsdk_header* h);
    bool CopyLatestBuffer(const irsdk_header* h);
    /** Bounds-checked pointer to variable `idx`'s first element in the copied buffer. */
    const uint8_t* Element(int idx, int32_t& type_out) const;
    /** Drops the mapping and every cached view of it. */
    void Reset();

    SharedMemRegion m_region;

    std::vector<irsdk_varHeader> m_vars;
    std::unordered_map<std::string, int> m_index;
    bool m_vars_changed;
    int32_t m_vars_num;      /**< numVars of the cached table */
    int32_t m_vars_offset;   /**< varHeaderOffset of the cached table */

    std::vector<uint8_t> m_data; /**< private copy of the newest telemetry buffer */
    int32_t m_data_len;
    int32_t m_last_tick;
    int m_stale_polls; /**< consecutive Update() calls that saw no new tick */

    std::string m_session_info;
    int32_t m_last_session_info_update;
    bool m_session_info_changed;
};
