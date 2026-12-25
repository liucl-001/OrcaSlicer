// Result type and error vocabulary shared by the supervisor, the capability registry and the
// app-side port. Kept in its own header so nothing has to pull in the process machinery just to
// talk about a failed call.

#pragma once

#include <string>

namespace ph {

struct RpcResult {
    bool        ok      = false;
    std::string data    = "null"; // JSON text
    int         code    = 0;
    std::string message;
};

// Mirrors the JSON-RPC style codes already used by src/slicer_rpc.
constexpr int kErrNotReady     = -32000;
constexpr int kErrUnavailable  = -32001;
constexpr int kErrProtocol     = -32002;
constexpr int kErrTimeout      = -32006;
constexpr int kErrWrongThread  = -32010;
constexpr int kErrNotImplemented = -32011;
constexpr int kErrNoMethod     = -32601;
constexpr int kErrInvalidParams = -32602;

inline RpcResult rpc_error(int code, std::string message)
{
    RpcResult r;
    r.ok      = false;
    r.code    = code;
    r.message = std::move(message);
    return r;
}

inline RpcResult rpc_ok(std::string data_json)
{
    RpcResult r;
    r.ok   = true;
    r.data = std::move(data_json);
    return r;
}

} // namespace ph
