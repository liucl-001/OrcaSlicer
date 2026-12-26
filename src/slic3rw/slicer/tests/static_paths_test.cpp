// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

// The rules that decide which file a request gets. These are the interesting half of static hosting:
// the traversal refusal, the SPA fallback and the content types. Deliberately plain asserts with no
// test framework, so this binary links nothing but StaticPaths.cpp.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "StaticPaths.hpp"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
int g_checks   = 0;

void check(bool ok, const char *expr, int line)
{
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL line %d: %s\n", line, expr);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

std::string g_root;

void touch(const fs::path &path, const std::string &content = "x")
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << content;
}

void build_bundle()
{
    g_root = (fs::temp_directory_path() / "slic3rw_static_tests").string();
    fs::remove_all(g_root);
    touch(fs::path(g_root) / "index.html", "<!doctype html>");
    touch(fs::path(g_root) / "assets" / "index-abc.js", "console.log(1)");
    touch(fs::path(g_root) / "assets" / "index-abc.css", "body{}");
    touch(fs::path(g_root) / "favicon.ico", "ico");
    // Something outside the bundle, for the traversal cases.
    touch(fs::path(g_root).parent_path() / "slic3rw_static_tests_secret.txt", "secret");
}

void resolves_root_and_index()
{
    const auto slash = slic3rw::resolve_static_file(g_root, "/");
    CHECK(slash.has_value());
    CHECK(slash && fs::path(slash->path).filename() == "index.html");

    const auto named = slic3rw::resolve_static_file(g_root, "/index.html");
    CHECK(named.has_value());
    CHECK(named && named->extension == ".html");
}

void resolves_asset_and_strips_query()
{
    const auto asset = slic3rw::resolve_static_file(g_root, "/assets/index-abc.js?token=deadbeef");
    CHECK(asset.has_value());
    CHECK(asset && asset->extension == ".js");
    CHECK(asset && fs::path(asset->path).filename() == "index-abc.js");
}

void falls_back_to_index_for_application_routes()
{
    const auto route = slic3rw::resolve_static_file(g_root, "/plates/2/settings");
    CHECK(route.has_value());
    CHECK(route && fs::path(route->path).filename() == "index.html");
}

void refuses_missing_file_with_extension()
{
    CHECK(!slic3rw::resolve_static_file(g_root, "/assets/missing.js").has_value());
    CHECK(!slic3rw::resolve_static_file(g_root, "/nope.css").has_value());
}

void refuses_traversal()
{
    CHECK(!slic3rw::resolve_static_file(g_root, "/../slic3rw_static_tests_secret.txt").has_value());
    CHECK(!slic3rw::resolve_static_file(g_root, "/assets/../../slic3rw_static_tests_secret.txt").has_value());
    CHECK(!slic3rw::resolve_static_file(g_root, "/..%2fsecret").has_value());
}

void refuses_relative_and_empty_root()
{
    CHECK(!slic3rw::resolve_static_file(g_root, "index.html").has_value());
    CHECK(!slic3rw::resolve_static_file("", "/").has_value());
}

void maps_content_types()
{
    CHECK(std::string(slic3rw::mime_for_extension(".html")) == "text/html; charset=utf-8");
    CHECK(std::string(slic3rw::mime_for_extension(".js")) == "text/javascript; charset=utf-8");
    CHECK(std::string(slic3rw::mime_for_extension(".css")) == "text/css; charset=utf-8");
    CHECK(std::string(slic3rw::mime_for_extension(".ico")) == "image/x-icon");
    CHECK(std::string(slic3rw::mime_for_extension(".wasm")) == "application/octet-stream");
}

void marks_only_the_entry_document_uncacheable()
{
    CHECK(slic3rw::is_entry_document("index.html"));
    CHECK(!slic3rw::is_entry_document("index-abc.js"));
}

}  // namespace

int main()
{
    build_bundle();
    resolves_root_and_index();
    resolves_asset_and_strips_query();
    falls_back_to_index_for_application_routes();
    refuses_missing_file_with_extension();
    refuses_traversal();
    refuses_relative_and_empty_root();
    maps_content_types();
    marks_only_the_entry_document_uncacheable();

    fs::remove_all(g_root);
    std::printf("static_paths: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
