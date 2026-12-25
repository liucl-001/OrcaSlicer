// The application's HostPort. Everything a plugin process can ask the running program to do lands
// here, on the UI thread, and is answered with JSON.
//
// Deliberately one function with a switch on the capability name: the registry keeps the names,
// argument shapes and thread affinity, so this file stays a translation from (name, args) to plater
// / dialog / notification calls and never becomes a second copy of the capability catalogue.
//
// A capability that is declared but not implemented here answers kErrNotImplemented naming itself —
// a plugin author can tell "the host does not support this yet" from "I called it wrong".

#pragma once

#include "HostPort.hpp"

namespace plugin_host {

class GuiHostPort : public ph::HostPort {
public:
    ph::RpcResult invoke(ph::Face face, const std::string& name,
                         const std::string& args_json) override;
};

} // namespace plugin_host
