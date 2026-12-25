// App-side port. Everything that genuinely needs the application (plater, dialogs, tabs, downloads)
// is reached through this one interface, so the capability registry itself stays free of wx.
//
// Exactly one virtual per face on purpose: a new GUI capability is a name registered in the
// registry plus a case in the app adapter, not a new virtual on a growing interface.

#pragma once

#include "CapabilityRegistry.hpp"
#include "RpcResult.hpp"

#include <string>

namespace ph {

class HostPort {
public:
    virtual ~HostPort() = default;

    // `face` is never Event: events flow host -> plugin and are not invoked by the plugin.
    virtual RpcResult invoke(Face face, const std::string& name, const std::string& args_json) = 0;
};

// Used by tests and by the headless build: forwarded capabilities answer "not implemented"
// instead of silently succeeding.
class NullHostPort : public HostPort {
public:
    RpcResult invoke(Face face, const std::string& name, const std::string& args_json) override
    {
        (void) face;
        (void) args_json;
        return rpc_error(kErrNotImplemented, "'" + name + "' needs the application host");
    }
};

} // namespace ph
