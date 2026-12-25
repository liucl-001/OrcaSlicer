#include "slicer_rpc/SlicerRpcHost.hpp"

// The wx headers below need the Win32 declarations first; the GUI target gets
// these through its precompiled header, this library does not.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#endif

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <wx/app.h>
#include <wx/event.h>
#include <wx/thread.h>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "slic3r/GUI/BackgroundSlicingProcess.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"

namespace Slic3r {
namespace GUI {

namespace {

using json = nlohmann::json;

constexpr int DEFAULT_SLICE_TIMEOUT_S = 1800;

// Runs fn on the GUI thread and returns its result. Safe to call from an HTTP
// worker thread: wxTheApp->CallAfter queues the call onto the main loop, and
// exceptions (including RpcError) are rethrown in the caller.
template<typename Fn>
auto run_on_main(Fn &&fn) -> decltype(fn())
{
    using R = decltype(fn());
    if (wxTheApp == nullptr || wxIsMainThread())
        return fn();

    auto task    = std::make_shared<std::function<R()>>(std::forward<Fn>(fn));
    auto promise = std::make_shared<std::promise<R>>();
    auto future  = promise->get_future();
    wxTheApp->CallAfter([task, promise]() {
        try {
            if constexpr (std::is_void_v<R>) {
                (*task)();
                promise->set_value();
            } else {
                promise->set_value((*task)());
            }
        } catch (...) {
            promise->set_exception(std::current_exception());
        }
    });
    return future.get();
}

Plater *require_plater()
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        throw RpcError(-32001, "plater is not available yet");
    return plater;
}

json collect_presets(const PresetCollection &collection)
{
    json out = json::array();
    for (const Preset &preset : collection.get_presets())
        out.push_back(json{{"name", preset.name}, {"system", preset.is_system}});
    return out;
}

} // namespace

class SlicerRpcHostGui : public SlicerRpcHost
{
public:
    json call_method(const std::string &method, const json &params) override
    {
        if (method == "model.load")
            return model_load(params);
        if (method == "model.info")
            return model_info(params);
        if (method == "preset.list")
            return preset_list(params);
        if (method == "preset.set")
            return preset_set(params);
        if (method == "slice.run")
            return slice_run(params);
        if (method == "slice.cancel")
            return slice_cancel(params);
        if (method == "slice.status")
            return slice_status(params);
        throw RpcError(-32601, "unknown method: " + method);
    }

private:
    json model_load(const json &params)
    {
        std::vector<std::string> paths;
        if (params.contains("path") && params.at("path").is_string())
            paths.push_back(params.at("path").get<std::string>());
        if (params.contains("paths") && params.at("paths").is_array())
            for (const auto &item : params.at("paths"))
                if (item.is_string())
                    paths.push_back(item.get<std::string>());
        if (paths.empty())
            throw RpcError(-32602, "model.load needs 'path' or 'paths'");

        for (const std::string &path : paths) {
            if (!boost::filesystem::exists(path))
                throw RpcError(-32602, "no such file: " + path);
        }

        return run_on_main([paths]() -> json {
            Plater *plater = require_plater();
            // Same as File > New Project, then import like the user would.
            plater->new_project(true, true);

            std::vector<boost::filesystem::path> files;
            files.reserve(paths.size());
            for (const std::string &path : paths)
                files.emplace_back(path);

            const std::vector<size_t> plate_indices = plater->load_files(files);

            json objects = json::array();
            for (const ModelObject *object : plater->model().objects)
                objects.push_back(object->name);

            return json{
                {"files", files.size()},
                {"plates_loaded", plate_indices.size()},
                {"objects", std::move(objects)},
                {"plates", plater->get_partplate_list().get_plate_count()},
            };
        });
    }

    json model_info(const json &params)
    {
        (void)params;
        return run_on_main([]() -> json {
            Plater *plater  = require_plater();
            json    objects = json::array();
            for (const ModelObject *object : plater->model().objects)
                objects.push_back(object->name);

            return json{
                {"objects", std::move(objects)},
                {"plates", plater->get_partplate_list().get_plate_count()},
                {"export_scheduled", plater->is_export_gcode_scheduled()},
                {"project_file", plater->get_project_filename().ToStdString()},
            };
        });
    }

    json preset_list(const json &params)
    {
        std::string kind = params.value("type", std::string("all"));
        // Accept both the singular schema value and the plural result key.
        if (kind == "printers")
            kind = "printer";
        else if (kind == "processes")
            kind = "process";
        else if (kind == "filaments")
            kind = "filament";
        return run_on_main([kind]() -> json {
            PresetBundle *bundle = wxGetApp().preset_bundle;
            if (bundle == nullptr)
                throw RpcError(-32002, "preset bundle is not loaded");

            json out = json::object();
            if (kind == "all" || kind == "printer")
                out["printers"] = collect_presets(bundle->printers);
            if (kind == "all" || kind == "process")
                out["processes"] = collect_presets(bundle->prints);
            if (kind == "all" || kind == "filament")
                out["filaments"] = collect_presets(bundle->filaments);
            return out;
        });
    }

    // Switches the selected printer/process/filament presets the way the
    // dropdowns do, then applies them to the plater. A single 'filament' name
    // goes to every extruder, a list is assigned extruder by extruder.
    json preset_set(const json &params)
    {
        return run_on_main([params]() -> json {
            PresetBundle *bundle = wxGetApp().preset_bundle;
            if (bundle == nullptr)
                throw RpcError(-32002, "preset bundle is not loaded");

            // Validate up front: select_preset_by_name() silently falls back to
            // the first visible preset when the name is unknown.
            auto require = [](PresetCollection &collection, const std::string &name, const char *kind) {
                if (collection.find_preset(name) == nullptr)
                    throw RpcError(-32008, std::string("unknown ") + kind + " preset: " + name);
            };

            std::string              printer;
            std::string              process;
            std::vector<std::string> filaments;

            if (params.contains("printer")) {
                if (!params.at("printer").is_string())
                    throw RpcError(-32602, "'printer' must be a string");
                printer = params.at("printer").get<std::string>();
                require(bundle->printers, printer, "printer");
            }
            if (params.contains("process")) {
                if (!params.at("process").is_string())
                    throw RpcError(-32602, "'process' must be a string");
                process = params.at("process").get<std::string>();
                require(bundle->prints, process, "process");
            }
            if (params.contains("filament")) {
                if (const json &value = params.at("filament"); value.is_string()) {
                    filaments.push_back(value.get<std::string>());
                } else if (value.is_array()) {
                    for (const json &item : value) {
                        if (!item.is_string())
                            throw RpcError(-32602, "'filament' must be a string or an array of strings");
                        filaments.push_back(item.get<std::string>());
                    }
                } else {
                    throw RpcError(-32602, "'filament' must be a string or an array of strings");
                }
                for (const std::string &name : filaments)
                    require(bundle->filaments, name, "filament");
            }

            if (!printer.empty())
                bundle->printers.select_preset_by_name(printer, true);
            if (!process.empty())
                bundle->prints.select_preset_by_name(process, true);
            if (!filaments.empty()) {
                if (filaments.size() == 1) {
                    if (bundle->filament_presets.empty())
                        bundle->filament_presets.emplace_back();
                    for (std::string &slot : bundle->filament_presets)
                        slot = filaments.front();
                } else {
                    for (size_t i = 0; i < filaments.size(); ++i) {
                        if (i < bundle->filament_presets.size())
                            bundle->filament_presets[i] = filaments[i];
                        else
                            bundle->filament_presets.push_back(filaments[i]);
                    }
                }
            }

            // Push the new selection into the plater, like the preset dropdowns do.
            wxGetApp().load_current_presets();

            json actual_filaments = json::array();
            for (const std::string &name : bundle->filament_presets)
                actual_filaments.push_back(name);

            // The GUI overrides a selection that is incompatible with the rest
            // of the configuration, so report what actually ended up selected.
            const std::string actual_printer = bundle->printers.get_selected_preset_name();
            const std::string actual_process = bundle->prints.get_selected_preset_name();
            bool              applied        = printer.empty() || actual_printer == printer;
            applied = applied && (process.empty() || actual_process == process);
            applied = applied && (filaments.empty() || (actual_filaments.size() > 0 && actual_filaments[0] == filaments.front()));

            json out{
                {"printer", actual_printer},
                {"process", actual_process},
                {"filaments", std::move(actual_filaments)},
                {"applied", applied},
            };
            if (!applied)
                out["requested"] = json{{"printer", printer}, {"process", process}, {"filaments", filaments}};
            return out;
        });
    }

    json slice_run(const json &params)
    {
        const std::string output    = params.value("output", std::string());
        const int         timeout_s = params.value("timeout_s", DEFAULT_SLICE_TIMEOUT_S);
        const int         plate     = params.value("plate", 0);
        if (output.empty())
            throw RpcError(-32602, "slice.run needs 'output' (path of the G-code to write)");
        if (timeout_s <= 0)
            throw RpcError(-32602, "'timeout_s' must be positive");

        run_on_main([this, output, plate]() {
            Plater *plater = require_plater();
            if (plater->model().objects.empty())
                throw RpcError(-32003, "no model loaded");
            if (plater->is_export_gcode_scheduled())
                throw RpcError(-32004, "another export is already scheduled");
            if (plate > 0) {
                // The export works on the current plate, so select it first.
                const int count = plater->get_partplate_list().get_plate_count();
                if (plate > count)
                    throw RpcError(-32602, "plate " + std::to_string(plate) + " does not exist, the project has " + std::to_string(count));
                if (plater->get_partplate_list().get_curr_plate_index() != plate - 1)
                    plater->get_partplate_list().select_plate(plate - 1);
            }
            m_cancelled = false;
            if (!plater->export_gcode_to_file(output, true))
                throw RpcError(-32005, "cannot start the export");
        });

        // The export runs on the slicing background thread and reports back to
        // the GUI thread; poll the plater instead of listening for its event,
        // which is defined inside Plater.cpp and not exported across modules.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_s);
        bool       started  = false;
        for (;;) {
            const auto state = run_on_main([]() -> std::pair<bool, bool> {
                Plater *plater = require_plater();
                return {plater->is_export_gcode_scheduled(), plater->background_process().running()};
            });
            const bool busy = state.first || state.second;
            started = started || busy;
            // A cancelled run stops the worker but leaves the export path set
            // until the plater's completion handler resets it, so wait for both
            // flags to drop before reporting.
            if (started && !busy)
                break;
            if (m_cancelled && !state.second)
                break;
            if (std::chrono::steady_clock::now() >= deadline)
                throw RpcError(-32006, "slice did not finish within " + std::to_string(timeout_s) + "s");
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }

        if (m_cancelled)
            throw RpcError(-32010, "slice was cancelled");

        // The written name is not always the requested one: a file name
        // template is expanded through the print statistics, and a
        // post-processing script may rename the file. Report what is on disk.
        std::vector<boost::filesystem::path> written;
        boost::system::error_code            ec;
        if (boost::filesystem::exists(output, ec) && !ec) {
            written.emplace_back(output);
        } else {
            const boost::filesystem::path requested(output);
            const std::string             stem = requested.stem().string();
            const boost::filesystem::path dir  = requested.parent_path();
            boost::filesystem::directory_iterator it(dir, ec), end;
            if (!ec) {
                for (; it != end; it.increment(ec)) {
                    if (ec)
                        break;
                    boost::filesystem::path candidate = it->path();
                    if (!boost::filesystem::is_regular_file(candidate, ec) || ec)
                        continue;
                    const std::string candidate_stem = candidate.stem().string();
                    if (candidate_stem.size() < stem.size() || candidate_stem.compare(0, stem.size(), stem) != 0)
                        continue;
                    written.emplace_back(std::move(candidate));
                }
            }
        }

        if (written.empty())
            throw RpcError(-32007, "the export finished but no G-code was written to " + output);

        json files = json::array();
        for (const boost::filesystem::path &path : written) {
            json entry{{"path", path.string()}};
            const boost::uintmax_t size = boost::filesystem::file_size(path, ec);
            if (!ec)
                entry["size"] = size;
            files.push_back(std::move(entry));
        }

        json out{
            {"gcode", written.front().string()},
            {"exists", true},
            {"size", boost::filesystem::file_size(written.front(), ec)},
            {"files", std::move(files)},
        };
        return out;
    }

    // Stops the background slicing/export the way the GUI does: stop the worker
    // thread and drop the export path so the automatic background processing is
    // enabled again. reset_export() is a no-op while the thread is still alive,
    // in which case the plater's completion handler clears the path.
    json slice_cancel(const json &params)
    {
        (void)params;
        return run_on_main([this]() -> json {
            Plater *plater  = require_plater();
            auto   &process = plater->background_process();
            const bool was_scheduled = process.is_export_scheduled();
            const bool was_running   = process.running();
            m_cancelled = true;
            const bool stopped = was_running || was_scheduled ? (process.stop(), true) : false;
            process.reset_export();
            return json{
                {"export_was_scheduled", was_scheduled},
                {"was_running", was_running},
                {"stopped", stopped},
            };
        });
    }

    json slice_status(const json &params)
    {
        (void)params;
        return run_on_main([]() -> json {
            Plater     *plater  = require_plater();
            auto       &process = plater->background_process();
            return json{
                {"export_scheduled", plater->is_export_gcode_scheduled()},
                {"running", process.running()},
                {"current_plate", plater->get_partplate_list().get_curr_plate_index() + 1},
                {"plate_count", plater->get_partplate_list().get_plate_count()},
            };
        });
    }

    // Set by slice.cancel so a concurrent slice.run can report the cancel
    // instead of a missing output file.
    std::atomic<bool> m_cancelled{false};
};

std::unique_ptr<SlicerRpcHost> create_gui_rpc_host()
{
    return std::make_unique<SlicerRpcHostGui>();
}

} // namespace GUI
} // namespace Slic3r
