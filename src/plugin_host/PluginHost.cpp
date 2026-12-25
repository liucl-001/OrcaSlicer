#include "PluginHost.hpp"

#include <chrono>
#include <cstdlib>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>
#include <wx/app.h>
#include <wx/thread.h>

#include "libslic3r/Utils.hpp"
#include "libslic3r_version.h"

#include "CapabilityRegistry.hpp"
#include "HttpClient.hpp"
#include "PluginSupervisor.hpp"
#include "SettingsStore.hpp"
#include "capabilities/AppFaceCaps.hpp"
#include "capabilities/HttpCaps.hpp"
#include "capabilities/UtilityCaps.hpp"

#include "GuiHostPort.hpp"
#include "slic3r/GUI/GUI_App.hpp"

namespace plugin_host {

namespace {

using nlohmann::json;
using Slic3r::GUI::wxGetApp;

bool env_flag(const char* name)
{
    const char* value = std::getenv(name);
    if (value == nullptr)
        return false;
    const std::string text(value);
    return text == "1" || text == "true" || text == "yes" || text == "on";
}

std::string env_string(const char* name)
{
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
}

struct HostState {
    bool                                       started = false;
    GuiHostPort                                port;
    std::unique_ptr<ph::SettingsStore>         settings;
    std::unique_ptr<ph::HttpClient>            http;
    std::unique_ptr<ph::CapabilityRegistry>    registry;
    std::unique_ptr<ph::Supervisor>            plugin;

    // Events are queued by the UI thread and written by this thread: a wx handler must never block on
    // a socket, and the plugin must never see two frames interleaved.
    std::mutex                        event_mu;
    std::condition_variable           event_cv;
    std::deque<std::pair<std::string, std::string>> events;
    std::thread                       event_writer;
    bool                              event_stop = false;

    void start_event_writer()
    {
        event_writer = std::thread([this] {
            for (;;) {
                std::pair<std::string, std::string> item;
                {
                    std::unique_lock<std::mutex> lock(event_mu);
                    event_cv.wait(lock, [this] { return event_stop || !events.empty(); });
                    if (events.empty()) {
                        if (event_stop)
                            return;
                        continue;
                    }
                    item = std::move(events.front());
                    events.pop_front();
                }
                if (plugin)
                    plugin->send_event(item.first, item.second);
            }
        });
    }

    void stop_event_writer()
    {
        {
            std::lock_guard<std::mutex> lock(event_mu);
            event_stop = true;
        }
        event_cv.notify_all();
        if (event_writer.joinable())
            event_writer.join();
    }

    void enqueue_event(std::string topic, std::string payload)
    {
        {
            std::lock_guard<std::mutex> lock(event_mu);
            if (event_stop)
                return;
            events.emplace_back(std::move(topic), std::move(payload));
        }
        event_cv.notify_one();
    }
};

HostState& state()
{
    static HostState instance;
    return instance;
}

// Runs a few capability calls off the UI thread and logs what came back. This is the in-app check
// that the whole path works: worker thread -> affinity hop -> UI thread -> plater, and it costs
// nothing when disabled.
void run_selftest(ph::CapabilityRegistry& registry, ph::Supervisor* plugin, GuiHostPort& port)
{
    std::thread([&registry, plugin, &port] {
        const char* names[] = {"data.app.versions", "data.paths.temp",
                               "data.document.current_plate_index",
                               "data.document.default_gcode_file_name"};
        for (const char* name : names) {
            const ph::RpcResult result = registry.call(name, "null", 5000);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest " << name
                                    << " -> ok=" << result.ok << " code=" << result.code
                                    << " data=" << result.data << " msg=" << result.message;
        }
        if (plugin != nullptr) {
            const ph::RpcResult echo = plugin->call("echo", R"({"from":"app"})", 5000);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest plugin echo -> ok=" << echo.ok
                                    << " data=" << echo.data << " msg=" << echo.message;
        }

        // The UI round trip: the plugin asked for a tab, so wait for its button and click it. That
        // sends a "ui.control" event to the plugin, which answers by pushing a new label back.
        std::vector<std::pair<int, std::string>> buttons;
        for (int waited = 0; waited < 100 && buttons.empty(); ++waited) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            buttons = port.plugin_buttons();
        }
        if (buttons.empty()) {
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest found no plugin button (no UI plugin?)";
        } else {
            const auto& [tab, id] = buttons.front();
            const ph::RpcResult title = registry.call("data.ui.tab.title",
                                                      json{{"index", tab}}.dump(), 5000);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest tab " << tab
                                    << " title=" << title.data << " button=" << id;
            const bool clicked = port.simulate_control_click(tab, id);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest clicked '" << id
                                    << "' on tab " << tab << " ok=" << clicked;
        }
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest done";
    }).detach();
}

} // namespace

bool start()
{
    HostState& s = state();
    if (s.started)
        return true;
    if (!env_flag("ORCASLICER_PLUGIN_HOST")) {
        BOOST_LOG_TRIVIAL(debug) << "[plugin_host] disabled (ORCASLICER_PLUGIN_HOST not set)";
        return false;
    }

    if (wxTheApp == nullptr) {
        BOOST_LOG_TRIVIAL(error) << "[plugin_host] cannot start without a wxApp";
        return false;
    }

    // Settings live beside the other app data so every plugin process and the host itself read the
    // same values, which is the whole point of moving them out of the plugin objects.
    const boost::filesystem::path data_dir(Slic3r::data_dir());
    const boost::filesystem::path settings_path = data_dir / "plugin_host" / "settings.json";
    boost::system::error_code     ec;
    boost::filesystem::create_directories(settings_path.parent_path(), ec);
    if (ec)
        BOOST_LOG_TRIVIAL(warning) << "[plugin_host] cannot create " << settings_path.parent_path()
                                   << ": " << ec.message();

    s.settings = std::make_unique<ph::SettingsStore>(std::filesystem::path(settings_path.string()));
    std::string settings_error;
    if (!s.settings->load(&settings_error))
        BOOST_LOG_TRIVIAL(warning) << "[plugin_host] settings not loaded: " << settings_error;

    s.http = std::make_unique<ph::HttpClient>();
    s.registry = std::make_unique<ph::CapabilityRegistry>();

    ph::UtilityContext utility;
    utility.settings       = s.settings.get();
    utility.app_name       = SLIC3R_APP_NAME;
    utility.slic3r_version = SLIC3R_VERSION;
    utility.app_version    = SoftFever_VERSION;
    // The machine serial is not something this process can read; the capability answers empty and a
    // later adapter can fill it in for the one platform that has it.
    utility.pcid = [] { return std::string(); };
    ph::register_utility_capabilities(*s.registry, utility);
    ph::register_http_capabilities(*s.registry, *s.http);
    ph::register_app_face_capabilities(*s.registry);

    s.registry->set_host_port(&s.port);
    s.registry->set_ui_dispatch(
        [](std::function<void()> task) {
            if (wxTheApp == nullptr)
                return false;
            // CallAfter keeps the ordering FIFO with respect to wx events; the registry waits on the
            // task's own condition variable, so a slow capability blocks only its caller.
            wxTheApp->CallAfter(std::move(task));
            return true;
        },
        [] { return wxThread::IsMain(); });

    const std::string plugin_exe = env_string("ORCASLICER_PLUGIN_EXE");
    if (!plugin_exe.empty()) {
        ph::PluginSpec spec;
        const std::filesystem::path exe_path(plugin_exe);
        spec.id  = exe_path.stem().string();
        spec.exe = exe_path;
        spec.handshake_timeout_ms = 10000;

        // Semicolon separated, for running the demo plugin in its UI mode while bringing this up.
        const std::string plugin_args = env_string("ORCASLICER_PLUGIN_ARGS");
        for (size_t start = 0; start < plugin_args.size();) {
            const size_t end = plugin_args.find(';', start);
            spec.args.push_back(plugin_args.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos)
                break;
            start = end + 1;
        }

        s.plugin = std::make_unique<ph::Supervisor>(spec);
        // Plugin -> host: served on a supervisor worker thread, and the registry hops to the UI
        // thread for anything that has to be there.
        s.plugin->set_request_handler([registry = s.registry.get()](const std::string& name,
                                                                    const std::string& args) {
            return registry->call(name, args);
        });

        s.start_event_writer();
        s.port.set_event_sink([&s](const std::string& topic, const std::string& payload) {
            s.enqueue_event(topic, payload);
        });

        std::string err;
        const bool  ok = s.plugin->start(&err);
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] plugin " << plugin_exe << " start ok=" << ok
                                << " err=" << err << " status=" << s.plugin->status_json();
    } else {
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] no ORCASLICER_PLUGIN_EXE set, host only";
    }

    s.started = true;
    BOOST_LOG_TRIVIAL(info) << "[plugin_host] started with " << s.registry->size()
                            << " capabilities: " << s.registry->describe_json();

    if (env_flag("ORCASLICER_PLUGIN_HOST_SELFTEST"))
        run_selftest(*s.registry, s.plugin.get(), s.port);

    return true;
}

void stop()
{
    HostState& s = state();
    if (!s.started)
        return;

    if (s.plugin) {
        s.plugin->stop();
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] plugin stopped, status=" << s.plugin->status_json();
        s.stop_event_writer();
        s.port.set_event_sink(nullptr);
        s.plugin.reset();
    }
    // Detach the port before the objects it points at go away.
    if (s.registry)
        s.registry->set_host_port(nullptr);
    s.registry.reset();
    s.http.reset();
    s.settings.reset();
    s.started = false;
    BOOST_LOG_TRIVIAL(info) << "[plugin_host] stopped";
}

bool running()
{
    return state().started;
}

std::string status_json()
{
    HostState& s = state();
    json out;
    out["running"] = s.started;
    out["capabilities"] = s.registry ? s.registry->size() : 0;
    out["plugin"] = s.plugin ? json::parse(s.plugin->status_json(), nullptr, false) : json(nullptr);
    return out.dump();
}

} // namespace plugin_host
