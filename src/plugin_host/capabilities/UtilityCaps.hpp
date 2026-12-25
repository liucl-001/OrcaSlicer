// The utility capability group: environment facts, paths, and the login/session values.
//
// Replaces the 19 registered functions of the Anycubic UtilityPlugin, with one deliberate change:
// mutable values (download path, login state) live in SettingsStore instead of in the plugin
// object's members, so every plugin process and the host itself see the same value.

#pragma once

#include <functional>
#include <string>

namespace ph {

class CapabilityRegistry;
class SettingsStore;

struct UtilityContext {
    SettingsStore* settings = nullptr;
    std::string    app_name = "OrcaSlicer";
    std::string    slic3r_version;
    std::string    app_version;
    int            app_version_code = 0;
    std::string    default_region   = "Global";
    std::string    default_language = "en";
    // Machine id; the platform serial is not something this library can know.
    std::function<std::string()> pcid;
};

void register_utility_capabilities(CapabilityRegistry& registry, UtilityContext context);

} // namespace ph
