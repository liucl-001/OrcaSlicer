// HTTP client for capabilities that genuinely need the network (http.get / http.post /
// http.download). Synchronous by design: capability calls arrive on a worker thread of the host, and
// blocking there is bounded by the request timeout.
//
// Windows uses WinHTTP (no extra dependency, honours system proxy). The POSIX build reports a clear
// "not implemented" instead of silently failing; a libcurl adapter drops in behind the same class.

#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ph {

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::string body;
    std::string content_type = "application/json";
    std::vector<std::pair<std::string, std::string>> headers;
    int         timeout_ms   = 30000;
    size_t      max_bytes    = 100ull << 20; // refuse anything larger instead of filling memory
    std::string save_to;                     // when set, the body is streamed to this file
};

struct HttpResponse {
    int         status = 0;      // HTTP status, 0 when the request never completed
    std::string body;            // empty when save_to was used
    std::string saved_path;
    size_t      bytes  = 0;
    std::string error;           // transport-level failure text

    bool transport_ok() const { return error.empty(); }
    bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

class HttpClient {
public:
    HttpResponse perform(const HttpRequest& request) const;
};

} // namespace ph
