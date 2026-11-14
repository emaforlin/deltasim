#pragma once

#include <windows.h>

#include <cstddef>

/**
 * Assetto Corsa (AC1, Kunos 2014) shared memory: the three blocks AC1Provider reads.
 *
 * Field order and types from mdjarv/assettocorsasharedmemory (MIT; Physics.cs,
 * Graphics.cs, StaticInfo.cs: Pack = 4, UTF-16 strings), which tags each field
 * with the AC version that added it and follows the Kunos forum reference
 * (assettocorsamods.net/threads/doc-shared-memory-reference.58). Neither source
 * documents units, the gear encoding or what `abs`/`tc` hold; the comments below
 * say where a reading is ACC's convention, assumed for AC1 (#132).
 *
 * Each struct ends at the last field AC1Provider reads, on purpose:
 * - SharedMemReader maps sizeof(T), and a view larger than the block the game
 *   created fails. AC only appended fields, so a prefix fits every build from the
 *   one that added its last field (physics: clutch, AC 1.10).
 * - The static block's later fields are not settled: after penaltiesEnabled the
 *   forum reference declares bool where the C# source declares int, which moves
 *   everything after them.
 * To read a further field, extend the struct up to it in the source's order.
 *
 * The block names are ACC's too (providers/acc/acc_shmem.h). Which game wrote them
 * is told by the running process (providers/common/kunos_game.h), never by the
 * blocks themselves.
 */

#define AC1_PHYSICS L"Local\\acpmf_physics"
#define AC1_GRAPHICS L"Local\\acpmf_graphics"
#define AC1_STATIC L"Local\\acpmf_static"

/* A namespace because ACC's structs have the same names, in the global one, and
 * the session includes both providers. */
namespace ac1 {

#pragma pack(push, 4)

enum AC_STATUS : int { AC_OFF, AC_REPLAY, AC_LIVE, AC_PAUSE };

/* int underlying type: a value outside these enumerators is still a valid value
 * for AC1Provider to map to SESSION_UNKNOWN. */
enum AC_SESSION_TYPE : int {
    AC_UNKNOWN = -1,
    AC_PRACTICE,
    AC_QUALIFY,
    AC_RACE,
    AC_HOTLAP,
    AC_TIME_ATTACK,
    AC_DRIFT,
    AC_DRAG,
};

/* Changes every physics step; the player's car. */
struct SPageFilePhysics {
    int packetId;
    float gas;    // 0..1
    float brake;  // 0..1
    float fuel;   // liters, as in ACC
    int gear;     // 0=R, 1=N, 2=1st, as in ACC
    int rpms;
    float steerAngle;
    float speedKmh;
    float velocity[3];
    float accG[3];
    float wheelSlip[4];
    float wheelLoad[4];
    float wheelsPressure[4];  // psi, as in ACC [FL, FR, RL, RR]
    float wheelAngularSpeed[4];
    float tyreWear[4];
    float tyreDirtyLevel[4];
    float tyreCoreTemperature[4];  // °C [FL, FR, RL, RR]
    float camberRAD[4];
    float suspensionTravel[4];
    float drs;
    float tc;  // read as ACC reads it: intervention when > 0
    float heading;
    float pitch;
    float roll;
    float cgHeight;
    float carDamage[5];
    int numberOfTyresOut;
    int pitLimiterOn;
    float abs;  // read as ACC reads it: intervention when > 0
    float kersCharge;
    float kersInput;
    int autoShifterOn;
    float rideHeight[2];
    float turboBoost;  // AC 1.5
    float ballast;
    float airDensity;
    float airTemp;  // AC 1.6
    float roadTemp;
    float localAngularVel[3];
    float finalFF;
    float performanceMeter;  // AC 1.7
    int engineBrake;
    int ersRecoveryLevel;
    int ersPowerLevel;
    int ersHeatCharging;
    int ersIsCharging;
    float kersCurrentKJ;
    int drsAvailable;
    int drsEnabled;
    float brakeTemp[4];  // °C [FL, FR, RL, RR]
    float clutch;        // AC 1.10; 0..1
};

/* Changes every graphics step. Lines up with ACC's up to normalizedCarPosition,
 * except sessionTimeLeft, where ACC has iSplitTime. */
struct SPageFileGraphic {
    int packetId;
    AC_STATUS status;
    AC_SESSION_TYPE session;
    wchar_t currentTime[15];
    wchar_t lastTime[15];
    wchar_t bestTime[15];
    wchar_t split[15];
    int completedLaps;
    int position;
    int iCurrentTime;  // ms
    int iLastTime;     // ms
    int iBestTime;     // ms
    float sessionTimeLeft;
    float distanceTraveled;
    int isInPit;
    int currentSectorIndex;
    int lastSectorTime;  // ms
    int numberOfLaps;
    wchar_t tyreCompound[33];
};

/* Written once per session. */
struct SPageFileStatic {
    wchar_t smVersion[15];
    wchar_t acVersion[15];
    int numberOfSessions;
    int numCars;
    wchar_t carModel[33];  // the car's folder name, e.g. ks_ferrari_488_gt3
    wchar_t track[33];
};

#pragma pack(pop)

/* Offsets worked out by hand from the source's order and sizes, so a field added,
 * dropped or resized by mistake fails the build. Physics holds 4-byte fields
 * only, so it is checked on every host; the other two hold wchar_t, which is the
 * game's 2 bytes on Windows only (4 on Linux, where the host tests run). */
static_assert(offsetof(SPageFilePhysics, gear) == 16);
static_assert(offsetof(SPageFilePhysics, rpms) == 20);
static_assert(offsetof(SPageFilePhysics, speedKmh) == 28);
static_assert(offsetof(SPageFilePhysics, wheelsPressure) == 88);
static_assert(offsetof(SPageFilePhysics, tyreCoreTemperature) == 152);
static_assert(offsetof(SPageFilePhysics, tc) == 204);
static_assert(offsetof(SPageFilePhysics, pitLimiterOn) == 248);
static_assert(offsetof(SPageFilePhysics, abs) == 252);
static_assert(offsetof(SPageFilePhysics, brakeTemp) == 348);
static_assert(offsetof(SPageFilePhysics, clutch) == 364);
static_assert(sizeof(SPageFilePhysics) == 368);

constexpr bool kWindowsWideChar = sizeof(wchar_t) == 2;
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, status) == 4);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, session) == 8);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, completedLaps) == 132);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, position) == 136);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, iCurrentTime) == 140);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, iLastTime) == 144);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, iBestTime) == 148);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, lastSectorTime) == 168);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, numberOfLaps) == 172);
static_assert(!kWindowsWideChar || offsetof(SPageFileGraphic, tyreCompound) == 176);
static_assert(!kWindowsWideChar || sizeof(SPageFileGraphic) == 244);
static_assert(!kWindowsWideChar || offsetof(SPageFileStatic, numCars) == 64);
static_assert(!kWindowsWideChar || offsetof(SPageFileStatic, carModel) == 68);
static_assert(!kWindowsWideChar || offsetof(SPageFileStatic, track) == 134);
static_assert(!kWindowsWideChar || sizeof(SPageFileStatic) == 200);

}  // namespace ac1
