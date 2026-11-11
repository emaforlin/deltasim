/**
 * Host tests for the ACC provider, run against structs the test owns instead of
 * the game's shared memory.
 *
 * ACC publishes three fixed blocks (physics, graphics, static), each mapped by
 * name. tests/stubs/windows.h hands each name the struct registered for it in
 * winstub_named_mappings, so ACCProvider::Poll runs unchanged on any host.
 *
 * Fields are set by name, never by byte offset: wchar_t is 4 bytes on Linux and
 * 2 on Windows, so these structs do not have the game's layout here.
 */

#include <string.h>
#include <unity.h>
#include <wchar.h>

#include "acc_provider.h"
#include "acc_shmem.h"

extern "C" {
/** The single-region mapping the windows.h stub falls back to. ACC never uses it. */
void* irsdk_test_fake_mapping = nullptr;
}

namespace {

struct FakeAcc {
    SPageFilePhysics physics;
    SPageFileGraphic graphics;
    SPageFileStatic statics;
};

FakeAcc* g_acc = nullptr;

void MapBlocks(bool physics, bool graphics, bool statics) {
    winstub_named_mappings[0] = {ACC_PHYSICS, physics ? &g_acc->physics : nullptr};
    winstub_named_mappings[1] = {ACC_GRAPHICS, graphics ? &g_acc->graphics : nullptr};
    winstub_named_mappings[2] = {ACC_STATIC, statics ? &g_acc->statics : nullptr};
}

void UnmapBlocks() {
    for (WinStubMapping& m : winstub_named_mappings) {
        m = {};
    }
}

/* A car on track, each field the provider reads set to a value of its own, so a
 * field read from the wrong member shows up as another field's number. */
void WriteNominalFrame(FakeAcc& acc) {
    SPageFilePhysics& p = acc.physics;
    p.rpm = 7500;
    p.gear = 4;  // ACC: 0=R, 1=N, 2=1st, so 3rd
    p.speedKmh = 180.0f;
    p.gas = 0.75f;
    p.brake = 0.25f;
    p.clutch = 0.5f;
    p.fuel = 50.0f;
    p.waterTemp = 88.5f;
    p.ignitionOn = 1;
    p.starterEngineOn = 0;
    p.pitLimiterOn = 1;
    p.abs = 0.4f;
    p.tc = 0.0f;
    const float brake_temp[4] = {410.0f, 420.0f, 330.0f, 340.0f};
    const float pressure[4] = {27.1f, 27.2f, 27.3f, 27.4f};
    const float core_temp[4] = {80.0f, 81.0f, 82.0f, 83.0f};
    for (int i = 0; i < 4; i++) {
        p.brakeTemp[i] = brake_temp[i];
        p.wheelPressure[i] = pressure[i];
        p.tyreCoreTemperature[i] = core_temp[i];
    }

    SPageFileGraphic& g = acc.graphics;
    g.status = ACC_LIVE;
    g.session = ACC_RACE;
    g.completedLaps = 4;
    g.position = 6;
    g.iCurrentTime = 92500;
    g.iLastTime = 139000;
    g.iBestTime = 138246;
    g.iEstimatedLapTime = 138100;
    g.iSplitTime = 31000;
    g.lastSectorTime = 30500;
    g.numberOfLaps = 0;
    g.activeCars = 22;
    g.TC = 4;
    g.TCCUT = 2;
    g.EngineMap = 1;
    g.ABS = 3;
    g.fuelXLap = 2.8f;
    g.fuelEstimatedLaps = 17.5f;
    g.flashingLights = 0;
    g.lightsStage = 0;
    g.iDeltaLapTime = 432;
    g.isDeltaPositive = 0;
    wcscpy(g.tyreCompound, L"dry_compound");

    SPageFileStatic& s = acc.statics;
    s.numCars = 24;
    wcscpy(s.track, L"spa");
    wcscpy(s.carModel, L"mercedes_amg_gt3_evo");
}

/* `out` is reused across polls and never cleared, so a field the provider does
 * not write keeps whatever was there: 0xCC everywhere makes that visible. */
NormalizedTelemetry PoisonedTelemetry() {
    NormalizedTelemetry t;
    memset(&t, 0xCC, sizeof(t));
    return t;
}

/* Connect, then poll one nominal frame into a poisoned struct. */
NormalizedTelemetry PollNominal(ACCProvider& provider) {
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    return t;
}

}  // namespace

void setUp(void) {
    g_acc = new FakeAcc();  // value-initialised: every field 0
    MapBlocks(true, true, true);
}

void tearDown(void) {
    UnmapBlocks();
    delete g_acc;
    g_acc = nullptr;
}

/* ── Connection ──────────────────────────────────────────────────────────── */

static void test_connect_fails_when_acc_not_running(void) {
    UnmapBlocks();
    ACCProvider provider;
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_FALSE(provider.Connect());
    TEST_ASSERT_FALSE(provider.Poll(t));
}

static void test_connect_needs_all_three_blocks(void) {
    MapBlocks(true, true, false);
    ACCProvider provider;
    TEST_ASSERT_FALSE(provider.Connect());
}

static void test_provider_name_and_key(void) {
    ACCProvider provider;
    TEST_ASSERT_EQUAL_STRING("ACC", provider.Name());
    TEST_ASSERT_EQUAL_STRING("acc", provider.Key());
}

/* ── Fields copied as ACC publishes them ─────────────────────────────────── */

static void test_powertrain_is_copied(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_INT(7500, t.rpm);
    TEST_ASSERT_EQUAL_FLOAT(180.0f, t.speed);
    TEST_ASSERT_EQUAL_FLOAT(0.75f, t.throttle);
    TEST_ASSERT_EQUAL_FLOAT(0.25f, t.brake);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, t.clutch);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, t.fuel_remaining);
    TEST_ASSERT_EQUAL_FLOAT(2.8f, t.fuel_per_lap);
    TEST_ASSERT_EQUAL_FLOAT(17.5f, t.laps_remaining_on_fuel);
    TEST_ASSERT_EQUAL_FLOAT(88.5f, t.water_temp);
}

static void test_gear_is_shifted_to_the_contract(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    const int acc_gear[3] = {0, 1, 2};
    const int contract_gear[3] = {-1, 0, 1};  // R, N, 1st
    for (int i = 0; i < 3; i++) {
        g_acc->physics.gear = acc_gear[i];
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(contract_gear[i], t.gear);
    }
}

static void test_session_identity_strings_are_converted(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_STRING("spa", t.track_name);
    TEST_ASSERT_EQUAL_STRING("mercedes_amg_gt3_evo", t.car_model);
    TEST_ASSERT_EQUAL_STRING("mercedes_amg_gt3_evo", t.car_id);
}

static void test_electronics_are_copied(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_TRUE(t.ignition);
    TEST_ASSERT_FALSE(t.starter_engaged);
    TEST_ASSERT_TRUE(t.pit_limiter);
    TEST_ASSERT_TRUE(t.abs_working);  // abs > 0: intervening this instant
    TEST_ASSERT_FALSE(t.tc_working);
    TEST_ASSERT_FALSE(t.flashing_headlights);
    TEST_ASSERT_EQUAL_INT(3, t.abs_level);
    TEST_ASSERT_EQUAL_INT(4, t.tc_level);
    TEST_ASSERT_EQUAL_INT(2, t.tc_cut);
    TEST_ASSERT_EQUAL_INT(1, t.engine_map);
    TEST_ASSERT_EQUAL_FLOAT(410.0f, t.brake_temp[FL]);
    TEST_ASSERT_EQUAL_FLOAT(420.0f, t.brake_temp[FR]);
    TEST_ASSERT_EQUAL_FLOAT(330.0f, t.brake_temp[RL]);
    TEST_ASSERT_EQUAL_FLOAT(340.0f, t.brake_temp[RR]);
}

static void test_tyres_are_copied(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_FLOAT(27.1f, t.tyre_pressure[FL]);
    TEST_ASSERT_EQUAL_FLOAT(27.4f, t.tyre_pressure[RR]);
    TEST_ASSERT_EQUAL_FLOAT(80.0f, t.tyre_temp[FL]);
    TEST_ASSERT_EQUAL_FLOAT(83.0f, t.tyre_temp[RR]);
}

/* Raw here: the packer turns a time ACC does not have into TELEM_TIME_NONE. */
static void test_lap_times_are_copied_raw(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_INT(92500, t.current_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(138246, t.best_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(139000, t.last_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(138100, t.predicted_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(31000, t.current_sector_time_ms);
    TEST_ASSERT_EQUAL_INT(30500, t.last_sector_time_ms);
    TEST_ASSERT_EQUAL_INT(4, t.current_lap);
    TEST_ASSERT_EQUAL_INT(6, t.position);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_connect_fails_when_acc_not_running);
    RUN_TEST(test_connect_needs_all_three_blocks);
    RUN_TEST(test_provider_name_and_key);

    RUN_TEST(test_powertrain_is_copied);
    RUN_TEST(test_gear_is_shifted_to_the_contract);
    RUN_TEST(test_session_identity_strings_are_converted);
    RUN_TEST(test_electronics_are_copied);
    RUN_TEST(test_tyres_are_copied);
    RUN_TEST(test_lap_times_are_copied_raw);

    return UNITY_END();
}
