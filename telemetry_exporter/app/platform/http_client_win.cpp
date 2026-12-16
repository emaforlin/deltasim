#include "http_client_win.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

/* Short, because closing the window during a request waits for it (~FirmwareUpdater). */
constexpr int kResolveTimeoutMs = 5000;
constexpr int kConnectTimeoutMs = 5000;
constexpr int kSendTimeoutMs = 10000;
constexpr int kReceiveTimeoutMs = 10000;

constexpr DWORD kChunkBytes = 64 * 1024;

struct HandleCloser {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleCloser>;

HttpResponse Failed(std::string error) {
    HttpResponse response;
    response.error = std::move(error);
    return response;
}

/* GetLastError() of a WinHTTP call that just failed, as one line. */
HttpResponse LastError() {
    const DWORD code = GetLastError();
    switch (code) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return Failed("the server's name did not resolve (no network?)");
        case ERROR_WINHTTP_CANNOT_CONNECT:
            return Failed("could not connect");
        case ERROR_WINHTTP_TIMEOUT:
            return Failed("timed out");
        case ERROR_WINHTTP_SECURE_FAILURE:
            return Failed("secure connection failed");
        default:
            return Failed("WinHTTP error " + std::to_string(code));
    }
}

std::wstring Widen(const std::string& text) {
    const int length = static_cast<int>(text.size());
    const int wide_length = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
    std::wstring wide(static_cast<size_t>(wide_length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), length, wide.data(), wide_length);
    return wide;
}

class WinHttpClient : public HttpClient {
 public:
    HttpResponse Get(const std::string& url, size_t max_bytes, std::stop_token stop) override {
        const std::wstring wide = Widen(url);

        /* Lengths of 1 ask WinHttpCrackUrl for pointers into `wide`. */
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = 1;
        parts.dwHostNameLength = 1;
        parts.dwUrlPathLength = 1;
        parts.dwExtraInfoLength = 1;
        if (!WinHttpCrackUrl(wide.c_str(), static_cast<DWORD>(wide.size()), 0, &parts) ||
            (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) {
            return Failed("not an http:// or https:// address");
        }
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) +
                                  std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);

        const Handle session(WinHttpOpen(L"DeltaSimExporter", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session || !WinHttpSetTimeouts(session.get(), kResolveTimeoutMs, kConnectTimeoutMs, kSendTimeoutMs,
                                            kReceiveTimeoutMs)) {
            return LastError();
        }
        const Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
        if (!connection) {
            return LastError();
        }
        const Handle request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
        if (!request) {
            return LastError();
        }
        DWORD disable = WINHTTP_DISABLE_COOKIES;
        if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
            !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.get(), nullptr)) {
            return LastError();
        }

        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
            return LastError();
        }
        if (status != 200) {
            return Failed("HTTP " + std::to_string(status));
        }

        HttpResponse response;
        std::vector<uint8_t> chunk(kChunkBytes);
        while (true) {
            if (stop.stop_requested()) {
                return Failed("stopped");
            }
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.get(), &available)) {
                return LastError();
            }
            if (available == 0) {
                break;
            }
            DWORD read = 0;
            if (!WinHttpReadData(request.get(), chunk.data(), std::min(available, kChunkBytes), &read)) {
                return LastError();
            }
            if (read > max_bytes - response.body.size()) {
                return Failed("larger than " + std::to_string(max_bytes) + " bytes");
            }
            response.body.insert(response.body.end(), chunk.begin(), chunk.begin() + read);
        }
        response.ok = true;
        return response;
    }
};

}  // namespace

std::unique_ptr<HttpClient> MakeWinHttpClient() { return std::make_unique<WinHttpClient>(); }
