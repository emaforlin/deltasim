#include "irsdk_client.h"

#include <cstring>
#include <ostream>

namespace {

/* Sanity limits on header fields. The header is written by another process, so
 * every value derived from it is treated as untrusted before it is used to size
 * an allocation or offset a pointer. */
constexpr int32_t kMaxVars = 65536;
constexpr int32_t kMaxBufLen = 16 * 1024 * 1024;
constexpr int32_t kMaxSessionInfoLen = 16 * 1024 * 1024;
constexpr int kReadRetries = 3;

/* ~5 s at the exporter's 60 Hz poll rate. Long enough that a paused sim or an
 * alt-tab stall doesn't trigger a reconnect, short enough that closing iRacing
 * and reopening it is picked up without restarting the exporter. */
constexpr int kStaleResetPolls = 300;

/* The sim mutates tickCount underneath us; a plain load could be hoisted out of
 * the retry loop, which would defeat the torn-read check entirely. */
int32_t LoadTick(const irsdk_varBuf& buf) { return *static_cast<const volatile int32_t*>(&buf.tickCount); }

const char* VarTypeName(int32_t type) {
    switch (type) {
        case irsdk_char:
            return "char";
        case irsdk_bool:
            return "bool";
        case irsdk_int:
            return "int";
        case irsdk_bitField:
            return "bitField";
        case irsdk_float:
            return "float";
        case irsdk_double:
            return "double";
        default:
            return "?";
    }
}

/* varHeader strings are fixed-size and not guaranteed to be NUL-terminated. */
std::string BoundedString(const char* field, size_t field_size) {
    size_t n = 0;
    while (n < field_size && field[n] != '\0') {
        ++n;
    }
    return std::string(field, n);
}

}  // namespace

IrsdkClient::IrsdkClient()
    : m_region(IRSDK_MEMMAPFILENAME),
      m_vars_changed(false),
      m_vars_num(0),
      m_vars_offset(0),
      m_data_len(0),
      m_last_tick(-1),
      m_stale_polls(0),
      m_last_session_info_update(-1),
      m_session_info_changed(false) {}

void IrsdkClient::Reset() {
    m_region.close();
    m_vars.clear();
    m_index.clear();
    m_vars_changed = false;
    m_vars_num = 0;
    m_vars_offset = 0;
    m_data.clear();
    m_data_len = 0;
    m_last_tick = -1;
    m_stale_polls = 0;
    m_session_info.clear();
    m_last_session_info_update = -1;
    m_session_info_changed = false;
}

const irsdk_header* IrsdkClient::Header() const {
    return reinterpret_cast<const irsdk_header*>(m_region.base());
}

bool IrsdkClient::Connect() {
    if (!m_region.init()) {
        return false;
    }

    const irsdk_header* h = Header();
    if (!h) {
        return false;
    }

    /* The mapping can exist before the sim has finished filling it in, so a
     * successful MapViewOfFile is not enough to call ourselves connected — the
     * header has to describe something plausible. */
    if (h->ver < 1 || h->numVars <= 0 || h->numVars > kMaxVars || h->bufLen <= 0 || h->bufLen > kMaxBufLen ||
        h->numBuf <= 0 || h->numBuf > IRSDK_MAX_BUFS) {
        return false;
    }

    return true;
}

bool IrsdkClient::IsConnected() const {
    const irsdk_header* h = Header();
    return h != nullptr && (h->status & irsdk_stConnected) != 0;
}

int IrsdkClient::TickRate() const {
    const irsdk_header* h = Header();
    return h ? h->tickRate : 0;
}

bool IrsdkClient::Update() {
    if (!m_region.isMapped()) {
        return false;
    }

    const irsdk_header* h = Header();
    if (!h || h->numVars <= 0 || h->numVars > kMaxVars || h->bufLen <= 0 || h->bufLen > kMaxBufLen || h->numBuf <= 0 ||
        h->numBuf > IRSDK_MAX_BUFS) {
        return false;
    }

    if ((h->status & irsdk_stConnected) == 0) {
        /* In the menus / garage / after leaving a session. The region stays
         * mapped and the last buffer stays readable, but it is stale — say so
         * rather than let the caller ship frozen telemetry. */
        return false;
    }

    /* Order matters: the variable table has to be current before anything reads
     * the buffer through it. */
    if (!RefreshVarTable(h)) {
        return false;
    }
    RefreshSessionInfo(h);

    const int32_t previous_tick = m_last_tick;
    if (!CopyLatestBuffer(h)) {
        return false;
    }

    if (m_last_tick == previous_tick) {
        /* No new frame: the sim is paused, or it exited and left this mapping
         * behind frozen. Either way there is nothing new to report. */
        if (++m_stale_polls >= kStaleResetPolls) {
            Reset();
        }
        return false;
    }

    m_stale_polls = 0;
    return true;
}

bool IrsdkClient::RefreshVarTable(const irsdk_header* h) {
    if (h->numVars == m_vars_num && h->varHeaderOffset == m_vars_offset && !m_vars.empty()) {
        return true;  // unchanged
    }

    if (h->varHeaderOffset < static_cast<int32_t>(sizeof(irsdk_header))) {
        return false;
    }

    const irsdk_varHeader* table = reinterpret_cast<const irsdk_varHeader*>(m_region.base() + h->varHeaderOffset);

    m_vars.assign(table, table + h->numVars);

    m_index.clear();
    m_index.reserve(static_cast<size_t>(h->numVars) * 2);
    for (int i = 0; i < h->numVars; ++i) {
        m_index.emplace(BoundedString(m_vars[i].name, sizeof(m_vars[i].name)), i);
    }

    m_vars_num = h->numVars;
    m_vars_offset = h->varHeaderOffset;
    m_vars_changed = true;
    return true;
}

bool IrsdkClient::RefreshSessionInfo(const irsdk_header* h) {
    if (h->sessionInfoUpdate == m_last_session_info_update) {
        return true;  // unchanged
    }
    if (h->sessionInfoLen <= 0 || h->sessionInfoLen > kMaxSessionInfoLen ||
        h->sessionInfoOffset < static_cast<int32_t>(sizeof(irsdk_header))) {
        return false;
    }

    /* The YAML string has no double buffering, so it can be rewritten while we
     * copy it. Re-check the update counter afterwards and, if it moved, leave
     * the previous string in place and try again next tick. */
    int32_t update_before = h->sessionInfoUpdate;
    std::string copy(reinterpret_cast<const char*>(m_region.base() + h->sessionInfoOffset),
                     static_cast<size_t>(h->sessionInfoLen));
    if (h->sessionInfoUpdate != update_before) {
        return false;
    }

    m_session_info = std::move(copy);
    m_last_session_info_update = update_before;
    m_session_info_changed = true;
    return true;
}

bool IrsdkClient::CopyLatestBuffer(const irsdk_header* h) {
    if (m_data_len != h->bufLen) {
        m_data.assign(static_cast<size_t>(h->bufLen), 0);
        m_data_len = h->bufLen;
    }

    for (int attempt = 0; attempt < kReadRetries; ++attempt) {
        int best = -1;
        int32_t best_tick = -1;
        for (int i = 0; i < h->numBuf; ++i) {
            int32_t tick = LoadTick(h->varBuf[i]);
            if (tick > best_tick) {
                best_tick = tick;
                best = i;
            }
        }
        if (best < 0) {
            return false;
        }

        int32_t offset = h->varBuf[best].bufOffset;
        if (offset < static_cast<int32_t>(sizeof(irsdk_header))) {
            return false;
        }

        std::memcpy(m_data.data(), m_region.base() + offset, static_cast<size_t>(h->bufLen));

        /* Unchanged tick means the sim did not write over this buffer while we
         * were copying it, so the snapshot is internally consistent. */
        if (LoadTick(h->varBuf[best]) == best_tick) {
            m_last_tick = best_tick;
            return true;
        }
    }

    return false;
}

int IrsdkClient::Find(const char* name) const {
    if (!name) {
        return -1;
    }
    auto it = m_index.find(name);
    return (it == m_index.end()) ? -1 : it->second;
}

const uint8_t* IrsdkClient::Element(int idx, int32_t& type_out) const {
    if (idx < 0 || idx >= static_cast<int>(m_vars.size()) || m_data.empty()) {
        return nullptr;
    }

    const irsdk_varHeader& var = m_vars[static_cast<size_t>(idx)];
    if (var.type < 0 || var.type >= irsdk_ETCount) {
        return nullptr;
    }

    int32_t size = irsdk_VarTypeBytes[var.type];
    if (var.offset < 0 || size > m_data_len || var.offset > m_data_len - size) {
        return nullptr;
    }

    type_out = var.type;
    return m_data.data() + var.offset;
}

float IrsdkClient::GetFloat(int idx, float def) const {
    int32_t type = 0;
    const uint8_t* p = Element(idx, type);
    if (!p) {
        return def;
    }

    switch (type) {
        case irsdk_float: {
            float v;
            std::memcpy(&v, p, sizeof(v));
            return v;
        }
        case irsdk_double: {
            double v;
            std::memcpy(&v, p, sizeof(v));
            return static_cast<float>(v);
        }
        case irsdk_int:
        case irsdk_bitField: {
            int32_t v;
            std::memcpy(&v, p, sizeof(v));
            return static_cast<float>(v);
        }
        case irsdk_bool:
        case irsdk_char:
            return static_cast<float>(*p);
        default:
            return def;
    }
}

int IrsdkClient::GetInt(int idx, int def) const {
    int32_t type = 0;
    const uint8_t* p = Element(idx, type);
    if (!p) {
        return def;
    }

    switch (type) {
        case irsdk_int:
        case irsdk_bitField: {
            int32_t v;
            std::memcpy(&v, p, sizeof(v));
            return v;
        }
        case irsdk_float: {
            float v;
            std::memcpy(&v, p, sizeof(v));
            return static_cast<int>(v);
        }
        case irsdk_double: {
            double v;
            std::memcpy(&v, p, sizeof(v));
            return static_cast<int>(v);
        }
        case irsdk_bool:
        case irsdk_char:
            return static_cast<int>(*p);
        default:
            return def;
    }
}

bool IrsdkClient::GetBool(int idx, bool def) const {
    int32_t type = 0;
    const uint8_t* p = Element(idx, type);
    if (!p) {
        return def;
    }

    switch (type) {
        case irsdk_bool:
        case irsdk_char:
            return *p != 0;
        case irsdk_int:
        case irsdk_bitField: {
            int32_t v;
            std::memcpy(&v, p, sizeof(v));
            return v != 0;
        }
        case irsdk_float: {
            float v;
            std::memcpy(&v, p, sizeof(v));
            return v != 0.0f;
        }
        case irsdk_double: {
            double v;
            std::memcpy(&v, p, sizeof(v));
            return v != 0.0;
        }
        default:
            return def;
    }
}

void IrsdkClient::DumpVars(std::ostream& os) const {
    os << "iRacing variable table: " << m_vars.size() << " entries, buffer " << m_data_len << " bytes, tick rate "
       << TickRate() << " Hz\n";
    os << "  idx  name                             type      off   cnt  unit\n";

    for (size_t i = 0; i < m_vars.size(); ++i) {
        const irsdk_varHeader& v = m_vars[i];
        std::string name = BoundedString(v.name, sizeof(v.name));
        std::string unit = BoundedString(v.unit, sizeof(v.unit));

        os << "  " << i;
        for (size_t pad = std::to_string(i).size(); pad < 5; ++pad) {
            os << ' ';
        }
        os << name;
        for (size_t pad = name.size(); pad < 33; ++pad) {
            os << ' ';
        }
        os << VarTypeName(v.type);
        for (size_t pad = std::strlen(VarTypeName(v.type)); pad < 10; ++pad) {
            os << ' ';
        }
        os << v.offset << "  " << v.count << "  " << unit << '\n';
    }
}
