#include "file_dialog.h"

// clang-format off
#include <windows.h>
#include <commdlg.h>
// clang-format on

namespace {

std::wstring Widen(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    out.pop_back();  // the terminator
    return out;
}

std::string Narrow(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    out.pop_back();
    return out;
}

}  // namespace

std::optional<std::string> AskRecordingPath(const std::string& current) {
    wchar_t path[MAX_PATH] = {};
    const std::wstring start = Widen(current);
    if (start.size() < MAX_PATH) {
        start.copy(path, start.size());
    }

    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();  // modal to the exporter's window
    dialog.lpstrFilter = L"Telemetry recordings (*.trec)\0*.trec\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"trec";
    dialog.lpstrTitle = L"Record telemetry to";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;

    if (!GetSaveFileNameW(&dialog)) {
        return std::nullopt;
    }
    return Narrow(path);
}
