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
 * running". A game with several named blocks (ACC) registers each one in
 * `winstub_named_mappings` instead.
 *
 * Same idea as tests/stubs/lvgl.h and tests/stubs/esp_log.h — only enough
 * surface to compile and exercise the code under test.
 */
#pragma once

#include <stddef.h>
#include <wchar.h>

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

#ifdef __cplusplus
/** One block a test hands out by name. An inline variable, so a test that maps
 * a single region (iRacing) defines nothing for it. */
struct WinStubMapping {
    const wchar_t* name;
    void* view; /* null: the block is not there */
};
inline WinStubMapping winstub_named_mappings[4] = {};
#endif

WINSTUB_INLINE HANDLE OpenFileMappingW(DWORD access, BOOL inherit, const wchar_t* name) {
    (void)access;
    (void)inherit;
#ifdef __cplusplus
    for (const WinStubMapping& m : winstub_named_mappings) {
        if (m.name != nullptr && name != nullptr && wcscmp(m.name, name) == 0) {
            return m.view;
        }
    }
#else
    (void)name;
#endif
    /* The handle is the view itself: the code only checks it against null and
     * passes it back to MapViewOfFile, which returns it. */
    return irsdk_test_fake_mapping;
}

WINSTUB_INLINE LPVOID MapViewOfFile(HANDLE h, DWORD access, DWORD off_hi, DWORD off_lo, SIZE_T bytes) {
    (void)access;
    (void)off_hi;
    (void)off_lo;
    (void)bytes;
    return h;
}

WINSTUB_INLINE BOOL UnmapViewOfFile(const void* addr) {
    (void)addr;
    return TRUE;
}

WINSTUB_INLINE BOOL CloseHandle(HANDLE h) {
    (void)h;
    return TRUE;
}

/**
 * Wide to narrow, as ACC converts its strings. Only ASCII is converted, which
 * is all the tests feed it; any other character becomes '?'. Like Win32, with
 * src_len -1 the count includes the NUL, a dst_size of 0 asks for the size,
 * and a destination too short for the whole string fails with 0.
 */
WINSTUB_INLINE int WideCharToMultiByte(UINT code_page, DWORD flags, const wchar_t* src, int src_len, char* dst,
                                       int dst_size, const char* default_char, BOOL* used_default) {
    (void)code_page;
    (void)flags;
    (void)default_char;
    (void)used_default;
    if (src == WINSTUB_NULL) {
        return 0;
    }
    int n = src_len;
    if (n < 0) {
        n = (int)wcslen(src) + 1;
    }
    if (dst_size == 0) {
        return n;
    }
    if (n > dst_size) {
        return 0;
    }
    for (int i = 0; i < n; i++) {
        dst[i] = ((unsigned long)src[i] < 0x80u) ? (char)src[i] : '?';
    }
    return n;
}
