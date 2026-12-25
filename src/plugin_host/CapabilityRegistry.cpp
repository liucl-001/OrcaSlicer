#include "CapabilityRegistry.hpp"

#include "HostPort.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <exception>
#include <stdexcept>

using json = nlohmann::json;

namespace ph {
namespace {

RpcResult run_handler(const std::function<RpcResult(const std::string&)>& handler,
                      const std::string& args_json)
{
    try {
        return handler(args_json);
    } catch (const std::exception& e) {
        return rpc_error(kErrProtocol, std::string("capability threw: ") + e.what());
    } catch (...) {
        return rpc_error(kErrProtocol, "capability threw an unknown exception");
    }
}

// Argument checking is a shape check, not a JSON Schema validator: it catches the mistake that
// actually happens (a missing key) without pretending to validate types across the wire.
RpcResult check_args(const Capability& capability, const std::string& args_json)
{
    if (capability.required_args.empty())
        return rpc_ok("null");

    json args;
    try {
        args = args_json.empty() ? json::object() : json::parse(args_json);
    } catch (const std::exception& e) {
        return rpc_error(kErrInvalidParams, std::string("arguments are not valid JSON: ") + e.what());
    }
    if (!args.is_object())
        return rpc_error(kErrInvalidParams, "arguments must be a JSON object");

    for (const auto& key : capability.required_args) {
        if (!args.contains(key))
            return rpc_error(kErrInvalidParams, "missing argument '" + key + "' for " + capability.name);
    }
    return rpc_ok("null");
}

} // namespace

const char* to_string(Face face)
{
    switch (face) {
    case Face::Command: return "command";
    case Face::Action: return "action";
    case Face::Data: return "data";
    case Face::Event: return "event";
    }
    return "unknown";
}

bool face_from_string(const std::string& text, Face& out)
{
    if (text == "command") { out = Face::Command; return true; }
    if (text == "action") { out = Face::Action; return true; }
    if (text == "data") { out = Face::Data; return true; }
    if (text == "event") { out = Face::Event; return true; }
    return false;
}

CapabilityRegistry::CapabilityRegistry() = default;
CapabilityRegistry::~CapabilityRegistry() = default;

void CapabilityRegistry::add(Capability capability)
{
    if (capability.name.empty())
        throw std::invalid_argument("capability name must not be empty");

    auto stored = std::make_shared<const Capability>(std::move(capability));
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto inserted = m_capabilities.emplace(stored->name, stored);
    if (!inserted.second)
        throw std::invalid_argument("duplicate capability: " + stored->name);
}

void CapabilityRegistry::add_forwarded(const std::string& name, Face face, ThreadAffinity thread,
                                       const std::string& summary,
                                       std::vector<std::string> required_args)
{
    Capability capability;
    capability.name             = name;
    capability.face             = face;
    capability.thread           = thread;
    capability.forwarded_to_app = true;
    capability.summary          = summary;
    capability.required_args    = std::move(required_args);
    add(std::move(capability));
}

bool CapabilityRegistry::has(const std::string& name) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_capabilities.count(name) != 0;
}

std::vector<std::string> CapabilityRegistry::names() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> out;
    out.reserve(m_capabilities.size());
    for (const auto& entry : m_capabilities)
        out.push_back(entry.first);
    return out;
}

size_t CapabilityRegistry::size() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_capabilities.size();
}

void CapabilityRegistry::set_ui_dispatch(std::function<bool(std::function<void()>)> post_to_ui,
                                         std::function<bool()>                    is_ui_thread)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_post_to_ui    = std::move(post_to_ui);
    m_is_ui_thread  = std::move(is_ui_thread);
}

void CapabilityRegistry::set_host_port(HostPort* port)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_port = port;
}

RpcResult CapabilityRegistry::dispatch_local(const Capability& capability,
                                             const std::string& args_json, int timeout_ms)
{
    std::function<bool(std::function<void()>)> post_to_ui;
    std::function<bool()>                      is_ui_thread;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        post_to_ui   = m_post_to_ui;
        is_ui_thread = m_is_ui_thread;
    }

    // A UI-affine capability runs here only when the caller can prove it is the UI thread. If the
    // app has not installed a checker, "cannot prove" is treated as "not the UI thread": running wx
    // code off-thread because nobody could answer the question is exactly the failure mode this
    // whole layer exists to prevent.
    bool needs_hop = false;
    if (capability.thread == ThreadAffinity::Ui)
        needs_hop = !(is_ui_thread && is_ui_thread());

    if (!needs_hop)
        return run_handler(capability.handler, args_json);

    if (!post_to_ui)
        return rpc_error(kErrWrongThread,
                         capability.name +
                             " needs the UI thread, but no UI dispatcher is installed");

    struct Slot {
        std::mutex              mutex;
        std::condition_variable cv;
        bool                    done = false;
        RpcResult               result;
    };
    auto slot    = std::make_shared<Slot>();
    auto handler = capability.handler;

    const bool posted = post_to_ui([slot, handler, args_json] {
        const RpcResult result = run_handler(handler, args_json);
        {
            std::lock_guard<std::mutex> lock(slot->mutex);
            slot->result = result;
            slot->done   = true;
        }
        slot->cv.notify_all();
    });
    if (!posted)
        return rpc_error(kErrUnavailable, "the UI dispatcher rejected " + capability.name);

    const int wait_ms = timeout_ms > 0 ? timeout_ms : 30000;
    std::unique_lock<std::mutex> lock(slot->mutex);
    if (!slot->cv.wait_for(lock, std::chrono::milliseconds(wait_ms), [&] { return slot->done; }))
        return rpc_error(kErrTimeout, capability.name + " did not run on the UI thread within " +
                                          std::to_string(wait_ms) + " ms");
    return slot->result;
}

RpcResult CapabilityRegistry::call(const std::string& name, const std::string& args_json,
                                   int timeout_ms)
{
    std::shared_ptr<const Capability> capability;
    HostPort*                         port = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_capabilities.find(name);
        if (it == m_capabilities.end())
            return rpc_error(kErrNoMethod, "unknown capability '" + name + "'");
        capability = it->second;
        port       = m_port;
    }

    if (const RpcResult shape = check_args(*capability, args_json); !shape.ok)
        return shape;

    if (capability->forwarded_to_app) {
        if (port == nullptr)
            return rpc_error(kErrNotImplemented,
                             name + " needs the application host, which is not attached");
        return port->invoke(capability->face, name, args_json);
    }

    if (!capability->handler)
        return rpc_error(kErrNotImplemented, name + " has no implementation");

    return dispatch_local(*capability, args_json, timeout_ms);
}

std::string CapabilityRegistry::describe_json() const
{
    json out = json::array();
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& entry : m_capabilities) {
        const Capability& capability = *entry.second;
        json item{
            {"name", capability.name},
            {"face", to_string(capability.face)},
            {"thread", capability.thread == ThreadAffinity::Ui ? "ui" : "any"},
            {"implemented", capability.forwarded_to_app ? "app" : "host"},
            {"summary", capability.summary},
        };
        if (!capability.required_args.empty())
            item["required_args"] = capability.required_args;
        out.push_back(std::move(item));
    }
    return out.dump();
}

} // namespace ph
