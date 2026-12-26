// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#pragma once

// Route ownership. The only door a handler can be registered through is mount(), and mount()
// refuses any prefix that does not belong to the caller's own namespace. Dispatch re-checks the
// prefix against the token's owner, so a plugin cannot reach another plugin's routes even if it
// guesses them.

#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>

#include <httplib.h>

namespace slic3rw {

inline constexpr const char* kCoreOwner = "core";

// What a handler learns about the request. `subpath` is the request path with the mount prefix
// removed, so a plugin's handler never sees the shell's routing layout.
struct Ctx {
    std::string owner;    // owner the caller's token resolved to
    std::string prefix;   // mount prefix, e.g. "/p/alpha"
    std::string subpath;  // "/tool/run", always starts with '/'
};

using Handler = std::function<void(const httplib::Request&, httplib::Response&, const Ctx&)>;

enum class MountResult { ok, not_owned, bad_prefix, duplicate };

// Who may call a route. owner_only is the rule; only_plugins is the single documented exception
// (the publish gateway in core's namespace), and such a route must still police its own payload
// against the caller's owner.
enum class Callers { owner_only, owner_and_plugins };

class RouteTable {
public:
    // The single registration entry. A non-core owner may only mount under /p/<its own id>.
    MountResult mount(const std::string& prefix, const std::string& owner_id, Handler handler,
                      Callers callers = Callers::owner_only);

    struct Match {
        std::string prefix;
        std::string owner;
        const Handler* handler = nullptr;
        std::string subpath;
        Callers callers = Callers::owner_only;
    };
    // Longest-prefix match. std::nullopt means no route, which the caller answers with 404.
    std::optional<Match> match(const std::string& path) const;

    bool mounted(const std::string& prefix) const;
    std::vector<std::string> prefixes() const;

    static std::string plugin_prefix(const std::string& owner_id) { return "/p/" + owner_id; }
    // True when `path` sits inside `owner`'s namespace; core owns everything.
    static bool owns(const std::string& owner_id, const std::string& path);

private:
    struct Entry {
        std::string owner;
        Handler handler;
        Callers callers = Callers::owner_only;
    };
    mutable std::shared_mutex mu_;
    std::map<std::string, Entry> entries_;  // ordered by prefix, so longest match = last fit
};

// Normalises a declared prefix: no trailing slash (except "/"), no empty segments.
std::string normalize_prefix(const std::string& prefix);

}  // namespace slic3rw
