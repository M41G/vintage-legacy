// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there).
// Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace weaponview {
// Reads one game file whole. `path` is a lower-case game path with forward slashes, such as
// "models/weapons/w_rif_ak47_dropped.mdl" or "scripts/items/items_game.txt". False when there is none.
using ReadFile = std::function<bool(const std::string& path, std::vector<unsigned char>& out)>;

// Decoded 2D texture in straight 0xAABBGGRR (RGBA byte order) format.
struct RgbaImage {
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::uint32_t flags = 0;
    bool has_alpha = false;
    std::vector<std::uint32_t> pixels; // 0xAABBGGRR

    bool empty() const noexcept {
        return width <= 0 || height <= 0 ||
               pixels.size() != std::size_t(width) * std::size_t(height);
    }
};

// Decodes a Valve Texture Format (.vtf) file (v7.0..v7.5, DXT1/DXT3/DXT5 and uncompressed RGBA/BGRA/RGB/BGR).
// Selects the highest mipmap with max(width, height) <= max_dimension for fast preview loading.
bool decode_vtf(std::span<const unsigned char> bytes, RgbaImage& out, std::int32_t max_dimension = 512);

// Extracts the normalized $basetexture path (without leading "materials/" or trailing ".vtf") from a .vmt file.
std::string extract_vmt_basetexture(std::span<const unsigned char> vmt_bytes);

// Extracts a numeric VMT parameter (case-insensitive key, e.g. "$previewweaponobjscale").
float extract_vmt_float(std::span<const unsigned char> vmt_bytes, std::string_view key, float fallback);

struct PaintKitInfo {
    std::int32_t id = 0;
    std::int32_t style = 0;
    std::string name;
    std::string pattern;
    std::string vmt_path; // glove finishes: their material, "models/.../sporty_purple.vmt" (under materials/)
    std::array<std::array<std::uint8_t, 3>, 4> colors{{
        {180, 180, 180},
        {120, 120, 120},
        {80, 80, 80},
        {40, 40, 40},
    }};
    float pattern_scale = 1.0f;
    float offset_x_min = 0.0f, offset_x_max = 0.0f;
    float offset_y_min = 0.0f, offset_y_max = 0.0f;
    float rotate_min = 0.0f, rotate_max = 0.0f;
    float wear_min = 0.06f, wear_max = 0.80f;
    float phong_exponent = 16.0f;
    float phong_intensity = 0.25f;
    float phong_albedo_boost = 0.0f;
    bool only_first_material = false;
    bool ignore_weapon_size_scale = false;
};

// Parses scripts/items/items_game.txt on first use (retried while the file cannot be read) and looks up
// a paintkit by numeric ID. The table is kept for the life of the process.
const PaintKitInfo* find_paintkit_info(const ReadFile& read, std::int32_t paintkit_id);

// Loads the pattern .vtf for a paintkit from the game filesystem.
bool load_paintkit_pattern(const ReadFile& read, const PaintKitInfo& kit, RgbaImage& out,
                           std::int32_t max_dimension = 512);

// Composites a CS:GO paintkit onto a weapon's base texture (with optional paint mask,
// 3D position map, surface normal map, and weapon size scale factors). `ao` is the weapon's
// customization _ao texture: its alpha marks what no finish but a custom one covers (a magazine,
// a scope, a knife's cutting edge). Only the rows
// [row_begin, row_end) of the sheet are written (the whole sheet by default); returns the sheet's
// row count, 0 when there is nothing to composite.
std::int32_t composite_weapon_skin(const RgbaImage& base, const RgbaImage* mask,
                                   const PaintKitInfo& kit, const RgbaImage* pattern,
                                   std::int32_t quality, std::int32_t seed, RgbaImage& out,
                                   const RgbaImage* pos = nullptr,
                                   const RgbaImage* surface = nullptr,
                                   const RgbaImage* ao = nullptr, float obj_scale = 1.0f,
                                   float uv_scale = 1.0f, std::int32_t row_begin = 0,
                                   std::int32_t row_end = INT32_MAX);

// A glove finish: the game builds a glove's texture at run time from its `customcharacter` material.
struct GloveKit {
    std::array<std::array<float, 3>, 8> palette{}; // $palettecolor1..8, 0..1
    std::int32_t replace_index = 0;                 // $patternreplaceindex: the palette slot (1-based) the pattern covers, 0 none
    std::array<std::int32_t, 4> color_indices{};    // $patterncolorindices (1-based, 0 unused)
    bool custom_paint = false;                      // $custompaintjob: the pattern's own colours
    float pattern_scale = 1.0f;
    float offset_x_min = 0.0f, offset_x_max = 0.0f;
    float offset_y_min = 0.0f, offset_y_max = 0.0f;
    float rotate_min = 0.0f, rotate_max = 0.0f;
    float grunge_scale = 1.0f;
    float wear_min = 0.06f, wear_max = 0.80f;
    RgbaImage mask, ao, grunge, pattern; // mask: alpha the palette slot; ao: alpha the shading; grunge: dirt colour, alpha noise
};

// Reads the finish's material (kit.vmt_path) and its textures. False when the kit has none or its mask is missing.
bool load_glove_kit(const ReadFile& read, const PaintKitInfo& kit, GloveKit& out);

// Paints the glove sheet in the mask's texel space; rows [row_begin, row_end) only. Returns the sheet's row count,
// 0 when there is no mask.
std::int32_t composite_glove_skin(const GloveKit& kit, std::int32_t quality, std::int32_t seed, RgbaImage& out,
                                  std::int32_t row_begin = 0, std::int32_t row_end = INT32_MAX);

// The palette slot (0..7) a $materialmask alpha stands for: eight levels about 29.7 apart, from 18.
inline std::int32_t glove_palette_index(std::uint8_t alpha) noexcept {
    return std::clamp(std::int32_t(std::lround((float(alpha) - 18.0f) / 29.7f)), 0, 7);
}

// The colour the pattern paints where it replaces a palette slot: from palette[a], toward palette[b], [c], [d]
// by the pattern's R, G, B (indices are 1-based; 0 adds nothing).
inline void glove_pattern_color(const std::array<std::array<float, 3>, 8>& palette,
                                const std::array<std::int32_t, 4>& indices, const float pattern_rgb[3],
                                float out[3]) noexcept {
    const auto slot = [&](std::int32_t i) { return &palette[std::size_t(std::clamp(i, 1, 8) - 1)][0]; };
    for (int ch = 0; ch < 3; ++ch) {
        out[ch] = indices[0] > 0 ? slot(indices[0])[ch] : 0.0f;
        for (int k = 0; k < 3; ++k)
            if (indices[std::size_t(k) + 1] > 0)
                out[ch] += (slot(indices[std::size_t(k) + 1])[ch] - out[ch]) * pattern_rgb[k];
    }
}

} // namespace weaponview
