// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only
//
// Static-file resolution for the bundle the service serves at /. It is a separate translation unit
// with no dependency on libslic3r or wx, so its rules (traversal, SPA fallback, content types) can be
// tested without starting a slicer.

#ifndef slic3rw_StaticPaths_hpp_
#define slic3rw_StaticPaths_hpp_

#include <optional>
#include <string>

namespace slic3rw {

struct StaticFile
{
    std::string path;       // absolute path on disk
    std::string extension;  // lower-case, with the dot
};

// Resolves a request target ("/", "/assets/a.js?token=…", "/some/page") inside `root`.
// Returns nothing when the target escapes the root, names a missing file with an extension, or the
// bundle has no index.html to fall back to. A target without an extension that has no file of its own
// is an application route and answers with index.html.
std::optional<StaticFile> resolve_static_file(const std::string &root, const std::string &target);

// Content type for an extension ("html", "js", …), defaulting to application/octet-stream.
const char *mime_for_extension(const std::string &extension);

// True for a file that must not be cached (the entry document), because its name does not change
// between builds while the assets it references do.
bool is_entry_document(const std::string &filename);

}  // namespace slic3rw

#endif
