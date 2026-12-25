#ifndef slic3r_SlicerRpcHost_hpp_
#define slic3r_SlicerRpcHost_hpp_

#include <exception>
#include <memory>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace Slic3r {
namespace GUI {

// Method failure surfaced to JSON-RPC clients with the given error code.
class RpcError : public std::exception
{
public:
    RpcError(int code, std::string message) : m_code(code), m_message(std::move(message)) {}
    const char *what() const noexcept override { return m_message.c_str(); }
    int         code() const { return m_code; }

private:
    int         m_code;
    std::string m_message;
};

// Executes methods against the running GUI instance. The protocol layer in
// SlicerRpc.cpp stays GUI agnostic and forwards everything it does not answer
// itself to this interface, so the transport can be tested without a GUI.
class SlicerRpcHost
{
public:
    virtual ~SlicerRpcHost() = default;

    // Throws RpcError on failure; the return value becomes the JSON-RPC
    // "result". Called from an HTTP worker thread.
    virtual nlohmann::json call_method(const std::string &method, const nlohmann::json &params) = 0;
};

// Creates the host backed by wxGetApp() / Plater. Must be called on the GUI
// thread, once the plater exists.
std::unique_ptr<SlicerRpcHost> create_gui_rpc_host();

} // namespace GUI
} // namespace Slic3r

#endif
