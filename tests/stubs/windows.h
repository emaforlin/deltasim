/**
 * @file windows.h
 * @brief Test stub for the Win32 subset the telemetry exporter uses.
 *
 * The exporter is Windows-only, but the interesting parts — decoding iRacing's
 * self-describing shared-memory region and mapping it onto NormalizedTelemetry —
 * are plain arithmetic over a byte buffer. This stub lets those run on the host,
 * so the mapping is testable without Windows and without the game.
 *
 * The shared-memory calls return a buffer the test owns: assign
 * `irsdk_test_fake_mapping` to a synthetic region and OpenFileMappingW /
 * MapViewOfFile will hand it out. Leave it null to simulate "the sim isn't
 * running".
 *
 * Same idea as tests/stubs/lvgl.h and tests/stubs/esp_log.h — only enough
 * surface to compile and exercise the code under test.
 */
#pragma once

#include <stddef.h>

typedef void* HANDLE;
typedef void* LPVOID;
typedef int BOOL;
typedef unsigned long DWORD;
typedef size_t SIZE_T;
typedef unsigned int UINT;

#define FALSE 0
#define TRUE 1
#define FILE_MAP_READ 4
#define CP_UTF8 65001

#ifdef __cplusplus
extern "C" {
#endif

/** Region handed out by the mapping calls below. Defined by the test. */
extern void* irsdk_test_fake_mapping;

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#define WINSTUB_NULL nullptr
#define WINSTUB_INLINE inline
#else
#define WINSTUB_NULL ((void*)0)
#define WINSTUB_INLINE static inline
#endif

WINSTUB_INLINE HANDLE OpenFileMappingW(DWORD access, BOOL inherit, const wchar_t* name) {
    (void)access;
    (void)inherit;
    (void)name;
    /* Any non-null token will do; the code only checks it against null and
     * passes it back to MapViewOfFile. */
    return irsdk_test_fake_mapping ? (HANDLE)&irsdk_test_fake_mapping : WINSTUB_NULL;
}

WINSTUB_INLINE LPVOID MapViewOfFile(HANDLE h, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T bytes) {
    (void)h;
    (void)access;
    (void)off_hi;
    (void)off_lo;
    (void)bytes;
    return irsdk_test_fake_mapping;
}

WINSTUB_INLINE BOOL UnmapViewOfFile(const void* addr) {
    (void)addr;
    return TRUE;
}

WINSTUB_INLINE BOOL CloseHandle(HANDLE h) {
    (void)h;
    return TRUE;
}
