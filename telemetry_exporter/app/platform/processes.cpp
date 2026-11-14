#include "processes.h"

// clang-format off
#include <windows.h>
#include <tlhelp32.h>
// clang-format on

#include "utf8.h"

std::vector<std::string> ListProcessNames() {
    std::vector<std::string> names;

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return names;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        names.push_back(ToUtf8(entry.szExeFile));
    }

    CloseHandle(snapshot);
    return names;
}
