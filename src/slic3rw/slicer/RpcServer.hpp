// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only
//
// Loopback HTTP for the slicing service: POST /rpc (JSON-RPC 2.0), GET /events
// (SSE), GET /health. Boost.Beast, because Boost is already a dependency of the
// fork and this process must not pull in the shell's transport library.

#ifndef slic3rw_RpcServer_hpp_
#define slic3rw_RpcServer_hpp_

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

#include <nlohmann/json.hpp>

namespace slic3rw {

class SlicerService;

// One subscriber's queue. The HTTP thread blocks in pop(), any other thread
// pushes frames.
class SseChannel
{
public:
    void push(std::string frame);
    bool pop(std::string &out, int timeout_ms);
    void close();
    bool closed() const;

private:
    mutable std::mutex      m_mutex;
    std::condition_variable m_cv;
    std::deque<std::string> m_frames;
    bool                    m_closed{false};
};

class RpcServer
{
public:
    explicit RpcServer(SlicerService &service, std::string token);
    ~RpcServer();

    RpcServer(const RpcServer &)            = delete;
    RpcServer &operator=(const RpcServer &) = delete;

    // Binds 127.0.0.1:port (0 = ephemeral) and starts accepting. On success the
    // actual port is available from port().
    bool start(unsigned short port);
    void stop();

    unsigned short port() const;

    // Fans one event out to every subscriber; safe from any thread.
    void emit(const std::string &event, const nlohmann::json &data);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace slic3rw

#endif
