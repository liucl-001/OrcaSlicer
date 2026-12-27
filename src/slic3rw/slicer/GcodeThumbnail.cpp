// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

#include "GcodeThumbnail.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <boost/beast/core/detail/base64.hpp>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/PNGReadWrite.hpp"

namespace fs = std::filesystem;
using namespace Slic3r;

namespace slic3rw {

namespace {

struct Rgb {
    unsigned char r = 0, g = 0, b = 0;
};

/** The same colours the preview legend uses (web/src/lib/roles.ts), so a picture of a file and the
 *  path drawn on screen describe a print the same way. */
Rgb role_colour(ExtrusionRole role)
{
    switch (role) {
    case erExternalPerimeter: return {0xff, 0x6b, 0x6b};
    case erPerimeter: return {0xff, 0xd1, 0x66};
    case erOverhangPerimeter: return {0xf7, 0x7f, 0x00};
    case erSolidInfill: return {0x4c, 0x8b, 0xf5};
    case erTopSolidInfill: return {0x6b, 0xa8, 0xff};
    case erBottomSurface: return {0x3a, 0x7b, 0xd5};
    case erInternalInfill: return {0xff, 0xb7, 0x03};
    case erBridgeInfill: return {0x9b, 0x59, 0xb6};
    case erInternalBridgeInfill: return {0xb0, 0x7c, 0xc6};
    case erGapFill: return {0xe6, 0x7e, 0x22};
    case erIroning: return {0xb0, 0xb6, 0xc0};
    case erSkirt: return {0x9a, 0xa3, 0xb0};
    case erBrim: return {0x7f, 0x8c, 0x8d};
    case erSupportMaterial: return {0x54, 0xd3, 0x8a};
    case erSupportMaterialInterface: return {0x2e, 0xcc, 0x71};
    case erSupportTransition: return {0x27, 0xae, 0x60};
    case erWipeTower: return {0xf1, 0xc4, 0x0f};
    case erCustom: return {0xff, 0xff, 0xff};
    case erMixed: return {0x95, 0xa5, 0xa6};
    default: return {0xcc, 0xcc, 0xcc};
    }
}

/** A segment already projected into the picture, carrying the depth that decides what covers what. */
struct ProjectedSegment {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double depth = 0;
    Rgb    colour;
};

void draw_line(std::vector<unsigned char> &pixels, int width, int height, const ProjectedSegment &segment, Rgb colour)
{
    const double dx = segment.x1 - segment.x0;
    const double dy = segment.y1 - segment.y0;
    const int    steps = (int) std::max(std::fabs(dx), std::fabs(dy));
    if (steps <= 0) {
        // A move shorter than a pixel still marks its place, or thin walls on a 300 px picture of a
        // tall print would disappear entirely.
        const int px = (int) std::lround(segment.x0);
        const int py = (int) std::lround(segment.y0);
        if (px >= 0 && py >= 0 && px < width && py < height) {
            unsigned char *p = &pixels[((size_t) py * width + px) * 3];
            p[0] = colour.r;
            p[1] = colour.g;
            p[2] = colour.b;
        }
        return;
    }
    for (int i = 0; i <= steps; ++i) {
        const double t  = (double) i / (double) steps;
        const int    px = (int) std::lround(segment.x0 + dx * t);
        const int    py = (int) std::lround(segment.y0 + dy * t);
        if (px < 0 || py < 0 || px >= width || py >= height)
            continue;
        unsigned char *p = &pixels[((size_t) py * width + px) * 3];
        p[0]               = colour.r;
        p[1]               = colour.g;
        p[2]               = colour.b;
    }
}

} // namespace

std::vector<unsigned char> render_toolpath_png(const GCodeProcessorResult &result, const ThumbnailSize &size)
{
    if (size.width <= 0 || size.height <= 0)
        return {};

    // One projected segment per extrusion move, remembering the previous point of the same layer: a
    // G-code move is a point, and the line it draws is the step from the point before it.
    constexpr double yaw   = 45.0 * M_PI / 180.0; // turn the print so two faces are visible
    constexpr double pitch = 30.0 * M_PI / 180.0; // and look down on it
    const double     cos_y = std::cos(yaw), sin_y = std::sin(yaw);
    const double     cos_p = std::cos(pitch), sin_p = std::sin(pitch);

    std::vector<ProjectedSegment> segments;
    segments.reserve(result.moves.size());

    bool   has_previous = false;
    Vec3d  previous{0, 0, 0};
    for (const GCodeProcessorResult::MoveVertex &move : result.moves) {
        if (move.type != EMoveType::Extrude) {
            // A travel breaks the line: joining across it would draw a strand that is not printed.
            has_previous = false;
            continue;
        }
        const Vec3d current{move.position.x(), move.position.y(), move.position.z()};
        if (has_previous) {
            ProjectedSegment segment;
            const Vec3d      a = previous, b = current;
            // Rotate about Z, then tilt: the picture is orthographic, which is what a 300 px
            // thumbnail wants — a real camera adds nothing at this size.
            const auto project = [&](const Vec3d &v, double &sx, double &sy, double &depth) {
                const double rx = v.x() * cos_y - v.y() * sin_y;
                const double ry = v.x() * sin_y + v.y() * cos_y;
                sx              = rx;
                sy              = v.z() * cos_p - ry * sin_p;
                depth           = ry * cos_p + v.z() * sin_p;
            };
            double ax, ay, ad, bx, by, bd;
            project(a, ax, ay, ad);
            project(b, bx, by, bd);
            segment.x0    = ax;
            segment.y0    = ay;
            segment.x1    = bx;
            segment.y1    = by;
            segment.depth = 0.5 * (ad + bd);
            segment.colour = role_colour(move.extrusion_role);
            segments.push_back(segment);
        }
        previous     = current;
        has_previous = true;
    }
    if (segments.empty())
        return {};

    // The picture is framed on the object, not on every extrusion in the file. A prime line, a purge
    // blob or a custom extrusion can sit far from the print, and taking the plain extreme bounds would
    // shrink the print to a speck. The extrusions are bucketed on a coarse grid and only the largest
    // connected group of buckets is framed — the object is one connected group, a stray line is not.
    constexpr double cell_size = 4.0; // mm, in the projected plane
    struct CellKey {
        int x = 0, y = 0;
        bool operator<(const CellKey &other) const { return x < other.x || (x == other.x && y < other.y); }
    };
    const auto cell_of = [](const ProjectedSegment &s) {
        return CellKey{(int) std::floor(0.5 * (s.x0 + s.x1) / cell_size), (int) std::floor(0.5 * (s.y0 + s.y1) / cell_size)};
    };

    std::map<CellKey, size_t> cell_weights;
    for (const ProjectedSegment &s : segments)
        ++cell_weights[cell_of(s)];

    // Grow the heaviest bucket over its neighbours; whatever connects to it is the object.
    CellKey seed{0, 0};
    size_t  heaviest = 0;
    for (const auto &[key, weight] : cell_weights)
        if (weight > heaviest) {
            heaviest = weight;
            seed     = key;
        }

    std::set<CellKey> group;
    std::vector<CellKey> pending{seed};
    while (!pending.empty()) {
        const CellKey current = pending.back();
        pending.pop_back();
        if (!group.insert(current).second)
            continue;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                const CellKey neighbour{current.x + dx, current.y + dy};
                if (cell_weights.count(neighbour) != 0 && group.count(neighbour) == 0)
                    pending.push_back(neighbour);
            }
    }

    double min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    bool   first = true;
    for (const ProjectedSegment &s : segments) {
        if (group.count(cell_of(s)) == 0)
            continue;
        for (const double x : {s.x0, s.x1}) {
            min_x = first ? x : std::min(min_x, x);
            max_x = first ? x : std::max(max_x, x);
        }
        for (const double y : {s.y0, s.y1}) {
            min_y = first ? y : std::min(min_y, y);
            max_y = first ? y : std::max(max_y, y);
        }
        first = false;
    }
    if (first) {
        for (const ProjectedSegment &s : segments) {
            for (const double x : {s.x0, s.x1}) {
                min_x = first ? x : std::min(min_x, x);
                max_x = first ? x : std::max(max_x, x);
            }
            for (const double y : {s.y0, s.y1}) {
                min_y = first ? y : std::min(min_y, y);
                max_y = first ? y : std::max(max_y, y);
            }
            first = false;
        }
    }
    const double span_x = std::max(max_x - min_x, 1e-6);
    const double span_y = std::max(max_y - min_y, 1e-6);

    // Fit the print inside the picture with a margin, keeping its proportions so the shape of a print
    // stays recognisable in a 16 px icon and a 300 px panel alike.
    const double margin  = std::min(size.width, size.height) * 0.08;
    const double usable_w = size.width - 2.0 * margin;
    const double usable_h = size.height - 2.0 * margin;
    const double scale    = std::min(usable_w / span_x, usable_h / span_y);
    const double offset_x = margin + (usable_w - span_x * scale) * 0.5;
    const double offset_y = margin + (usable_h - span_y * scale) * 0.5;

    for (ProjectedSegment &s : segments) {
        s.x0 = offset_x + (s.x0 - min_x) * scale;
        s.x1 = offset_x + (s.x1 - min_x) * scale;
        // Screen y grows downwards, the print's z grows upwards.
        s.y0 = size.height - (offset_y + (s.y0 - min_y) * scale);
        s.y1 = size.height - (offset_y + (s.y1 - min_y) * scale);
    }

    // Painter's algorithm: far segments first, so the near wall covers what is behind it. Ties keep
    // their G-code order, which for equal depth is the order they were printed.
    std::stable_sort(segments.begin(), segments.end(),
                     [](const ProjectedSegment &a, const ProjectedSegment &b) { return a.depth < b.depth; });

    std::vector<unsigned char> pixels((size_t) size.width * size.height * 3, 0xF0);
    for (const ProjectedSegment &segment : segments)
        draw_line(pixels, size.width, size.height, segment, segment.colour);

    // The encoder only takes a path, so the bytes go through a temporary file and are read straight
    // back. The name carries the size and a counter so two pictures of one job never collide.
    static std::atomic<unsigned> counter{0};
    const std::string temp_name = "slic3rw_thumb_" + std::to_string(size.width) + "x" +
                                  std::to_string(size.height) + "_" + std::to_string(counter++) + ".png";
    const fs::path temp = fs::temp_directory_path() / temp_name;
    if (!png::write_rgb_to_file(temp.string(), (size_t) size.width, (size_t) size.height, pixels))
        return {};

    std::vector<unsigned char> bytes;
    {
        std::ifstream in(temp.string(), std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    // A plain remove: the executable only has to delete its own temporary, and pulling in another
    // filesystem header for that is not worth it.
    std::remove(temp.string().c_str());
    return bytes;
}

bool write_gcode_thumbnails(const std::string                         &path,
                            const GCodeProcessorResult                &result,
                            const std::vector<std::pair<ThumbnailSize, bool>> &sizes)
{
    if (sizes.empty())
        return true;

    std::ostringstream block;
    bool               wrote_any = false;
    for (const auto &[size, png] : sizes) {
        if (!png)
            continue;
        const std::vector<unsigned char> bytes = render_toolpath_png(result, size);
        if (bytes.empty())
            continue;

        std::string encoded;
        encoded.resize(boost::beast::detail::base64::encoded_size(bytes.size()));
        encoded.resize(boost::beast::detail::base64::encode((void *) encoded.data(), (const void *) bytes.data(), bytes.size()));

        // The block a firmware looks for, in the layout the wx build writes it.
        block << "; THUMBNAIL_BLOCK_START\n";
        block << ";\n";
        block << "; thumbnail begin " << size.width << "x" << size.height << " " << encoded.size() << "\n";
        constexpr size_t max_row_length = 78;
        while (encoded.size() > max_row_length) {
            block << "; " << encoded.substr(0, max_row_length) << "\n";
            encoded = encoded.substr(max_row_length);
        }
        if (!encoded.empty())
            block << "; " << encoded << "\n";
        block << "; thumbnail end\n";
        block << "; THUMBNAIL_BLOCK_END\n\n";
        wrote_any = true;
    }
    if (!wrote_any)
        return true;

    // `path` arrives as UTF-8 (that is what the service speaks). An fstream opened on the narrow
    // string would decode it with the ANSI code page and fail for any non-ASCII directory, and on
    // Windows a path built from a narrow string is decoded the same way — so it is u8path.
    const std::filesystem::path file_path = std::filesystem::u8path(path);

    std::ifstream in(file_path, std::ios::binary);
    if (!in)
        return false;
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    // Drop a block that is already there (a project sliced here before, then re-exported), so the file
    // never carries two.
    if (const size_t begin = body.find("; THUMBNAIL_BLOCK_START"); begin != std::string::npos) {
        const size_t end = body.find("; THUMBNAIL_BLOCK_END", begin);
        if (end != std::string::npos)
            body.erase(begin, end + std::string("; THUMBNAIL_BLOCK_END\n\n").size());
    }

    const std::string head = block.str();
    std::string       out;
    out.reserve(head.size() + body.size());
    out += head;
    out += body;

    std::ofstream file(file_path, std::ios::binary | std::ios::trunc);
    if (!file)
        return false;
    file.write(out.data(), (std::streamsize) out.size());
    return (bool) file;
}

} // namespace slic3rw
