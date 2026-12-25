// Download URL protocols: the piece of the old DownloaderPlugin that decides what a URL means and
// what the real file URL is. Ported from the author's own implementation
// (AnycubicSlicerNext/src/slic3r/Anycubic/plugins/downloader/detail/protocol), minus the raw
// callback plumbing: the result is a value the caller acts on, and progress/completion travel on
// the event channel.
//
// One upstream defect is fixed on purpose: PlainProtocol::can_handle() compared the scheme with
// `!=` twice, which made every URL "plain". Here http/https is checked properly and anything else
// is reported as unsupported instead of being handed to the generic downloader.

#pragma once

#include "HttpClient.hpp"

#include <memory>
#include <string>
#include <vector>

namespace ph {

// Numbers kept identical to the upstream enum so existing plugin code keeps its meaning.
enum class DownloadStatus : int {
    Complete      = 0,
    Canceled      = 1,
    Error         = -1,
    Timeout       = -2,
    NotSupported  = 2,
    Suggested     = 3,
};

struct WakeUpInfo {
    std::string access_token;
    std::string model_link;
    std::string hash;
    std::string file_name;
    std::string user_id;
    int         file_id    = -1;
    int         file_type  = -1;
    std::string region_cn;
    std::string prod;
};

struct ResolveContext {
    bool              test_env = false; // developer_mode
    bool              china_env = true; // region != "Global"
    const HttpClient* http       = nullptr;
    int               timeout_ms = 6000;
    // Test/alternate endpoint for the acnext resolver; empty means the regional default.
    std::string endpoint_override;
};

struct ResolvedDownload {
    bool           ok      = false;
    DownloadStatus status  = DownloadStatus::NotSupported;
    std::string    url;      // the URL the transfer should fetch
    std::string    filename; // suggested file name, sanitized
    std::string    error;
};

class DownloadProtocol {
public:
    virtual ~DownloadProtocol() = default;

    virtual const char* name() const = 0;
    virtual bool        matches(const std::string& url) const = 0;
    virtual ResolvedDownload resolve(const std::string& url, const ResolveContext& context) const = 0;
};

// http:// and https:// download directly; the file name comes from the URL path.
class PlainProtocol : public DownloadProtocol {
public:
    const char*        name() const override { return "plain"; }
    bool               matches(const std::string& url) const override;
    ResolvedDownload   resolve(const std::string& url, const ResolveContext& context) const override;
};

// acnext://open?jsonvalue=<base64 json>: a makeronline "wake up" link. The base64 payload names the
// file; the real URL is returned by the regional file service in exchange for a POST carrying the
// hash, the file name and the caller's token.
class AcNextProtocol : public DownloadProtocol {
public:
    const char*        name() const override { return "acnext"; }
    bool               matches(const std::string& url) const override;
    ResolvedDownload   resolve(const std::string& url, const ResolveContext& context) const override;

    // Exposed for testing and for previewing a link without downloading it.
    static bool        decode_wake_up(const std::string& url, WakeUpInfo& info, std::string& error);
    static std::string endpoint_for(const ResolveContext& context);
    static std::string request_body(const WakeUpInfo& info);
};

// Ordered registry: the first matching protocol wins, so acnext is registered before plain.
class DownloadProtocolRegistry {
public:
    DownloadProtocolRegistry();
    void add(std::unique_ptr<DownloadProtocol> protocol);

    ResolvedDownload resolve(const std::string& url, const ResolveContext& context) const;
    std::vector<std::string> names() const;

private:
    std::vector<std::unique_ptr<DownloadProtocol>> m_protocols;
};

// Strips directory components and characters that are illegal in file names on any platform.
std::string sanitize_filename(const std::string& name);

} // namespace ph
