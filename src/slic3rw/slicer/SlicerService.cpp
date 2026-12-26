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
#include <cstdio>
#include <future>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>

#include <wx/app.h>
#include <wx/event.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "slic3r/GUI/BackgroundSlicingProcess.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"

#include "libslic3r/GCode/GCodeProcessor.hpp"

#include <cmath>
#include <map>
#include <set>

namespace fs = boost::filesystem;
using nlohmann::json;

namespace slic3rw {

namespace {

// The GUI thread and the wxApp that owns the main loop, captured on the main
// thread. Reading wxTheApp from an HTTP worker is not dependable: the global
// only holds when the app was installed through wxIMPLEMENT_APP, which we
// deliberately do not use.
std::thread::id g_gui_thread;
wxApp        *g_wx_app = nullptr;

bool on_gui_thread() { return std::this_thread::get_id() == g_gui_thread; }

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
        plater->Bind(Slic3r::GUI::EVT_SLICING_UPDATE, [this](Slic3r::SlicingStatusEvent &e) {
            this->set_progress(e.status.text, e.status.percent);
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
    if (method == "plate.bed")           return plate_bed(p);
    if (method == "object.add_file")     return object_add_file(p);
    if (method == "object.remove")       return object_remove(p);
    if (method == "object.duplicate")    return object_duplicate(p);
    if (method == "object.transform")    return object_transform(p);
    if (method == "object.arrange")      return object_arrange(p);
    if (method == "object.info")         return object_info(p);
    if (method == "object.mesh")         return object_mesh(p);
    if (method == "preset.list")         return preset_list(p);
    if (method == "preset.set")          return preset_set(p);
    if (method == "config.get")          return config_get(p);
    if (method == "config.set")          return config_set(p);
    if (method == "slice.start")         return slice_start(p);
    if (method == "job.status")          return job_status(p);
    if (method == "job.cancel")          return job_cancel(p);
    if (method == "job.result")          return job_result(p);
    if (method == "supports.preview")    return supports_preview(p);
    if (method == "overhang.preview")    return overhang_preview(p);
    if (method == "seam.preview")        return seam_preview(p);
    if (method == "layer.preview")       return layer_preview(p);

    throw RpcError(-32601, "unknown method: " + method);
}

// ---------------------------------------------------------------- document

json SlicerService::document_new(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        plater->new_project(true, true);
        return json{{"plates", plater->get_partplate_list().get_plate_count()}};
    });
}

json SlicerService::document_open(const json &p)
{
    if (!p.contains("path") || !p.at("path").is_string())
        throw RpcError(-32602, "document.open needs 'path'");
    const std::string path = p.at("path").get<std::string>();
    if (!fs::exists(path))
        throw RpcError(-32602, "no such file: " + path);

    const bool replace = p.value("replace", true);

    return run_on_main([path, replace]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (replace)
            plater->new_project(true, true);
        const std::vector<fs::path> files{fs::path(path)};
        const std::vector<size_t>   plates = plater->load_files(files);

        json objects = json::array();
        for (const Slic3r::ModelObject *object : plater->model().objects)
            objects.push_back(object->name);

        return json{
            {"path", path},
            {"plates_loaded", plates.size()},
            {"plates", plater->get_partplate_list().get_plate_count()},
            {"objects", std::move(objects)},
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
        const fs::path      target(path);
        if (!target.parent_path().empty())
            fs::create_directories(target.parent_path());
        if (plater->export_3mf(target) != 0)
            throw RpcError(-32003, "cannot write the project: " + path);
        return json{{"path", path}, {"size", fs::file_size(target)}};
    });
}

json SlicerService::document_state(const json &)
{
    return run_on_main([]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();

        json objects = json::array();
        int  index   = 0;
        for (const Slic3r::ModelObject *object : plater->model().objects) {
            const Slic3r::BoundingBoxf3 box = object->bounding_box_exact();
            objects.push_back(json{
                {"id", index++},
                {"name", object->name},
                {"volumes", object->volumes.size()},
                {"instances", object->instances.size()},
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

    return run_on_main([plate]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        const int            count  = plater->get_partplate_list().get_plate_count();
        if (plate < 1 || plate > count)
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist, the document has " + std::to_string(count));
        if (plater->get_partplate_list().get_curr_plate_index() != plate - 1)
            plater->select_plate(plate - 1);
        return json{{"plate", plate}};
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
    if (!fs::exists(path))
        throw RpcError(-32602, "no such file: " + path);

    return run_on_main([path]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        const std::vector<fs::path> files{fs::path(path)};
        const std::vector<size_t>   plates = plater->load_files(files);
        json ids = json::array();
        for (size_t i = 0; i < plater->model().objects.size(); ++i)
            ids.push_back((int) i);
        return json{{"plates_loaded", plates.size()}, {"objects", std::move(ids)}};
    });
}

json SlicerService::object_remove(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.remove needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        plater->delete_object_from_model((size_t) id, true);
        plater->update();
        return json{{"removed", id}, {"objects", (int) plater->model().objects.size()}};
    });
}

json SlicerService::plate_add(const json &p)
{
    return run_on_main([p]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (!plater->can_add_plate())
            throw RpcError(-32004, "cannot add another plate to this document");
        const int index = plater->add_plate();
        if (index < 0)
            throw RpcError(-32004, "the plate was not added");
        (void) p; // 'type' and 'profile' are accepted for forward compatibility
        return json{{"plate", plater->get_partplate_list().get_plate_count()},
                    {"index", index + 1}};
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

    return run_on_main([id, count]() -> json {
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
        return json{{"ids", std::move(ids)},
                    {"objects", (int) model.objects.size()}};
    });
}

json SlicerService::object_transform(const json &p)
{
    if (!p.contains("id") || !p.at("id").is_number_integer())
        throw RpcError(-32602, "object.transform needs 'id'");
    const int id = p.at("id").get<int>();

    return run_on_main([id, p]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (id < 0 || (size_t) id >= plater->model().objects.size())
            throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
        Slic3r::ModelObject *object = plater->model().objects[(size_t) id];

        if (p.contains("translate") && p.at("translate").is_array() && p.at("translate").size() == 3) {
            const auto &t = p.at("translate");
            object->translate(t[0].get<double>(), t[1].get<double>(), t[2].get<double>());
        }
        if (p.contains("scale") && p.at("scale").is_number())
            object->scale(p.at("scale").get<double>());
        // Angles cross the wire in degrees, the unit a person reads off a dialog; libslic3r wants
        // radians. Converting here keeps every client from having to remember.
        if (p.contains("rotate") && p.at("rotate").is_number())
            object->rotate(p.at("rotate").get<double>() * M_PI / 180.0, Slic3r::Z);

        plater->update();
        return json{{"id", id}, {"bbox", bbox_to_json(object->bounding_box_exact())}};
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
        plater->arrange();

        std::weak_ptr<bool> alive = m_alive;
        std::thread([this, alive]() {
            while (!alive.expired()) {
                if (run_on_main([]() { return require_plater()->get_ui_job_worker().is_idle(); }))
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
            if (alive.expired())
                return;
            run_on_main([]() { require_plater()->update(); });
            this->emit("arrange.done", json{{"ok", true}});
        }).detach();

        return json{{"started", true}};
    });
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

        return json{{"plate", index + 1},
                    {"shape", std::move(shape)},
                    {"printable_height", height},
                    {"origin", json{origin.x(), origin.y(), origin.z()}}};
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

        // World coordinates, the same space supports.preview and layer.preview speak: the object's
        // first instance matrix composed with each volume's own matrix. The viewport then draws the
        // mesh where the slicer will print it, with no transform of its own to get wrong.
        const Slic3r::Transform3d instance =
            object->instances.empty() ? Slic3r::Transform3d(Slic3r::Matrix3d::Identity())
                                      : object->instances.front()->get_matrix();

        // Flat arrays, not arrays of triples: a TypedArray wants x,y,z,x,y,z and a face list wants
        // a,b,c,a,b,c, so the caller can hand both straight to a buffer attribute without a loop in
        // JS over every vertex of every part.
        json   vertices = json::array();
        json   indices  = json::array();
        size_t base     = 0;
        for (const Slic3r::ModelVolume *volume : object->volumes) {
            const Slic3r::TriangleMesh   &mesh   = volume->mesh();
            const ::indexed_triangle_set &its    = mesh.its;
            const Slic3r::Transform3d     matrix = instance * volume->get_matrix();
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
    return run_on_main([p]() -> json {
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

        Slic3r::GUI::wxGetApp().load_current_presets();

        json actual_filaments = json::array();
        for (const std::string &name : bundle->filament_presets)
            actual_filaments.push_back(name);

        const std::string actual_printer = bundle->printers.get_selected_preset_name();
        const std::string actual_process = bundle->prints.get_selected_preset_name();
        bool applied = printer.empty() || actual_printer == printer;
        applied      = applied && (process.empty() || actual_process == process);
        applied      = applied && (filaments.empty() || (!actual_filaments.empty() && actual_filaments[0] == filaments.front()));

        json out{{"printer", actual_printer}, {"process", actual_process},
                 {"filaments", std::move(actual_filaments)}, {"applied", applied}};
        if (!applied)
            out["requested"] = json{{"printer", printer}, {"process", process}, {"filaments", filaments}};
        return out;
    });
}

// ------------------------------------------------------------------ config

json SlicerService::config_get(const json &p)
{
    const std::string scope = p.value("scope", std::string("plate"));
    const int         id    = p.value("id", -1);

    return run_on_main([scope, id]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();
        if (scope == "plate") {
            const Slic3r::DynamicPrintConfig *config = plater->config();
            if (config == nullptr)
                throw RpcError(-32003, "the plate has no configuration yet");
            return json{{"scope", "plate"}, {"config", config_to_json(*config)}};
        }
        if (scope == "object") {
            if (id < 0 || (size_t) id >= plater->model().objects.size())
                throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
            return json{{"scope", "object"}, {"id", id},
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

    return run_on_main([scope, id, patch]() -> json {
        Slic3r::GUI::Plater *plater = require_plater();

        auto apply = [&patch](auto &config) {
            // Same substitution policy the GUI uses when the user edits a value:
            // a stale enum name is replaced instead of throwing.
            Slic3r::ConfigSubstitutionContext ctxt{Slic3r::ForwardCompatibilitySubstitutionRule::Enable};
            for (auto it = patch.begin(); it != patch.end(); ++it)
                config.set_deserialize(it.key(), it.value().is_string() ? it.value().get<std::string>()
                                                                       : it.value().dump(), ctxt);
        };

        if (scope == "object") {
            if (id < 0 || (size_t) id >= plater->model().objects.size())
                throw RpcError(-32002, "object " + std::to_string(id) + " does not exist");
            Slic3r::ModelObject *object = plater->model().objects[(size_t) id];
            apply(object->config);
            plater->update();
            return json{{"scope", "object"}, {"id", id}, {"config", config_to_json(object->config)}};
        }
        if (scope == "plate") {
            // Plate-wide overrides live in the edited process preset, exactly
            // like a change made in the settings panel.
            Slic3r::PresetBundle *bundle = require_presets();
            apply(bundle->prints.get_edited_preset().config);
            Slic3r::GUI::wxGetApp().load_current_presets();
            plater->update();
            return json{{"scope", "plate"}, {"applied", patch.size()}};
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
        const int current = run_on_main([]() { return require_plater()->get_partplate_list().get_curr_plate_index() + 1; });
        plates.push_back(current);
    }
    for (const int plate : plates)
        if (plate < 1 || plate > count)
            throw RpcError(-32002, "plate " + std::to_string(plate) + " does not exist, the document has " + std::to_string(count));

    std::string job_id;
    {
        std::lock_guard<std::mutex> lock(m_job_mutex);
        job_id = "job-" + std::to_string(++m_job_seq);
        m_job  = Job{};
        m_job.id    = job_id;
        m_job.state = "running";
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
            const std::string output = (fs::path(dir) / (base + (plates.size() > 1 ? "-" + std::to_string(plate) : "") + ".gcode")).string();

            run_on_main([plate, output]() {
                Slic3r::GUI::Plater *plater = require_plater();
                if (plater->model().objects.empty())
                    throw RpcError(-32003, "no object on the plate");
                if (plater->get_partplate_list().get_curr_plate_index() != plate - 1)
                    plater->select_plate(plate - 1);
                if (!plater->export_gcode_to_file(output, true))
                    throw RpcError(-32003, "cannot start the export");
            });

            // The export runs on the slicing background thread; wait for both
            // flags to drop, the way the GUI's own completion handler does.
            bool started = false;
            for (;;) {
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
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }

            if (!fs::exists(output))
                throw RpcError(-32007, "the export finished but no G-code was written to " + output);

            files.push_back(json{{"plate", plate}, {"path", output}, {"size", fs::file_size(output)}});
        }

        std::lock_guard<std::mutex> lock(m_job_mutex);
        m_job.state   = "done";
        m_job.percent = 100;
        m_job.phase   = "done";
        m_job.output  = plates.empty() ? std::string() : files.front().at("path").get<std::string>();
        m_job.result  = json{{"files", files}};

        // Remember what was last written; the previews read this file and no
        // other. Dropping the parsed cache here is what makes a new slice
        // visible to the next preview call.
        {
            std::lock_guard<std::mutex> gcode_lock(m_gcode_mutex);
            m_last_gcode = m_job.output;
            m_gcode.reset();
        }
        emit("job_done", json{{"job", job_id}, {"ok", true}});
    } catch (const std::exception &e) {
        std::lock_guard<std::mutex> lock(m_job_mutex);
        m_job.state = "failed";
        m_job.error = e.what();
        emit("job_done", json{{"job", job_id}, {"ok", false}, {"error", e.what()}});
    }
}

json SlicerService::job_status(const json &p)
{
    const std::string job = p.value("job", std::string());
    std::lock_guard<std::mutex> lock(m_job_mutex);
    if (m_job.id.empty())
        return json{{"job", ""}, {"state", "idle"}, {"percent", -1}};
    if (!job.empty() && job != m_job.id)
        throw RpcError(-32002, "unknown job: " + job);
    json out{{"job", m_job.id}, {"state", m_job.state}, {"phase", m_job.phase}, {"percent", m_job.percent}};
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
    return json{{"job", m_job.id}, {"result", m_job.result}};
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
    if (!fs::exists(path))
        throw RpcError(-32007, "the G-code of the last job is gone: " + path);

    auto parsed = std::make_shared<Slic3r::GCodeProcessorResult>();
    Slic3r::GCodeProcessor processor;
    processor.process_file(path);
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

} // namespace slic3rw
