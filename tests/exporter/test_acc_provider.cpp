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

#include <math.h>
#include <string.h>
#include <unity.h>
#include <wchar.h>

#include <cstdint>

#include "acc_provider.h"
#include "acc_shmem.h"
#include "io/packer/telemetry_packer.h"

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

/* car_model is 24 bytes. A longer id used to arrive empty; now it is cut to the
 * 23 characters that fit, and car_id (64 bytes) keeps all of it. */
static void test_long_car_model_is_truncated_not_emptied(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    wcscpy(g_acc->statics.carModel, L"lamborghini_huracan_gt3_evo2");
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_EQUAL_STRING("lamborghini_huracan_gt3", t.car_model);
    TEST_ASSERT_EQUAL_STRING("lamborghini_huracan_gt3_evo2", t.car_id);
}

/* Every one of the track's 33 characters set, with no NUL: read up to the
 * array's end, never past it. */
static void test_unterminated_track_is_read_within_its_array(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    for (wchar_t& c : g_acc->statics.track) {
        c = L'x';
    }
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_STRING("xxxxxxxxxxxxxxxxxxxxxxx", t.track_name);  // 23 of the 33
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

/* ── Mappings (#113) ─────────────────────────────────────────────────────── */

/* Before a lap exists ACC reports a time far longer than any lap. The provider
 * passes it on; what reaches the wire is TELEM_TIME_NONE. */
static void test_pre_first_lap_times_go_out_as_no_value(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    const int no_lap[2] = {INT32_MAX, -1};
    for (int v : no_lap) {
        g_acc->graphics.iLastTime = v;
        g_acc->graphics.iBestTime = v;
        g_acc->graphics.iEstimatedLapTime = v;
        TEST_ASSERT_TRUE(provider.Poll(t));

        const telemetry_session_t ses = CurateSession(t);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.last_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.best_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.predicted_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(92500, ses.current_lap_time_ms);  // the lap under way is still a time
    }
}

/* headlights_on used to be left unwritten, so its flag bit went out as
 * whatever the struct held: the poison here. */
static void test_headlights_follow_the_lights_stage(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());

    const int stage[3] = {0, 1, 2};
    const bool on[3] = {false, true, true};
    for (int i = 0; i < 3; i++) {
        g_acc->graphics.lightsStage = stage[i];
        NormalizedTelemetry t = PoisonedTelemetry();
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL(on[i], t.headlights_on);
        TEST_ASSERT_EQUAL_UINT8(on[i] ? TELEM_FLAG_HEADLIGHTS : 0, CurateElectronics(t).flags & TELEM_FLAG_HEADLIGHTS);
    }
}

/* ACC's shared memory has no oil temperature: no value, never a made-up 999. */
static void test_oil_temp_is_no_value(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);
    TEST_ASSERT_TRUE(isnan(t.oil_temp));
}

/* numberOfLaps is "not used" by ACC: whatever it holds is not a lap count. */
static void test_total_laps_is_no_value(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    g_acc->graphics.numberOfLaps = 30;
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(TELEM_COUNT_NONE, t.total_laps);
}

/* ACC's own delta, with its sign in a separate flag: the magnitude is taken
 * whatever sign iDeltaLapTime itself carries. */
static void test_delta_is_signed_by_is_delta_positive(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    struct Case {
        int raw;
        int positive;
        int expected;
    };
    const Case cases[] = {{432, 1, 432}, {432, 0, -432}, {-432, 0, -432}, {-432, 1, 432}, {0, 0, 0}};
    for (const Case& c : cases) {
        g_acc->graphics.iDeltaLapTime = c.raw;
        g_acc->graphics.isDeltaPositive = c.positive;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(c.expected, t.delta_time_ms);
    }
}

/* INT32_MIN has no int magnitude (abs() of it is undefined, and in practice
 * stays negative). It is taken as INT32_MAX, so the sign still follows the
 * flag; the packer then clamps the delta to the wire's int16. */
static void test_delta_of_int_min_keeps_the_flag_sign(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    g_acc->graphics.iDeltaLapTime = INT32_MIN;

    g_acc->graphics.isDeltaPositive = 1;
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(INT32_MAX, t.delta_time_ms);
    TEST_ASSERT_EQUAL_INT16(32767, CurateSession(t).delta_time_ms);

    g_acc->graphics.isDeltaPositive = 0;
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(-INT32_MAX, t.delta_time_ms);
    TEST_ASSERT_EQUAL_INT16(-32768, CurateSession(t).delta_time_ms);
}

/* The contract is grid size; activeCars counts only the cars on track. */
static void test_total_cars_is_the_grid_size(void) {
    ACCProvider provider;
    const NormalizedTelemetry t = PollNominal(provider);
    TEST_ASSERT_EQUAL_INT(24, t.total_cars);  // numCars, not activeCars (22)
}

static void test_session_type_is_mapped_onto_the_contract(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    struct Case {
        ACC_SESSION_TYPE acc;
        session_type_t expected;
    };
    const Case cases[] = {
        {ACC_UNKNOWN, SESSION_UNKNOWN},   {ACC_PRACTICE, SESSION_PRACTICE},
        {ACC_QUALIFY, SESSION_QUALIFY},   {ACC_RACE, SESSION_RACE},
        {ACC_HOTLAP, SESSION_HOTLAP},     {ACC_TIMEATTACK, SESSION_UNKNOWN},
        {ACC_DRIFT, SESSION_UNKNOWN},     {ACC_DRAG, SESSION_UNKNOWN},
        {ACC_HOTSTINT, SESSION_UNKNOWN},  {ACC_HOTSTINT_SUPERPOLE, SESSION_QUALIFY},
        {static_cast<ACC_SESSION_TYPE>(42), SESSION_UNKNOWN},
    };
    for (const Case& c : cases) {
        g_acc->graphics.session = c.acc;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(c.expected, t.session_type);
    }
}

static void test_tyre_compound_comes_from_its_name(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    struct Case {
        const wchar_t* name;
        tyre_compound_t expected;
    };
    const Case cases[] = {
        {L"wet_compound", TYRE_WET}, {L"dry_compound", TYRE_SLICKS}, {L"WET", TYRE_WET},
        {L"inter", TYRE_UNKNOWN},    {L"", TYRE_UNKNOWN},
    };
    for (const Case& c : cases) {
        wcscpy(g_acc->graphics.tyreCompound, c.name);
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(c.expected, t.tyre_compound);
    }
}

/* Nothing guarantees ACC terminated the string. Every one of its 33 characters
 * set, with no NUL, must still map without reading past it. */
static void test_unterminated_tyre_compound_is_unknown(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    for (wchar_t& c : g_acc->graphics.tyreCompound) {
        c = L'x';
    }
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(TYRE_UNKNOWN, t.tyre_compound);
}

/* ── fuel_used: derived from the fuel level, not copied from usedFuel ────── */

/* One frame of a fuel sequence: what ACC publishes, and the stint it means. */
struct FuelStep {
    int session_index;
    float level;
    float used;
};

/* Polls each step into one struct, as TelemetryPump does. */
static void PollFuelSteps(ACCProvider& provider, const FuelStep* steps, size_t count) {
    NormalizedTelemetry t = PoisonedTelemetry();
    for (size_t i = 0; i < count; i++) {
        g_acc->graphics.sessionIndex = steps[i].session_index;
        g_acc->physics.fuel = steps[i].level;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_FLOAT_WITHIN(0.001f, steps[i].used, t.fuel_used);
    }
}

static void test_fuel_used_follows_the_stint(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    g_acc->graphics.usedFuel = 99.0f;  // never read: a value of its own shows it if it were
    TEST_ASSERT_TRUE(provider.Connect());

    const FuelStep steps[] = {
        {0, 50.0f, 0.0f},   // the stint starts
        {0, 48.0f, 2.0f},   // draining
        {0, 48.0f, 2.0f},   // stopped, no fuel: holds
        {0, 48.04f, 2.0f},  // a rise within the noise: still holds
        {0, 48.08f, 2.0f},  //
        {0, 48.16f, 0.0f},  // ACC refuels a little each frame: past the threshold, a refuel
        {0, 48.24f, 0.0f},  // still filling
        {0, 70.0f, 0.0f},   //
        {0, 69.0f, 1.0f},   // draining again
        {1, 69.0f, 0.0f},   // the next session
        {1, 68.5f, 0.5f},   //
    };
    PollFuelSteps(provider, steps, sizeof(steps) / sizeof(steps[0]));
}

/* Leaving to the menus ends the session: no stint until a car is live again,
 * whatever the next session's index. */
static void test_fuel_used_restarts_after_the_menus(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    const FuelStep before[] = {{0, 50.0f, 0.0f}, {0, 45.0f, 5.0f}};
    PollFuelSteps(provider, before, 2);

    g_acc->graphics.status = ACC_OFF;
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_TRUE(isnan(t.fuel_used));

    g_acc->graphics.status = ACC_LIVE;
    const FuelStep after[] = {{0, 40.0f, 0.0f}, {0, 39.0f, 1.0f}};
    PollFuelSteps(provider, after, 2);
}

/* A replay shows the replayed car's fuel: the live stint holds through it. */
static void test_fuel_used_holds_through_a_replay(void) {
    ACCProvider provider;
    WriteNominalFrame(*g_acc);
    TEST_ASSERT_TRUE(provider.Connect());
    const FuelStep live[] = {{0, 50.0f, 0.0f}, {0, 45.0f, 5.0f}};
    PollFuelSteps(provider, live, 2);

    g_acc->graphics.status = ACC_REPLAY;
    const FuelStep replay[] = {{0, 60.0f, 5.0f}, {0, 30.0f, 5.0f}};
    PollFuelSteps(provider, replay, 2);

    g_acc->graphics.status = ACC_LIVE;
    const FuelStep back[] = {{0, 45.0f, 5.0f}, {0, 44.0f, 6.0f}};
    PollFuelSteps(provider, back, 2);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_connect_fails_when_acc_not_running);
    RUN_TEST(test_connect_needs_all_three_blocks);
    RUN_TEST(test_provider_name_and_key);

    RUN_TEST(test_powertrain_is_copied);
    RUN_TEST(test_gear_is_shifted_to_the_contract);
    RUN_TEST(test_session_identity_strings_are_converted);
    RUN_TEST(test_long_car_model_is_truncated_not_emptied);
    RUN_TEST(test_unterminated_track_is_read_within_its_array);
    RUN_TEST(test_electronics_are_copied);
    RUN_TEST(test_tyres_are_copied);
    RUN_TEST(test_lap_times_are_copied_raw);

    RUN_TEST(test_pre_first_lap_times_go_out_as_no_value);
    RUN_TEST(test_headlights_follow_the_lights_stage);
    RUN_TEST(test_oil_temp_is_no_value);
    RUN_TEST(test_total_laps_is_no_value);
    RUN_TEST(test_delta_is_signed_by_is_delta_positive);
    RUN_TEST(test_delta_of_int_min_keeps_the_flag_sign);
    RUN_TEST(test_total_cars_is_the_grid_size);
    RUN_TEST(test_session_type_is_mapped_onto_the_contract);
    RUN_TEST(test_tyre_compound_comes_from_its_name);
    RUN_TEST(test_unterminated_tyre_compound_is_unknown);

    RUN_TEST(test_fuel_used_follows_the_stint);
    RUN_TEST(test_fuel_used_restarts_after_the_menus);
    RUN_TEST(test_fuel_used_holds_through_a_replay);

    return UNITY_END();
}
