// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

#include "StaticPaths.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>

namespace fs = std::filesystem;

namespace slic3rw {

namespace {

std::string lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char) std::tolower(c); });
    return value;
}

}  // namespace

std::optional<StaticFile> resolve_static_file(const std::string &root, const std::string &target)
{
    if (root.empty())
        return std::nullopt;

    std::string path = target;
    if (const auto query = path.find('?'); query != std::string::npos)
        path.resize(query);
    if (path.find("..") != std::string::npos)
        return std::nullopt;  // a request is a path inside the bundle or it is nothing
    if (path.empty() || path.back() == '/')
        path += "index.html";
    if (path.front() != '/')
        return std::nullopt;

    std::error_code ec;
    const fs::path root_path = fs::weakly_canonical(fs::path(root), ec);
    if (ec)
        return std::nullopt;

    fs::path file = fs::weakly_canonical(root_path / path.substr(1), ec);
    if (ec)
        return std::nullopt;
    // Belongs to the bundle, or it does not exist as far as this server is concerned.
    const std::string file_text = file.string();
    const std::string root_text = root_path.string();
    if (file_text.compare(0, root_text.size(), root_text) != 0)
        return std::nullopt;

    if (!fs::is_regular_file(file, ec)) {
        if (fs::path(path).has_extension())
            return std::nullopt;
        // An application route: hand the page the entry document and let the page route itself.
        file = root_path / "index.html";
        if (!fs::is_regular_file(file, ec))
            return std::nullopt;
    }

    return StaticFile{file.string(), lower(file.extension().string())};
}

const char *mime_for_extension(const std::string &extension)
{
    static const std::map<std::string, const char *> table{
        {".html", "text/html; charset=utf-8"},
        {".js", "text/javascript; charset=utf-8"},
        {".mjs", "text/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"},
        {".json", "application/json; charset=utf-8"},
        {".svg", "image/svg+xml"},
        {".png", "image/png"},
        {".jpg", "image/jpeg"},
        {".ico", "image/x-icon"},
        {".woff2", "font/woff2"},
        {".map", "application/json; charset=utf-8"},
    };
    const auto it = table.find(extension);
    return it == table.end() ? "application/octet-stream" : it->second;
}

bool is_entry_document(const std::string &filename)
{
    return filename == "index.html";
}

}  // namespace slic3rw
