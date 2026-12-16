/**
 * @file http_client.h
 * @brief The one HTTP request the firmware offer makes (#128): a GET into memory.
 *
 * WinHTTP implements it (app/platform/http_client_win.cpp); tests use a fake.
 */

#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

struct HttpResponse {
    bool ok = false;  // HTTP 200, and the body within the limit
    std::vector<uint8_t> body;
    std::string error;  // why not ok, one line: "HTTP 404", "timed out", "stopped", ...
};

class HttpClient {
 public:
    virtual ~HttpClient() = default;

    /** @brief GET @p url, at most @p max_bytes of body. Blocks; @p stop ends it early. */
    virtual HttpResponse Get(const std::string& url, size_t max_bytes, std::stop_token stop) = 0;
};

#endif /* HTTP_CLIENT_H */
