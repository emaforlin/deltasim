/**
 * @file http_client_win.h
 * @brief HttpClient over WinHTTP, for the GUI's firmware check (#128).
 *
 * No <windows.h> here: gui_app.cpp includes this.
 */

#ifndef HTTP_CLIENT_WIN_H
#define HTTP_CLIENT_WIN_H

#include <memory>

#include "app/update/http_client.h"

/** @brief GETs with the system's proxy, no cookies, User-Agent "DeltaSimExporter". */
std::unique_ptr<HttpClient> MakeWinHttpClient();

#endif /* HTTP_CLIENT_WIN_H */
