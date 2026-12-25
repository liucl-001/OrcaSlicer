#include "HttpClient.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <winhttp.h>
#endif

namespace ph {
namespace {

struct ParsedUrl {
    bool        https = false;
    std::string host;
    uint16_t    port  = 0;
    std::string path  = "/";
};

bool parse_url(const std::string& url, ParsedUrl& out)
{
    const std::string prefix_https = "https://";
    const std::string prefix_http  = "http://";

    std::string rest;
    if (url.rfind(prefix_https, 0) == 0) {
        out.https = true;
        rest      = url.substr(prefix_https.size());
    } else if (url.rfind(prefix_http, 0) == 0) {
        out.https = false;
        rest      = url.substr(prefix_http.size());
    } else {
        return false;
    }

    const size_t slash = rest.find('/');
    std::string  authority = slash == std::string::npos ? rest : rest.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);

    const size_t colon = authority.rfind(':');
    if (colon != std::string::npos && authority.find(']') == std::string::npos) {
        out.host = authority.substr(0, colon);
        out.port = static_cast<uint16_t>(std::atoi(authority.c_str() + colon + 1));
    } else {
        out.host = authority;
    }
    if (out.port == 0)
        out.port = out.https ? 443 : 80;
    return !out.host.empty();
}

#ifdef _WIN32

std::wstring widen(const std::string& text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1)
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}

struct WinHttpHandles {
    HINTERNET session = nullptr;
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;

    ~WinHttpHandles()
    {
        if (request != nullptr)
            WinHttpCloseHandle(request);
        if (connect != nullptr)
            WinHttpCloseHandle(connect);
        if (session != nullptr)
            WinHttpCloseHandle(session);
    }
};

#endif

} // namespace

HttpResponse HttpClient::perform(const HttpRequest& request) const
{
    HttpResponse response;

    ParsedUrl url;
    if (!parse_url(request.url, url)) {
        response.error = "unsupported url (only http:// and https://): " + request.url;
        return response;
    }

    if (!request.save_to.empty()) {
        std::error_code ec;
        const auto parent = std::filesystem::path(request.save_to).parent_path();
        if (!parent.empty())
            std::filesystem::create_directories(parent, ec);
    }

#ifdef _WIN32
    WinHttpHandles handles;
    // A loopback peer must never be routed through the user's proxy: it is either our own test
    // server or a plugin's local helper, and IE proxy settings routinely break 127.0.0.1.
    const bool loopback = url.host == "127.0.0.1" || url.host == "localhost" || url.host == "::1";
    handles.session = WinHttpOpen(L"OrcaSlicer-PluginHost/1.0",
                                  loopback ? WINHTTP_ACCESS_TYPE_NO_PROXY
                                           : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (handles.session == nullptr) {
        response.error = "WinHttpOpen failed";
        return response;
    }
    WinHttpSetTimeouts(handles.session, request.timeout_ms, request.timeout_ms,
                       request.timeout_ms, request.timeout_ms);

    const std::wstring host = widen(url.host);
    handles.connect         = WinHttpConnect(handles.session, host.c_str(), url.port, 0);
    if (handles.connect == nullptr) {
        response.error = "WinHttpConnect failed for " + url.host;
        return response;
    }

    const std::wstring verb = widen(request.method);
    const std::wstring path = widen(url.path);
    handles.request = WinHttpOpenRequest(handles.connect, verb.c_str(), path.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         url.https ? WINHTTP_FLAG_SECURE : 0);
    if (handles.request == nullptr) {
        response.error = "WinHttpOpenRequest failed";
        return response;
    }

    if (!request.body.empty()) {
        const std::wstring content_type = widen(request.content_type);
        WinHttpAddRequestHeaders(handles.request, (L"Content-Type: " + content_type).c_str(),
                                 static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
    }
    for (const auto& header : request.headers) {
        const std::wstring line = widen(header.first + ": " + header.second);
        WinHttpAddRequestHeaders(handles.request, line.c_str(), static_cast<DWORD>(-1),
                                 WINHTTP_ADDREQ_FLAG_ADD);
    }

    if (!WinHttpSendRequest(handles.request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            request.body.empty()
                                ? WINHTTP_NO_REQUEST_DATA
                                : const_cast<char*>(request.body.data()),
                            static_cast<DWORD>(request.body.size()),
                            static_cast<DWORD>(request.body.size()), 0)) {
        response.error = "WinHttpSendRequest failed: " + std::to_string(GetLastError());
        return response;
    }
    if (!WinHttpReceiveResponse(handles.request, nullptr)) {
        response.error = "WinHttpReceiveResponse failed: " + std::to_string(GetLastError());
        return response;
    }

    DWORD status     = 0;
    DWORD status_len = sizeof(status);
    WinHttpQueryHeaders(handles.request,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len,
                        WINHTTP_NO_HEADER_INDEX);
    response.status = static_cast<int>(status);

    std::ofstream file;
    if (!request.save_to.empty()) {
        file.open(request.save_to, std::ios::binary | std::ios::trunc);
        if (!file) {
            response.error = "cannot write " + request.save_to;
            return response;
        }
    }

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(handles.request, &available)) {
            response.error = "WinHttpQueryDataAvailable failed";
            return response;
        }
        if (available == 0)
            break;
        if (response.bytes + available > request.max_bytes) {
            response.error = "response exceeds the " + std::to_string(request.max_bytes) +
                             " byte limit";
            return response;
        }
        std::string chunk(available, '\0');
        DWORD       read = 0;
        if (!WinHttpReadData(handles.request, chunk.data(), available, &read)) {
            response.error = "WinHttpReadData failed";
            return response;
        }
        chunk.resize(read);
        response.bytes += read;
        if (file.is_open())
            file.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        else
            response.body += chunk;
    }

    if (file.is_open()) {
        file.close();
        response.saved_path = request.save_to;
    }
    return response;
#else
    (void) request;
    response.error = "HTTP transport is not implemented on this platform yet";
    return response;
#endif
}

} // namespace ph
