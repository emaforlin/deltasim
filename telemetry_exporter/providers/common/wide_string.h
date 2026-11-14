#pragma once

#include <windows.h>

#include <cstddef>
#include <cstring>

/**
 * A game's wide string into a fixed-size narrow buffer, as UTF-8, always
 * NUL-terminated.
 *
 * The source is a fixed array in shared memory, and nothing guarantees the game
 * terminated it, so it is read up to its first NUL or its last element. A string
 * that does not fit `dst` is cut at the last whole character that does: a car id
 * longer than the 24-byte car_model still reaches the dash, minus its tail.
 * A string Windows cannot convert yields "".
 *
 * Header-only, for the providers whose game publishes wchar_t strings (ACC, AC1).
 */
template <size_t N>
void CopyWideToNarrow(char* dst, size_t dst_size, const wchar_t (&src)[N]) {
    if (dst_size == 0) {
        return;
    }
    dst[0] = '\0';

    size_t length = 0;
    while (length < N && src[length] != L'\0') {
        ++length;
    }
    if (length == 0) {
        return;
    }

    /* A UTF-16 unit is at most 3 UTF-8 bytes; a surrogate pair, two units, is 4. */
    char full[3 * N];
    const int written = WideCharToMultiByte(CP_UTF8, 0, src, static_cast<int>(length), full,
                                            static_cast<int>(sizeof(full)), nullptr, nullptr);
    if (written <= 0) {
        return;
    }

    size_t n = static_cast<size_t>(written);
    if (n > dst_size - 1) {
        n = dst_size - 1;
        /* full[n] is the first byte left out. A continuation byte (10xxxxxx) there
         * means the character before the cut is split: drop all of it. */
        while (n > 0 && (static_cast<unsigned char>(full[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    std::memcpy(dst, full, n);
    dst[n] = '\0';
}
