// Capabilities that genuinely need the application: the plater, dialogs, tabs, the notebook, the
// notification manager, the downloader and the plugin package manager.
//
// They are *declared* here and executed by HostPort, so the names, argument shapes and thread
// affinity are fixed in one place and the app adapter has a contract to implement. A capability
// that is declared but not implemented fails with kErrNotImplemented instead of pretending to
// succeed — the Anycubic manager plugin returned false from every method and nobody noticed.

#pragma once

namespace ph {

class CapabilityRegistry;

void register_app_face_capabilities(CapabilityRegistry& registry);

} // namespace ph
