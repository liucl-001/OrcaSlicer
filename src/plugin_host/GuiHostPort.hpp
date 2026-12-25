// The application's HostPort. Everything a plugin process can ask the running program to do lands
// here, on the UI thread, and is answered with JSON.
//
// Deliberately one function with a switch on the capability name: the registry keeps the names,
// argument shapes and thread affinity, so this file stays a translation from (name, args) to plater
// / dialog / notification calls and never becomes a second copy of the capability catalogue.
//
// A capability that is declared but not implemented here answers kErrNotImplemented naming itself —
// a plugin author can tell "the host does not support this yet" from "I called it wrong".
//
// Nothing from the plugin's process becomes a wx object here. A tab is described by the plugin
// (title plus a list of controls) and built from the host's own widgets; control events go back over
// the event channel as topic "ui.control".

#pragma once

#include "HostPort.hpp"

#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace plugin_host {

// Delivers an event to the plugin that owns it. Called from the UI thread, so the implementation has
// to be cheap and must not block: the app's sink queues the frame for a writer thread. An empty
// plugin id means "everyone".
using EventSink = std::function<void(const std::string& plugin_id, const std::string& topic,
                                     const std::string& payload_json)>;

class GuiHostPort : public ph::HostPort {
public:
    void set_event_sink(EventSink sink);

    // `caller` names the plugin on whose behalf the capability runs. It is what keeps one plugin out
    // of another's tabs; an empty caller is the host itself (self-test, future console).
    ph::RpcResult invoke(const std::string& caller, ph::Face face, const std::string& name,
                         const std::string& args_json) override;

    // Debug helpers for the startup self-test: (tab, control id, owner) of every plugin button, and a
    // way to fire one through exactly the path a real click takes. Both are no-ops in a release
    // sense — nothing else calls them.
    std::vector<std::tuple<int, std::string, std::string>> plugin_buttons() const;
    bool simulate_control_click(int tab, const std::string& id);
};

} // namespace plugin_host
