#include "skin_binding.h"
#include "render_formatters.h"
#include "telemetry_protocol.h"
#include <stddef.h>
#include <string.h>
#include <limits.h>

/* ── Internal table entry ──────────────────────────────────────────────── */

typedef struct {
    const char             *key;
    telemetry_packet_type_t packet_type;
    size_t                  field_offset; /**< offsetof result; SIZE_MAX → ctx=NULL */
    render_fmt_fn_t         formatter;
} skin_binding_entry_t;

/* ── Static lookup table ───────────────────────────────────────────────── */

static const skin_binding_entry_t s_table[] = {
    /* ── Powertrain ──────────────────────────────────────────────────── */
    {
        "powertrain.rpm",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, rpm),
        fmt_uint16
    },
    {
        "powertrain.speed_kph",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, speed_kph),
        fmt_float0
    },
    {
        /* fmt_gear uses the whole struct, not a single field; ctx = NULL */
        "powertrain.gear",
        TELEM_PKT_POWERTRAIN,
        SIZE_MAX,
        fmt_gear
    },
    {
        "powertrain.fuel_kg",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, fuel_kg),
        fmt_float1
    },
    {
        "powertrain.water_temp_c",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, water_temp_c),
        fmt_float1
    },
    {
        "powertrain.throttle_pct",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, throttle_pct),
        fmt_uint8
    },
    {
        "powertrain.brake_pct",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, brake_pct),
        fmt_uint8
    },
    {
        "powertrain.clutch_pct",
        TELEM_PKT_POWERTRAIN,
        offsetof(telemetry_powertrain_t, clutch_pct),
        fmt_uint8
    },

    /* ── Session ─────────────────────────────────────────────────────── */
    {
        "session.current_lap_time_ms",
        TELEM_PKT_SESSION,
        offsetof(telemetry_session_t, current_lap_time_ms),
        fmt_uint32
    },
    {
        "session.best_lap_time_ms",
        TELEM_PKT_SESSION,
        offsetof(telemetry_session_t, best_lap_time_ms),
        fmt_uint32
    },
    {
        "session.last_lap_time_ms",
        TELEM_PKT_SESSION,
        offsetof(telemetry_session_t, last_lap_time_ms),
        fmt_uint32
    },
    {
        "session.current_lap",
        TELEM_PKT_SESSION,
        offsetof(telemetry_session_t, current_lap),
        fmt_uint16
    },
    {
        "session.position",
        TELEM_PKT_SESSION,
        offsetof(telemetry_session_t, position),
        fmt_int16
    },

    /* ── Electronics ─────────────────────────────────────────────────── */
    {
        "electronics.abs_level",
        TELEM_PKT_ELECTRONICS,
        offsetof(telemetry_electronics_t, abs_level),
        fmt_uint8
    },
    {
        "electronics.tc_level",
        TELEM_PKT_ELECTRONICS,
        offsetof(telemetry_electronics_t, tc_level),
        fmt_uint8
    },
    {
        "electronics.engine_map",
        TELEM_PKT_ELECTRONICS,
        offsetof(telemetry_electronics_t, engine_map),
        fmt_uint8
    },
};

#define TABLE_SIZE (sizeof(s_table) / sizeof(s_table[0]))

/* ── Public functions ──────────────────────────────────────────────────── */

bool skin_binding_resolve(const char *key, skin_binding_info_t *out) {
    if (!key || !out) {
        return false;
    }

    for (size_t i = 0; i < TABLE_SIZE; i++) {
        if (strcmp(s_table[i].key, key) == 0) {
            out->packet_type  = s_table[i].packet_type;
            out->field_offset = s_table[i].field_offset;
            out->formatter    = s_table[i].formatter;
            return true;
        }
    }
    return false;
}

size_t skin_binding_table_size(void) {
    return TABLE_SIZE;
}
