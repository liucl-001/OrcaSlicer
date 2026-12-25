#ifndef slic3r_SlicerRpc_hpp_
#define slic3r_SlicerRpc_hpp_

#include <memory>

namespace Slic3r {
namespace GUI {

// Loopback JSON-RPC 2.0 endpoint plus a thin MCP transport, so an external
// client can drive the running GUI instance through exactly the same code
// path the user exercises by clicking (same plater, same presets, same
// slicing). Slicing through this endpoint therefore produces the same G-code
// as manual GUI slicing.
//
// Environment:
//   ORCASLICER_RPC=0        disable the endpoint entirely
//   ORCASLICER_RPC_PORT=N   preferred TCP port (default 13619); an ephemeral
//                           port is used when the preferred one is taken
//
// The listening port and a bearer token are written to <data_dir>/rpc.json
// so local clients can discover and authenticate. Every request must carry
// "Authorization: Bearer <token>".
//
// HTTP surface:
//   POST /rpc   JSON-RPC 2.0 (single request or batch)
//   POST /mcp   MCP streamable HTTP (initialize, tools/list, tools/call)
class SlicerRpcServer
{
public:
    SlicerRpcServer();
    ~SlicerRpcServer();

    SlicerRpcServer(const SlicerRpcServer&)            = delete;
    SlicerRpcServer& operator=(const SlicerRpcServer&) = delete;

    // Starts listening. Returns true when the endpoint is up.
    bool start();
    void stop();
    bool           is_running() const;
    unsigned short port() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace GUI
} // namespace Slic3r

#endif
