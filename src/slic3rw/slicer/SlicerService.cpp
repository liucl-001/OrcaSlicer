// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

#include "SlicerService.hpp"

// wx needs the Win32 declarations before its own headers; this library does not
// get them from the GUI target's precompiled header.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// wx/msw/wrapcctl.h derives a struct from HDITEM, which lives here. With
// WIN32_LEAN_AND_MEAN windows.h leaves the common controls out, so pull them in.
#include <commctrl.h>
#endif

#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <future>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>

#include <wx/app.h>
#include <wx/event.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/BackgroundSlicingProcess.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Jobs/Worker.hpp"
#include "libslic3r/GCode/Thumbnails.hpp"

#include "GcodeThumbnail.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"

#include <cmath>
#include <map>
#include <set>

namespace fs = boost::filesystem;
using nlohmann::json;

namespace slic3rw {

/** A request path, decoded from the UTF-8 that JSON carries, and the reverse for paths handed back
 *  out. Declared here because the document and object handlers are the first users; the definitions
 *  sit with the other path helpers further down. */
static fs::path    path_from_utf8(const std::string &text);
static std::string utf8_from_path(const fs::path &path);
/** The path the slicer is given for a request path: the same file, or an ASCII-root copy of it. */
static fs::path    stage_model_for_slicer(const fs::path &source);
static fs::path    ascii_staging_root();

namespace {

// The GUI thread and the wxApp that owns the main loop, captured on the main
// thread. Reading wxTheApp from an HTTP worker is not dependable: the global
// only holds when the app was installed through wxIMPLEMENT_APP, which we
// deliberately do not use.
std::thread::id g_gui_thread;
wxApp        *g_wx_app = nullptr;

bool on_gui_thread() { return std::this_thread::get_id() == g_gui_thread; }

/** Temporary diagnostic: prints a job stage to stderr so a hang can be located from the log instead
 *  of guessed at. Enabled by SLIC3RW_TRACE=1. */
void job_trace(const char *stage)
{
    static const bool on = std::getenv("SLIC3RW_TRACE") != nullptr;
    if (!on)
        return;
    std::fprintf(stderr, "[job] %s\n", stage);
    std::fflush(stderr);
}

void job_trace(const std::string &stage) { job_trace(stage.c_str()); }

// Runs fn on the GUI thread and returns its result. The HTTP threads and the
// job thread use this for every call into the plater: none of that code is
// thread safe, and CallAfter is the only queue the main loop drains.
template<typename Fn>
auto run_on_main(Fn &&fn) -> decltype(fn())
{
    using R = decltype(fn());
    if (on_gui_thread())
        return fn();

    auto task    = std::make_shared<std::function<R()>>(std::forward<Fn>(fn));
    auto promise = std::make_shared<std::promise<R>>();
    auto future  = promise->get_future();
    wxApp *app   = g_wx_app != nullptr ? g_wx_app : wxTheApp;
    if (app == nullptr)
        throw RpcError(-32603, "no wxApp: the GUI thread is gone");
    app->CallAfter([task, promise]() {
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

Slic3r::GUI::Plater *require_plater()
{
    Slic3r::GUI::Plater *plater = Slic3r::GUI::wxGetApp().plater();
    if (plater == nullptr)
        throw RpcError(-32001, "no document: the plater is not available");
    return plater;
}

Slic3r::PresetBundle *require_presets()
{
    Slic3r::PresetBundle *bundle = Slic3r::GUI::wxGetApp().preset_bundle;
    if (bundle == nullptr)
        throw RpcError(-32001, "no presets: the preset bundle is not loaded");
    return bundle;
}

json bbox_to_json(const Slic3r::BoundingBoxf3 &box)
{
    if (box.defined)
        return json{{"min", {box.min.x(), box.min.y(), box.min.z()}},
                    {"max", {box.max.x(), box.max.y(), box.max.z()}}};
    return json{{"min", {0.0, 0.0, 0.0}}, {"max", {0.0, 0.0, 0.0}}};
}

// Works for DynamicPrintConfig and for ModelConfig, which both expose keys() and
// option() but share no common base.
template<typename Config>
json config_to_json(const Config &config)
{
    json out = json::object();
    for (const std::string &key : config.keys()) {
        const Slic3r::ConfigOption *opt = config.option(key);
        if (opt != nullptr)
            out[key] = opt->serialize();
    }
    return out;
}

const char *preset_kind_name(Slic3r::Preset::Type type)
{
    switch (type) {
    case Slic3r::Preset::TYPE_PRINTER: return "printer";
    case Slic3r::Preset::TYPE_PRINT: return "process";
    case Slic3r::Preset::TYPE_FILAMENT: return "filament";
    default: return "other";
    }
}

} // namespace

void SlicerService::note_gui_thread(void *wx_app)
{
    g_gui_thread = std::this_thread::get_id();
    g_wx_app     = static_cast<wxApp *>(wx_app);
}

SlicerService::SlicerService()
    : m_alive(std::make_shared<bool>(true))
{
    // Slice progress is published by the background slicing process as an event
    // on the plater. Forward it so the UI can draw a bar without polling.
    if (Slic3r::GUI::Plater *plater = Slic3r::GUI::wxGetApp().plater()) {
        // Nothing is drawn behind the canvas here, so the plater must not try to repaint it: those
        // calls stall the GUI thread the whole service is queued on.
        plater->set_headless(true);
        plater->Bind(Slic3r::GUI::EVT_SLICING_UPDATE, [this](Slic3r::SlicingStatusEvent &e) {
            this->set_progress(e.status.text, e.status.percent);
            // The running job reports the same numbers, so a page polling job.status sees them too.
            std::lock_guard<std::mutex> lock(m_job_mutex);
            if (m_job.state == "running" && e.status.percent >= 0) {
                m_job.percent = e.status.percent;
                m_job.phase   = e.status.text;
            }
        });
    }
}

SlicerService::~SlicerService()
{
    // Watcher threads hold a weak reference to this flag; clearing it first
    // means none of them can touch the service while it is being torn down.
    if (m_alive)
        *m_alive = false;
    shutdown();
}

void SlicerService::set_emitter(EventEmitter emitter)
{
    m_emitter = std::move(emitter);
}

void SlicerService::emit(const std::string &event, const json &data)
{
    if (m_emitter)
        m_emitter(event, data);
}

void SlicerService::set_progress(const std::string &phase, int percent)
{
    {
        std::lock_guard<std::mutex> lock(m_job_mutex);
        if (m_job.state != "running")
            return;
        m_job.phase   = phase;
        m_job.percent = percent;
        emit("slice_progress", json{{"job", m_job.id}, {"phase", phase}, {"percent", percent}});
    }
}

void SlicerService::shutdown()
{
    m_cancel = true;
    if (m_worker.joinable())
        m_worker.join();
}

json SlicerService::call(const std::string &method, const json &params)
{
    const json &p = params.is_null() ? json::object() : params;

    if (method == "document.new")        return document_new(p);
    if (method == "document.open")       return document_open(p);
    if (method == "document.save")       return document_save(p);
    if (method == "document.state")      return document_state(p);
    if (method == "plate.list")          return plate_list(p);
    if (method == "plate.select")        return plate_select(p);
    if (method == "plate.add")           return plate_add(p);
    if (method == "plate.remove")        return plate_remove(p);
    if (method == "plate.duplicate")     return plate_duplicate(p);
    if (method == "plate.rename")        return plate_rename(p);
    if (method == "plate.bed")           return plate_bed(p);
    if (method == "bed.texture")         return bed_texture(p);
    if (method == "object.add_file")     return object_add_file(p);
    if (method == "object.remove")       return object_remove(p);
    if (method == "object.duplicate")    return object_duplicate(p);
    if (method == "object.transform")    return object_transform(p);
    if (method == "object.arrange")      return object_arrange(p);
    if (method == "object.add_instance") return object_add_instance(p);
    if (method == "object.remove_instance") return object_remove_instance(p);
    if (method == "object.orient")       return object_orient(p);
    if (method == "object.split")        return object_split(p);
    if (method == "object.layer_height") return object_layer_height(p);
    if (method == "object.info")         return object_info(p);
    if (method == "object.mesh")         return object_mesh(p);
    if (method == "object.set_filament") return object_set_filament(p);
    if (method == "preset.list")         return preset_list(p);
    if (method == "preset.set")          return preset_set(p);
    if (method == "preset.schema")       return preset_schema(p);
    if (method == "printer.list")        return printer_list(p);
    if (method == "filament.slots")      return filament_slots(p);
    if (method == "filament.set")        return filament_set(p);
    if (method == "config.get")          return config_get(p);
    if (method == "config.set")          return config_set(p);
    if (method == "shadow.state")        return shadow_state(p);
    if (method == "shadow.commit")       return shadow_commit(p);
    if (method == "shadow.discard")      return shadow_discard(p);
    if (method == "slice.start")         return slice_start(p);
    if (method == "job.status")          return job_status(p);
    if (method == "job.cancel")          return job_cancel(p);
    if (method == "job.result")          return job_result(p);
    if (method == "supports.preview")    return supports_preview(p);
    if (method == "overhang.preview")    return overhang_preview(p);
    if (method == "seam.preview")        return seam_preview(p);
    if (method == "layer.preview")       return layer_preview(p);
    if (method == "toolpath.preview")    return toolpath_preview(p);
    if (method == "gcode.thumbnail")     return gcode_thumbnail(p);
    if (method == "gcode.statistics")    return gcode_statistics(p);
    if (method == "gcode.current")       return gcode_current(p);

    throw RpcError(-32601, "unknown method: " + method);
}

// ---------------------------------------------------------------- document

json SlicerService::document_new(const json &)
{
    return run_on_main([this]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        plater->new_project(true, true);
        // A new project brings its own presets; replaying the old shadow onto them would apply one
        // document's edits to another.
        m_shadow = Shadow{};
        shadow_changed();
        return json{{"plates", plater->get_partplate_list().get_plate_count()}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::document_open(const json &p)
{
    if (!p.contains("path") || !p.at("path").is_string())
        throw RpcError(-32602, "document.open needs 'path'");
    const std::string path = p.at("path").get<std::string>();
    if (!fs::exists(path_from_utf8(path)))
        throw RpcError(-32602, "no such file: " + path);

    const bool replace = p.value("replace", true);

    return run_on_main([this, path, replace]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (replace)
            plater->new_project(true, true);
        const std::vector<fs::path> files{stage_model_for_slicer(path_from_utf8(path))};
        const std::vector<size_t>   plates = plater->load_files(files);
        if (replace) {
            // A project carries its own printer, process and filament presets: the shadow belongs to
            // the document that was open before it.
            m_shadow = Shadow{};
            shadow_changed();
        }

        json objects = json::array();
        for (const Slic3r::ModelObject *object : plater->model().objects)
            objects.push_back(object->name);

        return json{
            {"path", path},
            {"plates_loaded", plates.size()},
            {"plates", plater->get_partplate_list().get_plate_count()},
            {"objects", std::move(objects)},
            {"rev", m_shadow.rev},
        };
    });
}

json SlicerService::document_save(const json &p)
{
    if (!p.contains("path") || !p.at("path").is_string())
        throw RpcError(-32602, "document.save needs 'path'");
    const std::string path = p.at("path").get<std::string>();

    return run_on_main([path]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        // A save destination is a request path too: the project has to land in a folder the user
        // named in their own language. The writer opens the file the same narrow way the loader does,
        // so a non-ASCII destination is written through the staging root and then moved into place.
        const fs::path     target = path_from_utf8(path);
        const std::wstring wide   = target.wstring();
        const bool plain = std::none_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0x7f; });
        fs::path write_to = target;
        const fs::path root = plain ? fs::path() : ascii_staging_root();
        if (!root.empty())
            write_to = root / path_from_utf8("project.3mf");
        if (!write_to.parent_path().empty())
            fs::create_directories(write_to.parent_path());
        if (plater->export_3mf(write_to) != 0)
            throw RpcError(-32003, "cannot write the project: " + path);
        if (write_to != target) {
            boost::system::error_code ec;
            if (!target.parent_path().empty())
                fs::create_directories(target.parent_path(), ec);
            fs::copy_file(write_to, target, fs::copy_options::overwrite_existing, ec);
            if (ec)
                throw RpcError(-32003, "cannot write the project: " + path);
            fs::remove(write_to, ec);
        }
        return json{{"path", path}, {"size", fs::file_size(target)}};
    });
}

json SlicerService::document_state(const json &)
{
    return run_on_main([this]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();

        // Settle the document once, before anybody can import into it. The plater the window creates
        // on start-up is not yet the one a "new project" produces, and the first import then lands on
        // a plate that is not the selected one — the plate bar shows two plates and the slice runs on
        // the empty one.
        if (!m_document_settled) {
            plater->new_project(true, true);
            m_document_settled = true;
        }

        json objects = json::array();
        int  index   = 0;
        for (const Slic3r::ModelObject *object : plater->model().objects) {
            const Slic3r::BoundingBoxf3 box = object->bounding_box_exact();
            // One object can sit on the plate several times. The page has to draw every copy, so each
            // instance carries its placement: a translate and the Z rotation libslic3r stores.
            json placements = json::array();
            for (const Slic3r::ModelInstance *instance : object->instances)
                placements.push_back(json{{"x", instance->get_offset().x()},
                                          {"y", instance->get_offset().y()},
                                          {"z", instance->get_offset().z()},
                                          {"rotation", instance->get_rotation()},
                                          {"scale", instance->get_scaling_factor()}});
            objects.push_back(json{
                {"id", index++},
                {"name", object->name},
                {"volumes", object->volumes.size()},
                {"instances", object->instances.size()},
                {"placements", std::move(placements)},
                {"bbox", bbox_to_json(box)},
            });
        }

        json presets = json{
            {"printer", ""}, {"process", ""}, {"filaments", json::array()}};
        if (Slic3r::PresetBundle *bundle = Slic3r::GUI::wxGetApp().preset_bundle) {
            presets["printer"] = bundle->printers.get_selected_preset_name();
            presets["process"] = bundle->prints.get_selected_preset_name();
            // One entry per extruder, and the extruders of a multi-material profile usually share
            // the same filament; a picker wants each name once.
            std::set<std::string> seen;
            for (const std::string &name : bundle->filament_presets)
                if (seen.insert(name).second)
                    presets["filaments"].push_back(name);
        }

        const Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();
        return json{
            {"plates", plates.get_plate_count()},
            {"current_plate", plates.get_curr_plate_index() + 1},
            {"objects", std::move(objects)},
            {"presets", std::move(presets)},
            {"project", plater->get_project_filename().ToStdString()},
        };
    });
}

// ------------------------------------------------------------------- plate

json SlicerService::plate_list(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::GUI::Plater      *plater = require_plater();
        Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();

        json out = json::array();
        for (int i = 0; i < plates.get_plate_count(); ++i) {
            Slic3r::GUI::PartPlate *plate = plates.get_plate(i);
            out.push_back(json{
                {"plate", i + 1},
                {"current", i == plates.get_curr_plate_index()},
                {"objects", plate == nullptr ? 0 : (int) plate->get_objects_on_this_plate().size()},
            });
        }
        return out;
    });
}

json SlicerService::plate_select(const json &p)
{
    if (!p.contains("plate") || !p.at("plate").is_number_integer())
        throw RpcError(-32602, "plate.select needs 'plate' (1-based)");
    const int plate = p.at("plate").get<int>();

    return run_on_main([this, plate]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        const int            count  = plater->get_partplate_list().get_plate_count();
        if (plate < 1 || plate > count)
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist, the document has " + std::to_string(count));
        if (plater->get_partplate_list().get_curr_plate_index() != plate - 1)
            plater->select_plate(plate - 1);
        // The current plate is document state every client reads, so a switch is announced like any
        // other edit: the plate bar of a second window must not keep pointing at the old one.
        shadow_changed();
        return json{{"plate", plate}, {"rev", m_shadow.rev}};
    });
}

// ------------------------------------------------------------------ object

json SlicerService::object_add_file(const json &p)
{
    for (const char *key : {"path", "format"})
        (void) key; // format is inferred from the extension; accepted and ignored
    if (!p.contains("path") || !p.at("path").is_string())
        throw RpcError(-32602, "object.add_file needs 'path'");
    const std::string path = p.at("path").get<std::string>();
    if (!fs::exists(path_from_utf8(path)))
        throw RpcError(-32602, "no such file: " + path);

    return run_on_main([this, path]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (!m_document_settled) {
            plater->new_project(true, true);
            m_document_settled = true;
        }
        const size_t before = plater->model().objects.size();
        const std::vector<fs::path> files{stage_model_for_slicer(path_from_utf8(path))};
        const std::vector<size_t>   plates = plater->load_files(files);
        json ids = json::array();
        for (size_t i = 0; i < plater->model().objects.size(); ++i)
            ids.push_back((int) i);
        shadow_changed();
        // A load drops the new object where the plate is free; with an object already there it lands
        // on top of it. The window follows an import with the same arrange pass, so the two models
        // end up side by side instead of inside each other. It finishes on the job worker and is
        // announced by `arrange.done`, exactly like the Arrange button.
        const bool arranging = before > 0 && ids.size() > before;
        if (arranging)
            start_arrange();
        return json{{"plates_loaded", plates.size()}, {"objects", std::move(ids)},
                    {"arranging", arranging}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_remove(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.remove needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([this, id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        plater->delete_object_from_model((size_t) id, true);
        plater->update();
        // Removing an object renumbers every object after it, so a stale view of the list is worse
        // than a stale value: the whole document view is announced as changed.
        shadow_changed();
        return json{{"removed", id}, {"objects", (int) plater->model().objects.size()}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::plate_add(const json &p)
{
    return run_on_main([this, p]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (!plater->can_add_plate())
            throw RpcError(-32004, "cannot add another plate to this document");
        const int index = plater->add_plate();
        if (index < 0)
            throw RpcError(-32004, "the plate was not added");
        (void) p; // 'type' and 'profile' are accepted for forward compatibility
        shadow_changed();
        return json{{"plate", plater->get_partplate_list().get_plate_count()},
                    {"index", index + 1}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_duplicate(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.duplicate needs 'id'");
    const int id    = p.at("id").get<int>();
    const int count = p.value("count", 1);
    if (count < 1)
        throw RpcError(-32602, "object.duplicate needs a positive 'count'");

    return run_on_main([this, id, count]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        Slic3r::Model       &model  = plater->model();
        if (id < 0 || (size_t) id >= model.objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");

        // Model::add_object(const ModelObject&) is the same deep copy the GUI's
        // clone path uses: volumes, instances and per-object config come along.
        const Slic3r::ModelObject *source = model.objects[(size_t) id];
        const double width = source->bounding_box_exact().size().x();

        json ids = json::array();
        for (int i = 0; i < count; ++i) {
            Slic3r::ModelObject *copy = model.add_object(*source);
            // Shift each copy clear of the previous one instead of dropping it
            // on top: no overlap to explain away, and object.arrange can still
            // tidy the plate afterwards.
            copy->translate((width + 5.0) * (i + 1), 0.0, 0.0);
            copy->name = source->name + "-copy";
            ids.push_back((int) (model.objects.size() - 1));
        }
        plater->update();
        shadow_changed();
        return json{{"ids", std::move(ids)},
                    {"objects", (int) model.objects.size()},
                    {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_transform(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.transform needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([this, id, p]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        Slic3r::ModelObject *object = plater->model().objects[(size_t) id];

        if (p.contains("translate") && p.at("translate").is_array() && p.at("translate").size() == 3) {
            const auto &t = p.at("translate");
            // Move the placement, not the mesh. Translating the object bakes the shift into the
            // vertices, so `document.state` keeps reporting the old placement, a second drag starts
            // from a drifted origin, and saving the project stores geometry that no longer matches
            // the file it came from. The instance offset is the one number every client reads back.
            if (object->instances.empty()) {
                object->translate(t[0].get<double>(), t[1].get<double>(), t[2].get<double>());
            } else {
                Slic3r::ModelInstance *instance = object->instances.front();
                const Slic3r::Vec3d    offset   = instance->get_offset();
                instance->set_offset(Slic3r::Vec3d(offset.x() + t[0].get<double>(),
                                                   offset.y() + t[1].get<double>(),
                                                   offset.z() + t[2].get<double>()));
            }
        }
        if (p.contains("scale") && p.at("scale").is_number())
            object->scale(p.at("scale").get<double>());
        // Angles cross the wire in degrees, the unit a person reads off a dialog; libslic3r wants
        // radians. Converting here keeps every client from having to remember.
        if (p.contains("rotate") && p.at("rotate").is_number())
            object->rotate(p.at("rotate").get<double>() * M_PI / 180.0, Slic3r::Z);

        plater->update();
        shadow_changed();
        return json{{"id", id}, {"bbox", bbox_to_json(object->bounding_box_exact())}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_arrange(const json &p)
{
    (void) p;
    return run_on_main([this]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (plater->model().objects.empty())
            throw RpcError(-32003, "no object to arrange");
        if (!plater->get_ui_job_worker().is_idle())
            throw RpcError(-32004, "another arrangement is already running");

        // Arrangement is a UI job: it runs on the job worker and finalises in
        // the main loop. Blocking the main thread until it is done would stop
        // the very loop that finalises it, so the call reports "started" and a
        // watcher announces the end as an event.
        start_arrange();

        return json{{"started", true}};
    });
}

json SlicerService::object_add_instance(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.add_instance needs 'id'");
    const int id    = p.at("id").get<int>();
    const int count = p.value("count", 1);

    return run_on_main([this, id, count]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        if (count <= 0)
            throw RpcError(-32602, "count has to be positive");

        Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
        const size_t         before = object->instances.size();
        for (int i = 0; i < count; ++i)
            object->add_instance();
        plater->update();
        shadow_changed();
        // A new instance lands on top of the first one; the arrange pass moves the copies into free
        // space, which is what the wx button does as well.
        start_arrange();
        return json{{"id", id}, {"instances", (int) object->instances.size()},
                    {"added", (int) (object->instances.size() - before)}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_remove_instance(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.remove_instance needs 'id'");
    const int id    = p.at("id").get<int>();
    const int count = p.value("count", 1);

    return run_on_main([this, id, count]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        if (count <= 0)
            throw RpcError(-32602, "count has to be positive");

        // One instance always stays: an object with no instance is not on the plate at all, and the
        // wx button is disabled in the same situation rather than deleting the last one.
        Slic3r::ModelObject *object  = plater->model().objects[(size_t) id];
        size_t               removed = 0;
        while (removed < (size_t) count && object->instances.size() > 1) {
            object->delete_instance(object->instances.size() - 1);
            ++removed;
        }
        plater->update();
        shadow_changed();
        return json{{"id", id}, {"instances", (int) object->instances.size()},
                    {"removed", (int) removed}, {"rev", m_shadow.rev}};
    });
}

/** Splits one object, the two ways the wx canvas offers: into separate objects (one per part) and
 *  into separate parts of the same object. Both are the upstream operations rather than a re-duction
 *  here — a split that keeps painting and layer ranges correct is a model operation, not a service
 *  one. */
json SlicerService::object_split(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.split needs 'id'");
    const int         id   = p.at("id").get<int>();
    const std::string mode = p.value("mode", std::string("objects"));

    return run_on_main([this, id, mode]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        const size_t before = plater->model().objects.size();

        if (mode == "parts") {
            Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
            if (object->volumes.empty() || !object->volumes.front()->is_splittable())
                throw RpcError(-32005, "the object is one part and cannot be split into parts");
            const Slic3r::PresetBundle *bundle = require_presets();
            const size_t filament_count = std::max<size_t>(1, bundle->filaments.size());
            const bool   keep_painting  = Slic3r::GUI::wxGetApp().app_config->get_bool("keep_painting");
            for (Slic3r::ModelVolume *volume : object->volumes)
                if (volume->is_splittable())
                    volume->split(filament_count, keep_painting);
        } else if (mode == "objects") {
            // The upstream split refuses (with a box nobody can answer here) when there is only one
            // part; the check up front turns that into a plain error for the caller.
            Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
            if (object->volumes.size() < 2)
                throw RpcError(-32005, "the object is one part and cannot be split into objects");
            plater->split_object(id, true);
        } else
            throw RpcError(-32602, "mode has to be 'objects' or 'parts'");

        plater->update();
        shadow_changed();
        return json{{"id", id}, {"mode", mode},
                    {"objects", (int) plater->model().objects.size()},
                    {"created", (int) plater->model().objects.size() - (int) before},
                    {"rev", m_shadow.rev}};
    });
}

/** Variable layer height, the part of the wx canvas that changes the layer height over a Z range of
 *  one object. The canvas draws it by hand; the model keeps it as layer ranges, so a range is what
 *  this call writes, in the same place the slicer reads it from. */
json SlicerService::object_layer_height(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.layer_height needs 'id'");
    const int    id     = p.at("id").get<int>();
    const double from   = p.value("from", 0.0);
    const double to     = p.value("to", 0.0);
    const double height = p.value("height", 0.0);
    const bool   clear  = p.value("clear", false);
    // Read-only form, so a panel can show the ranges without writing one: the same call answers both
    // questions because they are about the same thing.
    const bool   list   = p.value("list", false);

    return run_on_main([this, id, from, to, height, clear, list]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
        if (!list) {
            if (clear) {
                object->layer_config_ranges.clear();
            } else {
                if (to <= from)
                    throw RpcError(-32602, "'to' has to be above 'from'");
                if (height <= 0.0)
                    throw RpcError(-32602, "'height' has to be positive");
                // One range, keyed by its Z span: the same shape the canvas produces, so the slicer
                // treats a range set here and one set by hand identically.
                object->layer_config_ranges[Slic3r::t_layer_height_range{from, to}].set("layer_height", height);
            }
            plater->update();
            shadow_changed();
        }

        json ranges = json::array();
        for (const auto &entry : object->layer_config_ranges)
            ranges.push_back(json{{"from", entry.first.first}, {"to", entry.first.second},
                                  {"height", entry.second.opt_float("layer_height")}});
        return json{{"id", id}, {"ranges", std::move(ranges)}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_orient(const json &p)
{
    (void) p;
    return run_on_main([this]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (plater->model().objects.empty())
            throw RpcError(-32003, "no object to orient");
        if (!plater->get_ui_job_worker().is_idle())
            throw RpcError(-32004, "another job is already running");

        // Same shape as the arrange pass: a UI job on the worker, announced when it finishes.
        plater->orient();
        watch_ui_job("orient.done", "notice.oriented", "Orientation finished");
        return json{{"started", true}};
    });
}

/** Starts the arrange pass and watches for its end. Shared by the Arrange button and by an import
 *  that lands next to an existing model: both need the finished positions published, or the page
 *  keeps drawing the models where they were loaded. */
void SlicerService::start_arrange()
{
    // The wx Arrange menu carries a minimum object distance; a headless run never opened that menu,
    // so it stayed at 0 and imported models landed almost touching — which reads as one blob and
    // gives a slicer almost no room for a skirt. 10 mm is one of the distances that menu offers.
    run_on_main([]() {
        if (Slic3r::GUI::GLCanvas3D *canvas = require_plater()->get_current_canvas3D())
            canvas->get_arrange_settings().distance = 10.f;
        return true;
    });

    require_plater()->arrange();
    watch_ui_job("arrange.done", "notice.arranged", "Arrangement finished");
}

/** Watches a UI job and announces its end.
 *
 *  The job runs on the UI worker and finalises in the main loop, so whoever started it returns at
 *  once and the finished state — positions, orientations — has to be published afterwards. The
 *  notification goes through the notice centre rather than the page that asked, because the job
 *  finishes on its own schedule and the user may be looking somewhere else by then. */
void SlicerService::watch_ui_job(const std::string &event, const std::string &notice_key, const std::string &notice_text)
{
    std::weak_ptr<bool> alive = m_alive;
    std::thread([this, alive, event, notice_key, notice_text]() {
        while (!alive.expired()) {
            if (run_on_main([]() { return require_plater()->get_ui_job_worker().is_idle(); }))
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        if (alive.expired())
            return;
        run_on_main([]() { require_plater()->update(); });
        this->emit(event, json{{"ok", true}});
        if (!notice_key.empty())
            this->notice("success", notice_key, notice_text);
    }).detach();
}


json SlicerService::object_info(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.info needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        const Slic3r::ModelObject *object = plater->model().objects[(size_t) id];

        const Slic3r::TriangleMesh &mesh = object->mesh();
        return json{
            {"id", id},
            {"name", object->name},
            {"bbox", bbox_to_json(object->bounding_box_exact())},
            {"facets", mesh.facets_count()},
            {"volumes", object->volumes.size()},
            {"instances", object->instances.size()},
        };
    });
}

// ------------------------------------------------------------------ preset

/** A path that arrived over RPC, decoded properly. JSON carries UTF-8, but a boost::filesystem::path
 *  built from a narrow string on Windows decodes it with the ANSI code page instead — so a model in
 *  "C:\Users\张三\Desktop\零件.stl" becomes a path that does not exist, and the import fails with
 *  "no such file" while the file is plainly there. Every request path goes through here. */
static fs::path path_from_utf8(const std::string &text)
{
    if (text.empty())
        return fs::path();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    if (length <= 0)
        return fs::path(text);
    std::wstring wide(size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), wide.data(), length);
    return fs::path(wide);
}

/** The reverse: a path as UTF-8, which is what this service speaks. */
static std::string utf8_from_path(const fs::path &path)
{
    const std::wstring wide = path.wstring();
    if (wide.empty())
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
        return {};
    std::string text(size_t(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), int(wide.size()), text.data(), length, nullptr, nullptr);
    return text;
}

/** The root a model is copied into before the slicer sees it.
 *
 *  Decoding the request path is not enough: the slicer itself opens the file through the ANSI code
 *  page in places, so anything under a folder whose name is not ASCII fails half way through the
 *  load — with an error about a string, not about the file. A copy under an all-ASCII root removes
 *  that whole class of failure without touching how the slicer works. Chosen once; empty when no
 *  ASCII root can be written, in which case the original path is used unchanged. */
static fs::path ascii_staging_root()
{
    static const fs::path root = [] {
        std::vector<fs::path> candidates;
        wchar_t program_data[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"ProgramData", program_data, MAX_PATH))
            candidates.emplace_back(fs::path(program_data) / L"slic3rw-stage");
        candidates.emplace_back(fs::path(L"C:\\slic3rw-stage"));
        for (const fs::path &candidate : candidates) {
            const std::wstring wide = candidate.wstring();
            bool ascii = std::none_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0x7f; });
            if (!ascii)
                continue;
            boost::system::error_code ec;
            fs::create_directories(candidate, ec);
            if (!fs::is_directory(candidate, ec))
                continue;
            // A copy only has to outlive the load that reads it, so the copies of an earlier run are
            // dropped here. An hour of grace keeps a second instance's in-flight copy alive.
            const std::string own = std::to_string(GetCurrentProcessId());
            const std::time_t now = std::time(nullptr);
            for (fs::directory_iterator it(candidate, ec), end; !ec && it != end; it.increment(ec)) {
                const fs::path entry = it->path();
                if (entry.filename().string() == own)
                    continue;
                boost::system::error_code inner;
                const std::time_t written = fs::last_write_time(entry, inner);
                if (!inner && now - written > 3600)
                    fs::remove_all(entry, inner);
            }
            const fs::path mine = candidate / own;
            boost::system::error_code made;
            fs::create_directories(mine, made);
            return mine;
        }
        return fs::path();
    }();
    return root;
}

/** The path handed to the slicer for `source`: the same file when its path is already ASCII, a copy
 *  under the staging root otherwise. The copy keeps the original file name, because the slicer names
 *  the imported object after it — a hashed name would show up in the object list. */
static fs::path stage_model_for_slicer(const fs::path &source)
{
    const std::wstring wide = source.wstring();
    const bool ascii = std::none_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0x7f; });
    if (ascii)
        return source;

    const fs::path root = ascii_staging_root();
    if (root.empty())
        return source;

    const std::string name = utf8_from_path(source.filename());
    bool printable = !name.empty() && std::none_of(name.begin(), name.end(), [](unsigned char c) { return c >= 0x80; });
    std::string leaf = printable ? name : [&] {
        unsigned long long hash = 1469598103934665603ull;
        for (wchar_t c : wide)
            hash = (hash ^ (unsigned long long) c) * 1099511628211ull;
        return "model-" + std::to_string(hash) + utf8_from_path(source.extension());
    }();

    boost::system::error_code ec;
    const fs::path target = root / path_from_utf8(leaf);
    fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);
    if (ec)
        return source;
    return target;
}

static std::string bed_texture_path(const Slic3r::Preset &printer);
json SlicerService::plate_bed(const json &p)
{
    const int wanted = p.value("plate", 0);

    return run_on_main([wanted]() -> json {
        Slic3r::GUI::Plater        *plater = require_plater();
        Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();
        const int                   index  = wanted > 0 ? wanted - 1 : plates.get_curr_plate_index();
        Slic3r::GUI::PartPlate     *plate  = plates.get_plate(index);
        if (plate == nullptr)
            throw RpcError(-32002, "plate " + std::to_string(index + 1) + " does not exist");

        // The bed outline the slicer itself uses: the polygon the plate was set up with, plus the
        // printable height from its own config. The viewport draws exactly this, never a guess.
        json shape = json::array();
        for (const Slic3r::Vec2d &point : plate->get_shape())
            shape.push_back(json{point.x(), point.y()});

        // The plate's own config carries the bed but not the machine height, which lives in the
        // printer preset; the merged full config is where both are already resolved. printable_height
        // is a float option but full_config() may hold it as an int, so read it through the generic
        // serialise path rather than assuming one concrete type.
        double height = 0.0;
        if (Slic3r::PresetBundle *bundle = require_presets()) {
            const Slic3r::DynamicPrintConfig &full = bundle->full_config();
            if (const Slic3r::ConfigOption *option = full.option("printable_height"))
                height = option->serialize().empty() ? 0.0 : std::atof(option->serialize().c_str());
        }
        const Slic3r::Vec3d origin = plate->get_origin();

        // What the bed is called and which picture it wears. The wx view prints the machine name on
        // the plate and textures the plate from the vendor profile, so the same two things are what
        // the page needs: the name to write along the edge, and whether a texture exists to fetch.
        std::string printer_name;
        std::string printer_model;
        bool        has_texture = false;
        if (Slic3r::PresetBundle *bundle = require_presets()) {
            const Slic3r::Preset &selected = bundle->printers.get_selected_preset();
            printer_name = selected.name;
            if (const auto *model = selected.config.option<Slic3r::ConfigOptionString>("printer_model"))
                printer_model = model->value;
            has_texture = !bed_texture_path(selected).empty();
        }

        return json{{"plate", index + 1},
                    {"shape", std::move(shape)},
                    {"printable_height", height},
                    {"printer", printer_name},
                    {"model", printer_model},
                    {"texture", has_texture},
                    {"origin", json{origin.x(), origin.y(), origin.z()}}};
    });
}

/** The bed picture the wx view shows: the vendor's own build-plate texture, found through the
 *  preset exactly the way the 3D bed finds it, so a page and the wx view show one picture. Empty when
 *  the machine has none, in which case the page keeps its plain plate. */
std::string bed_texture_path(const Slic3r::Preset &printer)
{
    std::string path = Slic3r::PresetUtils::system_printer_bed_texture(printer);
    if (path.empty())
        if (const auto *custom = printer.config.option<Slic3r::ConfigOptionString>("bed_texture"))
            path = custom->value;

    boost::system::error_code ec;
    if (!path.empty() && !boost::filesystem::exists(path, ec))
        path.clear();
    return path;
}

json SlicerService::bed_texture(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        const Slic3r::Preset &printer = bundle->printers.get_selected_preset();
        const std::string     path    = bed_texture_path(printer);

        // The file is the vendor's, read as it lies on disk and handed over verbatim: parsing or
        // re-rendering it here would be a second opinion about what the bed looks like.
        std::string svg;
        if (!path.empty()) {
            std::ifstream in(path, std::ios::binary);
            if (in) {
                std::string contents((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                // A texture is a few KB. Anything this size is a wrong file, not a build plate.
                if (contents.size() <= 4u * 1024u * 1024u)
                    svg = std::move(contents);
            }
        }

        return json{{"found", !svg.empty()},
                    {"path", path},
                    {"printer", printer.name},
                    {"svg", std::move(svg)}};
    });
}

json SlicerService::object_mesh(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.mesh needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        const Slic3r::ModelObject *object = plater->model().objects[(size_t) id];

        // World coordinates, the same space supports.preview and layer.preview speak: each instance's
        // matrix composed with each volume's own matrix. The viewport then draws the mesh where the
        // slicer will print it, with no transform of its own to get wrong. Every instance is expanded
        // here rather than sent as a placement: one object often sits on the plate several times, and
        // a page that only draws the first copy shows one part where the plate has three.
        json   vertices = json::array();
        json   indices  = json::array();
        size_t base     = 0;
        std::vector<Slic3r::Transform3d> placements;
        if (object->instances.empty())
            placements.emplace_back(Slic3r::Matrix3d::Identity());
        else
            for (const Slic3r::ModelInstance *instance : object->instances)
                placements.push_back(instance->get_matrix());

        for (const Slic3r::Transform3d &placement : placements) {
            for (const Slic3r::ModelVolume *volume : object->volumes) {
                const Slic3r::TriangleMesh   &mesh   = volume->mesh();
                const ::indexed_triangle_set &its    = mesh.its;
                const Slic3r::Transform3d     matrix = placement * volume->get_matrix();
                for (const Slic3r::Vec3f &vertex : its.vertices) {
                    const Slic3r::Vec3d world = matrix * vertex.cast<double>();
                    vertices.push_back(world.x());
                    vertices.push_back(world.y());
                    vertices.push_back(world.z());
                }
                for (const auto &face : its.indices) {
                    indices.push_back((int) (face(0) + base));
                    indices.push_back((int) (face(1) + base));
                    indices.push_back((int) (face(2) + base));
                }
                base += its.vertices.size();
            }
        }

        // A painted or modified object has several volumes; the caller gets one buffer with all of
        // them, because that is what the scene draws and splitting them only moves the join to JS.
        json parts = json::array();
        for (size_t i = 0; i < object->volumes.size(); ++i) {
            const Slic3r::ModelVolume *volume = object->volumes[i];
            parts.push_back(json{{"index", (int) i},
                                 {"name", volume->name},
                                 {"type", (int) volume->type()},
                                 {"facets", volume->mesh().facets_count()}});
        }

        return json{{"id", id},
                    {"name", object->name},
                    {"vertices", std::move(vertices)},
                    {"indices", std::move(indices)},
                    {"parts", std::move(parts)},
                    {"bbox", bbox_to_json(object->bounding_box_exact())}};
    });
}

json SlicerService::preset_list(const json &p)
{
    std::string kind = p.value("kind", std::string("all"));
    return run_on_main([kind]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        auto collect = [](const Slic3r::PresetCollection &collection) {
            json items = json::array();
            // The bundle carries the same preset name under several vendors; selection is by name,
            // so listing it twice only makes the picker longer.
            std::set<std::string> seen;
            for (const Slic3r::Preset &preset : collection.get_presets()) {
                if (!seen.insert(preset.name).second)
                    continue;
                items.push_back(json{{"name", preset.name},
                                     {"source", preset.is_system ? "system" : "user"},
                                     {"visible", preset.is_visible},
                                     {"selected", preset.name == collection.get_selected_preset_name()}});
            }
            return items;
        };

        json out = json::object();
        if (kind == "all" || kind == "printer") out["printer"] = collect(bundle->printers);
        if (kind == "all" || kind == "process") out["process"] = collect(bundle->prints);
        if (kind == "all" || kind == "filament") out["filament"] = collect(bundle->filaments);
        if (out.empty())
            throw RpcError(-32602, "unknown preset kind: " + kind);
        return out;
    });
}

json SlicerService::preset_set(const json &p)
{
    return run_on_main([this, p]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();

        auto require = [](Slic3r::PresetCollection &collection, const std::string &name, const char *kind) {
            if (collection.find_preset(name) == nullptr)
                throw RpcError(-32002, std::string("unknown ") + kind + " preset: " + name);
        };

        std::string              printer;
        std::string              process;
        std::vector<std::string> filaments;

        if (p.contains("printer")) {
            printer = p.at("printer").get<std::string>();
            require(bundle->printers, printer, "printer");
        }
        if (p.contains("process")) {
            process = p.at("process").get<std::string>();
            require(bundle->prints, process, "process");
        }
        if (p.contains("filament")) {
            const json &value = p.at("filament");
            if (value.is_string())
                filaments.push_back(value.get<std::string>());
            else
                for (const json &item : value)
                    filaments.push_back(item.get<std::string>());
            for (const std::string &name : filaments)
                require(bundle->filaments, name, "filament");
        }

        // Switching the machine, the process or a spool is a shadow edit like any other. Writing it
        // into the bundle here would lose it on the next reload, and a page that kept showing the old
        // selection would then disagree with what the slicer uses — the exact drift this prevents.
        if (!printer.empty())
            m_shadow.printer_name = printer;
        if (!process.empty())
            m_shadow.process_name = process;
        if (!filaments.empty()) {
            if (filaments.size() == 1) {
                m_shadow.filament_names.assign(std::max<size_t>(1, bundle->filament_presets.size()), filaments.front());
            } else {
                m_shadow.filament_names = filaments;
            }
        }
        shadow_changed();

        // Replaying reloads the presets and applies the shadow, so the settings the pages are showing
        // survive the switch.
        apply_shadow();

        json actual_filaments = json::array();
        for (const std::string &name : bundle->filament_presets)
            actual_filaments.push_back(name);

        const std::string actual_printer = bundle->printers.get_selected_preset_name();
        const std::string actual_process = bundle->prints.get_selected_preset_name();

        // The shadow now says what is really selected, not what was asked for: after a machine switch
        // the process and the spools may have been replaced by compatible ones, and a shadow that kept
        // the request would fight the bundle on every replay.
        m_shadow.printer_name = actual_printer;
        m_shadow.process_name = actual_process;
        m_shadow.filament_names.clear();
        for (const json &name : actual_filaments)
            m_shadow.filament_names.push_back(name.get<std::string>());

        bool applied = printer.empty() || actual_printer == printer;
        applied      = applied && (process.empty() || actual_process == process);
        applied      = applied && (filaments.empty() || (!actual_filaments.empty() && actual_filaments[0] == filaments.front()));

        json out{{"printer", actual_printer}, {"process", actual_process},
                 {"filaments", std::move(actual_filaments)}, {"applied", applied}, {"rev", m_shadow.rev}};
        if (!applied)
            out["requested"] = json{{"printer", printer}, {"process", process}, {"filaments", filaments}};
        return out;
    });
}

// ------------------------------------------------------------------ config

namespace {
/** Writes one patch into a config. The same substitution policy the GUI uses when the user edits a
 *  value: a stale enum name is replaced instead of throwing. */
void apply_patch(Slic3r::DynamicPrintConfig &config, const nlohmann::json &patch)
{
    Slic3r::ConfigSubstitutionContext ctxt{Slic3r::ForwardCompatibilitySubstitutionRule::Enable};
    for (auto it = patch.begin(); it != patch.end(); ++it)
        config.set_deserialize(it.key(), it.value().is_string() ? it.value().get<std::string>() : it.value().dump(), ctxt);
}

/** Merges a patch into a shadow branch. A later edit of the same key wins, which is what a client
 *  that types twice expects, and keys other clients set in between are kept. */
void merge_patch(nlohmann::json &branch, const nlohmann::json &patch)
{
    if (!branch.is_object())
        branch = nlohmann::json::object();
    for (auto it = patch.begin(); it != patch.end(); ++it)
        branch[it.key()] = it.value();
}
} // namespace

size_t SlicerService::Shadow::keys() const
{
    size_t n = 0;
    for (const auto &[target, patch] : presets)
        n += patch.size();
    for (const auto &[id, patch] : objects)
        n += patch.size();
    return n;
}

json SlicerService::Shadow::keys_of(const std::string &preset_kind, const std::string &name) const
{
    json keys = json::array();
    auto it = presets.find(preset_kind + ":" + name);
    if (it == presets.end())
        return keys;
    for (auto key = it->second.begin(); key != it->second.end(); ++key)
        keys.push_back(key.key());
    return keys;
}

json SlicerService::Shadow::describe() const
{
    json overlays = json::array();
    for (const auto &[target, patch] : presets)
        overlays.push_back(json{{"preset", target}, {"keys", patch.size()}});
    json object_overlays = json::array();
    for (const auto &[id, patch] : objects)
        object_overlays.push_back(json{{"object", id}, {"keys", patch.size()}});
    return json{{"rev", rev}, {"dirty", dirty()}, {"keys", keys()},
                {"printer", printer_name}, {"process", process_name},
                {"filaments", filament_names}, {"overlays", overlays},
                {"objects", object_overlays}};
}

void SlicerService::apply_shadow()
{
    Slic3r::PresetBundle *bundle = require_presets();

    // 1. Which presets are selected. A switch is a shadow edit like any other, so it is replayed here
    //    rather than being written straight into the bundle by the caller: whoever reads the bundle
    //    afterwards sees the selection the pages are showing.
    // A machine that was never installed from the configuration wizard is in the bundle but invisible.
    // The GUI can only offer visible presets, yet it un-hides the one it is asked to select; do the
    // same, otherwise `select_preset_by_name` quietly falls back to the first visible preset and the
    // switch reports success while nothing moved.
    auto unhide = [](Slic3r::PresetCollection &collection, const std::string &name) {
        if (Slic3r::Preset *preset = collection.find_preset(name, false, true))
            preset->is_visible = true;
    };
    if (!m_shadow.printer_name.empty())
        unhide(bundle->printers, m_shadow.printer_name);
    if (!m_shadow.process_name.empty())
        unhide(bundle->prints, m_shadow.process_name);
    for (const std::string &name : m_shadow.filament_names)
        unhide(bundle->filaments, name);

    bool machine_switched = false;
    if (!m_shadow.printer_name.empty() && bundle->printers.get_selected_preset_name() != m_shadow.printer_name &&
        bundle->printers.select_preset_by_name(m_shadow.printer_name, true))
        machine_switched = true;
    if (machine_switched) {
        // A process preset is written for one machine. Selecting a new printer without this leaves the
        // old machine's process selected, and the next reload throws the switch away — the GUI does the
        // same call for the same reason.
        bundle->update_compatible(Slic3r::PresetSelectCompatibleType::Always);
        // update_compatible() recomputes which process/filament presets are offered for the new
        // machine, so re-assert the ones the shadow asked for before those selections are replayed.
        if (!m_shadow.process_name.empty())
            unhide(bundle->prints, m_shadow.process_name);
        for (const std::string &name : m_shadow.filament_names)
            unhide(bundle->filaments, name);
    }
    if (!m_shadow.process_name.empty() && bundle->prints.get_selected_preset_name() != m_shadow.process_name &&
        bundle->prints.find_preset(m_shadow.process_name) != nullptr)
        bundle->prints.select_preset_by_name(m_shadow.process_name, true);
    const size_t slots = std::min(m_shadow.filament_names.size(), bundle->filament_presets.size());
    for (size_t i = 0; i < slots; ++i)
        if (bundle->filament_presets[i] != m_shadow.filament_names[i] &&
            bundle->filaments.find_preset(m_shadow.filament_names[i]) != nullptr)
            bundle->filament_presets[i] = m_shadow.filament_names[i];

    // 2. The values typed on top of the selection, but only for the presets that are selected now: an
    //    overlay belongs to one preset, so another machine's bed size never lands on this one.
    auto apply_named = [this](Slic3r::Preset &preset, const char *kind) {
        auto it = m_shadow.presets.find(std::string(kind) + ":" + preset.name);
        if (it != m_shadow.presets.end())
            apply_patch(preset.config, it->second);
    };
    apply_named(bundle->prints.get_edited_preset(), "process");
    apply_named(bundle->printers.get_edited_preset(), "printer");
    for (const std::string &name : bundle->filament_presets) {
        Slic3r::Preset *preset = bundle->filaments.find_preset(name);
        if (preset != nullptr)
            apply_named(*preset, "filament");
    }

    Slic3r::GUI::wxGetApp().load_current_presets();
    // 3. The per-object settings. They live on the model object, not on a preset, but they move the
    //    slice just as much, so they are replayed from the same shadow and survive a preset switch.
    Slic3r::GUI::Plater *plater = require_plater();
    for (const auto &[id, patch] : m_shadow.objects)
        if (id >= 0 && (size_t) id < plater->model().objects.size()) {
            // ModelConfigObject is the object-level subset of the print config; set_deserialize is the
            // same call the GUI makes when a value is typed on an object row.
            Slic3r::ConfigSubstitutionContext ctxt{Slic3r::ForwardCompatibilitySubstitutionRule::Enable};
            Slic3r::ModelConfigObject &config = plater->model().objects[(size_t) id]->config;
            for (auto it = patch.begin(); it != patch.end(); ++it)
                config.set_deserialize(it.key(), it.value().is_string() ? it.value().get<std::string>()
                                                                       : it.value().dump(), ctxt);
        }
    plater->update();
}

void SlicerService::notice(const std::string &level, const std::string &key, const std::string &message,
                           const json &params, bool dialog)
{
    emit("notice", json{{"level", level}, {"key", key}, {"message", message},
                        {"params", params}, {"dialog", dialog}});
}

void SlicerService::shadow_changed()
{
    // One place bumps the revision, so no mutation path can forget to announce itself: every client
    // holding an older rev learns that its panel is stale, and the one that made the change learns
    // the rev it should now quote.
    m_shadow.rev = ++m_rev;
    emit("shadow_changed", m_shadow.describe());
}

json SlicerService::shadow_state(const json &)
{
    return run_on_main([this]() { return m_shadow.describe(); });
}

json SlicerService::shadow_commit(const json &)
{
    return run_on_main([this]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        json saved = json::array();
        // Only presets that actually carry an overlay are written: saving an untouched preset would
        // rewrite the file with a fresh timestamp for nothing.
        auto commit = [&saved](Slic3r::PresetCollection &collection, const char *kind, const std::string &name) {
            if (name.empty() || collection.find_preset(name) == nullptr)
                return;
            collection.select_preset_by_name(name, true);
            collection.save_current_preset(name);
            saved.push_back(json{{"kind", kind}, {"name", name}});
        };
        for (const auto &[target, patch] : m_shadow.presets) {
            const size_t colon = target.find(':');
            if (colon == std::string::npos)
                continue;
            const std::string kind = target.substr(0, colon);
            const std::string name = target.substr(colon + 1);
            if (kind == "process")
                commit(bundle->prints, "process", name);
            else if (kind == "printer")
                commit(bundle->printers, "printer", name);
            else if (kind == "filament")
                commit(bundle->filaments, "filament", name);
            else
                continue;
        }

        m_shadow = Shadow{};
        shadow_changed();
        Slic3r::GUI::wxGetApp().load_current_presets();
        require_plater()->update();
        return json{{"saved", std::move(saved)}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::shadow_discard(const json &)
{
    return run_on_main([this]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        const json dropped = m_shadow.describe();
        m_shadow = Shadow{};
        // Re-selecting a preset throws away the edits that were applied to its working copy, so the
        // discard really drops them instead of just forgetting that they were made.
        if (auto name = bundle->prints.get_selected_preset_name(); !name.empty())
            bundle->prints.select_preset_by_name(name, true);
        if (auto name = bundle->printers.get_selected_preset_name(); !name.empty())
            bundle->printers.select_preset_by_name(name, true);
        for (const std::string &name : bundle->filament_presets)
            if (!name.empty() && bundle->filaments.find_preset(name) != nullptr)
                bundle->filaments.select_preset_by_name(name, true);
        shadow_changed();
        Slic3r::GUI::wxGetApp().load_current_presets();
        require_plater()->update();
        return json{{"dropped", dropped}, {"rev", m_shadow.rev}};
    });
}

json SlicerService::config_get(const json &p)
{
    const std::string scope = p.value("scope", std::string("plate"));
    const int         id    = p.value("id", -1);

    // Preset pages read a whole preset's config, not the plate's; keeping one entry
    // point means a client does not have to know which of two calls to make.
    if (scope == "preset") {
        const std::string kind = p.value("kind", std::string("process"));
        return run_on_main([this, kind, id]() { return this->config_get_preset(kind, id); });
    }

    return run_on_main([this, scope, id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (scope == "plate") {
            const Slic3r::DynamicPrintConfig *config = plater->config();
            if (config == nullptr)
                throw RpcError(-32003, "the plate has no configuration yet");
            return json{{"scope", "plate"}, {"rev", m_shadow.rev}, {"config", config_to_json(*config)}};
        }
        if (scope == "object") {
            if (id < 0 || (size_t) id >= plater->model().objects.size())
                throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
            return json{{"scope", "object"}, {"id", id}, {"rev", m_shadow.rev},
                        {"config", config_to_json(plater->model().objects[(size_t) id]->config)}};
        }
        throw RpcError(-32602, "unknown scope: " + scope);
    });
}

json SlicerService::config_set(const json &p)
{
    if (!p.contains("config") || !p.at("config").is_object())
        throw RpcError(-32602, "config.set needs 'config' (an object of key -> value)");
    const std::string scope = p.value("scope", std::string("object"));
    const int         id    = p.value("id", -1);
    const json        patch = p.at("config");
    const std::string preset_kind = p.value("kind", std::string("process"));
    const int         preset_slot = p.value("slot", 1);

    return run_on_main([this, scope, id, patch, preset_kind, preset_slot]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();

        if (scope == "object") {
            // An object's own settings are part of the slice just like a device setting, so they take
            // the same route: into the shadow, announced, then replayed onto the model. Writing them
            // straight onto the object would leave every other page showing the old value until it
            // happened to reload.
            if (id < 0 || (size_t) id >= plater->model().objects.size())
                throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
            Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
            for (auto it = patch.begin(); it != patch.end(); ++it)
                // An object carries only the options that were overridden on it, so "does this object
                // have the key" is not the question — "is this a real slice setting" is.
                if (!Slic3r::print_config_def.has(it.key()))
                    throw RpcError(-32602, "unknown object setting: " + it.key());
            merge_patch(m_shadow.objects[id], patch);
            shadow_changed();
            apply_shadow();
            return json{{"scope", "object"}, {"id", id}, {"rev", m_shadow.rev},
                        {"config", config_to_json(object->config)}};
        }
        if (scope == "plate" || scope == "preset") {
            // A device setting edit goes into the shadow first, never straight into the preset file.
            // The page therefore keeps what it shows across a preset switch or a reload, and the
            // slice that follows uses exactly what the page shows — the two cannot drift apart.
            // Printer options (bed size, thumbnails, machine limits) live in the printer preset, which
            // is why a plate-scope edit could not turn thumbnails on.
            const std::string kind = scope == "plate" ? std::string("process") : preset_kind;
            Slic3r::PresetBundle *bundle = require_presets();
            // The overlay is keyed by the preset being edited, so the value stays with the machine or
            // the spool it belongs to and cannot leak onto whichever one is selected next.
            std::string target;
            const Slic3r::DynamicPrintConfig *schema = nullptr;
            if (kind == "process") {
                target = "process:" + bundle->prints.get_selected_preset_name();
                schema = &bundle->prints.get_edited_preset().config;
            } else if (kind == "printer") {
                target = "printer:" + bundle->printers.get_selected_preset_name();
                schema = &bundle->printers.get_edited_preset().config;
            } else if (kind == "filament") {
                const int slot = preset_slot;
                if (slot < 1 || (size_t) slot > bundle->filament_presets.size())
                    throw RpcError(-32002, "slot " + std::to_string(slot) + " does not exist");
                const std::string &name = bundle->filament_presets[(size_t) slot - 1];
                Slic3r::Preset *preset = bundle->filaments.find_preset(name);
                if (preset == nullptr)
                    throw RpcError(-32002, "unknown filament preset: " + name);
                target = "filament:" + name;
                schema = &preset->config;
            } else
                throw RpcError(-32602, "config.set kind must be process, printer or filament");
            // An unknown key would sit in the shadow for ever: nothing displays it, nothing applies it,
            // and the page that sent it believes the value took. Refuse it here, where the sender can
            // still see which key was wrong.
            if (schema != nullptr)
                for (auto it = patch.begin(); it != patch.end(); ++it)
                    if (!schema->has(it.key()))
                        throw RpcError(-32602, "unknown " + kind + " setting: " + it.key());
            merge_patch(m_shadow.presets[target], patch);
            shadow_changed();
            apply_shadow();
            return json{{"scope", scope}, {"kind", kind}, {"applied", patch.size()}, {"rev", m_shadow.rev}};
        }
        throw RpcError(-32602, "unknown scope: " + scope);
    });
}

// ------------------------------------------------------------------- slice

json SlicerService::slice_start(const json &p)
{
    if (m_worker.joinable())
        m_worker.join(); // reap a finished job before starting the next one

    std::string dir;
    std::string name = "plate";
    if (p.contains("export")) {
        const json &e = p.at("export");
        dir  = e.value("dir", std::string());
        name = e.value("name", name);
    }
    if (dir.empty())
        throw RpcError(-32602, "slice.start needs 'export.dir'");

    std::vector<int> plates;
    if (p.contains("plates") && p.at("plates").is_array()) {
        for (const json &item : p.at("plates"))
            plates.push_back(item.get<int>());
    }

    const int count = run_on_main([]() { return require_plater()->get_partplate_list().get_plate_count(); });
    if (plates.empty()) {
        // "Slice" with no plate list means the whole document, the way the GUI's "slice all" does:
        // a project routinely holds objects on a plate that is not the one on screen — adding a
        // plate switches to the new, empty one — and slicing only the visible plate would then
        // report "no object" while the document plainly has some. Empty plates are skipped by the
        // job itself, so listing them all costs nothing.
        for (int plate = 1; plate <= count; ++plate)
            plates.push_back(plate);
    }
    for (const int plate : plates)
        if (plate < 1 || plate > count)
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist, the document has " + std::to_string(count));

    // The slice runs with the shadow replayed on top of the presets, so it uses the settings the page
    // shows. A client that knows which revision it was showing can prove that: if the service has
    // accepted edits since, the slice would not match its panel, and it is told to reload instead of
    // getting G-code that quietly disagrees with the screen.
    const uint64_t rev = run_on_main([this]() -> uint64_t {
        apply_shadow();
        return m_shadow.rev;
    });
    if (p.contains("rev") && p.at("rev").is_number_unsigned() && p.at("rev").get<uint64_t>() != rev)
        throw RpcError(-32009, "settings changed since rev " + std::to_string(p.at("rev").get<uint64_t>()) +
                                   ", the service is at rev " + std::to_string(rev) + "; reload the page's settings");

    std::string job_id;
    {
        std::lock_guard<std::mutex> lock(m_job_mutex);
        job_id = "job-" + std::to_string(++m_job_seq);
        m_job  = Job{};
        m_job.id    = job_id;
        m_job.state = "running";
        m_job.rev   = rev;
    }
    m_cancel = false;

    fs::create_directories(dir);
    m_worker = std::thread([this, job_id, plates, dir, name]() {
        this->run_job(job_id, plates, dir, name);
    });
    return json{{"job", job_id}};
}

void SlicerService::run_job(std::string job_id, std::vector<int> plates, std::string dir, std::string name)
{
    try {
        json files = json::array();
        json skipped = json::array();

        // Which pictures the file should carry comes from the printer profile's `thumbnails` option,
        // exactly as the wx build reads it. Only PNG is drawn here; the other formats are what a
        // firmware-specific encoder would write, and this is one renderer, not five.
        std::string thumbnail_source;
        const std::vector<std::pair<slic3rw::ThumbnailSize, bool>> thumbnails = run_on_main([&thumbnail_source]() {
            std::vector<std::pair<slic3rw::ThumbnailSize, bool>> out;
            Slic3r::PresetBundle *bundle = Slic3r::GUI::wxGetApp().preset_bundle;
            if (bundle == nullptr) {
                thumbnail_source = "no preset bundle";
                return out;
            }
            // The option lives in the printer preset. full_config() merges the three presets, which is
            // what the wx export path reads, so it is the first thing to try; a bundle without a
            // selected printer has nothing to merge and the printer preset is read directly.
            const Slic3r::DynamicPrintConfig full = bundle->full_config(false);
            const Slic3r::ConfigBase *config     = &full;
            if (config->option<Slic3r::ConfigOptionString>("thumbnails") == nullptr)
                config = &bundle->printers.get_edited_preset().config;

            if (const auto value = config->option<Slic3r::ConfigOptionString>("thumbnails"))
                thumbnail_source = value->value;
            const auto list = Slic3r::GCodeThumbnails::make_and_check_thumbnail_list(*config);
            for (const auto &[format, size] : list.first)
                out.push_back({slic3rw::ThumbnailSize{(int) size.x(), (int) size.y()},
                               format == Slic3r::GCodeThumbnailsFormat::PNG});

            // A printer profile that asks for no picture at all (the generic machine ships an empty
            // list) would leave every file from here without a preview, which is the one thing a
            // file viewer and a printer screen both need. Fall back to the sizes every firmware
            // understands rather than writing nothing.
            if (out.empty()) {
                thumbnail_source = "defaults, the printer asks for none";
                for (const auto size : {slic3rw::ThumbnailSize{16, 16}, {220, 124}, {440, 260}})
                    out.push_back({size, true});
            }
            return out;
        });
        if (thumbnails.empty())
            job_trace("thumbnail list empty, option = '" + thumbnail_source + "'");

        for (const int plate : plates) {
            if (m_cancel) {
                std::lock_guard<std::mutex> lock(m_job_mutex);
                m_job.state = "cancelled";
                emit("job_done", json{{"job", job_id}, {"ok", false}, {"error", "cancelled"}});
                return;
            }

            // The caller may pass either a bare name or a name already carrying
            // the extension; both must end up as <name>.gcode, not <name>.gcode.gcode.
            std::string base = name;
            if (base.size() >= 6 && base.compare(base.size() - 6, 6, ".gcode") == 0)
                base.resize(base.size() - 6);
            // The export directory is a request path too: without the UTF-8 decode an export into a
            // Chinese folder writes nowhere. Everything between here and the move below — the writer,
            // the G-code parser, the thumbnail block — works on one path, and the slicer reaches the
            // file through the ANSI code page in several of those steps. So a non-ASCII destination is
            // written through the ASCII staging root and moved into place at the end, rather than
            // trusting each of those steps to handle the encoding.
            const fs::path wanted_output =
                path_from_utf8(dir) / path_from_utf8(base + (plates.size() > 1 ? "-" + std::to_string(plate) : "") + ".gcode");
            fs::path actual_output = wanted_output;
            {
                const std::wstring wide = wanted_output.wstring();
                const bool plain = std::none_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0x7f; });
                const fs::path root = plain ? fs::path() : ascii_staging_root();
                if (!root.empty())
                    actual_output = root / wanted_output.filename();
            }
            const std::string output = utf8_from_path(actual_output);

            // Selecting the plate comes first: the object list the export reads is per plate, so
            // checking for objects before switching would look at the plate that happened to be
            // selected last. The count has to be that of the plate's own objects, not of the whole
            // Model — the Model holds every plate's objects, so `model().objects` is non-empty even
            // when the plate being sliced carries nothing, and exporting such a plate schedules an
            // export over an empty print that never starts and never finishes.
            const int object_count = run_on_main([plate]() {
                job_trace("select plate enter");
                Slic3r::GUI::Plater *plater = require_plater();
                if (plater->get_partplate_list().get_curr_plate_index() != plate - 1)
                    plater->select_plate(plate - 1);
                job_trace("select plate done");
                Slic3r::GUI::PartPlate *current = plater->get_partplate_list().get_plate(plate - 1);
                return current == nullptr ? 0 : (int) current->get_objects_on_this_plate().size();
            });
            job_trace("plate inspected");
            // An empty plate is skipped rather than failed: the GUI lets a project carry an unused
            // plate after "add plate", and slicing all of them must not turn that into an error.
            if (object_count == 0) {
                skipped.push_back(plate);
                job_trace("plate skipped (no objects)");
                continue;
            }
            run_on_main([output]() {
                job_trace("export enter");
                Slic3r::GUI::Plater *plater = require_plater();
                // A previous export that was scheduled but never started leaves m_export_path
                // behind, and schedule_export then silently does nothing — export_gcode_to_file
                // still returns success, so the job would wait for an export that never runs.
                // Clearing the leftover here is what makes a second export (and every plate after
                // the first) possible at all.
                if (!plater->background_process().running() && plater->background_process().is_export_scheduled())
                    plater->background_process().reset_export();
                // The plater refuses to start a print while its UI job worker is busy ("ui jobs
                // running, return false" in restart_background_process) — and with more than one plate
                // a later plate does reach the export while an earlier plate's own bookkeeping job is
                // still in flight, which silently schedules the export and never starts it. Waiting for
                // the worker here is what makes a multi-plate job actually run.
                job_trace(("ui worker idle=" + std::to_string((int) plater->get_ui_job_worker().is_idle())).c_str());
                plater->get_ui_job_worker().wait_for_idle(10000);
                job_trace("ui worker waited");
                // The plate thumbnail is rendered through the 3D canvas, and this process has no
                // visible window, so there is no OpenGL context behind the canvas. Calling that
                // callback from the slicing thread dereferences it and takes the whole service down
                // with an access violation (0xc0000005, offset 0), which reproduces whenever a
                // printer profile asks for thumbnails. Dropping the callback here means the G-code
                // is written without a THUMBNAIL block instead of the process dying; the option
                // itself still round-trips through config.get / config.set.
                plater->background_process().set_thumbnail_cb(Slic3r::ThumbnailsGeneratorCallback());
                if (!plater->export_gcode_to_file(output, true))
                    throw RpcError(-32003, "cannot start the export");
                job_trace("export accepted");
            });
            job_trace("export call returned");

            // The export runs on the slicing background thread; wait for both flags to drop, the way
            // the GUI's own completion handler does. `started` is set as soon as the export was
            // accepted — waiting for the flags to be observed busy would miss an export that fails
            // in the first 200 ms and then spin here forever, which is exactly how an empty plate
            // used to hang the job.
            bool started = true;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(30);
            int polls = 0;
            for (;;) {
                if (++polls % 25 == 1)
                    job_trace("polling export state");
                if (m_cancel) {
                    run_on_main([]() {
                        auto &process = require_plater()->background_process();
                        process.stop();
                        process.reset_export();
                    });
                    std::lock_guard<std::mutex> lock(m_job_mutex);
                    m_job.state = "cancelled";
                    emit("job_done", json{{"job", job_id}, {"ok", false}, {"error", "cancelled"}});
                    return;
                }
                const auto state = run_on_main([]() -> std::pair<bool, bool> {
                    Slic3r::GUI::Plater *plater = require_plater();
                    return {plater->is_export_gcode_scheduled(), plater->background_process().running()};
                });
                const bool busy = state.first || state.second;
                started         = started || busy;
                if (started && !busy)
                    break;
                if (std::chrono::steady_clock::now() > deadline) {
                    run_on_main([]() {
                        auto &process = require_plater()->background_process();
                        process.stop();
                        process.reset_export();
                    });
                    throw RpcError(-32008, "the export did not finish within 30 minutes: " + output);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }

            if (!fs::exists(path_from_utf8(output)))
                throw RpcError(-32007, "the export finished but no G-code was written to " + output);

            // The preview picture a firmware shows comes from a THUMBNAIL block inside the file. The wx
            // build renders it through the 3D canvas, which this process has no OpenGL context for; the
            // picture is drawn here from the parsed G-code instead, so a file sliced by the service
            // still opens with a preview on the printer's screen. A failure only costs the picture.
            if (!thumbnails.empty()) {
                Slic3r::GCodeProcessor processor;
                processor.process_file(output);
                if (!write_gcode_thumbnails(output, processor.get_result(), thumbnails))
                    job_trace("thumbnail block not written");
            }

            // The file was written under the staging root when the destination is not ASCII; put it
            // where the caller asked for it now that nothing else has to open it.
            if (actual_output != wanted_output) {
                boost::system::error_code ec;
                if (!wanted_output.parent_path().empty())
                    fs::create_directories(wanted_output.parent_path(), ec);
                fs::copy_file(actual_output, wanted_output, fs::copy_options::overwrite_existing, ec);
                if (ec)
                    throw RpcError(-32007, "cannot move the G-code to " + utf8_from_path(wanted_output) + ": " + ec.message());
                fs::remove(actual_output, ec);
            }

            files.push_back(json{{"plate", plate},
                                 {"path", utf8_from_path(wanted_output)},
                                 {"size", fs::file_size(wanted_output)}});
        }

        // Every requested plate was empty: that is a failure the caller has to hear about, not a job
        // that quietly wrote nothing.
        if (files.empty())
            throw RpcError(-32003, "no object on any of the requested plates");

        std::string output;
        {
            std::lock_guard<std::mutex> lock(m_job_mutex);
            m_job.state   = "done";
            m_job.percent = 100;
            m_job.phase   = "done";
            m_job.output  = files.front().at("path").get<std::string>();
            m_job.result  = json{{"files", files}, {"skipped", skipped}};
            output        = m_job.output;
        }

        // Remember what was last written; the previews read this file and no
        // other. Dropping the parsed cache here is what makes a new slice
        // visible to the next preview call.
        {
            std::lock_guard<std::mutex> gcode_lock(m_gcode_mutex);
            m_last_gcode = output;
            m_gcode.reset();
        }
        emit("job_done", json{{"job", job_id}, {"ok", true}});
    } catch (const std::exception &e) {
        std::string what = e.what();
        {
            std::lock_guard<std::mutex> lock(m_job_mutex);
            m_job.state = "failed";
            m_job.error = what;
        }
        emit("job_done", json{{"job", job_id}, {"ok", false}, {"error", what}});
    }
}

json SlicerService::job_status(const json &p)
{
    const std::string job = p.value("job", std::string());
    if (m_job.id.empty())
        return json{{"job", ""}, {"state", "idle"}, {"percent", -1}};
    if (!job.empty() && job != m_job.id)
        throw RpcError(-32002, "unknown job: " + job);
    json out{{"job", m_job.id}, {"state", m_job.state}, {"phase", m_job.phase}, {"percent", m_job.percent},
             {"rev", m_job.rev}};
    if (!m_job.error.empty())
        out["error"] = m_job.error;
    return out;
}

json SlicerService::job_cancel(const json &p)
{
    (void) p;
    m_cancel = true;
    return json{{"cancel_requested", true}};
}

json SlicerService::job_result(const json &p)
{
    const std::string job = p.value("job", std::string());
    std::lock_guard<std::mutex> lock(m_job_mutex);
    if (m_job.id.empty() || (!job.empty() && job != m_job.id))
        throw RpcError(-32002, "unknown job: " + job);
    if (m_job.state == "failed")
        throw RpcError(-32006, m_job.error);
    if (m_job.state != "done")
        throw RpcError(-32004, "the job is still " + m_job.state);
    return json{{"job", m_job.id}, {"rev", m_job.rev}, {"result", m_job.result}};
}

// ---------------------------------------------------------------- previews
//
// All four previews answer from data that already exists: the G-code a job
// wrote, read with the same processor the viewer uses, or the model volumes the
// slicer is about to use. Nothing is re-derived, so a preview cannot drift from
// what gets printed.

std::shared_ptr<const Slic3r::GCodeProcessorResult> SlicerService::gcode_result()
{
    std::string path;
    {
        std::lock_guard<std::mutex> lock(m_gcode_mutex);
        if (auto cached = m_gcode)
            return cached;
        path = m_last_gcode;
    }
    if (path.empty())
        throw RpcError(-32004, "nothing has been sliced yet: call slice.start first");
    if (!fs::exists(path_from_utf8(path)))
        throw RpcError(-32007, "the G-code of the last job is gone: " + path);

    auto parsed = std::make_shared<Slic3r::GCodeProcessorResult>();
    Slic3r::GCodeProcessor processor;
    // The parser is handed a narrow path as well, so a G-code file under a non-ASCII folder is read
    // through the same staging copy the import uses rather than failing on the encoding.
    processor.process_file(utf8_from_path(stage_model_for_slicer(path_from_utf8(path))));
    *parsed = processor.get_result();

    {
        std::lock_guard<std::mutex> lock(m_gcode_mutex);
        // Two previews may race here; either parsed copy is the same file.
        if (!m_gcode)
            m_gcode = parsed;
        return m_gcode;
    }
}

json SlicerService::layer_preview(const json &p)
{
    const std::string mode = p.value("mode", std::string("both"));
    if (mode != "extrusion" && mode != "travel" && mode != "both")
        throw RpcError(-32602, "layer.preview mode must be extrusion, travel or both");

    const std::shared_ptr<const Slic3r::GCodeProcessorResult> result = gcode_result();

    // Moves are bucketed by print height, not by the order they appear in: a
    // print visits layers in order, but travel and lift moves wander between
    // heights and must not invent extra layers. Only buckets that hold a move
    // the caller asked for are counted, so the slider matches what is drawn.
    std::map<unsigned, std::vector<const Slic3r::GCodeProcessorResult::MoveVertex *>> by_height;
    for (const Slic3r::GCodeProcessorResult::MoveVertex &move : result->moves) {
        const bool extrusion = move.type == Slic3r::EMoveType::Extrude;
        if (!extrusion && move.type != Slic3r::EMoveType::Travel)
            continue;
        if (mode == "extrusion" && !extrusion)
            continue;
        if (mode == "travel" && extrusion)
            continue;
        // The processor already decided which layer a move belongs to. Keying on
        // the raw z instead would split one layer into a dozen: travelling
        // between layers ramps z, and those intermediate heights are not layers.
        by_height[move.layer_id].push_back(&move);
    }
    if (by_height.empty())
        throw RpcError(-32007, "the last G-code has no moves to preview");

    std::vector<unsigned> heights;
    heights.reserve(by_height.size());
    for (const auto &entry : by_height)
        heights.push_back(entry.first);

    const int last = (int) heights.size() - 1;
    int       from = p.value("from", 0);
    int       to   = p.value("to", last);
    if (from < 0 || to < from || from > last)
        throw RpcError(-32602, "layer.preview range " + std::to_string(from) + ".." + std::to_string(to) +
                                   " is outside 0.." + std::to_string(last));
    to = std::min(to, last);

    json layers = json::array();
    for (int layer = from; layer <= to; ++layer) {
        const unsigned key = heights[(size_t) layer];
        // print_z is the layer height the slicer reported; fall back to the
        // first move's z only when the file carries no such record.
        double z = 0.0;
        // Segments, not points: a move carries only where it ends, and a viewer that had to
        // remember the previous point per category would be re-deriving the geometry on every
        // frame. Four numbers per segment also survive the trip as numbers a Float32Array can
        // take directly, instead of one object per move.
        json   extrusion = json::array();
        json   support   = json::array();
        json   travel    = json::array();
        bool   has_previous = false;
        double px = 0.0, py = 0.0;
        for (const Slic3r::GCodeProcessorResult::MoveVertex *move : by_height.at(key)) {
            const bool extrusion_move = move->type == Slic3r::EMoveType::Extrude;
            if (z == 0.0)
                z = move->print_z > 0.0f ? (double) move->print_z : (double) move->position.z();
            const double x = std::round(move->position.x() * 1000.0) / 1000.0;
            const double y = std::round(move->position.y() * 1000.0) / 1000.0;
            if (has_previous) {
                // The connecting segment belongs to the move that produced it; a travel followed by
                // an extrusion is one travel, not a half-extruded line.
                json &bucket = extrusion_move ? (Slic3r::is_support(move->extrusion_role) ? support : extrusion)
                                              : travel;
                bucket.push_back(px);
                bucket.push_back(py);
                bucket.push_back(x);
                bucket.push_back(y);
            }
            has_previous = true;
            px           = x;
            py           = y;
        }
        json entry = json{{"index", layer}, {"layer_id", key}, {"z", z}};
        if (!extrusion.empty())
            entry["extrusion"] = std::move(extrusion);
        if (!support.empty())
            entry["support"] = std::move(support);
        if (!travel.empty())
            entry["travel"] = std::move(travel);
        layers.push_back(std::move(entry));
    }

    return json{{"layers", std::move(layers)},
                {"layer_count", (int) heights.size()},
                {"from", from},
                {"to", to}};
}

json SlicerService::seam_preview(const json &p)
{
    (void) p;
    const std::shared_ptr<const Slic3r::GCodeProcessorResult> result = gcode_result();

    // The seam is where the outer wall loop starts, so the honest answer is the
    // first external-perimeter point of every layer, plus whatever the processor
    // itself flagged as a seam. The two sets overlap; they are merged per layer.
    json            points = json::array();
    std::set<unsigned> claimed;
    for (const Slic3r::GCodeProcessorResult::MoveVertex &move : result->moves) {
        if (move.type != Slic3r::EMoveType::Seam)
            continue;
        claimed.insert(move.layer_id);
        points.push_back(json{{"x", move.position.x()},
                              {"y", move.position.y()},
                              {"z", move.print_z > 0.0f ? (double) move.print_z : (double) move.position.z()},
                              {"layer_id", move.layer_id},
                              {"source", "processor"}});
    }

    std::set<unsigned> seen;
    for (const Slic3r::GCodeProcessorResult::MoveVertex &move : result->moves) {
        if (move.type != Slic3r::EMoveType::Extrude || move.extrusion_role != Slic3r::erExternalPerimeter)
            continue;
        const unsigned key = move.layer_id;
        if (!seen.insert(key).second || claimed.count(key) != 0)
            continue;
        points.push_back(json{{"x", move.position.x()},
                              {"y", move.position.y()},
                              {"z", move.print_z > 0.0f ? (double) move.print_z : (double) move.position.z()},
                              {"layer_id", move.layer_id},
                              {"source", "wall_start"}});
    }

    const int count = (int) points.size();
    return json{{"points", std::move(points)}, {"count", count}};
}

json SlicerService::supports_preview(const json &p)
{
    (void) p;

    // 1. The volumes the slicer will treat as support: enforcers and blockers.
    //    Their triangles go out as they are, already in world coordinates.
    json volumes = json::array();
    run_on_main([&volumes]() {
        Slic3r::GUI::Plater *plater = require_plater();
        const Slic3r::Model &model  = plater->model();
        for (size_t i = 0; i < model.objects.size(); ++i) {
            const Slic3r::ModelObject *object = model.objects[i];
            const Slic3r::Transform3d trafo =
                object->instances.empty() ? Slic3r::Transform3d::Identity()
                                          : object->instances.front()->get_matrix();
            for (const Slic3r::ModelVolume *volume : object->volumes) {
                const char *role = nullptr;
                if (volume->type() == Slic3r::ModelVolumeType::SUPPORT_ENFORCER)
                    role = "enforcer";
                else if (volume->type() == Slic3r::ModelVolumeType::SUPPORT_BLOCKER)
                    role = "blocker";
                if (role == nullptr)
                    continue;

                const ::indexed_triangle_set &its    = volume->mesh().its;
                const Slic3r::Transform3d     matrix = trafo * volume->get_matrix();
                // Flat arrays and world coordinates, same as object.mesh: an enforcer drawn where
                // the model is not would be worse than not drawing it at all.
                std::vector<float>  vertices;
                std::vector<int>    triangles;
                vertices.reserve(its.vertices.size() * 3);
                triangles.reserve(its.indices.size() * 3);
                for (const Slic3r::Vec3f &vertex : its.vertices) {
                    const Slic3r::Vec3d world = matrix * vertex.cast<double>();
                    vertices.push_back((float) world.x());
                    vertices.push_back((float) world.y());
                    vertices.push_back((float) world.z());
                }
                for (const auto &t : its.indices) {
                    triangles.push_back((int) t(0));
                    triangles.push_back((int) t(1));
                    triangles.push_back((int) t(2));
                }
                volumes.push_back(json{{"object", (int) i},
                                       {"role", role},
                                       {"vertices", std::move(vertices)},
                                       {"triangles", std::move(triangles)}});
            }
        }
    });

    // 2. What the last slice actually produced. When nothing has been sliced the
    //    model side alone is the honest answer, so that is not an error.
    json result_block = json{{"sliced", false}};
    try {
        const std::shared_ptr<const Slic3r::GCodeProcessorResult> result = gcode_result();
        Slic3r::BoundingBoxf3 box;
        size_t             segments = 0;
        for (const Slic3r::GCodeProcessorResult::MoveVertex &move : result->moves) {
            if (move.type != Slic3r::EMoveType::Extrude || !Slic3r::is_support(move.extrusion_role))
                continue;
            box.merge(move.position.cast<double>());
            ++segments;
        }
        result_block = json{{"sliced", true},
                            {"segments", (int) segments},
                            {"bbox", bbox_to_json(box)}};
    } catch (const RpcError &) {
        // no slice yet: keep the model-side answer
    }

    return json{{"volumes", std::move(volumes)}, {"result", std::move(result_block)}};
}

json SlicerService::overhang_preview(const json &p)
{
    // Faces whose outward normal points down more steeply than the angle the
    // caller asks for. 45 degrees is the same threshold the support generator
    // uses by default, so the preview and the supports agree out of the box.
    const double angle = p.value("angle", 45.0);
    if (angle <= 0.0 || angle >= 90.0)
        throw RpcError(-32602, "overhang.preview angle must be between 0 and 90 degrees");
    const double threshold = -std::cos(angle * M_PI / 180.0);

    return run_on_main([threshold, angle]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        const Slic3r::Model &model  = plater->model();

        json faces = json::array();
        for (size_t i = 0; i < model.objects.size(); ++i) {
            const Slic3r::ModelObject *object = model.objects[i];
            // One instance is enough to tell which faces overhang; the caller
            // gets the object id and reapplies its own transform.
            const Slic3r::Transform3d trafo =
                object->instances.empty() ? Slic3r::Transform3d::Identity()
                                          : object->instances.front()->get_matrix();

            for (const Slic3r::ModelVolume *volume : object->volumes) {
                if (volume->type() != Slic3r::ModelVolumeType::MODEL_PART &&
                    volume->type() != Slic3r::ModelVolumeType::PARAMETER_MODIFIER)
                    continue;
                const ::indexed_triangle_set &its    = volume->mesh().its;
                const Slic3r::Transform3d           matrix = trafo * volume->get_matrix();
                json                               ids    = json::array();
                for (size_t f = 0; f < its.indices.size(); ++f) {
                    const auto &a = its.vertices[(size_t) its.indices[f](0)];
                    const auto &b = its.vertices[(size_t) its.indices[f](1)];
                    const auto &c = its.vertices[(size_t) its.indices[f](2)];
                    const Slic3r::Vec3d  n = ((b - a).cast<double>().cross((c - a).cast<double>())).normalized();
                    // Rotating the normal is enough; the faces themselves are
                    // reported by index, as facet ids.
                    const Slic3r::Vec3d world = (matrix.matrix().block<3, 3>(0, 0) * n).normalized();
                    if (world.z() < threshold)
                        ids.push_back((int) f);
                }
                if (!ids.empty())
                    faces.push_back(json{{"object", (int) i}, {"volume", volume->name}, {"faces", std::move(ids)}});
            }
        }
        return json{{"angle", angle}, {"faces", std::move(faces)}};
    });
}

// -------------------------------------------------------------- multi-plate

json SlicerService::plate_remove(const json &p)
{
    if (!p.contains("plate") || !p.at("plate").is_number_integer())
        throw RpcError(-32602, "plate.remove needs 'plate' (1-based)");
    const int plate = p.at("plate").get<int>();

    return run_on_main([this, plate]() -> json {
        Slic3r::GUI::Plater      *plater = require_plater();
        Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();
        if (plate < 1 || plate > plates.get_plate_count())
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist, the document has " +
                                       std::to_string(plates.get_plate_count()));
        // The document cannot be without a plate: the GUI greys the same action out.
        if (!plater->can_delete_plate())
            throw RpcError(-32004, "the last plate of a document cannot be removed");
        plater->delete_plate(plate - 1);
        shadow_changed();
        return json{{"plates", plates.get_plate_count()},
                    {"current_plate", plates.get_curr_plate_index() + 1},
                    {"rev", m_shadow.rev}};
    });
}

json SlicerService::plate_duplicate(const json &p)
{
    if (!p.contains("plate") || !p.at("plate").is_number_integer())
        throw RpcError(-32602, "plate.duplicate needs 'plate' (1-based)");
    const int plate = p.at("plate").get<int>();

    return run_on_main([this, plate]() -> json {
        Slic3r::GUI::Plater      *plater = require_plater();
        Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();
        if (plate < 1 || plate > plates.get_plate_count())
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist");
        if (!plater->can_add_plate())
            throw RpcError(-32004, "cannot add another plate to this document");
        const int created = plater->duplicate_plate(plate - 1);
        if (created < 0)
            throw RpcError(-32004, "the plate was not duplicated");
        shadow_changed();
        return json{{"plate", created + 1},
                    {"plates", plates.get_plate_count()},
                    {"objects", (int) plater->model().objects.size()},
                    {"rev", m_shadow.rev}};
    });
}

json SlicerService::plate_rename(const json &p)
{
    if (!p.contains("plate") || !p.at("plate").is_number_integer())
        throw RpcError(-32602, "plate.rename needs 'plate' (1-based)");
    if (!p.contains("name") || !p.at("name").is_string())
        throw RpcError(-32602, "plate.rename needs 'name'");
    const int         plate = p.at("plate").get<int>();
    const std::string name  = p.at("name").get<std::string>();

    return run_on_main([this, plate, name]() -> json {
        Slic3r::GUI::Plater      *plater = require_plater();
        Slic3r::GUI::PartPlateList &plates = plater->get_partplate_list();
        if (plate < 1 || plate > plates.get_plate_count())
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist");
        // rename_plate is the undoable path the GUI's own plate menu uses; setting
        // the name straight on the PartPlate would skip the undo record.
        plater->rename_plate(plate - 1, name);
        shadow_changed();
        return json{{"plate", plate}, {"name", name}, {"rev", m_shadow.rev}};
    });
}

// ------------------------------------------------------------- the machines

json SlicerService::printer_list(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();

        // A printer is described by what a person needs to tell two of them apart
        // and what the plate view has to know: bed size, height, nozzles, model.
        auto bed_size = [](const Slic3r::DynamicPrintConfig &config) -> std::pair<double, double> {
            const Slic3r::ConfigOptionPoints *area = config.option<Slic3r::ConfigOptionPoints>("printable_area");
            if (area == nullptr || area->values.empty())
                return {0.0, 0.0};
            double min_x = area->values.front().x(), max_x = min_x;
            double min_y = area->values.front().y(), max_y = min_y;
            for (const Slic3r::Vec2d &point : area->values) {
                min_x = std::min(min_x, point.x());
                max_x = std::max(max_x, point.x());
                min_y = std::min(min_y, point.y());
                max_y = std::max(max_y, point.y());
            }
            return {max_x - min_x, max_y - min_y};
        };

        const std::string selected = bundle->printers.get_selected_preset_name();
        json              printers = json::array();
        std::set<std::string> seen;
        for (const Slic3r::Preset &preset : bundle->printers.get_presets()) {
            if (!seen.insert(preset.name).second)
                continue;
            const Slic3r::DynamicPrintConfig &config = preset.config;

            json nozzles = json::array();
            if (const auto *diameters = config.option<Slic3r::ConfigOptionFloats>("nozzle_diameter"))
                for (const double value : diameters->values)
                    nozzles.push_back(value);

            double height = 0.0;
            if (const auto *option = config.option<Slic3r::ConfigOptionFloat>("printable_height"))
                height = option->value;

            std::string model;
            if (const auto *option = config.option<Slic3r::ConfigOptionString>("printer_model"))
                model = option->value;

            const auto size = bed_size(config);
            printers.push_back(json{
                {"name", preset.name},
                {"model", model},
                {"source", preset.is_system ? "system" : "user"},
                {"visible", preset.is_visible},
                {"selected", preset.name == selected},
                {"bed", json{size.first, size.second}},
                {"printable_height", height},
                {"nozzles", std::move(nozzles)},
            });
        }
        return json{{"printers", std::move(printers)}, {"selected", selected}};
    });
}

// ---------------------------------------------------------------- filaments

namespace {

// One slot is one extruder's filament: what the printer will actually load there.
json slot_to_json(const Slic3r::Preset *preset, int index, const std::string &name)
{
    json slot{{"index", index}, {"name", name}};
    if (preset == nullptr)
        return slot;
    const Slic3r::DynamicPrintConfig &config = preset->config;

    auto first_string = [&config](const char *key) -> std::string {
        if (const auto *option = config.option<Slic3r::ConfigOptionStrings>(key))
            if (!option->values.empty())
                return option->values.front();
        return {};
    };
    auto first_int = [&config](const char *key) -> int {
        if (const auto *option = config.option<Slic3r::ConfigOptionInts>(key))
            if (!option->values.empty())
                return option->values.front();
        return 0;
    };
    auto first_float = [&config](const char *key) -> double {
        if (const auto *option = config.option<Slic3r::ConfigOptionFloats>(key))
            if (!option->values.empty())
                return option->values.front();
        return 0.0;
    };

    slot["type"]           = first_string("filament_type");
    slot["colour"]         = first_string("filament_colour");
    slot["nozzle_temp"]    = first_int("nozzle_temperature");
    slot["bed_temp"]       = first_int("hot_plate_temp");
    slot["density"]        = first_float("filament_density");
    slot["cost"]           = first_float("filament_cost");
    slot["spool_weight"]   = first_float("filament_spool_weight");
    slot["source"]         = preset->is_system ? "system" : "user";
    return slot;
}

json slots_of(Slic3r::PresetBundle &bundle)
{
    json slots = json::array();
    for (size_t i = 0; i < bundle.filament_presets.size(); ++i) {
        const std::string  &name   = bundle.filament_presets[i];
        const Slic3r::Preset *preset = bundle.filaments.find_preset(name);
        slots.push_back(slot_to_json(preset, (int) i + 1, name));
    }
    return slots;
}

} // namespace

json SlicerService::filament_slots(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        // The printer decides how many filaments the machine can hold; a plate with
        // fewer slots than extruders is what makes a multi-colour print fail late.
        size_t extruders = bundle->filament_presets.size();
        json   slots     = slots_of(*bundle);

        // A filament preset does not carry its colour: the colour is a property of the
        // project (the spool loaded in the machine), kept in the plate config. Reading it
        // there is what makes the slot list match the AMS picture on screen.
        if (Slic3r::GUI::Plater *plater = Slic3r::GUI::wxGetApp().plater())
            if (const Slic3r::DynamicPrintConfig *config = plater->config())
                if (const auto *colours = config->option<Slic3r::ConfigOptionStrings>("filament_colour"))
                    for (size_t i = 0; i < slots.size() && i < colours->values.size(); ++i)
                        if (slots[i]["colour"].get<std::string>().empty())
                            slots[i]["colour"] = colours->values[i];

        json out{{"slots", std::move(slots)}, {"extruders", (int) extruders}};
        if (const Slic3r::Preset *printer = &bundle->printers.get_selected_preset())
            if (const auto *nozzles = printer->config.option<Slic3r::ConfigOptionFloats>("nozzle_diameter"))
                out["nozzles"] = (int) nozzles->values.size();
        return out;
    });
}

json SlicerService::filament_set(const json &p)
{
    if (!p.contains("slot") || !p.at("slot").is_number_integer())
        throw RpcError(-32602, "filament.set needs 'slot' (1-based)");
    if (!p.contains("name") || !p.at("name").is_string())
        throw RpcError(-32602, "filament.set needs 'name'");
    const int         slot = p.at("slot").get<int>();
    const std::string name = p.at("name").get<std::string>();

    return run_on_main([this, slot, name]() -> json {
        Slic3r::PresetBundle *bundle = require_presets();
        if (bundle->filaments.find_preset(name) == nullptr)
            throw RpcError(-32002, "unknown filament preset: " + name);
        if (slot < 1 || (size_t) slot > bundle->filament_presets.size())
            throw RpcError(-32002, "slot " + std::to_string(slot) + " does not exist, the machine has " +
                                       std::to_string(bundle->filament_presets.size()));
        // Same rule as preset.set: the spool goes into the shadow, and replaying it loads the preset
        // and puts back the values typed into that slot, so swapping a spool cannot silently undo them.
        if (m_shadow.filament_names.size() < (size_t) slot)
            m_shadow.filament_names.resize((size_t) slot);
        m_shadow.filament_names[(size_t) slot - 1] = name;
        shadow_changed();
        apply_shadow();
        return json{{"slots", slots_of(*bundle)}, {"extruders", (int) bundle->filament_presets.size()},
                    {"rev", m_shadow.rev}};
    });
}

json SlicerService::object_set_filament(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.set_filament needs 'id'");
    if (!p.contains("filament") || !p.at("filament").is_number_integer())
        throw RpcError(-32602, "object.set_filament needs 'filament' (1-based extruder)");
    const int id       = p.at("id").get<int>();
    const int filament = p.at("filament").get<int>();
    if (filament < 1)
        throw RpcError(-32602, "object.set_filament needs a 1-based 'filament'");

    return run_on_main([this, id, filament]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        Slic3r::ModelObject *object = plater->model().objects[(size_t) id];

        // Per-object filament is the object's own "extruder" override; the same
        // key the GUI writes when a filament is picked for a selection.
        Slic3r::ConfigSubstitutionContext ctxt{Slic3r::ForwardCompatibilitySubstitutionRule::Enable};
        object->config.set_deserialize("extruder", std::to_string(filament), ctxt);
        if (!ctxt.empty())
            throw RpcError(-32005, "the object does not accept a filament override: " + ctxt.substitutions.front().old_value);
        plater->update();

        std::string stored;
        if (const Slic3r::ConfigOption *option = object->config.option("extruder"))
            stored = option->serialize();
        shadow_changed();
        return json{{"id", id}, {"filament", stored.empty() ? std::to_string(filament) : stored},
                    {"rev", m_shadow.rev}};
    });
}

// ------------------------------------------------------------------- schema

namespace {

// The GUI builds its settings pages from these definitions, so publishing them is
// what lets a web panel show the same rows with the same labels, units and limits
// instead of a hand-picked subset that drifts from PrintConfig.cpp.
const char *option_type_name(Slic3r::ConfigOptionType type)
{
    switch (type) {
    case Slic3r::coFloat: return "float";
    case Slic3r::coFloats: return "floats";
    case Slic3r::coInt: return "int";
    case Slic3r::coInts: return "ints";
    case Slic3r::coString: return "string";
    case Slic3r::coStrings: return "strings";
    case Slic3r::coPercent: return "percent";
    case Slic3r::coPercents: return "percents";
    case Slic3r::coFloatOrPercent: return "float_or_percent";
    case Slic3r::coFloatsOrPercents: return "floats_or_percents";
    case Slic3r::coPoint: return "point";
    case Slic3r::coPoints: return "points";
    case Slic3r::coPoint3: return "point3";
    case Slic3r::coBool: return "bool";
    case Slic3r::coBools: return "bools";
    case Slic3r::coEnum: return "enum";
    case Slic3r::coEnums: return "enums";
    default: return "other";
    }
}

} // namespace

json SlicerService::preset_schema(const json &p)
{
    const std::string kind = p.value("kind", std::string("process"));

    const std::vector<std::string> *keys = nullptr;
    if (kind == "process")
        keys = &Slic3r::Preset::print_options();
    else if (kind == "filament")
        keys = &Slic3r::Preset::filament_options();
    else if (kind == "printer")
        keys = &Slic3r::Preset::printer_options();
    else
        throw RpcError(-32602, "preset.schema kind must be process, filament or printer");

    const Slic3r::PrintConfigDef &definitions = Slic3r::print_config_def;

    json options = json::array();
    for (const std::string &key : *keys) {
        const Slic3r::ConfigOptionDef *definition = definitions.get(key);
        if (definition == nullptr)
            continue;
        json option{
            {"key", key},
            {"label", definition->label.empty() ? key : definition->label},
            {"tooltip", definition->tooltip},
            {"category", definition->category},
            {"sidetext", definition->sidetext},
            {"type", option_type_name(definition->type)},
            {"mode", (int) definition->mode},
            {"readonly", definition->readonly},
            {"min", definition->min},
            {"max", definition->max},
        };
        if (!definition->full_label.empty())
            option["full_label"] = definition->full_label;
        if (definition->default_value)
            option["default"] = definition->default_value->serialize();
        if (!definition->enum_values.empty()) {
            option["enum_values"] = definition->enum_values;
            option["enum_labels"] = definition->enum_labels;
        }
        if (!definition->ratio_over.empty())
            option["ratio_over"] = definition->ratio_over;
        options.push_back(std::move(option));
    }
    return json{{"kind", kind}, {"count", (int) options.size()}, {"options", std::move(options)}};
}

json SlicerService::config_get_preset(const std::string &kind, int index)
{
    Slic3r::PresetBundle *bundle = require_presets();

    // `dirty` lists the keys this preset has changed and has not saved yet: what is showing is the
    // shadow, and the client can mark the rows without diffing 400 options itself.
    if (kind == "process") {
        const Slic3r::Preset &preset = bundle->prints.get_edited_preset();
        return json{{"kind", kind}, {"name", preset.name}, {"rev", m_shadow.rev},
                    {"dirty", m_shadow.keys_of("process", preset.name)}, {"config", config_to_json(preset.config)}};
    }
    if (kind == "printer") {
        const Slic3r::Preset &preset = bundle->printers.get_edited_preset();
        return json{{"kind", kind}, {"name", preset.name}, {"rev", m_shadow.rev},
                    {"dirty", m_shadow.keys_of("printer", preset.name)}, {"config", config_to_json(preset.config)}};
    }
    if (kind == "filament") {
        // Filament settings are per slot: slot N is the preset the Nth extruder loads.
        const int slot = index > 0 ? index : 1;
        if ((size_t) slot > bundle->filament_presets.size())
            throw RpcError(-32002, "slot " + std::to_string(slot) + " does not exist");
        const std::string    &name   = bundle->filament_presets[(size_t) slot - 1];
        const Slic3r::Preset *preset = bundle->filaments.find_preset(name);
        if (preset == nullptr)
            throw RpcError(-32002, "unknown filament preset: " + name);
        return json{{"kind", kind}, {"name", name}, {"slot", slot}, {"rev", m_shadow.rev},
                    {"dirty", m_shadow.keys_of("filament", name)}, {"config", config_to_json(preset->config)}};
    }
    throw RpcError(-32602, "config.get kind must be process, filament or printer");
}

// --------------------------------------------------------- toolpath preview
//
// layer.preview answers "what is on this layer". This one answers "which feature is
// that line": every segment is grouped by its extrusion role, the same split the
// GUI legend uses, so the web preview can colour and toggle features instead of
// drawing one blue mass.

namespace {

const char *role_name(Slic3r::ExtrusionRole role)
{
    switch (role) {
    case Slic3r::erPerimeter: return "perimeter";
    case Slic3r::erExternalPerimeter: return "external_perimeter";
    case Slic3r::erOverhangPerimeter: return "overhang_perimeter";
    case Slic3r::erInternalInfill: return "internal_infill";
    case Slic3r::erSolidInfill: return "solid_infill";
    case Slic3r::erTopSolidInfill: return "top_solid_infill";
    case Slic3r::erBottomSurface: return "bottom_surface";
    case Slic3r::erIroning: return "ironing";
    case Slic3r::erBridgeInfill: return "bridge_infill";
    case Slic3r::erInternalBridgeInfill: return "internal_bridge_infill";
    case Slic3r::erGapFill: return "gap_fill";
    case Slic3r::erSkirt: return "skirt";
    case Slic3r::erBrim: return "brim";
    case Slic3r::erSupportMaterial: return "support_material";
    case Slic3r::erSupportMaterialInterface: return "support_material_interface";
    case Slic3r::erSupportTransition: return "support_transition";
    case Slic3r::erWipeTower: return "wipe_tower";
    case Slic3r::erCustom: return "custom";
    case Slic3r::erMixed: return "mixed";
    default: return "none";
    }
}

} // namespace

json SlicerService::toolpath_preview(const json &p)
{
    (void) p;
    const std::shared_ptr<const Slic3r::GCodeProcessorResult> result = gcode_result();

    std::map<unsigned, std::vector<const Slic3r::GCodeProcessorResult::MoveVertex *>> by_layer;
    for (const Slic3r::GCodeProcessorResult::MoveVertex &move : result->moves)
        if (move.type == Slic3r::EMoveType::Extrude)
            by_layer[move.layer_id].push_back(&move);
    if (by_layer.empty())
        throw RpcError(-32007, "the last G-code has no extrusion to preview");

    std::set<int>       roles_seen;
    json                layers = json::array();
    int                 index  = 0;
    for (const auto &[layer_id, moves] : by_layer) {
        // Role -> flat segments for this layer. Segments rather than points, so the
        // viewport never has to remember a previous position per role.
        std::map<int, json> segments;
        double              z          = 0.0;
        bool                has_previous = false;
        double              px = 0.0, py = 0.0;
        for (const Slic3r::GCodeProcessorResult::MoveVertex *move : moves) {
            if (z == 0.0)
                z = move->print_z > 0.0f ? (double) move->print_z : (double) move->position.z();
            const double x = std::round(move->position.x() * 1000.0) / 1000.0;
            const double y = std::round(move->position.y() * 1000.0) / 1000.0;
            const int    role = (int) move->extrusion_role;
            roles_seen.insert(role);
            json &bucket = segments.count(role) != 0 ? segments.at(role) : (segments[role] = json::array());
            if (has_previous) {
                bucket.push_back(px);
                bucket.push_back(py);
                bucket.push_back(x);
                bucket.push_back(y);
            }
            has_previous = true;
            px           = x;
            py           = y;
        }
        json roles = json::object();
        for (auto &[role, flat] : segments)
            roles[std::to_string(role)] = std::move(flat);
        layers.push_back(json{{"index", index++}, {"layer_id", layer_id}, {"z", z}, {"roles", std::move(roles)}});
    }

    json roles = json::array();
    for (const int role : roles_seen)
        roles.push_back(json{{"id", role}, {"name", role_name((Slic3r::ExtrusionRole) role)}});

    // Count first: reading layers.size() after the move below would report 0.
    const int layer_count = (int) layers.size();
    return json{{"layers", std::move(layers)},
                {"layer_count", layer_count},
                {"roles", std::move(roles)}};
}

// ------------------------------------------------------ statistics of the last G-code
//
// The wx Preview tab prints three numbers next to the toolpath: how long the print takes, how
// much filament it eats and how far the head travels. They are read from the same parsed G-code
// the previews draw, so the panel can never contradict the picture.
//
// Time comes from the processor's own estimate (the "normal" time model — the machine's real
// acceleration limits). Filament and travel are summed from the moves, which is exact: every
// extrusion move carries its own filament delta and every travel move its own distance.

json SlicerService::gcode_statistics(const json &)
{
    const std::shared_ptr<const Slic3r::GCodeProcessorResult> result = gcode_result();
    const Slic3r::PrintEstimatedStatistics &stats = result->print_statistics;

    // The numbers come from the processor's own tallies rather than a second pass over the moves:
    // those tallies already fold in every E axis change the file contains (retractions, wipes, the
    // filament that goes into the wipe tower), so they match what the wx Preview tab and the
    // printer's own screen report for the same file.
    double       length = 0.0;
    double       volume = 0.0;
    double       weight = 0.0;
    bool         have_weight = true;   // stays true only while every used filament declares a density
    json         extruders = json::array();
    for (const auto &[extruder, mm3] : stats.total_volumes_per_extruder) {
        if (mm3 <= 0.0)
            continue;
        // Filament length follows from the volume and the strand's cross-section; the diameter the
        // G-code itself declares is the only one that can be trusted here.
        const double diameter = extruder < result->filament_diameters.size() && result->filament_diameters[extruder] > 0.0
                                    ? (double) result->filament_diameters[extruder]
                                    : 1.75;
        const double area     = M_PI * 0.25 * diameter * diameter;
        const double mm       = mm3 / area;
        // Grams need the material density, which only some filaments declare. A partial weight
        // would be a wrong weight, so it is reported only when every used filament has one.
        const double density = extruder < result->filament_densities.size() ? (double) result->filament_densities[extruder] : 0.0;
        const double grams   = density > 0.0 ? mm3 / 1000.0 * density : 0.0;
        if (density > 0.0)
            weight += grams;
        else
            have_weight = false;
        length += mm;
        volume += mm3;
        extruders.push_back(json{{"extruder", (int) extruder}, {"length_mm", mm}, {"volume_mm3", mm3}, {"weight_g", grams}});
    }

    const double seconds =
        (double) stats.modes[(size_t) Slic3r::PrintEstimatedStatistics::ETimeMode::Normal].time;

    json out{{"time_seconds", seconds},
             {"filament_length_mm", length},
             {"filament_volume_mm3", volume},
             {"travel_mm", (double) stats.total_travel_distance},
             {"per_extruder", std::move(extruders)}};
    // `extruders` was moved into `out` above, so the guard is on the total, not on the array.
    if (have_weight && weight > 0.0)
        out["filament_weight_g"] = weight;
    return out;
}

json SlicerService::gcode_current(const json &)
{
    std::string path;
    {
        std::lock_guard<std::mutex> lock(m_gcode_mutex);
        path = m_last_gcode;
    }
    return json{{"path", path}, {"exists", !path.empty() && fs::exists(path_from_utf8(path))}};
}

// ------------------------------------------------------- thumbnail in G-code
//
// The slicer writes the plate picture into the G-code as a base64 PNG block, which
// is what a printer's screen shows before a print. Reading it back means the web
// panel shows the very image the printer will, not a second render that could
// disagree with it.

json SlicerService::gcode_thumbnail(const json &p)
{
    std::string path = p.value("path", std::string());
    if (path.empty()) {
        std::lock_guard<std::mutex> lock(m_gcode_mutex);
        path = m_last_gcode;
    }
    if (path.empty())
        throw RpcError(-32004, "nothing has been sliced yet: call slice.start first");
    if (!fs::exists(path_from_utf8(path)))
        throw RpcError(-32007, "the G-code of the last job is gone: " + path);

    // The G-code path is UTF-8; a Windows path or stream opened on the narrow string reads it as ANSI.
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file)
        throw RpcError(-32007, "cannot open the G-code: " + path);

    // The file carries one picture per configured size. A panel wants the biggest one it can get, so
    // every block is read and the largest kept rather than stopping at the first.
    struct Block {
        int         width = 0, height = 0;
        size_t      declared = 0;
        std::string encoded;
    };
    Block       best;
    bool        inside     = false;
    bool        collecting = false;
    Block       current;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!inside) {
            // Any of the formats the slicer can emit is announced by this marker.
            if (line.find("THUMBNAIL_BLOCK_START") != std::string::npos) {
                inside     = true;
                collecting = false;
                current    = Block{};
            }
            continue;
        }
        if (!collecting) {
            // "; thumbnail begin 300x300 12345"
            const size_t tag = line.find(" begin ");
            if (tag != std::string::npos) {
                const size_t x = line.find('x', tag);
                if (x != std::string::npos) {
                    const size_t space = line.find(' ', x);
                    try {
                        current.width    = std::stoi(line.substr(tag + 7, x - (tag + 7)));
                        current.height   = std::stoi(line.substr(x + 1, space - (x + 1)));
                        current.declared = (size_t) std::stoull(line.substr(space + 1));
                    } catch (const std::exception &) {
                        current.width = current.height = 0;
                        current.declared               = 0;
                    }
                    collecting = true;
                }
            } else if (line.find("THUMBNAIL_BLOCK_END") != std::string::npos) {
                inside = false;
            }
            continue;
        }
        if (line.find(" end") != std::string::npos && line.rfind(";", 0) == 0 && line.size() < 40) {
            if (!current.encoded.empty() &&
                (long) current.width * (long) current.height > (long) best.width * (long) best.height)
                best = current;
            collecting = false;
            continue;
        }
        if (line.find("THUMBNAIL_BLOCK_END") != std::string::npos) {
            inside = false;
            continue;
        }
        // Body lines look like "; <base64>"; the prefix is part of the comment.
        if (line.rfind("; ", 0) == 0)
            current.encoded += line.substr(2);
        else if (line.rfind(";", 0) == 0)
            current.encoded += line.substr(1);
    }

    if (best.encoded.empty())
        return json{{"path", path},
                    {"found", false},
                    {"reason", "this G-code carries no thumbnail block; the file was written before the picture "
                               "was added, or by an export that skipped it"}};

    return json{{"path", path},
                {"found", true},
                {"width", best.width},
                {"height", best.height},
                {"declared_bytes", best.declared},
                {"mime", "image/png"},
                {"base64", std::move(best.encoded)}};
}

} // namespace slic3rw
