/**
 * Host tests for the iRacing provider, run against a synthetic shared-memory
 * region instead of the real sim.
 *
 * iRacing's region is self-describing — a header, a variable table that says
 * where each named field lives, and rotating telemetry buffers — so it can be
 * built byte for byte here. That makes the two things most likely to be silently
 * wrong testable without Windows and without the game: the buffer/table decoding
 * in IrsdkClient, and the unit conversions in IRacingProvider::Poll.
 *
 * tests/stubs/windows.h hands our buffer to OpenFileMappingW/MapViewOfFile via
 * the irsdk_test_fake_mapping pointer below.
 */

#include <math.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "iracing_provider.h"
#include "irsdk_client.h"
#include "irsdk_defines.h"

extern "C" {
/** Definition of the region the windows.h stub hands to the code under test. */
void* irsdk_test_fake_mapping = nullptr;
}

namespace {

struct VarDef {
    const char* name;
    int32_t type;
    int32_t offset;
};

/* Byte offsets inside a telemetry buffer. Arbitrary, but they have to agree with
 * what the variable table advertises — which is exactly what the decoding under
 * test relies on. */
constexpr int32_t kBufLen = 144;
constexpr int32_t kNumBuf = 2;
constexpr int32_t kSessionInfoCap = 8192;

const VarDef kVars[] = {
    {"RPM", irsdk_float, 0},
    {"Gear", irsdk_int, 4},
    {"Speed", irsdk_float, 8},
    {"Throttle", irsdk_float, 12},
    {"Brake", irsdk_float, 16},
    {"Clutch", irsdk_float, 20},
    {"FuelLevel", irsdk_float, 24},
    {"WaterTemp", irsdk_float, 28},
    {"OilTemp", irsdk_float, 32},
    {"EngineWarnings", irsdk_bitField, 36},
    {"IsOnTrack", irsdk_bool, 40},
    {"BrakeABSactive", irsdk_bool, 41},
    {"dcABS", irsdk_float, 44},
    {"dcTractionControl", irsdk_float, 48},
    {"LFtempCM", irsdk_float, 52},
    {"RFtempCM", irsdk_float, 56},
    {"LRtempCM", irsdk_float, 60},
    {"RRtempCM", irsdk_float, 64},
    {"LFpressure", irsdk_float, 68},
    {"RFpressure", irsdk_float, 72},
    {"LRpressure", irsdk_float, 76},
    {"RRpressure", irsdk_float, 80},
    {"LapCompleted", irsdk_int, 84},
    {"LapCurrentLapTime", irsdk_float, 88},
    {"LapBestLapTime", irsdk_float, 92},
    {"LapLastLapTime", irsdk_float, 96},
    {"LapDeltaToSessionBestLap", irsdk_float, 100},
    {"PlayerCarPosition", irsdk_int, 104},
    {"SessionNum", irsdk_int, 108},
    {"SessionLapsRemain", irsdk_int, 112},
    {"PlayerCarIdx", irsdk_int, 116},
    {"SessionTimeAsDouble", irsdk_double, 120},
    {"LapDeltaToSessionBestLap_OK", irsdk_bool, 128},
    {"dcTractionControl2", irsdk_float, 132},
    {"dcHeadlightFlash", irsdk_bool, 136},
    /* Deliberately describes a field that would run past the end of the buffer:
     * the table comes from another process and must not be trusted blindly. */
    {"BeyondBufferEnd", irsdk_float, 142},
};
constexpr int kNumVars = static_cast<int>(sizeof(kVars) / sizeof(kVars[0]));

const char kSessionInfo[] =
    "---\n"
    "WeekendInfo:\n"
    " TrackDisplayName: Circuit de Spa-Francorchamps\n"
    "SessionInfo:\n"
    " Sessions:\n"
    " - SessionNum: 0\n"
    "   SessionLaps: unlimited\n"
    "   SessionType: Practice\n"
    " - SessionNum: 2\n"
    "   SessionLaps: 25\n"
    "   SessionType: Race\n"
    "DriverInfo:\n"
    " Drivers:\n"
    " - CarIdx: 0\n"
    "   CarScreenName: Safety PCar\n"
    "   CarPath: safety pcfr\n"
    "   CarIsPaceCar: 1\n"
    " - CarIdx: 3\n"
    "   CarScreenName: Porsche 911 GT3 R\n"
    "   CarPath: porsche911gt3r\n"
    "   CarIsPaceCar: 0\n"
    " - CarIdx: 7\n"
    "   CarScreenName: Mercedes-AMG GT3 2020\n"
    "   CarPath: mercedesamgevogt3\n"
    "   CarIsPaceCar: 0\n";

/** A stand-in for the running sim: owns the region and writes into it. */
class FakeSim {
   public:
    FakeSim() : m_tick(0) { Build(); }

    void* base() { return m_mem.data(); }

    irsdk_header* hdr() { return reinterpret_cast<irsdk_header*>(m_mem.data()); }

    uint8_t* buffer(int i) { return m_mem.data() + hdr()->varBuf[i].bufOffset; }

    int32_t OffsetOf(const char* name) const {
        for (int i = 0; i < kNumVars; i++) {
            if (strcmp(kVars[i].name, name) == 0) {
                return kVars[i].offset;
            }
        }
        TEST_FAIL_MESSAGE("unknown test variable");
        return 0;
    }

    void SetFloat(const char* name, float v, int buf = 0) { memcpy(buffer(buf) + OffsetOf(name), &v, sizeof(v)); }
    void SetInt(const char* name, int32_t v, int buf = 0) { memcpy(buffer(buf) + OffsetOf(name), &v, sizeof(v)); }
    void SetDouble(const char* name, double v, int buf = 0) { memcpy(buffer(buf) + OffsetOf(name), &v, sizeof(v)); }
    void SetBool(const char* name, bool v, int buf = 0) { buffer(buf)[OffsetOf(name)] = v ? 1 : 0; }

    void SetTick(int buf, int32_t tick) { hdr()->varBuf[buf].tickCount = tick; }

    /** Publishes a new frame on buffer `buf`, the way the sim would. */
    void Publish(int buf = 0) { SetTick(buf, ++m_tick); }

    void Disconnect() { hdr()->status = 0; }

    /** Drops `name` from the variable table, as a car without that control
     * would. Call it before Connect(): the provider resolves names there. */
    void HideVar(const char* name) {
        irsdk_varHeader* table = reinterpret_cast<irsdk_varHeader*>(m_mem.data() + hdr()->varHeaderOffset);
        for (int i = 0; i < kNumVars; i++) {
            if (strcmp(kVars[i].name, name) == 0) {
                table[i].name[0] = '\0';
                return;
            }
        }
        TEST_FAIL_MESSAGE("unknown test variable");
    }

    void SetSessionInfo(const char* yaml) {
        irsdk_header* h = hdr();
        size_t n = strlen(yaml);
        TEST_ASSERT_LESS_THAN_size_t(static_cast<size_t>(kSessionInfoCap), n);
        memcpy(m_mem.data() + h->sessionInfoOffset, yaml, n);
        h->sessionInfoLen = static_cast<int32_t>(n);
        h->sessionInfoUpdate++;
    }

   private:
    void Build() {
        const int32_t var_table_offset = static_cast<int32_t>(sizeof(irsdk_header));
        const int32_t session_info_offset = var_table_offset + kNumVars * static_cast<int32_t>(sizeof(irsdk_varHeader));
        const int32_t buf_offset = session_info_offset + kSessionInfoCap;

        m_mem.assign(static_cast<size_t>(buf_offset + kNumBuf * kBufLen), 0);

        irsdk_header* h = hdr();
        h->ver = IRSDK_VER;
        h->status = irsdk_stConnected;
        h->tickRate = 60;
        h->sessionInfoUpdate = 1;
        h->sessionInfoOffset = session_info_offset;
        h->numVars = kNumVars;
        h->varHeaderOffset = var_table_offset;
        h->numBuf = kNumBuf;
        h->bufLen = kBufLen;
        for (int i = 0; i < kNumBuf; i++) {
            h->varBuf[i].bufOffset = buf_offset + i * kBufLen;
            h->varBuf[i].tickCount = 0;
        }

        irsdk_varHeader* table = reinterpret_cast<irsdk_varHeader*>(m_mem.data() + var_table_offset);
        for (int i = 0; i < kNumVars; i++) {
            table[i].type = kVars[i].type;
            table[i].offset = kVars[i].offset;
            table[i].count = 1;
            table[i].countAsTime = false;
            /* Note the SDK does not promise these are NUL-terminated when the name
             * fills the field; leave that to the code under test. */
            strncpy(table[i].name, kVars[i].name, sizeof(table[i].name) - 1);
        }

        size_t n = strlen(kSessionInfo);
        memcpy(m_mem.data() + session_info_offset, kSessionInfo, n);
        h->sessionInfoLen = static_cast<int32_t>(n);
    }

    std::vector<uint8_t> m_mem;
    int32_t m_tick;
};

FakeSim* g_sim = nullptr;

/** Writes a complete, plausible frame so tests only have to override what they care about. */
void WriteNominalFrame(FakeSim& sim) {
    sim.SetFloat("RPM", 7500.4f);
    sim.SetInt("Gear", 3);
    sim.SetFloat("Speed", 50.0f);  // m/s
    sim.SetFloat("Throttle", 0.75f);
    sim.SetFloat("Brake", 0.0f);
    sim.SetFloat("Clutch", 1.0f);
    sim.SetFloat("FuelLevel", 50.0f);
    sim.SetFloat("WaterTemp", 88.5f);
    sim.SetFloat("OilTemp", 104.25f);
    sim.SetInt("EngineWarnings", 0);
    sim.SetBool("IsOnTrack", true);
    sim.SetBool("BrakeABSactive", false);
    sim.SetFloat("dcABS", 4.0f);
    sim.SetFloat("dcTractionControl", 2.0f);
    sim.SetFloat("dcTractionControl2", 3.0f);
    sim.SetBool("dcHeadlightFlash", false);
    sim.SetFloat("LFtempCM", 80.0f);
    sim.SetFloat("RFtempCM", 81.0f);
    sim.SetFloat("LRtempCM", 82.0f);
    sim.SetFloat("RRtempCM", 83.0f);
    sim.SetFloat("LFpressure", 200.0f);  // kPa
    sim.SetFloat("RFpressure", 201.0f);
    sim.SetFloat("LRpressure", 202.0f);
    sim.SetFloat("RRpressure", 203.0f);
    sim.SetInt("LapCompleted", 4);
    sim.SetFloat("LapCurrentLapTime", 92.5f);
    sim.SetFloat("LapBestLapTime", 138.246f);
    sim.SetFloat("LapLastLapTime", 139.0f);
    sim.SetFloat("LapDeltaToSessionBestLap", -0.432f);
    sim.SetBool("LapDeltaToSessionBestLap_OK", true);
    sim.SetInt("PlayerCarPosition", 6);
    sim.SetInt("SessionNum", 2);
    sim.SetInt("SessionLapsRemain", 21);
    sim.SetInt("PlayerCarIdx", 7);
    sim.Publish();
}

/* Fills the struct with a non-zero pattern so a field the provider forgets to
 * write shows up as garbage instead of passing by accident. TelemetryPump
 * reuses one NormalizedTelemetry and never clears it, so this mirrors reality. */
NormalizedTelemetry PoisonedTelemetry() {
    NormalizedTelemetry t;
    memset(&t, 0xCC, sizeof(t));
    return t;
}

}  // namespace

void setUp(void) {
    g_sim = new FakeSim();
    irsdk_test_fake_mapping = g_sim->base();
}

void tearDown(void) {
    irsdk_test_fake_mapping = nullptr;
    delete g_sim;
    g_sim = nullptr;
}

/* ── IrsdkClient: region decoding ─────────────────────────────────────────── */

static void test_connect_fails_when_sim_not_running(void) {
    irsdk_test_fake_mapping = nullptr;
    IrsdkClient client;
    TEST_ASSERT_FALSE(client.Connect());
    TEST_ASSERT_FALSE(client.IsMapped());
}

static void test_connect_rejects_an_unfilled_header(void) {
    /* The mapping can exist before the sim has written the header into it. */
    g_sim->hdr()->numVars = 0;
    IrsdkClient client;
    TEST_ASSERT_FALSE(client.Connect());
}

static void test_variable_lookup(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, client.Find("RPM"));
    TEST_ASSERT_EQUAL_INT(-1, client.Find("dcThrottleShape"));  // absent on this car
    TEST_ASSERT_EQUAL_INT(-1, client.Find(nullptr));

    TEST_ASSERT_EQUAL_FLOAT(7500.4f, client.GetFloat(client.Find("RPM")));
    TEST_ASSERT_EQUAL_INT(3, client.GetInt(client.Find("Gear")));
    TEST_ASSERT_TRUE(client.GetBool(client.Find("IsOnTrack")));
}

static void test_missing_variable_returns_caller_default(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    TEST_ASSERT_EQUAL_FLOAT(7.5f, client.GetFloat(-1, 7.5f));
    TEST_ASSERT_EQUAL_INT(42, client.GetInt(-1, 42));
    TEST_ASSERT_TRUE(client.GetBool(-1, true));
}

static void test_offset_past_buffer_end_is_rejected(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    int idx = client.Find("BeyondBufferEnd");
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, idx);  // present in the table...
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, client.GetFloat(idx, -1.0f));  // ...but not readable
}

static void test_types_are_converted_for_the_caller(void) {
    /* Whether a car publishes e.g. dcABS as float or int is not the caller's
     * problem, so the getters convert. */
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetDouble("SessionTimeAsDouble", 1234.5);
    TEST_ASSERT_TRUE(client.Update());

    TEST_ASSERT_EQUAL_INT(7500, client.GetInt(client.Find("RPM")));         // float read as int
    TEST_ASSERT_EQUAL_FLOAT(3.0f, client.GetFloat(client.Find("Gear")));    // int read as float
    TEST_ASSERT_EQUAL_FLOAT(1234.5f, client.GetFloat(client.Find("SessionTimeAsDouble")));  // double
    TEST_ASSERT_TRUE(client.GetBool(client.Find("RPM")));                   // non-zero float
}

static void test_update_reports_only_new_frames(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    /* A frozen tick counter means either a paused sim or one that exited and left
     * its mapping behind — there is nothing new either way. */
    TEST_ASSERT_FALSE(client.Update());

    g_sim->Publish();
    TEST_ASSERT_TRUE(client.Update());
}

static void test_update_fails_while_not_in_a_session(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    g_sim->Disconnect();  // menus / garage
    g_sim->Publish();
    TEST_ASSERT_FALSE(client.Update());
    TEST_ASSERT_FALSE(client.IsConnected());
}

static void test_reads_the_buffer_with_the_highest_tick(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());

    WriteNominalFrame(*g_sim);  // buffer 0
    TEST_ASSERT_TRUE(client.Update());
    TEST_ASSERT_EQUAL_INT(3, client.GetInt(client.Find("Gear")));

    /* The sim rotates buffers; the newest one is the one to read, not buffer 0. */
    g_sim->SetInt("Gear", 5, /*buf=*/1);
    g_sim->Publish(/*buf=*/1);
    TEST_ASSERT_TRUE(client.Update());
    TEST_ASSERT_EQUAL_INT(5, client.GetInt(client.Find("Gear")));
}

static void test_session_info_change_is_flagged_once(void) {
    IrsdkClient client;
    TEST_ASSERT_TRUE(client.Connect());
    WriteNominalFrame(*g_sim);
    TEST_ASSERT_TRUE(client.Update());

    TEST_ASSERT_TRUE(client.SessionInfoChanged());
    client.ClearSessionInfoChanged();

    g_sim->Publish();
    TEST_ASSERT_TRUE(client.Update());
    TEST_ASSERT_FALSE(client.SessionInfoChanged());  // YAML did not change

    g_sim->SetSessionInfo("---\nWeekendInfo:\n TrackDisplayName: Monza\n");
    g_sim->Publish();
    TEST_ASSERT_TRUE(client.Update());
    TEST_ASSERT_TRUE(client.SessionInfoChanged());
    TEST_ASSERT_NOT_NULL(strstr(client.SessionInfo().c_str(), "Monza"));
}

/* ── IRacingProvider: the mapping onto NormalizedTelemetry ────────────────── */

static void test_poll_fails_when_sim_not_running(void) {
    irsdk_test_fake_mapping = nullptr;
    IRacingProvider provider;
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_FALSE(provider.Connect());
    TEST_ASSERT_FALSE(provider.Poll(t));
}

static void test_provider_key(void) {
    IRacingProvider provider;
    TEST_ASSERT_EQUAL_STRING("ir", provider.Key());
}

static void test_car_id_is_cleared_when_the_session_yaml_is_empty(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetSessionInfo("");

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_STRING("", t.car_id);
    TEST_ASSERT_EQUAL_STRING("", t.car_model);
}

static void test_provider_name(void) {
    IRacingProvider provider;
    TEST_ASSERT_EQUAL_STRING("iRacing", provider.Name());
}

static void test_powertrain_unit_conversions(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_EQUAL_INT(7500, t.rpm);
    TEST_ASSERT_EQUAL_INT(3, t.gear);        // iRacing already uses -1=R/0=N/1..n
    TEST_ASSERT_EQUAL_FLOAT(180.0f, t.speed);  // 50 m/s -> km/h
    TEST_ASSERT_EQUAL_FLOAT(0.75f, t.throttle);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, t.clutch);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, t.fuel_remaining);
    TEST_ASSERT_EQUAL_FLOAT(88.5f, t.water_temp);
    TEST_ASSERT_EQUAL_FLOAT(104.25f, t.oil_temp);
}

static void test_gear_is_not_shifted(void) {
    /* ACC reports 0=R/1=N and subtracts one; doing the same here would report
     * neutral as reverse. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetInt("Gear", 0);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(0, t.gear);

    g_sim->SetInt("Gear", -1);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(-1, t.gear);
}

static void test_tyre_pressure_is_converted_to_psi(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    // 200 kPa is 29.0 psi; a pass-through would read 200 on the dashboard.
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 29.0076f, t.tyre_pressure[FL]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 29.1526f, t.tyre_pressure[FR]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 29.2977f, t.tyre_pressure[RL]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 29.4427f, t.tyre_pressure[RR]);

    // Temperatures pass through, but the corner order does not: LF/RF/LR/RR -> FL/FR/RL/RR.
    TEST_ASSERT_EQUAL_FLOAT(80.0f, t.tyre_temp[FL]);
    TEST_ASSERT_EQUAL_FLOAT(81.0f, t.tyre_temp[FR]);
    TEST_ASSERT_EQUAL_FLOAT(82.0f, t.tyre_temp[RL]);
    TEST_ASSERT_EQUAL_FLOAT(83.0f, t.tyre_temp[RR]);
}

static void test_lap_times_become_milliseconds(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_EQUAL_INT(92500, t.current_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(138246, t.best_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(139000, t.last_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(-432, t.delta_time_ms);  // deltas keep their sign
    TEST_ASSERT_EQUAL_INT(4, t.current_lap);
    TEST_ASSERT_EQUAL_INT(6, t.position);
}

static void test_predicted_lap_is_best_lap_plus_delta(void) {
    /* The delta is to the session best, so that is the base, not the last lap
     * (139.0 s here, which would give 138568). */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(138246 - 432, t.predicted_lap_time_ms);
}

static void test_predicted_lap_is_zero_while_the_delta_is_invalid(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetBool("LapDeltaToSessionBestLap_OK", false);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(0, t.predicted_lap_time_ms);
}

static void test_unset_lap_times_report_zero(void) {
    /* iRacing publishes -1 until a lap is on the board; forwarding that would
     * render as a huge time after the unsigned cast in the packer. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetFloat("LapBestLapTime", -1.0f);
    g_sim->SetFloat("LapLastLapTime", -1.0f);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_EQUAL_INT(0, t.best_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(0, t.last_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(0, t.predicted_lap_time_ms);  // a valid delta alone is not enough
}

static void test_electronics_flags(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetInt("EngineWarnings", irsdk_pitSpeedLimiter | irsdk_waterTempWarning);
    g_sim->SetBool("BrakeABSactive", true);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_TRUE(t.pit_limiter);
    TEST_ASSERT_TRUE(t.abs_working);
    TEST_ASSERT_TRUE(t.ignition);  // on track, engine not stalled
    TEST_ASSERT_EQUAL_INT(4, t.abs_level);
    TEST_ASSERT_EQUAL_INT(2, t.tc_level);
    TEST_ASSERT_EQUAL_INT(3, t.tc_cut);
    TEST_ASSERT_FALSE(t.flashing_headlights);
    TEST_ASSERT_EQUAL_INT(0, t.engine_map);  // no engine-map variable on this car
}

static void test_headlight_flash_is_read(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetBool("dcHeadlightFlash", true);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_TRUE(t.flashing_headlights);
    TEST_ASSERT_FALSE(t.headlights_on);  // a flash is its own flag
}

/* Many cars have no TC cut control, and some no flash. Their values must read
 * as 0 and off, not as whatever the reused struct held: the buffer still holds
 * a 4 and a true, which only a lookup by the hidden names would find. */
static void test_car_without_tc_cut_or_flash_reports_zero(void) {
    g_sim->HideVar("dcTractionControl2");
    g_sim->HideVar("dcHeadlightFlash");
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetFloat("dcTractionControl2", 4.0f);
    g_sim->SetBool("dcHeadlightFlash", true);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(0, t.tc_cut);
    TEST_ASSERT_FALSE(t.flashing_headlights);
    TEST_ASSERT_EQUAL_INT(2, t.tc_level);  // the rest of the car is unaffected
}

static void test_stalled_engine_clears_ignition(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);
    g_sim->SetInt("EngineWarnings", irsdk_engineStalled);
    g_sim->Publish();

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FALSE(t.ignition);
}

static void test_fields_iracing_does_not_publish_are_written_anyway(void) {
    /* `out` is reused across polls and never cleared, so anything the provider
     * leaves alone travels down the wire as whatever was already in memory. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    /* Flag bits 1, 4 and 5: no iRacing variable, always 0. */
    TEST_ASSERT_FALSE(t.headlights_on);
    TEST_ASSERT_FALSE(t.starter_engaged);
    TEST_ASSERT_FALSE(t.tc_working);
    /* The rest go out as the wire's "no value", which the dash shows as -- or -:--.--- */
    TEST_ASSERT_EQUAL_INT(TYRE_UNKNOWN, t.tyre_compound);
    TEST_ASSERT_EQUAL_INT(TELEM_TIME_NONE, t.current_sector_time_ms);
    TEST_ASSERT_EQUAL_INT(TELEM_TIME_NONE, t.last_sector_time_ms);
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(isnan(t.brake_temp[i]));
    }
}

static void test_session_identity_comes_from_the_yaml(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    // 24-byte field, so the name is truncated but stays terminated.
    TEST_ASSERT_EQUAL_STRING("Circuit de Spa-Francorc", t.track_name);
    // The car is found by PlayerCarIdx, not by position in the Drivers list.
    TEST_ASSERT_EQUAL_STRING("Mercedes-AMG GT3 2020", t.car_model);
    // car_id is the CarPath of that same entry, written rather than left poisoned.
    TEST_ASSERT_EQUAL_STRING("mercedesamgevogt3", t.car_id);
    TEST_ASSERT_TRUE(strcmp(t.car_id, t.car_model) != 0);
    TEST_ASSERT_EQUAL_INT(SESSION_RACE, t.session_type);  // SessionNum 2
    TEST_ASSERT_EQUAL_INT(25, t.total_laps);
    TEST_ASSERT_EQUAL_INT(2, t.total_cars);  // three Drivers entries, minus the pace car
}

static void test_session_type_follows_the_session_number(void) {
    /* A weekend moves practice -> qualify -> race by bumping SessionNum, often
     * without rewriting the YAML. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(SESSION_RACE, t.session_type);

    g_sim->SetInt("SessionNum", 0);
    /* A timed session: iRacing reports "unlimited" laps in both the YAML and
     * SessionLapsRemain. 32767 must not reach the dashboard as a lap count. */
    g_sim->SetInt("SessionLapsRemain", IRSDK_UNLIMITED_LAPS);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(SESSION_PRACTICE, t.session_type);
    TEST_ASSERT_EQUAL_INT(0, t.total_laps);
}

static void test_fuel_per_lap_is_derived_across_laps(void) {
    /* iRacing has no fuel-per-lap variable; it comes from watching the tank
     * across a completed lap. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, t.fuel_per_lap);  // nothing to measure yet
    TEST_ASSERT_EQUAL_FLOAT(0.0f, t.laps_remaining_on_fuel);

    g_sim->SetInt("LapCompleted", 5);
    g_sim->SetFloat("FuelLevel", 47.5f);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, t.fuel_per_lap);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 19.0f, t.laps_remaining_on_fuel);
}

static void test_refuelling_does_not_poison_fuel_per_lap(void) {
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    g_sim->SetInt("LapCompleted", 5);
    g_sim->SetFloat("FuelLevel", 47.5f);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, t.fuel_per_lap);

    // Pitted: the tank went up over the lap, which is not a consumption sample.
    g_sim->SetInt("LapCompleted", 6);
    g_sim->SetFloat("FuelLevel", 90.0f);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, t.fuel_per_lap);
}

/* One frame of a fuel sequence: what the sim publishes, and the stint it means. */
struct FuelStep {
    int session_num;
    float level;
    float used;
};

static void test_fuel_used_follows_the_stint(void) {
    /* iRacing only has the level: the stint is every drop of it since the last
     * refuel or session change (the fuel_used contract, providers/README.md). */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    const FuelStep steps[] = {
        {2, 50.0f, 0.0f},   // the stint starts
        {2, 48.5f, 1.5f},   // draining
        {2, 46.0f, 4.0f},   //
        {2, 46.0f, 4.0f},   // stopped, no fuel: holds
        {2, 46.05f, 4.0f},  // a rise within the noise: still holds
        {2, 60.0f, 0.0f},   // refuel
        {2, 75.0f, 0.0f},   // still filling
        {2, 73.0f, 2.0f},   // draining again
        {0, 73.0f, 0.0f},   // the next session
        {0, 72.0f, 1.0f},   //
    };
    NormalizedTelemetry t = PoisonedTelemetry();
    for (const FuelStep& s : steps) {
        g_sim->SetInt("SessionNum", s.session_num);
        g_sim->SetFloat("FuelLevel", s.level);
        g_sim->Publish();
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_FLOAT_WITHIN(0.001f, s.used, t.fuel_used);
    }
}

/* kSessionInfo with a WeekendInfo SubSessionID, as a hosted or official session has. */
static std::string SessionInfoWithSubSession(int id) {
    std::string yaml(kSessionInfo);
    const std::string anchor = "WeekendInfo:\n";
    yaml.insert(yaml.find(anchor) + anchor.size(), " SubSessionID: " + std::to_string(id) + "\n");
    return yaml;
}

static void test_fuel_used_resets_on_a_new_subsession(void) {
    /* Two servers' races can share SessionNum 2: only SubSessionID tells them
     * apart, and the new car's lower tank is not fuel this stint used. */
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    g_sim->SetSessionInfo(SessionInfoWithSubSession(1000).c_str());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.fuel_used);

    g_sim->SetFloat("FuelLevel", 45.0f);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, t.fuel_used);

    g_sim->SetSessionInfo(SessionInfoWithSubSession(2000).c_str());
    g_sim->SetFloat("FuelLevel", 40.0f);
    g_sim->Publish();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, t.fuel_used);
}

static void test_fuel_used_is_no_value_without_fuel_level(void) {
    g_sim->HideVar("FuelLevel");
    IRacingProvider provider;
    TEST_ASSERT_TRUE(provider.Connect());
    WriteNominalFrame(*g_sim);

    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_TRUE(isnan(t.fuel_used));
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_connect_fails_when_sim_not_running);
    RUN_TEST(test_connect_rejects_an_unfilled_header);
    RUN_TEST(test_variable_lookup);
    RUN_TEST(test_missing_variable_returns_caller_default);
    RUN_TEST(test_offset_past_buffer_end_is_rejected);
    RUN_TEST(test_types_are_converted_for_the_caller);
    RUN_TEST(test_update_reports_only_new_frames);
    RUN_TEST(test_update_fails_while_not_in_a_session);
    RUN_TEST(test_reads_the_buffer_with_the_highest_tick);
    RUN_TEST(test_session_info_change_is_flagged_once);

    RUN_TEST(test_poll_fails_when_sim_not_running);
    RUN_TEST(test_provider_name);
    RUN_TEST(test_provider_key);
    RUN_TEST(test_car_id_is_cleared_when_the_session_yaml_is_empty);
    RUN_TEST(test_powertrain_unit_conversions);
    RUN_TEST(test_gear_is_not_shifted);
    RUN_TEST(test_tyre_pressure_is_converted_to_psi);
    RUN_TEST(test_lap_times_become_milliseconds);
    RUN_TEST(test_predicted_lap_is_best_lap_plus_delta);
    RUN_TEST(test_predicted_lap_is_zero_while_the_delta_is_invalid);
    RUN_TEST(test_unset_lap_times_report_zero);
    RUN_TEST(test_electronics_flags);
    RUN_TEST(test_headlight_flash_is_read);
    RUN_TEST(test_car_without_tc_cut_or_flash_reports_zero);
    RUN_TEST(test_stalled_engine_clears_ignition);
    RUN_TEST(test_fields_iracing_does_not_publish_are_written_anyway);
    RUN_TEST(test_session_identity_comes_from_the_yaml);
    RUN_TEST(test_session_type_follows_the_session_number);
    RUN_TEST(test_fuel_per_lap_is_derived_across_laps);
    RUN_TEST(test_refuelling_does_not_poison_fuel_per_lap);
    RUN_TEST(test_fuel_used_follows_the_stint);
    RUN_TEST(test_fuel_used_resets_on_a_new_subsession);
    RUN_TEST(test_fuel_used_is_no_value_without_fuel_level);

    return UNITY_END();
}
