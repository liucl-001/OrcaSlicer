// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#pragma once

// One event bus for the whole program. Panels and the workbench read frames over SSE; the shell and
// plugins publish into it. Publishing is coalesced on a short tick so a hot topic cannot
// saturate the single connection a browser gives us.

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace slic3rw {

struct SseFrame {
    std::string event;
    std::string data;
};

class SseHub {
public:
    class Subscription {
    public:
        // Blocks up to `timeout` for a frame. Returns false on timeout or after close().
        bool wait_pop(SseFrame& out, std::chrono::milliseconds timeout);
        void close();
        bool closed() const;
        // A subscription is created for one client, whose patterns were validated by the caller.
        bool matches(const std::string& topic) const;

        std::vector<std::string> patterns;

    private:
        friend class SseHub;
        mutable std::mutex mu_;
        std::condition_variable cv_;
        std::deque<SseFrame> queue_;
        bool closed_ = false;
    };
    using SubPtr = std::shared_ptr<Subscription>;

    explicit SseHub(std::chrono::milliseconds throttle = std::chrono::milliseconds(100));
    ~SseHub();
    SseHub(const SseHub&) = delete;
    SseHub& operator=(const SseHub&) = delete;

    // Coalesced: within one tick only the newest frame per (topic, event) survives.
    void publish(const std::string& topic, const std::string& event, std::string data);
    // Straight to the subscribers, no coalescing. Used by tests and control frames.
    void publish_now(const std::string& topic, const std::string& event, std::string data);

    SubPtr subscribe(std::vector<std::string> patterns);
    void unsubscribe(const SubPtr& sub);

    // A plugin may publish to /p/<id> and below; core may publish anywhere.
    static bool topic_owned_by(const std::string& owner_id, const std::string& topic);

    size_t subscriber_count() const;

private:
    void ticker();

    std::chrono::milliseconds throttle_;
    mutable std::mutex mu_;
    std::vector<std::weak_ptr<Subscription>> subs_;
    std::vector<std::pair<std::string, std::pair<std::string, SseFrame>>> pending_;  // key -> (topic, frame)
    std::condition_variable ticker_cv_;
    bool stopping_ = false;
    std::thread ticker_;
};

}  // namespace slic3rw
