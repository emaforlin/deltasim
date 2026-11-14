/**
 * Host tests for the Assetto Corsa (AC1) provider, run against structs the test
 * owns instead of the game's shared memory.
 *
 * AC1 publishes three fixed blocks under ACC's names (physics, graphics,
 * static). tests/stubs/windows.h hands each name the struct registered for it in
 * winstub_named_mappings, so AC1Provider::Poll runs unchanged on any host.
 *
 * Fields are set by name, never by byte offset: wchar_t is 4 bytes on Linux and
 * 2 on Windows, so the graphics and static structs do not have the game's
 * layout here (ac1_shmem.h checks that layout on Windows builds).
 */

#include <math.h>
#include <string.h>
#include <unity.h>
#include <wchar.h>

#include <cstdint>

#include "ac1_provider.h"
#include "ac1_shmem.h"
#include "io/packer/telemetry_packer.h"

extern "C" {
/** The single-region mapping the windows.h stub falls back to. AC1 never uses it. */
void* irsdk_test_fake_mapping = nullptr;
}

namespace {

struct FakeAc1 {
    ac1::SPageFilePhysics physics;
    ac1::SPageFileGraphic graphics;
    ac1::SPageFileStatic statics;
};

FakeAc1* g_ac1 = nullptr;

void MapBlocks(bool physics, bool graphics, bool statics) {
    winstub_named_mappings[0] = {AC1_PHYSICS, physics ? &g_ac1->physics : nullptr};
    winstub_named_mappings[1] = {AC1_GRAPHICS, graphics ? &g_ac1->graphics : nullptr};
    winstub_named_mappings[2] = {AC1_STATIC, statics ? &g_ac1->statics : nullptr};
}

void UnmapBlocks() {
    for (WinStubMapping& m : winstub_named_mappings) {
        m = {};
    }
}

/* A car on track, each field the provider reads set to a value of its own, so a
 * field read from the wrong member shows up as another field's number. */
void WriteNominalFrame(FakeAc1& ac1) {
    ac1::SPageFilePhysics& p = ac1.physics;
    p.rpms = 7200;
    p.gear = 4;  // 0=R, 1=N, 2=1st, so 3rd
    p.speedKmh = 165.0f;
    p.gas = 0.7f;
    p.brake = 0.2f;
    p.clutch = 0.4f;
    p.fuel = 42.0f;
    p.pitLimiterOn = 1;
    p.abs = 0.3f;
    p.tc = 0.0f;
    const float brake_temp[4] = {510.0f, 520.0f, 430.0f, 440.0f};
    const float pressure[4] = {26.1f, 26.2f, 26.3f, 26.4f};
    const float core_temp[4] = {78.0f, 79.0f, 76.0f, 77.0f};
    for (int i = 0; i < 4; i++) {
        p.brakeTemp[i] = brake_temp[i];
        p.wheelsPressure[i] = pressure[i];
        p.tyreCoreTemperature[i] = core_temp[i];
    }

    ac1::SPageFileGraphic& g = ac1.graphics;
    g.status = ac1::AC_LIVE;
    g.session = ac1::AC_RACE;
    g.completedLaps = 3;
    g.position = 5;
    g.iCurrentTime = 61500;
    g.iLastTime = 121000;
    g.iBestTime = 120400;
    g.sessionTimeLeft = 900000.0f;  // ACC's iSplitTime slot: never a sector time
    g.lastSectorTime = 40100;
    g.numberOfLaps = 12;
    wcscpy(g.tyreCompound, L"Semislicks (SM)");

    ac1::SPageFileStatic& s = ac1.statics;
    s.numCars = 18;
    wcscpy(s.track, L"ks_nordschleife");
    wcscpy(s.carModel, L"ks_ferrari_488_gt3");
}

/* `out` is reused across polls and never cleared, so a field the provider does
 * not write keeps whatever was there: 0xCC everywhere makes that visible. */
NormalizedTelemetry PoisonedTelemetry() {
    NormalizedTelemetry t;
    memset(&t, 0xCC, sizeof(t));
    return t;
}

/* Connect, then poll one nominal frame into a poisoned struct. */
NormalizedTelemetry PollNominal(AC1Provider& provider) {
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    return t;
}

}  // namespace

void setUp(void) {
    g_ac1 = new FakeAc1();  // value-initialised: every field 0
    MapBlocks(true, true, true);
}

void tearDown(void) {
    UnmapBlocks();
    delete g_ac1;
    g_ac1 = nullptr;
}

/* ── Connection ──────────────────────────────────────────────────────────── */

static void test_connect_fails_when_ac1_not_running(void) {
    UnmapBlocks();
    AC1Provider provider;
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_FALSE(provider.Connect());
    TEST_ASSERT_FALSE(provider.Poll(t));
}

static void test_connect_needs_all_three_blocks(void) {
    MapBlocks(true, false, true);
    AC1Provider provider;
    TEST_ASSERT_FALSE(provider.Connect());
}

static void test_provider_name_and_key(void) {
    AC1Provider provider;
    TEST_ASSERT_EQUAL_STRING("Assetto Corsa", provider.Name());
    TEST_ASSERT_EQUAL_STRING("ac1", provider.Key());
}

/* ── Fields copied as AC1 publishes them ─────────────────────────────────── */

static void test_powertrain_is_copied(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_INT(7200, t.rpm);
    TEST_ASSERT_EQUAL_FLOAT(165.0f, t.speed);
    TEST_ASSERT_EQUAL_FLOAT(0.7f, t.throttle);
    TEST_ASSERT_EQUAL_FLOAT(0.2f, t.brake);
    TEST_ASSERT_EQUAL_FLOAT(0.4f, t.clutch);
    TEST_ASSERT_EQUAL_FLOAT(42.0f, t.fuel_remaining);
}

static void test_gear_is_shifted_to_the_contract(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    const int ac1_gear[4] = {0, 1, 2, 7};
    const int contract_gear[4] = {-1, 0, 1, 6};  // R, N, 1st, 6th
    for (int i = 0; i < 4; i++) {
        g_ac1->physics.gear = ac1_gear[i];
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(contract_gear[i], t.gear);
    }
}

static void test_session_identity_strings_are_converted(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_STRING("ks_nordschleife", t.track_name);
    TEST_ASSERT_EQUAL_STRING("ks_ferrari_488_gt3", t.car_model);
    TEST_ASSERT_EQUAL_STRING("ks_ferrari_488_gt3", t.car_id);
}

/* Many AC1 car ids are folder names longer than the 24-byte car_model: cut to
 * the 23 characters that fit, while car_id (the car_skins key) keeps all 25. */
static void test_long_car_model_is_truncated_not_emptied(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    wcscpy(g_ac1->statics.carModel, L"ks_porsche_911_gt3_r_2016");
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));

    TEST_ASSERT_EQUAL_STRING("ks_porsche_911_gt3_r_20", t.car_model);
    TEST_ASSERT_EQUAL_STRING("ks_porsche_911_gt3_r_2016", t.car_id);
    TEST_ASSERT_EQUAL_STRING("ks_porsche_911_gt3_r_20", CurateSessionId(t).car_model);
}

static void test_electronics_are_copied(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_TRUE(t.pit_limiter);
    TEST_ASSERT_TRUE(t.abs_working);  // abs > 0, as ACC reads it
    TEST_ASSERT_FALSE(t.tc_working);
    TEST_ASSERT_EQUAL_FLOAT(510.0f, t.brake_temp[FL]);
    TEST_ASSERT_EQUAL_FLOAT(520.0f, t.brake_temp[FR]);
    TEST_ASSERT_EQUAL_FLOAT(430.0f, t.brake_temp[RL]);
    TEST_ASSERT_EQUAL_FLOAT(440.0f, t.brake_temp[RR]);
}

static void test_tyres_are_copied(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_FLOAT(26.1f, t.tyre_pressure[FL]);
    TEST_ASSERT_EQUAL_FLOAT(26.4f, t.tyre_pressure[RR]);
    TEST_ASSERT_EQUAL_FLOAT(78.0f, t.tyre_temp[FL]);
    TEST_ASSERT_EQUAL_FLOAT(77.0f, t.tyre_temp[RR]);
}

/* Raw here: the packer turns a time AC1 does not have into TELEM_TIME_NONE. */
static void test_lap_times_are_copied_raw(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_EQUAL_INT(61500, t.current_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(120400, t.best_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(121000, t.last_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(40100, t.last_sector_time_ms);
    TEST_ASSERT_EQUAL_INT(3, t.current_lap);
    TEST_ASSERT_EQUAL_INT(5, t.position);
    TEST_ASSERT_EQUAL_INT(18, t.total_cars);
}

/* ── What AC1 does not publish ───────────────────────────────────────────── */

/* Every field of the "not in AC1" row, written into a poisoned struct: none may
 * keep the poison, and each goes out as the wire's "no value". */
static void test_fields_ac1_lacks_go_out_as_no_value(void) {
    AC1Provider provider;
    const NormalizedTelemetry t = PollNominal(provider);

    TEST_ASSERT_TRUE(isnan(t.water_temp));
    TEST_ASSERT_TRUE(isnan(t.oil_temp));
    TEST_ASSERT_TRUE(isnan(t.fuel_per_lap));
    TEST_ASSERT_TRUE(isnan(t.laps_remaining_on_fuel));

    TEST_ASSERT_EQUAL_INT(0, t.current_sector_time_ms);  // not sessionTimeLeft (900000)
    TEST_ASSERT_EQUAL_INT(0, t.predicted_lap_time_ms);
    TEST_ASSERT_EQUAL_INT(0, t.delta_time_ms);
    const telemetry_session_t ses = CurateSession(t);
    TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.current_sector_time_ms);
    TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.predicted_lap_time_ms);

    TEST_ASSERT_FALSE(t.ignition);
    TEST_ASSERT_FALSE(t.starter_engaged);
    TEST_ASSERT_FALSE(t.headlights_on);
    TEST_ASSERT_FALSE(t.flashing_headlights);
    const uint8_t flags = CurateElectronics(t).flags;
    TEST_ASSERT_EQUAL_UINT8(0, flags & (TELEM_FLAG_IGNITION | TELEM_FLAG_STARTER | TELEM_FLAG_HEADLIGHTS |
                                        TELEM_FLAG_FLASH_HEADLIGHTS));

    TEST_ASSERT_EQUAL_INT(0, t.abs_level);
    TEST_ASSERT_EQUAL_INT(0, t.tc_level);
    TEST_ASSERT_EQUAL_INT(0, t.tc_cut);
    TEST_ASSERT_EQUAL_INT(0, t.engine_map);
}

/* numberOfLaps is the race's lap count, and 0 in a timed session. */
static void test_total_laps_comes_from_number_of_laps(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(12, t.total_laps);

    const int timed[2] = {0, -1};
    for (int laps : timed) {
        g_ac1->graphics.numberOfLaps = laps;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(TELEM_COUNT_NONE, t.total_laps);
        TEST_ASSERT_EQUAL_UINT16(TELEM_COUNT_NONE, CurateSession(t).total_laps);
    }
}

static void test_session_type_is_mapped_onto_the_contract(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    struct Case {
        ac1::AC_SESSION_TYPE ac1;
        session_type_t expected;
    };
    const Case cases[] = {
        {ac1::AC_UNKNOWN, SESSION_UNKNOWN},     {ac1::AC_PRACTICE, SESSION_PRACTICE},
        {ac1::AC_QUALIFY, SESSION_QUALIFY},     {ac1::AC_RACE, SESSION_RACE},
        {ac1::AC_HOTLAP, SESSION_HOTLAP},       {ac1::AC_TIME_ATTACK, SESSION_UNKNOWN},
        {ac1::AC_DRIFT, SESSION_UNKNOWN},       {ac1::AC_DRAG, SESSION_UNKNOWN},
        {static_cast<ac1::AC_SESSION_TYPE>(42), SESSION_UNKNOWN},
    };
    for (const Case& c : cases) {
        g_ac1->graphics.session = c.ac1;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT(c.expected, t.session_type);
    }
}

static void test_tyre_compound_comes_from_its_name(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();

    struct Case {
        const wchar_t* name;
        tyre_compound_t expected;
    };
    const Case cases[] = {
        {L"Semislicks (SM)", TYRE_SLICKS},
        {L"Street (ST)", TYRE_SLICKS},
        {L"Soft (S)", TYRE_SLICKS},
        {L"Wet (W)", TYRE_WET},
        {L"Intermediate (I)", TYRE_INTERMEDIATE},
        {L"INTER", TYRE_INTERMEDIATE},
        {L"", TYRE_UNKNOWN},
    };
    for (const Case& c : cases) {
        wcscpy(g_ac1->graphics.tyreCompound, c.name);
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_EQUAL_INT_MESSAGE(c.expected, t.tyre_compound, "compound");
    }
}

/* Nothing guarantees AC1 terminated the name. Every one of its 33 characters
 * set, with no NUL, must still map without reading past it. */
static void test_unterminated_tyre_compound_is_read_within_its_array(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    for (wchar_t& c : g_ac1->graphics.tyreCompound) {
        c = L'x';
    }
    TEST_ASSERT_TRUE(provider.Connect());
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_EQUAL_INT(TYRE_SLICKS, t.tyre_compound);
}

/* ── fuel_used: derived from the fuel level ──────────────────────────────── */

/* One frame of a fuel sequence: what AC1 publishes, and the stint it means. */
struct FuelStep {
    ac1::AC_SESSION_TYPE session;
    float level;
    float used;
};

/* Polls each step into one struct, as TelemetryPump does. */
static void PollFuelSteps(AC1Provider& provider, const FuelStep* steps, size_t count) {
    NormalizedTelemetry t = PoisonedTelemetry();
    for (size_t i = 0; i < count; i++) {
        g_ac1->graphics.session = steps[i].session;
        g_ac1->physics.fuel = steps[i].level;
        TEST_ASSERT_TRUE(provider.Poll(t));
        TEST_ASSERT_FLOAT_WITHIN(0.001f, steps[i].used, t.fuel_used);
    }
}

/* AC1 has no session index: the next session of a weekend is a new session type. */
static void test_fuel_used_follows_the_stint(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());

    const FuelStep steps[] = {
        {ac1::AC_QUALIFY, 30.0f, 0.0f},  // the stint starts
        {ac1::AC_QUALIFY, 28.0f, 2.0f},  // draining
        {ac1::AC_QUALIFY, 28.0f, 2.0f},  // stopped, no fuel: holds
        {ac1::AC_QUALIFY, 50.0f, 0.0f},  // a refuel
        {ac1::AC_QUALIFY, 49.0f, 1.0f},  //
        {ac1::AC_RACE, 49.0f, 0.0f},     // the race: a new stint on the same tank
        {ac1::AC_RACE, 47.5f, 1.5f},     //
    };
    PollFuelSteps(provider, steps, sizeof(steps) / sizeof(steps[0]));
}

/* Leaving to the menus ends the session: no stint until a car is live again. */
static void test_fuel_used_restarts_after_the_menus(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    const FuelStep before[] = {{ac1::AC_RACE, 50.0f, 0.0f}, {ac1::AC_RACE, 45.0f, 5.0f}};
    PollFuelSteps(provider, before, 2);

    g_ac1->graphics.status = ac1::AC_OFF;
    NormalizedTelemetry t = PoisonedTelemetry();
    TEST_ASSERT_TRUE(provider.Poll(t));
    TEST_ASSERT_TRUE(isnan(t.fuel_used));

    g_ac1->graphics.status = ac1::AC_LIVE;
    const FuelStep after[] = {{ac1::AC_RACE, 40.0f, 0.0f}, {ac1::AC_RACE, 39.0f, 1.0f}};
    PollFuelSteps(provider, after, 2);
}

/* A replay shows the replayed car's fuel: the live stint holds through it. */
static void test_fuel_used_holds_through_a_replay(void) {
    AC1Provider provider;
    WriteNominalFrame(*g_ac1);
    TEST_ASSERT_TRUE(provider.Connect());
    const FuelStep live[] = {{ac1::AC_RACE, 50.0f, 0.0f}, {ac1::AC_RACE, 45.0f, 5.0f}};
    PollFuelSteps(provider, live, 2);

    g_ac1->graphics.status = ac1::AC_REPLAY;
    const FuelStep replay[] = {{ac1::AC_RACE, 60.0f, 5.0f}, {ac1::AC_RACE, 30.0f, 5.0f}};
    PollFuelSteps(provider, replay, 2);

    g_ac1->graphics.status = ac1::AC_LIVE;
    const FuelStep back[] = {{ac1::AC_RACE, 45.0f, 5.0f}, {ac1::AC_RACE, 44.0f, 6.0f}};
    PollFuelSteps(provider, back, 2);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_connect_fails_when_ac1_not_running);
    RUN_TEST(test_connect_needs_all_three_blocks);
    RUN_TEST(test_provider_name_and_key);

    RUN_TEST(test_powertrain_is_copied);
    RUN_TEST(test_gear_is_shifted_to_the_contract);
    RUN_TEST(test_session_identity_strings_are_converted);
    RUN_TEST(test_long_car_model_is_truncated_not_emptied);
    RUN_TEST(test_electronics_are_copied);
    RUN_TEST(test_tyres_are_copied);
    RUN_TEST(test_lap_times_are_copied_raw);

    RUN_TEST(test_fields_ac1_lacks_go_out_as_no_value);
    RUN_TEST(test_total_laps_comes_from_number_of_laps);
    RUN_TEST(test_session_type_is_mapped_onto_the_contract);
    RUN_TEST(test_tyre_compound_comes_from_its_name);
    RUN_TEST(test_unterminated_tyre_compound_is_read_within_its_array);

    RUN_TEST(test_fuel_used_follows_the_stint);
    RUN_TEST(test_fuel_used_restarts_after_the_menus);
    RUN_TEST(test_fuel_used_holds_through_a_replay);

    return UNITY_END();
}
