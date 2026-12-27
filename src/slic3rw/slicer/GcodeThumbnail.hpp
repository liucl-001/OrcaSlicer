// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace Slic3r { struct GCodeProcessorResult; }

namespace slic3rw {

/** The smallest and largest side a G-code thumbnail is drawn at. A firmware reads these out of the
 *  file and shows one of them, so both are written. */
struct ThumbnailSize {
    int width  = 0;
    int height = 0;
};

/** Draws the extrusions of a sliced result as a small isometric picture, the way the printer's screen
 *  shows a file. Pure CPU: the service runs without a window, so there is no OpenGL context behind the
 *  plater's own canvas renderer.
 *
 *  Returns an empty buffer when the result holds nothing to draw. */
std::vector<unsigned char> render_toolpath_png(const Slic3r::GCodeProcessorResult &result,
                                               const ThumbnailSize              &size);

/** Writes the THUMBNAIL block for `sizes` into the head of the G-code file at `path`, replacing one
 *  that is already there. Returns false when the file could not be read or written; a file without a
 *  block is still a valid G-code, so the caller treats this as a diagnostic rather than a failure. */
bool write_gcode_thumbnails(const std::string                                  &path,
                            const Slic3r::GCodeProcessorResult                 &result,
                            const std::vector<std::pair<ThumbnailSize, bool>>  &sizes);

} // namespace slic3rw
