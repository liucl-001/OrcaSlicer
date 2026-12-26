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
    struct Job {
        std::string   id;
        std::string   state{"idle"};   // idle | running | done | failed | cancelled
        std::string   phase;
        int           percent{-1};
        std::string   output;
        std::string   error;
        nlohmann::json result;
    };

    // Methods. Each runs on the GUI thread.
    nlohmann::json document_new(const nlohmann::json &p);
    nlohmann::json document_open(const nlohmann::json &p);
    nlohmann::json document_save(const nlohmann::json &p);
    nlohmann::json document_state(const nlohmann::json &p);
    nlohmann::json plate_list(const nlohmann::json &p);
    nlohmann::json plate_select(const nlohmann::json &p);
    nlohmann::json object_add_file(const nlohmann::json &p);
    nlohmann::json object_remove(const nlohmann::json &p);
    nlohmann::json object_duplicate(const nlohmann::json &p);
    nlohmann::json object_transform(const nlohmann::json &p);
    nlohmann::json object_info(const nlohmann::json &p);
    nlohmann::json preset_list(const nlohmann::json &p);
    nlohmann::json preset_set(const nlohmann::json &p);
    nlohmann::json config_get(const nlohmann::json &p);
    nlohmann::json config_set(const nlohmann::json &p);
    nlohmann::json slice_start(const nlohmann::json &p);
    nlohmann::json job_status(const nlohmann::json &p);
    nlohmann::json job_cancel(const nlohmann::json &p);
    nlohmann::json job_result(const nlohmann::json &p);

    // Runs the job: one file per requested plate.
    void run_job(std::string job_id, std::vector<int> plates, std::string dir, std::string name);

    void emit(const std::string &event, const nlohmann::json &data);
    void set_progress(const std::string &phase, int percent);

    EventEmitter m_emitter;
    mutable std::mutex m_job_mutex;
    Job              m_job;
    std::atomic<bool> m_cancel{false};
    std::thread       m_worker;
    uint64_t          m_job_seq{0};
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
