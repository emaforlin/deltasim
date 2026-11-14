/**
 * @file utf8.h
 * @brief Windows' wide strings as the UTF-8 the rest of the exporter uses.
 *
 * Shared by devices.cpp and processes.cpp. Includes <windows.h>, so it stays
 * inside app/platform/: no public header of this library includes it.
 */

#ifndef PLATFORM_UTF8_H
#define PLATFORM_UTF8_H

#include <windows.h>

#include <string>

/** A NUL-terminated wide string as UTF-8; "" if it is empty or not convertible. */
inline std::string ToUtf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    out.pop_back();  // the terminator WideCharToMultiByte counted
    return out;
}

#endif /* PLATFORM_UTF8_H */
