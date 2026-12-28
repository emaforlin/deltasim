#pragma once

#include <cstdint>

/**
 * @file irsdk_defines.h
 * @brief Raw memory layout of the iRacing SDK shared-memory region.
 *
 * Transcribed from the public irsdk_defines.h shipped with the iRacing SDK.
 * Copyright (c) 2013, iRacing.com Motorsport Simulations, LLC. All rights reserved.
 * BSD-3-Clause: the conditions and the disclaimer are in THIRD_PARTY_NOTICES.md.
 * These structs describe an *external* process's memory: every field, its type
 * and its order must match the SDK exactly, the same way acc_shmem.h mirrors
 * ACC's pages. The static_asserts at the bottom are the guard rail — if a
 * compiler ever lays these out differently, the build fails instead of silently
 * reading garbage at the wrong offsets.
 *
 * The SDK declares the fields as plain `int`; we spell them int32_t so the
 * layout is explicit and this header stays compilable off-Windows for tests.
 *
 * Region layout:
 *
 *   +0                       irsdk_header
 *   +varHeaderOffset         irsdk_varHeader[numVars]   — the variable table
 *   +sessionInfoOffset       YAML string, sessionInfoLen bytes, ISO-8859-1
 *   +varBuf[i].bufOffset     telemetry buffer i, bufLen bytes (numBuf of them)
 *
 * Unlike ACC, the set of variables is not fixed: it depends on the car being
 * driven, so fields must be looked up by name at runtime (see IrsdkClient).
 */

/* Kernel object names. The sim creates these; we only ever open them. */
#define IRSDK_MEMMAPFILENAME L"Local\\IRSDKMemMapFileName"
#define IRSDK_DATAVALIDEVENTNAME L"Local\\IRSDKDataValidEvent"

constexpr int32_t IRSDK_MAX_BUFS = 4;
constexpr int32_t IRSDK_MAX_STRING = 32;
constexpr int32_t IRSDK_MAX_DESC = 64;
constexpr int32_t IRSDK_UNLIMITED_LAPS = 32767;
constexpr float IRSDK_UNLIMITED_TIME = 604800.0f;
constexpr int32_t IRSDK_VER = 2;

enum irsdk_VarType {
    irsdk_char = 0,
    irsdk_bool,
    irsdk_int,
    irsdk_bitField,
    irsdk_float,
    irsdk_double,
    irsdk_ETCount,
};

/* Size in bytes of one element of each irsdk_VarType. */
constexpr int32_t irsdk_VarTypeBytes[irsdk_ETCount] = {
    1,  // irsdk_char
    1,  // irsdk_bool
    4,  // irsdk_int
    4,  // irsdk_bitField
    4,  // irsdk_float
    8,  // irsdk_double
};

enum irsdk_StatusField {
    irsdk_stConnected = 1,
};

enum irsdk_SessionState {
    irsdk_StateInvalid = 0,
    irsdk_StateGetInCar,
    irsdk_StateWarmup,
    irsdk_StateParadeLaps,
    irsdk_StateRacing,
    irsdk_StateCheckered,
    irsdk_StateCoolDown,
};

enum irsdk_TrkLoc {
    irsdk_NotInWorld = -1,
    irsdk_OffTrack = 0,
    irsdk_InPitStall,
    irsdk_AproachingPits,
    irsdk_OnTrack,
};

/* Bitfield published as the "EngineWarnings" variable. */
enum irsdk_EngineWarnings {
    irsdk_waterTempWarning = 0x0001,
    irsdk_fuelPressureWarning = 0x0002,
    irsdk_oilPressureWarning = 0x0004,
    irsdk_engineStalled = 0x0008,
    irsdk_pitSpeedLimiter = 0x0010,
    irsdk_revLimiterActive = 0x0020,
    irsdk_oilTempWarning = 0x0040,
};

/* One entry of the variable table: where a named field lives inside a telemetry
 * buffer, and how to decode it. */
struct irsdk_varHeader {
    int32_t type;    /**< irsdk_VarType */
    int32_t offset;  /**< byte offset from the start of a telemetry buffer */
    int32_t count;   /**< number of elements; > 1 for arrays */
    bool countAsTime;
    char pad[3];  // (16 byte align)

    char name[IRSDK_MAX_STRING];
    char desc[IRSDK_MAX_DESC];
    char unit[IRSDK_MAX_STRING];
};

/* One of the rotating telemetry buffers. */
struct irsdk_varBuf {
    int32_t tickCount; /**< incremented by the sim; used to detect changes/torn reads */
    int32_t bufOffset; /**< byte offset of the buffer from the start of the region */
    int32_t pad[2];    // (16 byte align)
};

struct irsdk_header {
    int32_t ver;      /**< API version, IRSDK_VER */
    int32_t status;   /**< bitfield of irsdk_StatusField */
    int32_t tickRate; /**< ticks per second (60 or 360 etc) */

    /* Session information, updated periodically. */
    int32_t sessionInfoUpdate; /**< incremented when the session info string changes */
    int32_t sessionInfoLen;    /**< length in bytes of the session info string */
    int32_t sessionInfoOffset; /**< session info, encoded in YAML format */

    /* State data, output at tickRate. */
    int32_t numVars;         /**< length of the array pointed to by varHeaderOffset */
    int32_t varHeaderOffset; /**< offset to the irsdk_varHeader[numVars] array */

    int32_t numBuf;  /**< <= IRSDK_MAX_BUFS */
    int32_t bufLen;  /**< length in bytes of one telemetry buffer */
    int32_t pad1[2]; // (16 byte align)
    irsdk_varBuf varBuf[IRSDK_MAX_BUFS];
};

static_assert(sizeof(irsdk_varHeader) == 144, "irsdk_varHeader must match the iRacing SDK layout");
static_assert(sizeof(irsdk_varBuf) == 16, "irsdk_varBuf must match the iRacing SDK layout");
static_assert(sizeof(irsdk_header) == 112, "irsdk_header must match the iRacing SDK layout");
static_assert(sizeof(bool) == 1, "irsdk_varHeader assumes a 1-byte bool");
