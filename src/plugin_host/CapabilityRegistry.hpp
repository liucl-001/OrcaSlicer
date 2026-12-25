// The capability layer: one dispatch table for everything a plugin is allowed to ask the host to
// do, organised into the four generic faces from docs/HLSD/plugin-process-ui-bridge.md §3.1.
//
//   commands  side effects that produce a result ("import these files", "export the plate")
//   actions   user-invokable entries surfaced in the UI (catalogue + run)
//   data      read-only state ("current plate index", "download path")
//   events    host -> plugin notifications (subscribed, not called)
//
// Every capability declares its thread affinity. UI-affine capabilities are run on the UI thread
// through the dispatcher the app installs, and the caller gets the real result back — no
// fire-and-forget event posting, which is what made the in-process plugins fragile.
//
// This replaces the 48 REGISTER_FUNCATION entries of the Anycubic static plugins with a single
// table; the concrete mapping lives in docs/HLSD/plugin-process-ui-bridge.md §3.2.

#pragma once

#include "RpcResult.hpp"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ph {

enum class Face { Command, Action, Data, Event };
const char* to_string(Face face);
bool face_from_string(const std::string& text, Face& out);

enum class ThreadAffinity {
    Any, // safe to run on any thread
    Ui,  // touches wx widgets or plater state; must run on the UI thread
};

struct Capability {
    std::string    name;  // "data.document.current_plate_index"
    Face           face = Face::Data;
    ThreadAffinity thread = ThreadAffinity::Any;
    bool           forwarded_to_app = false; // implemented by HostPort, not by this library
    std::string    summary;
    std::vector<std::string> required_args; // keys that must be present in the argument object

    // (args_json) -> result. Empty for forwarded capabilities.
    std::function<RpcResult(const std::string& args_json)> handler;
};

class HostPort;

class CapabilityRegistry {
public:
    CapabilityRegistry();
    ~CapabilityRegistry();

    CapabilityRegistry(const CapabilityRegistry&)            = delete;
    CapabilityRegistry& operator=(const CapabilityRegistry&) = delete;

    // Throws std::invalid_argument on a duplicate name or an empty name.
    void add(Capability capability);
    void add_forwarded(const std::string& name, Face face, ThreadAffinity thread,
                       const std::string& summary, std::vector<std::string> required_args = {});

    bool has(const std::string& name) const;
    std::vector<std::string> names() const;
    size_t size() const;

    // Dispatches one call. Enforces existence, argument shape and thread affinity, then runs the
    // local handler or hands the call to the app.
    RpcResult call(const std::string& name, const std::string& args_json, int timeout_ms = 30000);

    // Catalogue for the plugin SDK / documentation tooling.
    std::string describe_json() const;

    // The app installs these two together. Without them, a UI-affine capability called from a
    // worker thread fails with kErrWrongThread instead of touching wx off-thread.
    void set_ui_dispatch(std::function<bool(std::function<void()>)> post_to_ui,
                         std::function<bool()>                    is_ui_thread);

    // Non-owning. When set, forwarded capabilities are routed here.
    void set_host_port(HostPort* port);

private:
    RpcResult dispatch_local(const Capability& capability, const std::string& args_json,
                             int timeout_ms);

    mutable std::mutex                              m_mutex;
    std::map<std::string, std::shared_ptr<const Capability>> m_capabilities;
    std::function<bool(std::function<void()>)>      m_post_to_ui;
    std::function<bool()>                           m_is_ui_thread;
    HostPort*                                       m_port = nullptr;
};

} // namespace ph
