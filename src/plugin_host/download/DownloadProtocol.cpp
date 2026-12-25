#include "DownloadProtocol.hpp"

#include "util/Base64.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>

using json = nlohmann::json;

namespace ph {
namespace {

struct UrlParts {
    std::string scheme;
    std::string host;   // authority without scheme, including port when present
    std::string path;   // everything from the first '/' after the authority
    std::string query;  // without the leading '?'
    bool        has_query = false;
};

bool split_url(const std::string& url, UrlParts& out)
{
    const size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos)
        return false;
    out.scheme = url.substr(0, scheme_end);
    std::transform(out.scheme.begin(), out.scheme.end(), out.scheme.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    const std::string rest = url.substr(scheme_end + 3);
    const size_t      slash = rest.find_first_of("/?#");
    out.host = slash == std::string::npos ? rest : rest.substr(0, slash);
    if (slash == std::string::npos)
        return !out.host.empty();

    std::string tail = rest.substr(slash);
    const size_t query_pos = tail.find('?');
    if (query_pos != std::string::npos) {
        out.has_query = true;
        out.query     = tail.substr(query_pos + 1);
        const size_t fragment = out.query.find('#');
        if (fragment != std::string::npos)
            out.query.resize(fragment);
        tail.resize(query_pos);
    }
    out.path = tail.empty() ? "/" : tail;
    return !out.host.empty();
}

std::string query_value(const std::string& query, const std::string& key)
{
    size_t pos = 0;
    while (pos < query.size()) {
        const size_t amp  = query.find('&', pos);
        const std::string pair = query.substr(pos, amp == std::string::npos ? std::string::npos
                                                                           : amp - pos);
        const size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            const std::string name = url_decode(pair.substr(0, eq));
            if (name == key)
                return url_decode(pair.substr(eq + 1));
        }
        if (amp == std::string::npos)
            break;
        pos = amp + 1;
    }
    return {};
}

std::string basename_of_path(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

std::string sanitize_filename(const std::string& name)
{
    std::string out;
    out.reserve(name.size());
    for (const char c : name) {
        const bool illegal = c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
                             c == '"' || c == '<' || c == '>' || c == '|' ||
                             static_cast<unsigned char>(c) < 0x20;
        out += illegal ? '_' : c;
    }
    // A name of only dots (".", "..") or empty would escape or collide; refuse it.
    if (out.empty() || out.find_first_not_of(". ") == std::string::npos)
        return "download.bin";
    return out;
}

// --- plain -------------------------------------------------------------------------------------

bool PlainProtocol::matches(const std::string& url) const
{
    UrlParts parts;
    if (!split_url(url, parts))
        return false;
    return parts.scheme == "http" || parts.scheme == "https";
}

ResolvedDownload PlainProtocol::resolve(const std::string& url, const ResolveContext&) const
{
    UrlParts parts;
    if (!split_url(url, parts)) {
        ResolvedDownload result;
        result.status = DownloadStatus::Error;
        result.error  = "malformed url";
        return result;
    }

    ResolvedDownload result;
    result.ok       = true;
    result.status   = DownloadStatus::Suggested;
    result.url      = url;
    result.filename = sanitize_filename(basename_of_path(parts.path));
    return result;
}

// --- acnext ------------------------------------------------------------------------------------

bool AcNextProtocol::matches(const std::string& url) const
{
    UrlParts parts;
    if (!split_url(url, parts))
        return false;
    return parts.scheme == "acnext" && parts.host == "open" && parts.has_query;
}

bool AcNextProtocol::decode_wake_up(const std::string& url, WakeUpInfo& info, std::string& error)
{
    UrlParts parts;
    if (!split_url(url, parts)) {
        error = "malformed url";
        return false;
    }
    const std::string jsonvalue = query_value(parts.query, "jsonvalue");
    if (jsonvalue.empty()) {
        error = "missing jsonvalue parameter";
        return false;
    }

    const std::string decoded = base64_decode(jsonvalue);
    if (decoded.empty()) {
        error = "jsonvalue is not valid base64";
        return false;
    }

    const json doc = json::parse(decoded, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        error = "jsonvalue does not contain a JSON object";
        return false;
    }

    auto text = [&doc](const char* key) {
        const auto it = doc.find(key);
        return it != doc.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    auto number = [&doc](const char* key) {
        const auto it = doc.find(key);
        return it != doc.end() && it->is_number_integer() ? it->get<int>() : -1;
    };

    info.access_token = text("accessToken");
    info.model_link   = text("modelLink");
    info.hash         = text("hash");
    info.file_name    = text("fileName");
    info.user_id      = text("userId");
    info.file_id      = number("fileId");
    info.file_type    = number("fileType");
    info.region_cn    = text("regionCn");
    info.prod         = text("prod");

    if (info.hash.empty() || info.file_name.empty()) {
        error = "jsonvalue lacks hash or fileName";
        return false;
    }
    return true;
}

std::string AcNextProtocol::endpoint_for(const ResolveContext& context)
{
    if (!context.endpoint_override.empty())
        return context.endpoint_override;

    // Same four endpoints as upstream, selected by (test env, region).
    static const char* kEndpoints[4] = {
        "https://api.makeronline.cn/file/fileService/download",          // cn
        "https://common-mo-itdev-cn.anycubic.com/file/fileService/download", // cn test
        "https://api.makeronline.com/file/fileService/download",         // global
        "https://common-mo-itdev.anycubic.com/file/fileService/download", // global test
    };
    int index = 0;
    if (context.test_env)
        index += 1;
    if (!context.china_env)
        index += 2;
    return kEndpoints[index];
}

std::string AcNextProtocol::request_body(const WakeUpInfo& info)
{
    // Field set and literal "9"/"0" strings are the vendor's protocol, not a choice.
    json body{
        {"sourceType", "9"},
        {"ip", "127.0.0.1"},
        {"userId", info.user_id},
        {"batchDownLoadFlg", "0"},
        {"hash", info.hash},
        {"fileName", info.file_name},
    };
    return body.dump();
}

ResolvedDownload AcNextProtocol::resolve(const std::string& url, const ResolveContext& context) const
{
    ResolvedDownload result;

    WakeUpInfo info;
    std::string error;
    if (!decode_wake_up(url, info, error)) {
        result.status = DownloadStatus::Error;
        result.error  = error;
        return result;
    }

    if (context.http == nullptr) {
        result.status = DownloadStatus::Error;
        result.error  = "no http transport for the acnext resolver";
        return result;
    }

    HttpRequest request;
    request.method       = "POST";
    request.url          = endpoint_for(context);
    request.body         = request_body(info);
    request.content_type = "application/json";
    request.timeout_ms   = context.timeout_ms;
    // The vendor's client sends the raw token in Authorization.
    request.headers.push_back({"Authorization", info.access_token});

    const HttpResponse response = context.http->perform(request);

    if (!response.transport_ok()) {
        result.status = DownloadStatus::Error;
        result.error  = response.error;
        return result;
    }
    if (response.status != 200) {
        result.status = DownloadStatus::Error;
        result.error  = "resolver returned HTTP " + std::to_string(response.status);
        return result;
    }

    const json doc = json::parse(response.body, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        result.status = DownloadStatus::Error;
        result.error  = "resolver response is not JSON";
        return result;
    }
    const auto data = doc.find("data");
    if (data == doc.end() || !data->is_string() || data->get<std::string>().empty()) {
        result.status = DownloadStatus::Error;
        result.error  = "resolver response has no data url";
        return result;
    }

    result.ok       = true;
    result.status   = DownloadStatus::Suggested;
    result.url      = data->get<std::string>();
    result.filename = sanitize_filename(info.file_name);
    return result;
}

// --- registry ----------------------------------------------------------------------------------

DownloadProtocolRegistry::DownloadProtocolRegistry()
{
    add(std::make_unique<AcNextProtocol>());
    add(std::make_unique<PlainProtocol>());
}

void DownloadProtocolRegistry::add(std::unique_ptr<DownloadProtocol> protocol)
{
    if (protocol != nullptr)
        m_protocols.push_back(std::move(protocol));
}

ResolvedDownload DownloadProtocolRegistry::resolve(const std::string& url,
                                                   const ResolveContext& context) const
{
    for (const auto& protocol : m_protocols)
        if (protocol->matches(url))
            return protocol->resolve(url, context);

    ResolvedDownload result;
    result.status = DownloadStatus::NotSupported;
    result.error  = "no protocol handles " + url;
    return result;
}

std::vector<std::string> DownloadProtocolRegistry::names() const
{
    std::vector<std::string> out;
    out.reserve(m_protocols.size());
    for (const auto& protocol : m_protocols)
        out.push_back(protocol->name());
    return out;
}

} // namespace ph
