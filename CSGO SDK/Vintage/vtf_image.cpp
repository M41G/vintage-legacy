// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there).
// Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "vtf_image.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace weaponview {
namespace {

template <class T> bool read_pod(std::span<const unsigned char> data, std::size_t offset, T& out) {
    if (offset > data.size() || sizeof(T) > data.size() - offset)
        return false;
    std::memcpy(&out, data.data() + offset, sizeof(T));
    return true;
}

std::uint32_t pack_rgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) noexcept {
    return std::uint32_t(r) | (std::uint32_t(g) << 8) | (std::uint32_t(b) << 16) |
           (std::uint32_t(a) << 24);
}

void unpack_rgb565(std::uint16_t c, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) noexcept {
    const auto r5 = (c >> 11) & 31u;
    const auto g6 = (c >> 5) & 63u;
    const auto b5 = c & 31u;
    r = std::uint8_t((r5 << 3) | (r5 >> 2));
    g = std::uint8_t((g6 << 2) | (g6 >> 4));
    b = std::uint8_t((b5 << 3) | (b5 >> 2));
}

std::size_t vtf_mip_bytes(std::int32_t format, std::int32_t w, std::int32_t h) noexcept {
    const auto bw = std::size_t((w + 3) / 4);
    const auto bh = std::size_t((h + 3) / 4);
    const auto px = std::size_t(w) * std::size_t(h);
    switch (format) {
    case 0: // RGBA8888
    case 1: // ABGR8888
    case 12: // BGRA8888
    case 16: // BGRX8888
        return px * 4;
    case 2: // RGB888
    case 3: // BGR888
        return px * 3;
    case 4: // RGB565
    case 6: // IA88
    case 17: // BGR565
    case 19: // BGRA4444
    case 21: // BGRA5551
        return px * 2;
    case 5: // I8
    case 8: // A8
        return px;
    case 13: // DXT1
    case 20: // DXT1_ONEBITALPHA
        return bw * bh * 8;
    case 14: // DXT3
    case 15: // DXT5
        return bw * bh * 16;
    default:
        return 0;
    }
}

bool decode_dxt_block_colors(const unsigned char* block, bool dxt1_mode,
                             std::array<std::array<std::uint8_t, 4>, 4>& palette) noexcept {
    std::uint16_t c0 = 0, c1 = 0;
    std::memcpy(&c0, block, 2);
    std::memcpy(&c1, block + 2, 2);
    unpack_rgb565(c0, palette[0][0], palette[0][1], palette[0][2]);
    palette[0][3] = 255;
    unpack_rgb565(c1, palette[1][0], palette[1][1], palette[1][2]);
    palette[1][3] = 255;
    if (!dxt1_mode || c0 > c1) {
        for (int ch = 0; ch < 3; ++ch) {
            palette[2][ch] = std::uint8_t((2 * palette[0][ch] + palette[1][ch] + 1) / 3);
            palette[3][ch] = std::uint8_t((palette[0][ch] + 2 * palette[1][ch] + 1) / 3);
        }
        palette[2][3] = 255;
        palette[3][3] = 255;
    } else {
        for (int ch = 0; ch < 3; ++ch) {
            palette[2][ch] = std::uint8_t((palette[0][ch] + palette[1][ch]) / 2);
            palette[3][ch] = 0;
        }
        palette[2][3] = 255;
        palette[3][3] = 0;
    }
    return true;
}

bool decode_mip(std::span<const unsigned char> src, std::int32_t format, std::int32_t w, std::int32_t h,
                RgbaImage& out) {
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096)
        return false;
    const auto needed = vtf_mip_bytes(format, w, h);
    if (!needed || src.size() < needed)
        return false;
    out.width = w;
    out.height = h;
    out.pixels.assign(std::size_t(w) * std::size_t(h), 0xFF000000u);
    const auto* p = reinterpret_cast<const std::uint8_t*>(src.data());

    if (format == 13 || format == 20 || format == 14 || format == 15) {
        const auto bx_count = (w + 3) / 4;
        const auto by_count = (h + 3) / 4;
        const std::size_t block_stride = (format == 13 || format == 20) ? 8 : 16;
        for (std::int32_t by = 0; by < by_count; ++by) {
            for (std::int32_t bx = 0; bx < bx_count; ++bx) {
                const auto* blk = src.data() + (std::size_t(by) * bx_count + bx) * block_stride;
                std::uint8_t alphas[16];
                std::memset(alphas, 255, sizeof alphas);
                const unsigned char* color_blk = blk;
                if (format == 14) { // DXT3 explicit 4-bit alpha
                    for (int i = 0; i < 8; ++i) {
                        const auto byte = static_cast<std::uint8_t>(blk[i]);
                        alphas[i * 2] = std::uint8_t((byte & 0x0Fu) * 17u);
                        alphas[i * 2 + 1] = std::uint8_t((byte >> 4) * 17u);
                    }
                    color_blk = blk + 8;
                } else if (format == 15) { // DXT5 interpolated alpha
                    const auto a0 = static_cast<std::uint8_t>(blk[0]);
                    const auto a1 = static_cast<std::uint8_t>(blk[1]);
                    std::uint8_t a_pal[8]{a0, a1};
                    if (a0 > a1) {
                        for (int k = 0; k < 6; ++k)
                            a_pal[2 + k] = std::uint8_t(((6 - k) * a0 + (1 + k) * a1 + 3) / 7);
                    } else {
                        for (int k = 0; k < 4; ++k)
                            a_pal[2 + k] = std::uint8_t(((4 - k) * a0 + (1 + k) * a1 + 2) / 5);
                        a_pal[6] = 0;
                        a_pal[7] = 255;
                    }
                    std::uint64_t bits = 0;
                    for (int i = 0; i < 6; ++i)
                        bits |= std::uint64_t(static_cast<std::uint8_t>(blk[2 + i])) << (8 * i);
                    for (int i = 0; i < 16; ++i)
                        alphas[i] = a_pal[(bits >> (3 * i)) & 7u];
                    color_blk = blk + 8;
                }
                std::array<std::array<std::uint8_t, 4>, 4> pal{};
                decode_dxt_block_colors(color_blk, format == 13 || format == 20, pal);
                std::uint32_t indices = 0;
                std::memcpy(&indices, color_blk + 4, 4);
                for (int py = 0; py < 4; ++py) {
                    const auto dy = by * 4 + py;
                    if (dy >= h)
                        continue;
                    for (int px = 0; px < 4; ++px) {
                        const auto dx = bx * 4 + px;
                        if (dx >= w)
                            continue;
                        const int slot = py * 4 + px;
                        const auto idx = (indices >> (2 * slot)) & 3u;
                        const auto a = (format == 13 || format == 20) ? pal[idx][3] : alphas[slot];
                        out.pixels[std::size_t(dy) * std::size_t(w) + std::size_t(dx)] =
                            pack_rgba(pal[idx][0], pal[idx][1], pal[idx][2], a);
                    }
                }
            }
        }
        return true;
    }

    const std::size_t count = std::size_t(w) * std::size_t(h);
    switch (format) {
    case 0: // RGBA8888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 4], p[i * 4 + 1], p[i * 4 + 2], p[i * 4 + 3]);
        return true;
    case 1: // ABGR8888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 4 + 3], p[i * 4 + 2], p[i * 4 + 1], p[i * 4]);
        return true;
    case 12: // BGRA8888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 4 + 2], p[i * 4 + 1], p[i * 4], p[i * 4 + 3]);
        return true;
    case 16: // BGRX8888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 4 + 2], p[i * 4 + 1], p[i * 4], 255);
        return true;
    case 2: // RGB888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 3], p[i * 3 + 1], p[i * 3 + 2], 255);
        return true;
    case 3: // BGR888
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 3 + 2], p[i * 3 + 1], p[i * 3], 255);
        return true;
    case 4: // RGB565
        for (std::size_t i = 0; i < count; ++i) {
            std::uint16_t v = 0;
            std::memcpy(&v, p + i * 2, 2);
            std::uint8_t r = 0, g = 0, b = 0;
            unpack_rgb565(v, r, g, b);
            out.pixels[i] = pack_rgba(r, g, b, 255);
        }
        return true;
    case 17: // BGR565
        for (std::size_t i = 0; i < count; ++i) {
            std::uint16_t v = 0;
            std::memcpy(&v, p + i * 2, 2);
            std::uint8_t b = 0, g = 0, r = 0;
            unpack_rgb565(v, b, g, r);
            out.pixels[i] = pack_rgba(r, g, b, 255);
        }
        return true;
    case 6: // IA88
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i * 2], p[i * 2], p[i * 2], p[i * 2 + 1]);
        return true;
    case 19: // BGRA4444
        for (std::size_t i = 0; i < count; ++i) {
            std::uint16_t v = 0;
            std::memcpy(&v, p + i * 2, 2);
            const auto b = std::uint8_t((v & 0xFu) * 17u);
            const auto g = std::uint8_t(((v >> 4) & 0xFu) * 17u);
            const auto r = std::uint8_t(((v >> 8) & 0xFu) * 17u);
            const auto a = std::uint8_t(((v >> 12) & 0xFu) * 17u);
            out.pixels[i] = pack_rgba(r, g, b, a);
        }
        return true;
    case 21: // BGRA5551
        for (std::size_t i = 0; i < count; ++i) {
            std::uint16_t v = 0;
            std::memcpy(&v, p + i * 2, 2);
            const auto b5 = v & 31u;
            const auto g5 = (v >> 5) & 31u;
            const auto r5 = (v >> 10) & 31u;
            const auto a = (v & 0x8000u) ? std::uint8_t(255) : std::uint8_t(0);
            out.pixels[i] =
                pack_rgba(std::uint8_t((r5 << 3) | (r5 >> 2)), std::uint8_t((g5 << 3) | (g5 >> 2)),
                          std::uint8_t((b5 << 3) | (b5 >> 2)), a);
        }
        return true;
    case 5: // I8
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(p[i], p[i], p[i], 255);
        return true;
    case 8: // A8
        for (std::size_t i = 0; i < count; ++i)
            out.pixels[i] = pack_rgba(255, 255, 255, p[i]);
        return true;
    default:
        return false;
    }
}

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::string normalize_material_path(std::string path) {
    for (char& c : path) {
        if (c == '\\')
            c = '/';
        else
            c = char(std::tolower(static_cast<unsigned char>(c)));
    }
    while (!path.empty() && path.front() == '/')
        path.erase(path.begin());
    if (path.rfind("materials/", 0) == 0)
        path.erase(0, 10);
    if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".vtf") == 0)
        path.resize(path.size() - 4);
    return path;
}

std::array<std::uint8_t, 3> parse_rgb_triplet(std::string_view s) noexcept {
    std::array<std::uint8_t, 3> out{160, 160, 160};
    const char* p = s.data();
    const char* end = s.data() + s.size();
    for (int i = 0; i < 3 && p < end; ++i) {
        while (p < end && (*p == ' ' || *p == '\t'))
            ++p;
        if (p < end && *p == '+')
            ++p;
        long v = 0; // from_chars stops at `end`; strtol read on past a view that ends in a number
        const auto [next, error] = std::from_chars(p, end, v);
        if (error == std::errc::result_out_of_range)
            v = *p == '-' ? 0 : 255; // too many digits: as far as it goes, not left at the default
        else if (error != std::errc{})
            break;
        out[std::size_t(i)] = std::uint8_t(std::clamp(v, 0L, 255L));
        p = next;
    }
    return out;
}

float parse_float_sv(std::string_view s, float fallback) noexcept {
    std::string tmp(s);
    char* end = nullptr;
    const float val = std::strtof(tmp.c_str(), &end);
    return (end && end != tmp.c_str() && std::isfinite(val)) ? val : fallback;
}

// Parses the top-level "paint_kits" block from items_game.txt.
void parse_items_game_paintkits(std::string_view text,
                                std::unordered_map<std::int32_t, PaintKitInfo>& map) {
    std::size_t pos = 0;
    const auto skip_ws = [&] {
        while (pos < text.size()) {
            const char c = text[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos;
            } else if (c == '/' && pos + 1 < text.size() && text[pos + 1] == '/') {
                while (pos < text.size() && text[pos] != '\n')
                    ++pos;
            } else {
                break;
            }
        }
    };
    const auto read_token = [&](std::string_view& token) -> bool {
        skip_ws();
        if (pos >= text.size())
            return false;
        if (text[pos] == '{' || text[pos] == '}') {
            token = text.substr(pos, 1);
            ++pos;
            return true;
        }
        if (text[pos] == '"') {
            const std::size_t start = ++pos;
            while (pos < text.size() && text[pos] != '"')
                ++pos;
            token = text.substr(start, pos - start);
            if (pos < text.size())
                ++pos;
            return true;
        }
        const std::size_t start = pos;
        while (pos < text.size() && text[pos] != ' ' && text[pos] != '\t' && text[pos] != '\r' &&
               text[pos] != '\n' && text[pos] != '{' && text[pos] != '}')
            ++pos;
        token = text.substr(start, pos - start);
        return !token.empty();
    };
    const auto skip_block = [&] {
        int depth = 1;
        std::string_view tok;
        while (depth > 0 && read_token(tok)) {
            if (tok == "{")
                ++depth;
            else if (tok == "}")
                --depth;
        }
    };

    // items_game.txt contains dozens of separate "paint_kits" { ... } blocks
    // (one per case/operation/collection). Parse every one of them.
    std::size_t search = 0;
    while (true) {
        const auto found = text.find("\"paint_kits\"", search);
        if (found == text.npos)
            return;
        pos = found + 12;
        std::string_view open;
        if (!read_token(open) || open != "{") {
            search = found + 12;
            continue;
        }

        std::string_view key;
        while (read_token(key)) {
            if (key == "}")
                break;
            std::string_view brace;
            if (!read_token(brace))
                break;
            if (brace != "{")
                continue;
            char* end = nullptr;
            const std::string id_str(key);
            const long id = std::strtol(id_str.c_str(), &end, 10);
            if (!end || *end != '\0' || id < 0) {
                skip_block();
                continue;
            }
            PaintKitInfo kit;
            kit.id = std::int32_t(id);
            std::string_view field;
            while (read_token(field)) {
                if (field == "}")
                    break;
                std::string_view val;
                if (!read_token(val))
                    break;
                if (val == "{") {
                    skip_block();
                    continue;
                }
                const auto low = to_lower_ascii(field);
                if (low == "name")
                    kit.name = std::string(val);
                else if (low == "style")
                    kit.style = std::atoi(std::string(val).c_str());
                else if (low == "pattern")
                    kit.pattern = normalize_material_path(std::string(val));
                else if (low == "vmt_path")
                    kit.vmt_path = normalize_material_path(std::string(val));
                else if (low == "color0")
                    kit.colors[0] = parse_rgb_triplet(val);
                else if (low == "color1")
                    kit.colors[1] = parse_rgb_triplet(val);
                else if (low == "color2")
                    kit.colors[2] = parse_rgb_triplet(val);
                else if (low == "color3")
                    kit.colors[3] = parse_rgb_triplet(val);
                else if (low == "pattern_scale")
                    kit.pattern_scale = std::clamp(parse_float_sv(val, 1.0f), 0.1f, 8.0f);
                else if (low == "pattern_offset_x_start")
                    kit.offset_x_min = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "pattern_offset_x_end")
                    kit.offset_x_max = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "pattern_offset_y_start")
                    kit.offset_y_min = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "pattern_offset_y_end")
                    kit.offset_y_max = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "pattern_rotate_start")
                    kit.rotate_min = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "pattern_rotate_end")
                    kit.rotate_max = std::clamp(parse_float_sv(val, 0.0f), -100000.0f, 100000.0f);
                else if (low == "wear_remap_min")
                    kit.wear_min = std::clamp(parse_float_sv(val, 0.06f), 0.0f, 1.0f);
                else if (low == "wear_remap_max")
                    kit.wear_max = std::clamp(parse_float_sv(val, 0.80f), 0.0f, 1.0f);
                else if (low == "phongexponent")
                    kit.phong_exponent = std::clamp(parse_float_sv(val, 16.0f), 1.0f, 255.0f);
                else if (low == "phongintensity")
                    kit.phong_intensity =
                        std::clamp(parse_float_sv(val, 25.0f) * 0.01f, 0.0f, 2.0f);
                else if (low == "phongalbedoboost")
                    kit.phong_albedo_boost = std::clamp(parse_float_sv(val, 0.0f), 0.0f, 100.0f);
                else if (low == "only_first_material")
                    kit.only_first_material = std::atoi(std::string(val).c_str()) != 0;
                else if (low == "ignore_weapon_size_scale")
                    kit.ignore_weapon_size_scale = std::atoi(std::string(val).c_str()) != 0;
            }
            map[kit.id] = std::move(kit);
        }
        search = pos;
    }
}

void sample_bilinear(const RgbaImage& img, float u, float v, float out[4]) noexcept {
    constexpr std::uint32_t clamp_s_flag = 0x0004u;
    constexpr std::uint32_t clamp_t_flag = 0x0008u;
    const bool clamp_u = (img.flags & clamp_s_flag) != 0;
    const bool clamp_v = (img.flags & clamp_t_flag) != 0;
    if (!std::isfinite(u + v))
        u = v = 0.0f;
    if (clamp_u)
        u = std::clamp(u, 0.0f, 1.0f);
    else
        u -= std::floor(u);
    if (clamp_v)
        v = std::clamp(v, 0.0f, 1.0f);
    else
        v -= std::floor(v);
    const float fx = u * float(img.width) - 0.5f;
    const float fy = v * float(img.height) - 0.5f;
    const auto x0 = std::int32_t(std::floor(fx));
    const auto y0 = std::int32_t(std::floor(fy));
    const float tx = fx - float(x0);
    const float ty = fy - float(y0);
    const auto coord = [](std::int32_t i, std::int32_t n, bool do_clamp) noexcept {
        if (do_clamp)
            return std::clamp(i, 0, n - 1);
        const auto m = i % n;
        return m < 0 ? m + n : m;
    };
    const auto wx0 = coord(x0, img.width, clamp_u), wx1 = coord(x0 + 1, img.width, clamp_u);
    const auto wy0 = coord(y0, img.height, clamp_v), wy1 = coord(y0 + 1, img.height, clamp_v);
    const std::uint32_t c00 = img.pixels[std::size_t(wy0) * img.width + wx0];
    const std::uint32_t c10 = img.pixels[std::size_t(wy0) * img.width + wx1];
    const std::uint32_t c01 = img.pixels[std::size_t(wy1) * img.width + wx0];
    const std::uint32_t c11 = img.pixels[std::size_t(wy1) * img.width + wx1];
    constexpr float inv255 = 1.0f / 255.0f;
    for (int ch = 0; ch < 4; ++ch) {
        const int shift = ch * 8;
        const float v00 = float((c00 >> shift) & 255u);
        const float v10 = float((c10 >> shift) & 255u);
        const float v01 = float((c01 >> shift) & 255u);
        const float v11 = float((c11 >> shift) & 255u);
        const float top = v00 + (v10 - v00) * tx;
        const float bot = v01 + (v11 - v01) * tx;
        out[ch] = (top + (bot - top) * ty) * inv255;
    }
}

float hash_seed(std::int32_t seed, std::uint32_t salt) noexcept {
    std::uint32_t x = std::uint32_t(seed) * 0x9E3779B1u ^ salt;
    x ^= x >> 16;
    x *= 0x85EBCA6Bu;
    x ^= x >> 13;
    x *= 0xC2B2AE35u;
    x ^= x >> 16;
    return float(x & 0xFFFFFFu) / float(0x1000000u);
}

// The value of a VMT key matched whole (extract_vmt_float's substring search would take "$patternreplaceindex"
// for "$pattern"), without quotes; empty when the key is missing or commented out.
std::string_view vmt_value(std::string_view text, std::string_view key) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto end = std::min(text.find('\n', pos), text.size());
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        const auto token = [&line]() -> std::string_view {
            line.remove_prefix(std::min(line.find_first_not_of(" \t\r"), line.size()));
            if (line.empty())
                return {};
            const bool quoted = line.front() == '"';
            const auto stop = std::min(quoted ? line.find('"', 1) : line.find_first_of(" \t\r\""), line.size());
            const auto value = line.substr(quoted ? 1 : 0, stop - (quoted ? 1 : 0));
            line.remove_prefix(std::min(stop + (quoted ? 1 : 0), line.size()));
            return value;
        };
        const auto name = token();
        if (name.size() == key.size() &&
            std::equal(name.begin(), name.end(), key.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            }))
            return token();
    }
    return {};
}

// Up to `count` numbers of a VMT vector such as "[ 139 125 105 ]"; the rest of `out` is left as it was.
void parse_vmt_vector(std::string_view s, float* out, int count) {
    const std::string tmp(s);
    const char* p = tmp.c_str();
    for (int i = 0; i < count; ++i) {
        while (*p == ' ' || *p == '\t' || *p == '[')
            ++p;
        char* end = nullptr;
        const float val = std::strtof(p, &end);
        if (end == p || !std::isfinite(val))
            return;
        out[i] = val;
        p = end;
    }
}

} // namespace

bool decode_vtf(std::span<const unsigned char> bytes, RgbaImage& out, std::int32_t max_dimension) {
    out = {};
    if (bytes.size() < 64)
        return false;
    std::uint32_t magic = 0, ver_major = 0, ver_minor = 0, header_size = 0;
    if (!read_pod(bytes, 0, magic) || magic != 0x00465456u || // "VTF\0"
        !read_pod(bytes, 4, ver_major) || ver_major != 7 || !read_pod(bytes, 8, ver_minor) ||
        !read_pod(bytes, 12, header_size) || header_size < 64 || header_size > bytes.size())
        return false;

    std::uint16_t width = 0, height = 0, frames = 1;
    std::uint32_t flags = 0;
    std::int32_t low_fmt = -1, high_fmt = -1;
    std::uint8_t low_w = 0, low_h = 0, mip_count = 1;
    if (!read_pod(bytes, 16, width) || !read_pod(bytes, 18, height) ||
        !read_pod(bytes, 20, flags) || !read_pod(bytes, 24, frames) ||
        !read_pod(bytes, 52, high_fmt) || !read_pod(bytes, 56, mip_count) ||
        !read_pod(bytes, 57, low_fmt) || !read_pod(bytes, 61, low_w) || !read_pod(bytes, 62, low_h))
        return false;
    if (width == 0 || height == 0 || mip_count == 0 || mip_count > 16) // 16 levels already reach 1x1 from 65535
        return false;
    if (frames == 0)
        frames = 1;

    std::uint16_t depth = 1;
    if (ver_minor >= 2 && header_size >= 65)
        (void)read_pod(bytes, 63, depth);
    if (depth == 0)
        depth = 1;

    // Determine start offset of high-res mipmap data.
    std::size_t data_offset = header_size;
    bool found_resource = false;
    if (ver_minor >= 3 && header_size >= 80) {
        std::uint32_t num_resources = 0;
        if (read_pod(bytes, 68, num_resources) && num_resources <= 64) {
            for (std::uint32_t i = 0; i < num_resources; ++i) {
                const std::size_t off = 80 + std::size_t(i) * 8;
                if (off + 8 > header_size)
                    break;
                const auto t0 = static_cast<std::uint8_t>(bytes[off]);
                const auto t1 = static_cast<std::uint8_t>(bytes[off + 1]);
                const auto t2 = static_cast<std::uint8_t>(bytes[off + 2]);
                if (t0 == 0x30 && t1 == 0x00 && t2 == 0x00) {
                    std::uint32_t res_off = 0;
                    if (read_pod(bytes, off + 4, res_off)) {
                        data_offset = res_off;
                        found_resource = true;
                    }
                    break;
                }
            }
        }
    }
    if (!found_resource && low_fmt >= 0 && low_w > 0 && low_h > 0)
        data_offset += vtf_mip_bytes(low_fmt, low_w, low_h);
    if (data_offset >= bytes.size())
        return false;

    const std::size_t faces = (flags & 0x4000u) ? ((ver_minor < 5) ? 7u : 6u) : 1u;
    const std::uint64_t slices = std::uint64_t(frames) * faces * depth; // 64-bit: frames x faces x depth can pass 2^32

    // Mipmaps are stored smallest-first (index mip_count-1 down to 0).
    std::size_t cursor = data_offset;
    std::size_t best_offset = 0;
    std::int32_t best_w = 0, best_h = 0;
    for (std::int32_t m = std::int32_t(mip_count) - 1; m >= 0; --m) {
        const auto mw = std::max(1, std::int32_t(width) >> m);
        const auto mh = std::max(1, std::int32_t(height) >> m);
        const auto slice_bytes = vtf_mip_bytes(high_fmt, mw, mh);
        if (!slice_bytes)
            return false;
        const std::uint64_t total_bytes = std::uint64_t(slice_bytes) * slices;
        if (cursor > bytes.size() || total_bytes > bytes.size() - cursor)
            break;
        if (best_w == 0 || (mw <= max_dimension && mh <= max_dimension)) {
            best_offset = cursor;
            best_w = mw;
            best_h = mh;
        }
        cursor += std::size_t(total_bytes); // fits: checked against the file above
    }
    // no mip small enough: a little over the limit is drawn, a texture with one huge level (64 MB decoded) is not
    if (best_w <= 0 || best_h <= 0 || best_w > 4 * max_dimension || best_h > 4 * max_dimension)
        return false;
    if (!decode_mip(bytes.subspan(best_offset), high_fmt, best_w, best_h, out))
        return false;
    out.flags = flags;
    out.has_alpha =
        (high_fmt == 0 || high_fmt == 1 || high_fmt == 6 || high_fmt == 8 || high_fmt == 12 ||
         high_fmt == 14 || high_fmt == 15 || high_fmt == 19 || high_fmt == 20 || high_fmt == 21);
    return true;
}

std::string extract_vmt_basetexture(std::span<const unsigned char> vmt_bytes) {
    if (vmt_bytes.empty())
        return {};
    const std::string_view text(reinterpret_cast<const char*>(vmt_bytes.data()), vmt_bytes.size());
    const auto lower = to_lower_ascii(text);
    std::size_t pos = 0;
    while (true) {
        const auto found = lower.find("$basetexture", pos);
        if (found == std::string::npos)
            return {};
        // Skip comments on the same line.
        const auto line_start = lower.rfind('\n', found);
        const auto comment = lower.find("//", line_start == std::string::npos ? 0 : line_start);
        if (comment != std::string::npos && comment < found) {
            pos = found + 12;
            continue;
        }
        std::size_t i = found + 12;
        if (i < text.size() && text[i] == '"')
            ++i;
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t'))
            ++i;
        if (i >= text.size())
            return {};
        std::string value;
        if (text[i] == '"') {
            ++i;
            const auto end = text.find('"', i);
            if (end != text.npos)
                value.assign(text.substr(i, end - i));
        } else {
            const auto start = i;
            while (i < text.size() && text[i] != ' ' && text[i] != '\t' && text[i] != '\r' &&
                   text[i] != '\n' && text[i] != '}')
                ++i;
            value.assign(text.substr(start, i - start));
        }
        if (!value.empty())
            return normalize_material_path(std::move(value));
        pos = found + 12;
    }
}

float extract_vmt_float(std::span<const unsigned char> vmt_bytes, std::string_view key,
                        float fallback) {
    if (vmt_bytes.empty() || key.empty())
        return fallback;
    const std::string_view text(reinterpret_cast<const char*>(vmt_bytes.data()), vmt_bytes.size());
    const auto lower = to_lower_ascii(text);
    const auto needle = to_lower_ascii(key);
    std::size_t pos = 0;
    while (true) {
        const auto found = lower.find(needle, pos);
        if (found == std::string::npos)
            return fallback;
        const auto line_start = lower.rfind('\n', found);
        const auto comment = lower.find("//", line_start == std::string::npos ? 0 : line_start);
        if (comment != std::string::npos && comment < found) {
            pos = found + needle.size();
            continue;
        }
        std::size_t i = found + needle.size();
        if (i < text.size() && text[i] == '"')
            ++i;
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t'))
            ++i;
        if (i >= text.size())
            return fallback;
        if (text[i] == '"')
            ++i;
        const std::size_t start = i;
        while (i < text.size() && text[i] != '"' && text[i] != ' ' && text[i] != '\t' &&
               text[i] != '\r' && text[i] != '\n' && text[i] != '}')
            ++i;
        if (i > start)
            return parse_float_sv(text.substr(start, i - start), fallback);
        pos = found + needle.size();
    }
}

const PaintKitInfo* find_paintkit_info(const ReadFile& read, std::int32_t paintkit_id) {
    if (paintkit_id <= 0)
        return nullptr;
    static std::mutex mutex;
    static bool parsed = false;
    static std::unordered_map<std::int32_t, PaintKitInfo> kits;
    std::lock_guard lock(mutex);
    if (!parsed && read) {
        std::vector<unsigned char> bytes;
        if (read("scripts/items/items_game.txt", bytes) && !bytes.empty()) {
            parsed = true;
            parse_items_game_paintkits({reinterpret_cast<const char*>(bytes.data()), bytes.size()},
                                       kits);
        }
    }
    const auto it = kits.find(paintkit_id);
    return it == kits.end() ? nullptr : &it->second;
}

bool load_paintkit_pattern(const ReadFile& read, const PaintKitInfo& kit, RgbaImage& out,
                           std::int32_t max_dimension) {
    // the name comes from items_game: like every other path read from a game file, it must not lead out of the game's folders
    if (kit.pattern.empty() || kit.pattern == "none" || !read || kit.pattern.find("..") != std::string::npos ||
        kit.pattern.find(':') != std::string::npos)
        return false;
    std::vector<unsigned char> data;
    auto try_path = [&](const std::string& vtf_path) -> bool {
        return read(vtf_path, data) && !data.empty() &&
               decode_vtf(data, out, max_dimension);
    };
    const char* primary = "custom";
    switch (kit.style) {
    case 2:
        primary = "hydrographic";
        break;
    case 3:
        primary = "spray";
        break;
    case 4:
    case 5:
        primary = "anodized_multi";
        break;
    case 6:
        primary = "anodized_air";
        break;
    case 7:
        primary = "custom";
        break;
    case 8:
        primary = "antiqued";
        break;
    case 9:
        primary = "gunsmith";
        break;
    default:
        break;
    }
    if (try_path("materials/models/weapons/customization/paints/" + std::string(primary) + "/" +
                 kit.pattern + ".vtf"))
        return true;
    static constexpr const char* fallbacks[] = {
        "custom", "gunsmith", "antiqued", "anodized_multi", "anodized_air", "hydrographic", "spray",
    };
    for (const char* dir : fallbacks) {
        if (!std::strcmp(dir, primary))
            continue;
        if (try_path("materials/models/weapons/customization/paints/" + std::string(dir) + "/" +
                     kit.pattern + ".vtf"))
            return true;
    }
    if (kit.pattern.find('/') != std::string::npos) {
        if (try_path("materials/" + kit.pattern + ".vtf"))
            return true;
        if (try_path("materials/models/weapons/customization/paints/" + kit.pattern + ".vtf"))
            return true;
    }
    return false;
}

std::int32_t composite_weapon_skin(const RgbaImage& base, const RgbaImage* mask,
                                   const PaintKitInfo& kit, const RgbaImage* pattern,
                                   std::int32_t quality, std::int32_t seed, RgbaImage& out,
                                   const RgbaImage* pos, const RgbaImage* surface,
                                   const RgbaImage* ao, float obj_scale, float uv_scale,
                                   std::int32_t row_begin, std::int32_t row_end) {
    if (base.empty() && (!pattern || pattern->empty())) {
        out = {};
        return 0;
    }
    const std::int32_t w = !base.empty() ? base.width : pattern->width;
    const std::int32_t h = !base.empty() ? base.height : pattern->height;
    out.width = w;
    out.height = h;
    out.pixels.resize(std::size_t(w) * std::size_t(h));

    const float q = std::clamp(float(quality) * 0.01f, 0.0f, 1.0f);
    const float wear = kit.wear_min + (1.0f - q) * (kit.wear_max - kit.wear_min);
    const float off_x =
        kit.offset_x_min + hash_seed(seed, 0x11111111u) * (kit.offset_x_max - kit.offset_x_min);
    const float off_y =
        kit.offset_y_min + hash_seed(seed, 0x22222222u) * (kit.offset_y_max - kit.offset_y_min);
    const float rot_deg =
        kit.rotate_min + hash_seed(seed, 0x33333333u) * (kit.rotate_max - kit.rotate_min);
    const float rad = rot_deg * 0.0174532925f;
    const float cs = std::cos(rad), sn = std::sin(rad);

    const bool projected_3d = (kit.style == 3 || kit.style == 6);
    const float size_mult = kit.ignore_weapon_size_scale
                                ? 1.0f
                                : std::clamp(projected_3d ? obj_scale : uv_scale, 0.15f, 4.0f);
    const float scale = std::max(0.1f, kit.pattern_scale * size_mult);

    const bool anodized = (kit.style == 4 || kit.style == 5 || kit.style == 6);
    // For anodized finishes (Fade, Doppler, Hot Rod, etc.), items_game.txt stores low-albedo
    // metallic tints paired with high phongalbedoboost (typically 30..100). Apply an adaptive
    // linear gain capped by the kit's brightest channel so dark tones (Doppler 7,9,18) stay deep
    // black-navy, dark metallics (Fade 84,52,14; Hot Rod 30,0,0) pop vividly, and already-bright
    // kits (Zebra 253) never blow out to white.
    float max_c = 0.0f;
    for (int i = 0; i < 4; ++i)
        for (int ch = 0; ch < 3; ++ch)
            max_c = std::max(max_c, float(kit.colors[std::size_t(i)][std::size_t(ch)]) / 255.0f);
    float anodized_gain = 1.0f;
    if (anodized && kit.phong_albedo_boost > 1.0f) {
        anodized_gain = 1.0f + std::clamp(kit.phong_albedo_boost, 0.0f, 120.0f) * 0.032f;
        if (max_c > 0.05f)
            anodized_gain = std::min(anodized_gain, 1.05f / max_c);
        anodized_gain = std::max(1.0f, anodized_gain);
    }
    float c[4][3];
    for (int i = 0; i < 4; ++i)
        for (int ch = 0; ch < 3; ++ch) {
            const float raw = float(kit.colors[std::size_t(i)][std::size_t(ch)]) / 255.0f;
            if (anodized)
                c[i][ch] = std::clamp(raw * anodized_gain, 0.0f, 1.0f);
            else // a plain gain: the friend's gamma lift (power 1/1.45) turned the near-black base
                 // coat of the AK-47 laminates olive and flattened camouflage next to the game's
                 // own inventory picture of a VariCamo Tec-9
                c[i][ch] = std::clamp(raw * 1.15f, 0.0f, 1.0f);
        }

    const bool has_base = !base.empty();
    const bool has_mask = mask && !mask->empty();
    const bool has_pattern = pattern && !pattern->empty();
    const bool has_pos = pos && !pos->empty();
    const bool has_surface = surface && !surface->empty();
    const bool has_ao = ao && !ao->empty() && ao->has_alpha;
    constexpr float inv255 = 1.0f / 255.0f;

    auto sample_triplanar = [&](float u, float v, float p_out[4]) noexcept {
        // Valve's customization *_pos.vtf files are stored bottom-up (V flipped) in BGRA8888 RGBM
        // encoding: decoded 3D object-space coords = rgb * (a * 16.0) in [0..2], centered at 1.0.
        float pos_px[4]{};
        sample_bilinear(*pos, u, 1.0f - v, pos_px);
        const float m = pos_px[3] * 16.0f;
        const float px = pos_px[0] * m;
        const float py = pos_px[1] * m;
        const float pz = pos_px[2] * m;

        auto sample_proj = [&](float a, float b, float dst[4]) noexcept {
            const float pu = ((a + off_x) * cs - (b + off_y) * sn) * scale;
            const float pv = ((a + off_x) * sn + (b + off_y) * cs) * scale;
            sample_bilinear(*pattern, pu, pv, dst);
        };

        if (!has_surface) {
            sample_proj(py, pz, p_out);
            return;
        }
        float s_px[4]{};
        sample_bilinear(*surface, u, v, s_px);
        const float nx = std::fabs(s_px[0] * 2.0f - 1.0f);
        const float ny = std::fabs(s_px[1] * 2.0f - 1.0f);
        const float nz = std::fabs(s_px[2] * 2.0f - 1.0f);
        float wx = nx * nx * nx * nx;
        float wy = ny * ny * ny * ny;
        float wz = nz * nz * nz * nz;
        const float wsum = wx + wy + wz;
        if (wsum < 1e-5f) {
            sample_proj(py, pz, p_out);
            return;
        }
        const float inv_w = 1.0f / wsum;
        wx *= inv_w;
        wy *= inv_w;
        wz *= inv_w;

        float sx[4]{}, sy[4]{}, sz[4]{};
        if (wx > 0.01f)
            sample_proj(py, pz, sx);
        if (wy > 0.01f)
            sample_proj(px, pz, sy);
        if (wz > 0.01f)
            sample_proj(py, px, sz);
        for (int ch = 0; ch < 4; ++ch)
            p_out[ch] = sx[ch] * wx + sy[ch] * wy + sz[ch] * wz;
    };

    for (std::int32_t y = std::max(row_begin, 0); y < std::min(row_end, h); ++y) {
        const float v = (float(y) + 0.5f) / float(h);
        for (std::int32_t x = 0; x < w; ++x) {
            const float u = (float(x) + 0.5f) / float(w);
            float b_px[4]{0.22f, 0.23f, 0.25f, 1.0f};
            if (has_base) {
                const std::uint32_t raw =
                    base.pixels[std::size_t(y) * std::size_t(w) + std::size_t(x)];
                b_px[0] = float(raw & 255u) * inv255;
                b_px[1] = float((raw >> 8) & 255u) * inv255;
                b_px[2] = float((raw >> 16) & 255u) * inv255;
                b_px[3] = float((raw >> 24) & 255u) * inv255;
            }
            float m_px[4]{1.0f, 0.0f, 0.0f, 0.0f};
            if (has_mask)
                sample_bilinear(*mask, u, v, m_px);

            // Seen in the game's own files and inventory pictures, not in the friend's code: the
            // alpha of the weapon's _ao texture is white where paint never goes (the Tec-9's
            // magazine, the AWP's scope and barrel, a blade's cutting edge). A custom finish is a
            // whole texture of its own and ignores it.
            float paintable = 1.0f;
            if (has_ao) {
                float ao_px[4]{};
                sample_bilinear(*ao, u, v, ao_px);
                paintable = 1.0f - ao_px[3];
            }

            float out_rgb[3]{b_px[0], b_px[1], b_px[2]};
            float paint_weight = 1.0f;

            if (kit.style == 7 || kit.style == 9) { // Custom / Gunsmith
                if (has_pattern) {
                    float p_px[4]{};
                    sample_bilinear(*pattern, u, v, p_px);
                    // Both cover the entire UV sheet.
                    // In CS:GO custom finishes, higher pattern alpha wears faster (0 = durable,
                    // 255 = scratches first). Opaque DXT1 patterns carry no wear alpha -> neutral.
                    const float wear_sens = pattern->has_alpha ? p_px[3] : 0.45f;
                    const float eff_wear =
                        (1.0f - q) * (kit.wear_max - kit.wear_min) + kit.wear_min * 0.30f;
                    const float scratch =
                        std::clamp((eff_wear - (1.0f - wear_sens) * 0.72f) * 2.4f, 0.0f, 0.85f);
                    const bool metal_zone = kit.style == 9 && has_mask && m_px[0] > 0.5f;
                    const float darken = metal_zone ? (1.0f - eff_wear * 0.48f) : 1.0f;
                    paint_weight = metal_zone ? 1.0f : 1.0f - scratch * 0.70f;
                    const float ao = has_base
                                         ? std::clamp(0.88f + (b_px[0] + b_px[1] + b_px[2]) * 0.08f,
                                                      0.86f, 1.08f)
                                         : 1.0f;
                    for (int ch = 0; ch < 3; ++ch) {
                        const float painted = std::clamp(p_px[ch] * ao * darken, 0.0f, 1.0f);
                        out_rgb[ch] = b_px[ch] + (painted - b_px[ch]) * paint_weight;
                    }
                }
            } else if (kit.style == 8) { // Patina
                // The pattern is the aged look of the metal (a mottled map, rarely a final color) and
                // the kit's first color the finish over it (blued steel, brass, case hardening):
                // measured against the game's own skin images the product is right, a little brighter
                // than the raw texture. It covers the metal only (Red channel of the mask), and wear
                // lets the bare metal (color0) show through.
                float p_px[4]{1.0f, 1.0f, 1.0f, 1.0f};
                if (has_pattern) {
                    const float cu = (u - 0.5f) * scale, cv = (v - 0.5f) * scale;
                    sample_bilinear(*pattern, cu * cs - cv * sn + 0.5f + off_x,
                                    cu * sn + cv * cs + 0.5f + off_y, p_px);
                }
                const float mask_paint =
                    (has_mask ? std::clamp(m_px[0], 0.0f, 1.0f) : 1.0f) * paintable;
                const float worn = std::clamp(wear * 0.5f, 0.0f, 0.5f);
                for (int ch = 0; ch < 3; ++ch) {
                    const float finish =
                        p_px[ch] * float(kit.colors[1][std::size_t(ch)]) * (1.5f / 255.0f);
                    const float bare = float(kit.colors[0][std::size_t(ch)]) / 255.0f;
                    const float painted = std::clamp(finish + (bare - finish) * worn, 0.0f, 1.0f);
                    out_rgb[ch] = b_px[ch] + (painted - b_px[ch]) * mask_paint;
                }
            } else if (kit.style == 1 ||
                       (kit.style == 4 && !has_pattern)) { // Solid Color / Anodized
                // Anodized (4) only paints the metal (Red channel). Solid Color (1) paints the whole
                // weapon, a color per zone of the mask: color0 where it is black, then R, G, B
                // (Candy Apple is dark gray, red, dark gray, dark gray: a red slide on a dark frame).
                const float mask_paint =
                    (has_mask && kit.style == 4 ? std::clamp(m_px[0], 0.0f, 1.0f) : 1.0f) * paintable;
                const float ao =
                    has_base
                        ? std::clamp(0.60f + (b_px[0] + b_px[1] + b_px[2]) * 0.35f, 0.55f, 1.18f)
                        : 1.0f;
                for (int ch = 0; ch < 3; ++ch) {
                    float col = c[0][ch];
                    if (kit.style == 1 && has_mask) {
                        col += (c[1][ch] - col) * m_px[0];
                        col += (c[2][ch] - col) * m_px[1];
                        col += (c[3][ch] - col) * m_px[2];
                    }
                    const float painted = std::clamp(col * ao, 0.0f, 1.0f);
                    out_rgb[ch] =
                        b_px[ch] + (painted - b_px[ch]) * mask_paint * (1.0f - wear * 0.45f);
                }
            } else {
                // Hydrographic (2), Spray (3), Anodized (4), Anodized Multi (5), Anodized Air (6)
                float p_px[4]{0.0f, 0.0f, 0.0f, 1.0f};
                if (has_pattern) {
                    if (projected_3d && has_pos) {
                        sample_triplanar(u, v, p_px);
                    } else {
                        const float cu = (u - 0.5f) * scale;
                        const float cv = (v - 0.5f) * scale;
                        const float pu = cu * cs - cv * sn + 0.5f + off_x;
                        const float pv = cu * sn + cv * cs + 0.5f + off_y;
                        sample_bilinear(*pattern, pu, pv, p_px);
                    }
                }

                // In CS:GO's _masks.vtf:
                // - Red (m_px[0]) is the primary metal/chassis area (knife blade, AWP stock, Glock slide).
                // - Green/Blue are secondary/handle/trim zones (e.g. Karambit handle, Five-SeveN frame).
                // - Black is a zone too (the AK-47's wood, the Tec-9's frame), not "unpainted".
                // Anodized (4/5/6) paints ONLY the Red channel. Hydrographic (2) and Spray-Paint (3)
                // also cover the black zone: the AK-47 laminates are drawn on its wood, and the game's
                // inventory picture of a camouflaged Tec-9 has a painted frame. Whether they reach the
                // Green/Blue zones could not be checked against the game; they are left bare here, as
                // the friend's code left them for Hydrographic.
                float mask_paint = 1.0f;
                if (has_mask) {
                    if (kit.style == 2 || kit.style == 3)
                        mask_paint =
                            std::clamp(1.0f - std::max(m_px[1], m_px[2]) + m_px[0], 0.0f, 1.0f);
                    else
                        mask_paint = std::clamp(m_px[0], 0.0f, 1.0f);
                }
                mask_paint *= paintable;
                const float ao =
                    has_base ? (anodized ? std::clamp(0.80f + (b_px[0] + b_px[1] + b_px[2]) * 0.14f,
                                                      0.78f, 1.08f)
                                         : std::clamp(0.68f + (b_px[0] + b_px[1] + b_px[2]) * 0.28f,
                                                      0.65f, 1.16f))
                             : 1.0f;
                const float paint_alpha = mask_paint * (1.0f - wear * 0.40f);
                for (int ch = 0; ch < 3; ++ch) {
                    // Valve CustomWeapon sequential channel overlay: R -> c1, G -> c2, B -> c3.
                    float col = c[0][ch];
                    col += (c[1][ch] - col) * p_px[0];
                    col += (c[2][ch] - col) * p_px[1];
                    col += (c[3][ch] - col) * p_px[2];
                    const float painted = std::clamp(col * ao, 0.0f, 1.0f);
                    out_rgb[ch] = b_px[ch] + (painted - b_px[ch]) * paint_alpha;
                }
            }

            const auto to_u8 = [](float val) noexcept {
                return std::uint8_t(std::clamp(int(std::lround(val * 255.0f)), 0, 255));
            };
            out.pixels[std::size_t(y) * std::size_t(w) + std::size_t(x)] =
                pack_rgba(to_u8(out_rgb[0]), to_u8(out_rgb[1]), to_u8(out_rgb[2]), 255);
        }
    }
    return h;
}

bool load_glove_kit(const ReadFile& read, const PaintKitInfo& kit, GloveKit& out) {
    out = {};
    // the paths come from items_game and the material: like every other path read from a game file, they must not
    // lead out of the game's folders
    const auto read_file = [&](const std::string& path, std::vector<unsigned char>& bytes) {
        return path.find("..") == std::string::npos && path.find(':') == std::string::npos && read(path, bytes) &&
               !bytes.empty();
    };
    std::vector<unsigned char> vmt;
    if (kit.vmt_path.empty() || !read || !read_file("materials/" + kit.vmt_path, vmt))
        return false;
    const std::string_view text(reinterpret_cast<const char*>(vmt.data()), vmt.size());
    const auto number = [&](std::string_view key, float fallback) {
        return parse_float_sv(vmt_value(text, key), fallback);
    };
    const auto texture = [&](std::string_view key, RgbaImage& img, std::int32_t max_dimension) {
        const auto path = vmt_value(text, key);
        std::vector<unsigned char> bytes;
        return !path.empty() &&
               read_file("materials/" + normalize_material_path(std::string(path)) + ".vtf", bytes) &&
               decode_vtf(bytes, img, max_dimension);
    };
    // 1024: the palette slots are drawn to the texel, a smaller mip blurs their borders into other slots
    if (!texture("$materialmask", out.mask, 1024))
        return false;
    (void)texture("$ao", out.ao, 512);
    (void)texture("$grunge", out.grunge, 512);
    (void)texture("$pattern", out.pattern, 512);

    for (int i = 0; i < 8; ++i) {
        float rgb[3]{};
        parse_vmt_vector(vmt_value(text, "$palettecolor" + std::to_string(i + 1)), rgb, 3);
        for (int ch = 0; ch < 3; ++ch)
            out.palette[std::size_t(i)][std::size_t(ch)] = std::clamp(rgb[ch] / 255.0f, 0.0f, 1.0f);
    }
    out.replace_index = std::int32_t(std::clamp(number("$patternreplaceindex", 0.0f), 0.0f, 8.0f));
    float indices[4]{};
    parse_vmt_vector(vmt_value(text, "$patterncolorindices"), indices, 4);
    for (int k = 0; k < 4; ++k)
        out.color_indices[std::size_t(k)] = std::int32_t(std::clamp(indices[k], 0.0f, 8.0f)); // clamped as float: a huge one doesn't cast
    out.custom_paint = number("$custompaintjob", 0.0f) != 0.0f;
    out.pattern_scale = std::clamp(number("$patternscale", 1.0f), 0.1f, 8.0f);
    out.offset_x_min = number("$pattern_offset_x_start", 0.0f);
    out.offset_x_max = number("$pattern_offset_x_end", 0.0f);
    out.offset_y_min = number("$pattern_offset_y_start", 0.0f);
    out.offset_y_max = number("$pattern_offset_y_end", 0.0f);
    out.rotate_min = number("$pattern_rotate_start", 0.0f);
    out.rotate_max = number("$pattern_rotate_end", 0.0f);
    out.grunge_scale = std::clamp(number("$grungescale", 1.0f), 0.1f, 8.0f);
    out.wear_min = kit.wear_min;
    out.wear_max = kit.wear_max;
    return true;
}

std::int32_t composite_glove_skin(const GloveKit& kit, std::int32_t quality, std::int32_t seed, RgbaImage& out,
                                  std::int32_t row_begin, std::int32_t row_end) {
    if (kit.mask.empty()) {
        out = {};
        return 0;
    }
    const std::int32_t w = kit.mask.width, h = kit.mask.height;
    out.width = w;
    out.height = h;
    out.pixels.resize(std::size_t(w) * std::size_t(h));

    const float q = std::clamp(float(quality) * 0.01f, 0.0f, 1.0f);
    const float wear = kit.wear_min + (1.0f - q) * (kit.wear_max - kit.wear_min);
    const float off_x = kit.offset_x_min + hash_seed(seed, 0x11111111u) * (kit.offset_x_max - kit.offset_x_min);
    const float off_y = kit.offset_y_min + hash_seed(seed, 0x22222222u) * (kit.offset_y_max - kit.offset_y_min);
    const float rad = (kit.rotate_min + hash_seed(seed, 0x33333333u) * (kit.rotate_max - kit.rotate_min)) * 0.0174532925f;
    const float cs = std::cos(rad), sn = std::sin(rad);
    const bool has_pattern = !kit.pattern.empty() && kit.replace_index > 0;
    const bool pattern_colors = !kit.custom_paint && kit.color_indices[0] > 0;

    for (std::int32_t y = std::max(row_begin, 0); y < std::min(row_end, h); ++y) {
        const float v = (float(y) + 0.5f) / float(h);
        for (std::int32_t x = 0; x < w; ++x) {
            const float u = (float(x) + 0.5f) / float(w);
            const std::size_t at = std::size_t(y) * std::size_t(w) + std::size_t(x);
            // read to the texel: a blended alpha between two slots would name a third
            const auto slot = glove_palette_index(std::uint8_t(kit.mask.pixels[at] >> 24));
            float col[3]{kit.palette[std::size_t(slot)][0], kit.palette[std::size_t(slot)][1],
                         kit.palette[std::size_t(slot)][2]};
            if (has_pattern && slot == kit.replace_index - 1) {
                float p_px[4]{};
                const float cu = (u - 0.5f) * kit.pattern_scale, cv = (v - 0.5f) * kit.pattern_scale;
                sample_bilinear(kit.pattern, cu * cs - cv * sn + 0.5f + off_x, cu * sn + cv * cs + 0.5f + off_y, p_px);
                if (pattern_colors)
                    glove_pattern_color(kit.palette, kit.color_indices, p_px, col);
                else
                    std::copy_n(p_px, 3, col);
            }
            if (!kit.ao.empty()) {
                float ao_px[4]{};
                sample_bilinear(kit.ao, u, v, ao_px);
                for (float& c : col)
                    c *= ao_px[3];
            }
            if (!kit.grunge.empty()) {
                // shortcut: dirt grows with wear where the grunge noise is high, not the game's curvature wear;
                // good enough for a preview, upgrade if worn gloves look wrong next to the game
                float g_px[4]{};
                sample_bilinear(kit.grunge, u * kit.grunge_scale, v * kit.grunge_scale, g_px);
                const float dirt = std::clamp(wear * (0.5f + g_px[3]), 0.0f, 1.0f) * 0.6f;
                for (int ch = 0; ch < 3; ++ch)
                    col[ch] += (col[ch] * g_px[ch] - col[ch]) * dirt;
            }
            const auto to_u8 = [](float val) noexcept {
                return std::uint8_t(std::clamp(int(std::lround(val * 255.0f)), 0, 255));
            };
            out.pixels[at] = pack_rgba(to_u8(col[0]), to_u8(col[1]), to_u8(col[2]), 255);
        }
    }
    return h;
}

} // namespace weaponview
