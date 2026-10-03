/**
 * @file file_dialog.h
 * @brief Windows' Save As dialog, kept out of gui_app.cpp so <windows.h> stays
 *        out of the ImGui code.
 */

#ifndef FILE_DIALOG_H
#define FILE_DIALOG_H

#include <optional>
#include <string>

/**
 * @brief Ask where to record telemetry (.trec). Blocks the GUI thread while
 *        open; the session keeps running on its own.
 * @param current  the path to start from (UTF-8); may be empty.
 * @return the chosen path (UTF-8), or nothing if the user cancelled.
 */
std::optional<std::string> AskRecordingPath(const std::string& current);

#endif /* FILE_DIALOG_H */
