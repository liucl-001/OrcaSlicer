// Lifecycle glue for the out-of-process plugin host.
//
// GUI_App calls start() once the plater and presets exist and stop() on shutdown. Everything else
// (wire protocol, supervisor, capability implementations) lives in the open-plugins SDK; this file
// only decides what the running app offers and which plugin processes to launch.
//
// Configuration is by environment variable, because the feature is still being brought up and
// turning it on must not require a rebuild:
//   ORCASLICER_PLUGIN_HOST=1          enable the host (default: off)
//   ORCASLICER_PLUGIN_EXE=<path>      plugin executable to supervise (optional)
//   ORCASLICER_PLUGIN_HOST_SELFTEST=1 run a few capability calls after start and log the results

#pragma once

#include <string>

namespace plugin_host {

// Returns false when the host is disabled by configuration or could not be set up; the reason is
// logged. Safe to call twice.
bool start();

// Stops supervised plugins and detaches the port. Must run on the UI thread.
void stop();

bool running();

// One-line JSON summary: capability count, plugin state, last error.
std::string status_json();

} // namespace plugin_host
