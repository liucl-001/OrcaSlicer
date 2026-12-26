// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#include "slic3rw/SseHub.hpp"

#include <algorithm>

namespace slic3rw {
namespace {

bool starts_with(const std::string& s, const std::string& head) {
    return s.size() >= head.size() && s.compare(0, head.size(), head) == 0;
}

}  // namespace

bool SseHub::Subscription::wait_pop(SseFrame& out, std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    if (!cv_.wait_for(lock, timeout, [this] { return closed_ || !queue_.empty(); }))
        return false;
    if (queue_.empty())
        return false;  // closed
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
}

void SseHub::Subscription::close() {
    {
        std::lock_guard lock(mu_);
        closed_ = true;
    }
    cv_.notify_all();
}

bool SseHub::Subscription::closed() const {
    std::lock_guard lock(mu_);
    return closed_;
}

bool SseHub::Subscription::matches(const std::string& topic) const {
    for (const std::string& p : patterns) {
        if (p == "*")
            return true;
        if (p == topic)
            return true;
        // A pattern ending in '/' is a namespace prefix: "/p/alpha/" covers "/p/alpha/tick".
        if (!p.empty() && p.back() == '/' && starts_with(topic, p))
            return true;
    }
    return false;
}

SseHub::SseHub(std::chrono::milliseconds throttle) : throttle_(throttle), ticker_([this] { ticker(); }) {}

SseHub::~SseHub() {
    {
        std::lock_guard lock(mu_);
        stopping_ = true;
    }
    ticker_cv_.notify_all();
    if (ticker_.joinable())
        ticker_.join();
}

bool SseHub::topic_owned_by(const std::string& owner_id, const std::string& topic) {
    if (owner_id == "core")
        return true;
    if (owner_id.empty() || topic.empty())
        return false;
    const std::string ns = "/p/" + owner_id;
    return topic == ns || starts_with(topic, ns + "/");
}

SseHub::SubPtr SseHub::subscribe(std::vector<std::string> patterns) {
    auto sub = std::make_shared<Subscription>();
    sub->patterns = std::move(patterns);
    {
        std::lock_guard lock(mu_);
        subs_.push_back(sub);
    }
    return sub;
}

void SseHub::unsubscribe(const SubPtr& sub) {
    if (!sub)
        return;
    sub->close();
    std::lock_guard lock(mu_);
    subs_.erase(std::remove_if(subs_.begin(), subs_.end(),
                               [&sub](const std::weak_ptr<Subscription>& w) {
                                   auto s = w.lock();
                                   return !s || s == sub;
                               }),
                subs_.end());
}

void SseHub::publish(const std::string& topic, const std::string& event, std::string data) {
    const std::string key = topic + '\x1f' + event;
    {
        std::lock_guard lock(mu_);
        auto it = std::find_if(pending_.begin(), pending_.end(),
                               [&key](const auto& kv) { return kv.first == key; });
        if (it != pending_.end()) {
            it->second.second.data = std::move(data);  // newest wins
            return;
        }
        pending_.emplace_back(key, std::make_pair(topic, SseFrame{event, std::move(data)}));
    }
    ticker_cv_.notify_all();
}

void SseHub::publish_now(const std::string& topic, const std::string& event, std::string data) {
    std::vector<SubPtr> targets;
    {
        std::lock_guard lock(mu_);
        subs_.erase(std::remove_if(subs_.begin(), subs_.end(),
                                   [](const std::weak_ptr<Subscription>& w) { return w.expired(); }),
                    subs_.end());
        for (const auto& w : subs_)
            if (auto s = w.lock(); s && s->matches(topic))
                targets.push_back(std::move(s));
    }
    for (const auto& s : targets) {
        std::lock_guard lock(s->mu_);
        s->queue_.push_back(SseFrame{event, data});
        s->cv_.notify_all();
    }
}

void SseHub::ticker() {
    std::unique_lock lock(mu_);
    while (!stopping_) {
        ticker_cv_.wait_for(lock, throttle_, [this] { return stopping_ || !pending_.empty(); });
        if (stopping_)
            break;
        if (pending_.empty())
            continue;
        auto batch = std::move(pending_);
        pending_.clear();
        lock.unlock();
        for (const auto& [key, te] : batch)
            publish_now(te.first, te.second.event, te.second.data);
        lock.lock();
    }
}

size_t SseHub::subscriber_count() const {
    std::lock_guard lock(mu_);
    size_t n = 0;
    for (const auto& w : subs_)
        if (!w.expired())
            ++n;
    return n;
}

}  // namespace slic3rw
