// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#include "slic3rw/RouteTable.hpp"

namespace slic3rw {
namespace {

bool starts_with(const std::string& s, const std::string& head) {
    return s.size() >= head.size() && s.compare(0, head.size(), head) == 0;
}

}  // namespace

std::string normalize_prefix(const std::string& prefix) {
    std::string out;
    out.reserve(prefix.size() + 1);
    if (prefix.empty() || prefix.front() != '/')
        out.push_back('/');
    for (char c : prefix) {
        if (c == '/' && !out.empty() && out.back() == '/')
            continue;  // collapse "//"
        out.push_back(c);
    }
    while (out.size() > 1 && out.back() == '/')
        out.pop_back();
    return out;
}

bool RouteTable::owns(const std::string& owner_id, const std::string& path) {
    if (owner_id == kCoreOwner)
        return true;
    if (owner_id.empty())
        return false;
    const std::string ns = plugin_prefix(owner_id);
    return path == ns || starts_with(path, ns + "/");
}

MountResult RouteTable::mount(const std::string& raw_prefix, const std::string& owner_id,
                              Handler handler, Callers callers) {
    if (owner_id.empty() || !handler)
        return MountResult::bad_prefix;

    const std::string prefix = normalize_prefix(raw_prefix);
    if (prefix == "/" || prefix.find("..") != std::string::npos ||
        prefix.find('.') != std::string::npos)
        return MountResult::bad_prefix;

    // A plugin owns exactly one namespace. Anything else is a land grab.
    if (owner_id != kCoreOwner && !owns(owner_id, prefix))
        return MountResult::not_owned;

    std::unique_lock lock(mu_);
    auto it = entries_.find(prefix);
    if (it != entries_.end()) {
        if (it->second.owner != owner_id)
            return MountResult::duplicate;
        it->second.handler = std::move(handler);  // same owner may replace its own route
        it->second.callers = callers;
        return MountResult::ok;
    }
    entries_.emplace(prefix, Entry{owner_id, std::move(handler), callers});
    return MountResult::ok;
}

std::optional<RouteTable::Match> RouteTable::match(const std::string& path) const {
    if (path.empty() || path.front() != '/')
        return std::nullopt;
    std::shared_lock lock(mu_);
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        const std::string& prefix = it->first;
        const bool exact = path == prefix;
        if (!exact && !starts_with(path, prefix + "/"))
            continue;
        Match m;
        m.prefix = prefix;
        m.owner = it->second.owner;
        m.handler = &it->second.handler;
        m.callers = it->second.callers;
        m.subpath = exact ? std::string("/") : path.substr(prefix.size());
        return m;
    }
    return std::nullopt;
}

bool RouteTable::mounted(const std::string& prefix) const {
    std::shared_lock lock(mu_);
    return entries_.count(normalize_prefix(prefix)) != 0;
}

std::vector<std::string> RouteTable::prefixes() const {
    std::shared_lock lock(mu_);
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const auto& [prefix, _] : entries_)
        out.push_back(prefix);
    return out;
}

}  // namespace slic3rw
