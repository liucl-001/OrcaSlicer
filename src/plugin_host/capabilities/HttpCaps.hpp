// HTTP capability group: the three functions of the old HttpClientPlugin, collapsed onto one
// transport. `http.download` streams to a file instead of building a whole body in memory, which is
// what the original did (it read the entire response into a std::string before writing it).

#pragma once

namespace ph {

class CapabilityRegistry;
class HttpClient;

void register_http_capabilities(CapabilityRegistry& registry, const HttpClient& client);

} // namespace ph
