#include "HttpCaps.hpp"

#include "CapabilityRegistry.hpp"
#include "HttpClient.hpp"

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace ph {
namespace {

RpcResult finish(const HttpResponse& response)
{
    if (!response.transport_ok())
        return rpc_error(kErrUnavailable, response.error);

    json out{{"status", response.status}, {"bytes", response.bytes}};
    if (!response.saved_path.empty())
        out["saved_path"] = response.saved_path;
    else
        out["body"] = response.body;
    return rpc_ok(out.dump());
}

// `max_bytes` is optional; when present it must actually be enforced, so it is parsed once here
// instead of per capability (only the download path used to read it).
void apply_limits(const json& args, HttpRequest& request)
{
    if (args.contains("max_bytes") && args["max_bytes"].is_number())
        request.max_bytes = args["max_bytes"].get<size_t>();
    if (args.contains("timeout_ms") && args["timeout_ms"].is_number())
        request.timeout_ms = args["timeout_ms"].get<int>();
}

} // namespace

void register_http_capabilities(CapabilityRegistry& registry, const HttpClient& client)
{
    registry.add({"command.http.get", Face::Command, ThreadAffinity::Any, false,
                  "GET a URL and return {status, body}", {"url"},
                  [&client](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      HttpRequest request;
                      request.method = "GET";
                      request.url    = args.value("url", std::string());
                      apply_limits(args, request);
                      return finish(client.perform(request));
                  }});

    registry.add({"command.http.post", Face::Command, ThreadAffinity::Any, false,
                  "POST a body to a URL and return {status, body}", {"url"},
                  [&client](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      HttpRequest request;
                      request.method       = "POST";
                      request.url          = args.value("url", std::string());
                      request.body         = args.value("body", std::string());
                      request.content_type = args.value("content_type", std::string("application/json"));
                      request.timeout_ms   = 30000;
                      apply_limits(args, request);
                      return finish(client.perform(request));
                  }});

    registry.add({"command.http.download", Face::Command, ThreadAffinity::Any, false,
                  "Download a URL straight to a file", {"url", "path"},
                  [&client](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      HttpRequest request;
                      request.method     = "GET";
                      request.url        = args.value("url", std::string());
                      request.save_to    = args.value("path", std::string());
                      request.timeout_ms = 300000;
                      apply_limits(args, request);
                      return finish(client.perform(request));
                  }});
}

} // namespace ph
