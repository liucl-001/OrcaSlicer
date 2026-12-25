#include "PluginHost.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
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
#include "PluginsHost.hpp"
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

struct PendingEvent {
    std::string plugin_id; // empty: every plugin
    std::string topic;
    std::string payload;
};

struct HostState {
    bool                                    started = false;
    GuiHostPort                             port;
    std::unique_ptr<ph::SettingsStore>      settings;
    std::unique_ptr<ph::HttpClient>         http;
    std::unique_ptr<ph::CapabilityRegistry> registry;
    std::unique_ptr<ph::PluginsHost>        plugins;

    // Events are queued by the UI thread and written by this thread: a wx handler must never block on
    // a socket, and a plugin must never see two frames interleaved.
    std::mutex                        event_mu;
    std::condition_variable           event_cv;
    std::deque<PendingEvent>          events;
    std::thread                       event_writer;
    bool                              event_stop = false;

    std::mutex                plugin_event_mu;
    std::deque<std::string>   plugin_events;

    // App state the plugins did not ask for. Polled through the registry (which hops to the UI
    // thread) and pushed out as events, so a plugin stays in step with the user without having to
    // poll the host itself — the alternative, every plugin polling, multiplies UI work by plugins.
    std::thread       watcher;
    std::atomic<bool> watcher_stop{false};
    int               last_plate = -1;

    void start_watcher()
    {
        watcher = std::thread([this] {
            while (!watcher_stop.load()) {
                for (int tick = 0; tick < 3 && !watcher_stop.load(); ++tick)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (watcher_stop.load() || !registry)
                    continue;
                const ph::RpcResult result =
                    registry->call("data.document.current_plate_index", "null", 2000);
                if (!result.ok)
                    continue;
                const json parsed = json::parse(result.data, nullptr, false);
                if (!parsed.is_number_integer())
                    continue;
                const int index = parsed.get<int>();
                if (index == last_plate)
                    continue;
                const int previous = last_plate;
                last_plate         = index;
                // Nothing to report until we know where we started: the first reading is the baseline.
                if (previous >= 0) {
                    BOOST_LOG_TRIVIAL(info) << "[plugin_host] plate changed " << previous << " -> "
                                            << index;
                    enqueue_event("", "app.plate.changed",
                                  json{{"index", index}, {"previous", previous}}.dump());
                } else {
                    BOOST_LOG_TRIVIAL(info) << "[plugin_host] plate baseline " << index;
                }
            }
        });
    }

    void stop_watcher()
    {
        watcher_stop.store(true);
        if (watcher.joinable())
            watcher.join();
    }

    void start_event_writer()
    {
        event_writer = std::thread([this] {
            for (;;) {
                PendingEvent item;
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
                if (plugins)
                    plugins->send_event(item.plugin_id, item.topic, item.payload);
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

    void enqueue_event(std::string plugin_id, std::string topic, std::string payload)
    {
        {
            std::lock_guard<std::mutex> lock(event_mu);
            if (event_stop)
                return;
            events.push_back(PendingEvent{std::move(plugin_id), std::move(topic), std::move(payload)});
        }
        event_cv.notify_one();
    }

    // Events a plugin raised on its own initiative. Nothing in the app subscribes to them yet, so the
    // log is the delivery, and the ring keeps the last few for whoever inspects a running instance.
    void note_plugin_event(const std::string& plugin_id, const std::string& topic, const std::string& payload)
    {
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] event from " << plugin_id << " " << topic << " "
                                << (payload.size() > 200 ? payload.substr(0, 200) + "..." : payload);
        std::lock_guard<std::mutex> lock(plugin_event_mu);
        plugin_events.push_back(plugin_id + " " + topic + " " + payload);
        while (plugin_events.size() > 32)
            plugin_events.pop_front();
    }
};

HostState& state()
{
    static HostState instance;
    return instance;
}

// Runs a few capability calls off the UI thread and logs what came back. This is the in-app check
// that the whole path works: worker thread -> affinity hop -> UI thread -> plater, per plugin, and it
// costs nothing when disabled.
void run_selftest(ph::CapabilityRegistry& registry, ph::PluginsHost* plugins, GuiHostPort& port)
{
    std::thread([&registry, plugins, &port] {
        const char* names[] = {"data.app.versions", "data.paths.temp",
                               "data.document.current_plate_index",
                               "data.document.default_gcode_file_name"};
        for (const char* name : names) {
            const ph::RpcResult result = registry.call(name, "null", 5000);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest " << name
                                    << " -> ok=" << result.ok << " code=" << result.code
                                    << " data=" << result.data << " msg=" << result.message;
        }
        if (plugins == nullptr)
            return;

        for (const std::string& id : plugins->ids()) {
            const ph::RpcResult echo = plugins->call(id, "echo", R"({"from":"app"})", 5000);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest plugin " << id
                                    << " echo -> ok=" << echo.ok << " data=" << echo.data
                                    << " msg=" << echo.message;
        }

        // The UI round trip: the plugin asked for a tab, so wait for its button and click it. That
        // sends a "ui.control" event back to that plugin, which answers by pushing a new label.
        std::vector<std::tuple<int, std::string, std::string>> buttons;
        for (int waited = 0; waited < 100 && buttons.empty(); ++waited) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            buttons = port.plugin_buttons();
        }
        if (buttons.empty()) {
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest found no plugin button (no UI plugin?)";
            return;
        }
        const auto& [tab, id, owner] = buttons.front();
        // A host capability, asked with the owner as caller: the port then also proves it accepts the
        // plugin that owns the tab.
        const ph::RpcResult title =
            registry.call("data.ui.tab.title", json{{"index", tab}}.dump(), 5000, owner);
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest tab " << tab << " owner=" << owner
                                << " title=" << title.data << " button=" << id;
        const bool clicked = port.simulate_control_click(tab, id);
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest clicked '" << id << "' on tab " << tab
                                << " ok=" << clicked;

        // Ownership is enforced, not just recorded: the first plugin must not be able to touch the
        // second one's tab. Only runs when there are two plugins to tell apart.
        for (const auto& [other_tab, other_id, other_owner] : port.plugin_buttons()) {
            if (other_owner.empty() || other_owner == owner)
                continue;
            const ph::RpcResult denied =
                registry.call("command.ui.control.set_value",
                              json{{"tab", other_tab}, {"id", other_id}, {"value", "hijacked"}}.dump(),
                              5000, owner);
            BOOST_LOG_TRIVIAL(info) << "[plugin_host] selftest cross-plugin write of tab " << other_tab
                                    << " as " << owner << " -> ok=" << denied.ok
                                    << " msg=" << denied.message;
            break;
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
    const boost::filesystem::path host_dir = data_dir / "plugin_host";
    const boost::filesystem::path settings_path = host_dir / "settings.json";
    const boost::filesystem::path manifest_path = host_dir / "plugins.json";
    boost::system::error_code     ec;
    boost::filesystem::create_directories(host_dir, ec);
    if (ec)
        BOOST_LOG_TRIVIAL(warning) << "[plugin_host] cannot create " << host_dir << ": " << ec.message();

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

    // Which plugin processes to run: a manifest in the data directory, so a user can add or remove a
    // plugin without a rebuild. ORCASLICER_PLUGIN_EXE stays as the one-plugin shortcut for tests and
    // for the very first run.
    s.plugins = std::make_unique<ph::PluginsHost>();
    // Shared-mode plugins publish where they can be found, and every window of this app looks in the
    // same place; keeping it under the data directory (not temp) is what lets a service survive a
    // restart of one window and be picked up by the next.
    s.plugins->set_endpoint_dir(std::filesystem::path(host_dir.string()));

    std::vector<ph::PluginEntry> entries;
    if (boost::filesystem::exists(manifest_path)) {
        std::string err;
        if (!s.plugins->load_manifest(std::filesystem::path(manifest_path.string()), &err))
            BOOST_LOG_TRIVIAL(error) << "[plugin_host] manifest " << manifest_path << ": " << err;
        entries = s.plugins->entries();
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] manifest " << manifest_path << " lists "
                                << entries.size() << " plugin(s)";
    } else if (const std::string plugin_exe = env_string("ORCASLICER_PLUGIN_EXE");
               !plugin_exe.empty()) {
        ph::PluginEntry entry;
        const std::filesystem::path exe_path(plugin_exe);
        entry.id  = exe_path.stem().string();
        entry.exe = exe_path;

        // Semicolon separated, for running the demo plugin in its UI mode while bringing this up.
        const std::string plugin_args = env_string("ORCASLICER_PLUGIN_ARGS");
        for (size_t start = 0; start < plugin_args.size();) {
            const size_t end = plugin_args.find(';', start);
            entry.args.push_back(plugin_args.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
        entries.push_back(std::move(entry));
        s.plugins->set_entries(entries);
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] no manifest, using ORCASLICER_PLUGIN_EXE";
    } else {
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] no manifest and no ORCASLICER_PLUGIN_EXE, host only";
    }

    if (!entries.empty()) {
        // Plugin -> host: served on a supervisor worker thread and carrying the caller id, so the
        // registry knows who is asking (tab ownership, attribution) and can hop to the UI thread for
        // anything that has to be there.
        s.plugins->set_request_handler([registry = s.registry.get()](const std::string& plugin_id,
                                                                     const std::string& name,
                                                                     const std::string& args) {
            return registry->call(name, args, -1, plugin_id);
        });

        s.start_event_writer();
        s.port.set_event_sink([&s](const std::string& plugin_id, const std::string& topic,
                                   const std::string& payload) {
            s.enqueue_event(plugin_id, topic, payload);
        });

        // Plugin -> host events: the app has no consumer for plugin-defined topics yet, so they go to
        // the log (and the ring below) rather than back into enqueue_event, which is the host-to-plugin
        // direction and would echo them straight back to every plugin.
        s.plugins->set_event_handler([&s](const std::string& plugin_id, const std::string& topic,
                                          const std::string& payload) {
            s.note_plugin_event(plugin_id, topic, payload);
        });

        s.plugins->start_all();
        s.start_watcher();
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] plugins started, status=" << s.plugins->status_json();
    }

    s.started = true;
    BOOST_LOG_TRIVIAL(info) << "[plugin_host] started with " << s.registry->size()
                            << " capabilities: " << s.registry->describe_json();

    if (env_flag("ORCASLICER_PLUGIN_HOST_SELFTEST"))
        run_selftest(*s.registry, s.plugins.get(), s.port);

    return true;
}

void stop()
{
    HostState& s = state();
    if (!s.started)
        return;

    if (s.plugins) {
        s.stop_watcher();
        s.plugins->stop_all();
        BOOST_LOG_TRIVIAL(info) << "[plugin_host] plugins stopped, status=" << s.plugins->status_json();
        s.stop_event_writer();
        s.port.set_event_sink(nullptr);
        s.plugins.reset();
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
    out["plugins"] = s.plugins ? json::parse(s.plugins->status_json(), nullptr, false) : json(nullptr);
    return out.dump();
}

} // namespace plugin_host
