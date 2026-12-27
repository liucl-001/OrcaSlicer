// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only
//
// The slicing service: one document, commands in, answers and events out.
// Every method drives the real GUI objects (Plater, PresetBundle, the
// background slicing process) so the result is what the user would have got
// by clicking. See docs/slicer-api.md for the contract.

#ifndef slic3rw_SlicerService_hpp_
#define slic3rw_SlicerService_hpp_

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace Slic3r {
// Only ever held through a shared_ptr here, so a forward declaration is enough
// and this header does not pull in the whole G-code processor. Spelled struct,
// as upstream declares it: class and struct mangle differently.
struct GCodeProcessorResult;
} // namespace Slic3r

namespace slic3rw {

// Emits a named event to every subscriber. Set by the transport once it is up.
using EventEmitter = std::function<void(const std::string &event, const nlohmann::json &data)>;

class SlicerService
{
public:
    SlicerService();
    ~SlicerService();

    SlicerService(const SlicerService &)            = delete;
    SlicerService &operator=(const SlicerService &) = delete;

    // Called once from the GUI thread right after the app is up. The service
    // marshals every plater call onto that thread, and it cannot learn which
    // thread that is from wx: the wxTheApp global is not reliable off the main
    // thread once the app object is created outside wxIMPLEMENT_APP.
    static void note_gui_thread(void *wx_app);

    void set_emitter(EventEmitter emitter);

    // Dispatches one JSON-RPC method. Throws RpcError on failure.
    nlohmann::json call(const std::string &method, const nlohmann::json &params);

    // Stops any running job. Safe to call from the app's exit path.
    void shutdown();

private:
    /** Everything the client has asked for that the slicer has not yet been given: which machine,
     *  which process and which spools are selected, plus the values changed on top of them. The
     *  bundle is only ever changed by replaying this — every accepted edit lands here first, an
     *  event tells every client the new revision, and a slice runs from a replayed shadow. That is
     *  what keeps a page from showing one thing while the slicer uses another.
     *
     *  Values are keyed by the **preset they were typed against**, not by kind: a bed size belongs to
     *  the machine it was measured on, so switching to another machine must not carry it over. An
     *  overlay for a preset that is not selected simply waits, and comes back with its preset.
     *  All access happens on the GUI thread (every entry point runs through run_on_main). */
    struct Shadow
    {
        std::string              printer_name;   // empty: keep whichever machine is selected
        std::string              process_name;   // empty: keep whichever process is selected
        std::vector<std::string> filament_names; // per slot, 1-based; shorter than the machine: keep the rest
        std::map<std::string, nlohmann::json> presets; // "<kind>:<preset name>" -> key -> value
        /* Per-object overrides, keyed by object id. An object's settings belong to the document rather
         * than to a device preset, but they change the slice just the same, so they go through the same
         * revision counter and the same announcement: one path for every parameter that can move a
         * slice result. Cleared whenever the document is replaced, because the ids then mean something
         * else. */
        std::map<int, nlohmann::json> objects; // object id -> key -> value
        uint64_t                 rev{0};

        bool   dirty() const { return !presets.empty() || !objects.empty(); }
        size_t keys() const;
        /** Keys of the overlay for one preset, or an empty array when it has none. */
        nlohmann::json keys_of(const std::string &preset_kind, const std::string &name) const;
        nlohmann::json describe() const;
    };

    struct Job {
        std::string   id;
        std::string   state{"idle"};   // idle | running | done | failed | cancelled
        std::string   phase;
        int           percent{-1};
        std::string   output;
        std::string   error;
        uint64_t      rev{0};          // shadow revision the job sliced with
        nlohmann::json result;
    };

    // Methods. Each runs on the GUI thread.
    nlohmann::json document_new(const nlohmann::json &p);
    nlohmann::json document_open(const nlohmann::json &p);
    nlohmann::json document_save(const nlohmann::json &p);
    nlohmann::json document_state(const nlohmann::json &p);
    nlohmann::json plate_list(const nlohmann::json &p);
    nlohmann::json plate_select(const nlohmann::json &p);
    nlohmann::json plate_add(const nlohmann::json &p);
    nlohmann::json plate_remove(const nlohmann::json &p);
    nlohmann::json plate_duplicate(const nlohmann::json &p);
    nlohmann::json plate_rename(const nlohmann::json &p);
    nlohmann::json plate_bed(const nlohmann::json &p);
    /** The vendor build-plate texture of the selected printer, as the wx 3D bed shows it. */
    nlohmann::json bed_texture(const nlohmann::json &p);
    nlohmann::json object_add_file(const nlohmann::json &p);
    nlohmann::json object_remove(const nlohmann::json &p);
    nlohmann::json object_duplicate(const nlohmann::json &p);
    nlohmann::json object_transform(const nlohmann::json &p);
    nlohmann::json object_arrange(const nlohmann::json &p);
    /** The instance tools of the canvas toolbar: one object, several copies of it on the plate. */
    nlohmann::json object_add_instance(const nlohmann::json &p);
    nlohmann::json object_remove_instance(const nlohmann::json &p);
    /** Automatic orientation, the "lay it flat" button of the original toolbar. */
    nlohmann::json object_orient(const nlohmann::json &p);
    /** Splits one object into separate objects or into separate parts. */
    nlohmann::json object_split(const nlohmann::json &p);
    /** Variable layer height: writes or clears a layer-height range on one object. */
    nlohmann::json object_layer_height(const nlohmann::json &p);
    /** Kicks off the arrange pass and publishes its result; the caller must be on the main thread. */
    void           start_arrange();
    /** Watches a UI job the caller has just started and announces its end. The job runs on the worker
     *  and finalises in the main loop, so the call that started it cannot wait for it. */
    void           watch_ui_job(const std::string &event, const std::string &notice_key,
                                const std::string &notice_text);
    nlohmann::json object_info(const nlohmann::json &p);
    nlohmann::json object_mesh(const nlohmann::json &p);
    nlohmann::json preset_list(const nlohmann::json &p);
    nlohmann::json preset_set(const nlohmann::json &p);
    nlohmann::json preset_schema(const nlohmann::json &p);
    nlohmann::json config_get(const nlohmann::json &p);
    nlohmann::json config_get_preset(const std::string &kind, int index);
    nlohmann::json config_set(const nlohmann::json &p);

    // The shadow: what the client changed, before anything is written to a preset file.
    nlohmann::json shadow_state(const nlohmann::json &p);
    nlohmann::json shadow_commit(const nlohmann::json &p);
    nlohmann::json shadow_discard(const nlohmann::json &p);

    // Replays the shadow on top of the currently selected presets and pushes the result into the
    // plater. The one place that owns "the settings the slicer will use", so no caller has to
    // remember to reload presets twice. Runs on the GUI thread.
    void apply_shadow();

    // Bumps the revision and tells every client the new shadow. Every mutation calls it, so no path
    // can change the settings without the panels hearing about it.
    void shadow_changed();
    nlohmann::json printer_list(const nlohmann::json &p);
    nlohmann::json filament_slots(const nlohmann::json &p);
    nlohmann::json filament_set(const nlohmann::json &p);
    nlohmann::json object_set_filament(const nlohmann::json &p);
    nlohmann::json slice_start(const nlohmann::json &p);
    nlohmann::json job_status(const nlohmann::json &p);
    nlohmann::json job_cancel(const nlohmann::json &p);
    nlohmann::json job_result(const nlohmann::json &p);

    // Previews. They read the G-code that was actually written, never a
    // re-derivation, so what the UI draws is what the printer gets.
    nlohmann::json supports_preview(const nlohmann::json &p);
    nlohmann::json overhang_preview(const nlohmann::json &p);
    nlohmann::json seam_preview(const nlohmann::json &p);
    nlohmann::json layer_preview(const nlohmann::json &p);
    nlohmann::json toolpath_preview(const nlohmann::json &p);

    // The numbers the wx Preview tab prints: estimated time, filament, travel. Read from the same
    // parsed G-code the previews draw from, so the panel cannot disagree with the toolpath.
    nlohmann::json gcode_statistics(const nlohmann::json &p);
    // The picture the slicer embedded in the G-code, read back out of it.
    nlohmann::json gcode_thumbnail(const nlohmann::json &p);
    // Whether this service holds a sliced result, and where it is. A freshly opened panel has no
    // local memory of a slice, so the G-code view asks this before deciding there is nothing to draw.
    nlohmann::json gcode_current(const nlohmann::json &p);

    // Parses (or returns the cached) result for the last G-code this service
    // produced. Throws when nothing has been sliced yet.
    std::shared_ptr<const Slic3r::GCodeProcessorResult> gcode_result();

    // Runs the job: one file per requested plate.
    void run_job(std::string job_id, std::vector<int> plates, std::string dir, std::string name);

    void emit(const std::string &event, const nlohmann::json &data);
    /** Raises a message the shell shows in its notification centre. `key` names one of the shell's own
     *  strings and `params` fill it, so the message is in the user's language; `message` is the English
     *  fallback for a client that does not know the key. `dialog` makes it wait for a click instead of
     *  fading away. A background job reports through here rather than each caller inventing a banner. */
    void notice(const std::string &level, const std::string &key, const std::string &message,
                const nlohmann::json &params = nlohmann::json::object(), bool dialog = false);
    void set_progress(const std::string &phase, int percent);

    EventEmitter m_emitter;
    mutable std::mutex m_job_mutex;
    Job              m_job;
    Shadow           m_shadow;
    // Monotonic edit counter. It survives a commit or discard, which reset the shadow but must not
    // reuse a revision number: a client holding "rev 12" has to be able to tell that 12 is old.
    uint64_t         m_rev{0};
    // A freshly started window has a plater whose plates are not yet the ones a "new project" makes:
    // the first import then lands on a plate nobody selected. The first state request settles that,
    // so every client — the page on start-up and a script's first call — sees the same document the
    // GUI would show after File > New. Main thread only.
    bool              m_document_settled{false};
    std::atomic<bool> m_cancel{false};
    std::thread       m_worker;
    uint64_t          m_job_seq{0};

    // Last G-code written by a job, and its parsed form. Guarded by its own
    // mutex: previews are read from HTTP workers while a job may still be
    // finishing on another thread.
    std::mutex        m_gcode_mutex;
    std::string       m_last_gcode;
    std::shared_ptr<const Slic3r::GCodeProcessorResult> m_gcode;

    // Set to false in the destructor so watcher threads that outlive a request
    // stop touching the service.
    std::shared_ptr<bool> m_alive;
};

// JSON-RPC / HTTP error with a numeric code (the code doubles as the HTTP status
// for transport-level failures, see docs/slicer-api.md).
class RpcError : public std::runtime_error
{
public:
    RpcError(int code, const std::string &message) : std::runtime_error(message), m_code(code) {}
    int code() const { return m_code; }

private:
    int m_code;
};

} // namespace slic3rw

#endif
