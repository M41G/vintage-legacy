// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there).
// Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#pragma once
#include <array>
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

} // namespace weaponview
