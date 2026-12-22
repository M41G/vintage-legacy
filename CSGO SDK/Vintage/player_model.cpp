// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there):
// its software render of a player model (model_raster there) and the loading around it. Pure file
// parsing and pixel math.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "player_model.hpp"
#include "studio_model.hpp"
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <span>

namespace weaponview {
namespace {

struct Vec {
    float x, y, z;
};
float dot(Vec a, Vec b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec normalized(Vec v) noexcept {
    const float length = std::sqrt(dot(v, v));
    return length > 1e-6f ? Vec{v.x / length, v.y / length, v.z / length} : Vec{0.0f, 0.0f, 1.0f};
}
float saturate(float value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}
struct Color {
    float r, g, b, a;
};
Color channels(std::uint32_t abgr) noexcept {
    constexpr float unit = 1.0f / 255.0f;
    return {float(abgr & 255) * unit, float((abgr >> 8) & 255) * unit,
            float((abgr >> 16) & 255) * unit, float(abgr >> 24) * unit};
}
// A bilinear lookup that wraps around, as the game's materials tile. The image is 0xAABBGGRR; its
// alpha is a gloss or environment mask in these materials, so the result is always opaque.
Color sample(const RgbaImage& image, float u, float v) noexcept {
    if (!(std::fabs(u) < 1e6f && std::fabs(v) < 1e6f))
        u = v = 0.0f; // coordinates from a damaged file can be anything a float holds
    u -= float(std::int32_t(u)); // the fraction, without the call floor() is
    v -= float(std::int32_t(v));
    u += u < 0.0f ? 1.0f : 0.0f;
    v += v < 0.0f ? 1.0f : 0.0f;
    const float fx = u * float(image.width) - 0.5f, fy = v * float(image.height) - 0.5f;
    // floor of a value no lower than -0.5, without the call
    const std::int32_t x0 = std::int32_t(fx + 1.0f) - 1, y0 = std::int32_t(fy + 1.0f) - 1;
    const float tx = fx - float(x0), ty = fy - float(y0);
    auto texel = [&](std::int32_t x, std::int32_t y) {
        x = x < 0 ? x + image.width : x >= image.width ? x - image.width : x;
        y = y < 0 ? y + image.height : y >= image.height ? y - image.height : y;
        return channels(image.pixels[std::size_t(y) * image.width + std::size_t(x)]);
    };
    const Color a = texel(x0, y0), b = texel(x0 + 1, y0), c = texel(x0, y0 + 1),
                d = texel(x0 + 1, y0 + 1);
    auto mix = [&](float p, float q, float r, float s) {
        return (p + (q - p) * tx) * (1.0f - ty) + (r + (s - r) * tx) * ty;
    };
    return {mix(a.r, b.r, c.r, d.r), mix(a.g, b.g, c.g, d.g), mix(a.b, b.b, c.b, d.b), 1.0f};
}

// Unit vectors in view space, where the camera looks down -z so z points at the viewer: a key light
// from the upper left, a fill from the right, and the half vector between the key and the viewer.
constexpr Vec key_light{-0.4008f, 0.6012f, 0.6913f};
constexpr Vec fill_light{0.6191f, -0.0999f, 0.7789f};
constexpr Vec half_vector{-0.2179f, 0.3269f, 0.9195f};

float lighting(Vec n) noexcept {
    return std::min(1.0f, 0.30f + 0.62f * std::max(0.0f, dot(n, key_light)) +
                              0.30f * std::max(0.0f, dot(n, fill_light)));
}

// What one pixel of the model looks like for a pass: the color modulates a white lit base, and the
// second color tints the phong highlight, the environment reflection or the rim. A null pass is
// the model as it comes, without chams: `surface`, its own texture color, lit.
Color shade(const PlayerPass* pass, Vec n, const Color& surface) noexcept {
    const float lit = lighting(n);
    // Textures are the unlit color of the surface and the game lights it far brighter than the
    // chams' white base (ambient, phong, rim); the friend matched the factor to the game's own
    // render of a model (the SAS portrait in the inventory).
    const float body = 0.75f + 1.50f * lit;
    if (!pass)
        return {saturate(surface.r * body), saturate(surface.g * body), saturate(surface.b * body),
                1.0f};
    const Color c = channels(pass->color), s = channels(pass->secondary);
    const float facing = saturate(n.z), edge = 1.0f - facing;
    const float rim = edge * edge * std::sqrt(edge);
    Color out{c.r * lit, c.g * lit, c.b * lit, c.a};
    switch (pass->material) {
    case 1: // Solid: flat color, no lighting
        out = c;
        break;
    case 2: { // Shaded: a white phong highlight as bright as the shine, the second color a reflection
              // strongest toward the edge (the game's shiny material: $phongboost and $envmaptint)
        const float spec =
            pass->shine * std::pow(saturate(dot(n, half_vector)), 4.0f + (1.0f - s.a) * 60.0f);
        const float reflection = 0.35f + 0.65f * rim;
        out = {out.r + spec + s.r * reflection, out.g + spec + s.g * reflection,
               out.b + spec + s.b * reflection, c.a};
        break;
    }
    case 3: { // Metallic: a blurred room reflected, weaker toward the middle when the alpha says so
        const float environment = 0.35f + 0.65f * (0.5f + 0.5f * n.y);
        const float fresnel = (1.0f - s.a) * rim + s.a;
        out = {c.r * lit * 0.7f + s.r * environment * fresnel * 0.8f,
               c.g * lit * 0.7f + s.g * environment * fresnel * 0.8f,
               c.b * lit * 0.7f + s.b * environment * fresnel * 0.8f, c.a};
        break;
    }
    case 4: { // Glow: the second color along the silhouette, as wide as the rim width says
        const float glow = (pass->glowFill + (1.0f - pass->glowFill) * std::pow(edge, pass->rimWidth)) * 1.4f;
        out = {out.r + s.r * glow, out.g + s.g * glow, out.b + s.b * glow, c.a};
        break;
    }
    case 5: // Bubble: mostly see-through, bright at the edge
        out = {c.r * lit * 0.5f + s.r * rim * 1.5f, c.g * lit * 0.5f + s.g * rim * 1.5f,
               c.b * lit * 0.5f + s.b * rim * 1.5f, c.a * (0.30f + 0.70f * rim)};
        break;
    case 6: // Original: the model's own surfaces, only tinted
        out = {surface.r * body * c.r, surface.g * body * c.g, surface.b * body * c.b, c.a};
        break;
    default:
        break;
    }
    return {saturate(out.r), saturate(out.g), saturate(out.b), saturate(out.a)};
}

// Box blur along rows or columns, in place.
void blur(std::vector<float>& values, std::int32_t width, std::int32_t height, std::int32_t radius,
          bool horizontal) {
    std::vector<float> line(std::size_t(horizontal ? width : height));
    const std::int32_t lines = horizontal ? height : width, length = std::int32_t(line.size());
    const float weight = 1.0f / float(2 * radius + 1);
    for (std::int32_t l = 0; l < lines; ++l) {
        auto at = [&](std::int32_t i) -> float& {
            return horizontal ? values[std::size_t(l) * width + i]
                              : values[std::size_t(i) * width + l];
        };
        float sum = 0.0f;
        for (std::int32_t i = -radius; i <= radius; ++i)
            sum += i >= 0 && i < length ? at(i) : 0.0f;
        for (std::int32_t i = 0; i < length; ++i) {
            line[std::size_t(i)] = sum * weight;
            const std::int32_t leaving = i - radius, entering = i + radius + 1;
            sum += (entering < length ? at(entering) : 0.0f) - (leaving >= 0 ? at(leaving) : 0.0f);
        }
        for (std::int32_t i = 0; i < length; ++i)
            at(i) = line[std::size_t(i)];
    }
}
std::uint32_t pack(float r, float g, float b, float a) noexcept {
    auto byte = [](float v) { return std::uint32_t(std::lround(saturate(v) * 255.0f)); };
    return byte(a) << 24 | byte(r) << 16 | byte(g) << 8 | byte(b);
}

// Where the model landed in the image.
struct Projection {
    float scale = 1.0f, x = 0.0f, y = 0.0f, cosine = 1.0f, sine = 0.0f;
    // A point of the model space as a pixel of the image.
    void project(float mx, float my, float mz, float& px, float& py) const noexcept {
        px = x + (mx * cosine + mz * sine) * scale;
        py = y - my * scale;
    }
};

// Where the model stands in a picture: all its outline depends on.
struct Placement {
    float yaw = 0;
    std::int32_t width = 0, height = 0;
    float top = 0, bottom = 0, center = 0;
    std::int32_t samples = 2; // supersampling per axis, resolved by averaging
    bool operator==(const Placement&) const = default;
};
// What a picture was drawn from. The scene's yaw and wallShare are zeroed: `place` and `wall_row`
// (the first row behind the wall, -1 for no wall) stand for them.
struct Shot {
    Placement place;
    PlayerScene scene;
    std::int32_t wall_row = -1;
    bool operator==(const Shot&) const = default;
};

// The nearest surface at one sample of the picture: which triangle, and where on it.
struct Sample {
    float depth = -1e30f; // toward the viewer; left this far back where the model is not
    float w0 = 0, w1 = 0; // the weights of the triangle's first two corners
    std::uint32_t triangle = 0;
};

// The depth pass of the friend's render: the model scaled so its feet land on row `bottom` and the
// top of its head on row `top`, centered on column `center`, turned by `yaw`. `nearest` receives
// width * samples by height * samples samples. The friend kept the normal and texture coordinates
// per sample; a triangle and two weights are a third less memory, and they are kept between
// pictures, so a new colour does not pay for this pass again at the same sample count (the coarse
// picture while something changes and the full one after it each run it once).
Projection rasterize(const StudioMesh& mesh, const Placement& place, std::vector<Sample>& nearest) {
    Projection projection;
    const float radians = place.yaw * 3.14159265f / 180.0f;
    projection.cosine = std::cos(radians);
    projection.sine = std::sin(radians);
    projection.scale = (place.bottom - place.top) / std::max(1.0f, mesh.maximum[1] - mesh.minimum[1]);
    projection.x = place.center;
    projection.y = place.bottom + mesh.minimum[1] * projection.scale; // the feet land on `bottom`

    const std::int32_t samples = place.samples;
    const std::int32_t w = place.width * samples, h = place.height * samples;
    struct Screen {
        float x, y, z;
    };
    std::vector<Screen> screen(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& v = mesh.vertices[i];
        float px, py;
        projection.project(v.x, v.y, v.z, px, py);
        screen[i] = {px * samples, py * samples, v.z * projection.cosine - v.x * projection.sine};
    }
    nearest.assign(std::size_t(w) * h, Sample{});
    // a damaged file can put a vertex anywhere a float reaches: such a triangle is not drawn
    const auto drawable = [](const Screen& p) noexcept {
        return std::fabs(p.x) < 1e6f && std::fabs(p.y) < 1e6f && std::isfinite(p.z);
    };
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto ia = mesh.indices[i], ib = mesh.indices[i + 1], ic = mesh.indices[i + 2];
        if (ia >= screen.size() || ib >= screen.size() || ic >= screen.size())
            continue;
        const Screen a = screen[ia], b = screen[ib], c = screen[ic];
        if (!drawable(a) || !drawable(b) || !drawable(c))
            continue;
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::fabs(area) < 1e-6f)
            continue;
        const std::int32_t x0 = std::max(0, std::int32_t(std::floor(std::min({a.x, b.x, c.x})))),
                           x1 = std::min(w - 1, std::int32_t(std::ceil(std::max({a.x, b.x, c.x})))),
                           y0 = std::max(0, std::int32_t(std::floor(std::min({a.y, b.y, c.y})))),
                           y1 = std::min(h - 1, std::int32_t(std::ceil(std::max({a.y, b.y, c.y}))));
        const float inverse = 1.0f / area;
        // what one sample to the right adds to the weights, which the friend worked out in full
        // at every sample
        const float step0 = (b.y - c.y) * inverse, step1 = (c.y - a.y) * inverse;
        for (std::int32_t y = y0; y <= y1; ++y) {
            const float px = float(x0) + 0.5f, py = float(y) + 0.5f;
            const float row0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inverse;
            const float row1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inverse;
            for (std::int32_t x = x0; x <= x1; ++x) {
                const float along = float(x - x0);
                const float w0 = row0 + along * step0, w1 = row1 + along * step1;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                    continue;
                const float z = w0 * a.z + w1 * b.z + w2 * c.z;
                auto& slot = nearest[std::size_t(y) * w + x];
                if (z > slot.depth)
                    slot = {z, w0, w1, std::uint32_t(i / 3)};
            }
        }
    }
    return projection;
}

// The friend's software render of a studio model, after the depth pass: one directional light
// pair and the material of the chams worked out per sample from the normal. `pixels` receives
// width * height values, 0xAARRGGBB with straight alpha, transparent where nothing is drawn.
//
// `textures` is the base texture of each material of the mesh, in the order of mesh.materials. A
// surface no chams cover (and the Original material) shows its texture, sampled with the mesh's UVs;
// a material whose texture is missing or empty shows a neutral gray instead.
void shade_picture(const StudioMesh& mesh, std::span<const RgbaImage> textures, const Shot& shot,
                   const Projection& projection, const std::vector<Sample>& nearest,
                   std::vector<std::uint32_t>& pixels) {
    const PlayerScene& scene = shot.scene;
    const std::int32_t width = shot.place.width, height = shot.place.height;
    const std::int32_t samples = shot.place.samples;
    const std::int32_t w = width * samples, h = height * samples;
    pixels.assign(std::size_t(width) * std::size_t(height), 0u);

    // Shade each sample, then average the samples of a pixel (premultiplied, so a translucent edge
    // does not darken) and keep how much of the pixel the model covers for the glow.
    struct Pixel {
        float r = 0, g = 0, b = 0, a = 0, coverage = 0, rim = 0;
    };
    std::vector<Pixel> resolved(std::size_t(width) * height);
    for (std::int32_t y = 0; y < h; ++y) {
        const std::int32_t row = y / samples;
        const bool behind = shot.wall_row >= 0 && row >= shot.wall_row;
        if (behind && !scene.occluded.enabled)
            continue; // the wall hides the model here
        const PlayerPass* pass = behind                  ? &scene.occluded
                                 : scene.visible.enabled ? &scene.visible
                                                         : nullptr;
        for (std::int32_t x = 0; x < w; ++x) {
            const Sample& s = nearest[std::size_t(y) * w + x];
            if (s.depth < -1e29f)
                continue;
            const float w0 = s.w0, w1 = s.w1, w2 = 1.0f - w0 - w1;
            const auto &va = mesh.vertices[mesh.indices[std::size_t(s.triangle) * 3]],
                       &vb = mesh.vertices[mesh.indices[std::size_t(s.triangle) * 3 + 1]],
                       &vc = mesh.vertices[mesh.indices[std::size_t(s.triangle) * 3 + 2]];
            // Only the model without chams, and the Original material, show the game's own texture;
            // without one the surface is a neutral gray (dark, as `shade` brightens it).
            Color base{0.30f, 0.31f, 0.33f, 1.0f};
            if (!pass || pass->material == 6) {
                const std::size_t material = s.triangle < mesh.triangle_materials.size()
                                                 ? mesh.triangle_materials[s.triangle]
                                                 : textures.size();
                if (material < textures.size() && !textures[material].empty())
                    base = sample(textures[material], w0 * va.u + w1 * vb.u + w2 * vc.u,
                                  w0 * va.v + w1 * vb.v + w2 * vc.v);
            }
            const float nx = w0 * va.nx + w1 * vb.nx + w2 * vc.nx,
                        nz = w0 * va.nz + w1 * vb.nz + w2 * vc.nz;
            const Vec normal = normalized({nx * projection.cosine + nz * projection.sine,
                                           w0 * va.ny + w1 * vb.ny + w2 * vc.ny,
                                           nz * projection.cosine - nx * projection.sine});
            const Color c = shade(pass, normal, base);
            const float edge = 1.0f - saturate(normal.z);
            auto& out = resolved[std::size_t(row) * width + x / samples];
            out.r += c.r * c.a;
            out.g += c.g * c.a;
            out.b += c.b * c.a;
            out.a += c.a;
            out.coverage += 1.0f;
            out.rim += edge * edge * std::sqrt(edge);
        }
    }
    const float inverse = 1.0f / float(samples * samples);

    // The glow: silhouette halo and/or 3D surface rim/edge highlight depending on style. The widest
    // halo is two box blurs of GlowMargin(height) / 2, so it ends GlowMargin(height) from the model.
    std::vector<float> halo;
    std::vector<float> tight_halo;
    const std::int32_t style = std::clamp(scene.glowStyle, 0, 4);
    if (scene.glow) {
        if (style == 0 || style == 3 || style == 4) {
            halo.resize(resolved.size());
            for (std::size_t i = 0; i < resolved.size(); ++i)
                halo[i] = resolved[i].coverage * inverse;
            const std::int32_t radius =
                style == 4 ? GlowMargin(height) / 2 : std::max(2, height / 64);
            for (int pass = 0; pass < 2; ++pass) {
                blur(halo, width, height, radius, true);
                blur(halo, width, height, radius, false);
            }
        }
        if (style == 1 || style == 2 || style == 3) {
            tight_halo.resize(resolved.size());
            for (std::size_t i = 0; i < resolved.size(); ++i)
                tight_halo[i] = resolved[i].coverage * inverse;
            const std::int32_t radius = style == 1 ? std::max(1, height / 150)
                                                   : std::max(1, height / 115);
            blur(tight_halo, width, height, radius, true);
            blur(tight_halo, width, height, radius, false);
        }
    }
    const Color glow = channels(scene.glowColor);
    for (std::size_t i = 0; i < resolved.size(); ++i) {
        const auto& p = resolved[i];
        const float model_alpha = p.a * inverse;
        const float coverage = p.coverage * inverse;
        float model_r = 0.0f, model_g = 0.0f, model_b = 0.0f;
        if (p.a > 0.0f) {
            const float sum = 1.0f / p.a;
            model_r = p.r * sum;
            model_g = p.g * sum;
            model_b = p.b * sum;
        }
        float glow_alpha = 0.0f;
        if (scene.glow) {
            if (style == 0) {
                glow_alpha = saturate(halo[i] * 2.4f) * glow.a;
            } else if (style == 1) {
                // Rim Glow 3D: fresnel rim lighting over the 3D surface plus a subtle tight edge.
                if (p.coverage > 0.0f) {
                    const float rim = p.rim / p.coverage;
                    const float rim_blend = saturate(rim * 1.65f + 0.10f) * glow.a;
                    model_r = saturate(model_r + glow.r * rim_blend * 1.25f);
                    model_g = saturate(model_g + glow.g * rim_blend * 1.25f);
                    model_b = saturate(model_b + glow.b * rim_blend * 1.25f);
                }
                glow_alpha = saturate(tight_halo[i] * 1.35f) * glow.a * 0.45f;
            } else if (style == 2 || style == 3) {
                // Edge Highlight / Pulse: crisp silhouette outline; pulse adds a boosted outer halo.
                const float boost = style == 3 ? 1.35f : 1.0f;
                const float outer = saturate(tight_halo[i] * 3.2f * boost);
                const float inner = coverage > 0.0f
                                        ? saturate((1.0f - tight_halo[i]) * 2.5f * boost) * glow.a
                                        : 0.0f;
                if (inner > 0.0f) {
                    model_r = saturate(model_r * (1.0f - inner * 0.55f) + glow.r * inner * 1.15f);
                    model_g = saturate(model_g * (1.0f - inner * 0.55f) + glow.g * inner * 1.15f);
                    model_b = saturate(model_b * (1.0f - inner * 0.55f) + glow.b * inner * 1.15f);
                }
                const float pulse_halo = style == 3 ? saturate(halo[i] * 2.1f) * 0.65f : 0.0f;
                glow_alpha = saturate(std::max(outer, pulse_halo)) * glow.a;
            } else {
                // Full bloom: translucent glow fill across the entire silhouette + wide outer halo.
                if (coverage > 0.0f) {
                    const float fill = glow.a * 0.65f;
                    model_r = saturate(model_r * (1.0f - fill) + glow.r * fill);
                    model_g = saturate(model_g * (1.0f - fill) + glow.g * fill);
                    model_b = saturate(model_b * (1.0f - fill) + glow.b * fill);
                }
                glow_alpha = saturate(halo[i] * 2.8f) * glow.a;
            }
        }
        const float alpha = model_alpha + glow_alpha * (1.0f - model_alpha);
        if (alpha <= 0.0f)
            continue;
        const float model_weight = model_alpha, glow_weight = glow_alpha * (1.0f - model_alpha);
        const float r = (model_r * model_weight + glow.r * glow_weight) / alpha,
                    g = (model_g * model_weight + glow.g * glow_weight) / alpha,
                    b = (model_b * model_weight + glow.b * glow_weight) / alpha;
        pixels[i] = pack(r, g, b, alpha);
    }
}

// The whole file at a game path taken from a model or material (any case, either slash); empty
// when there is none.
std::vector<unsigned char> game_file(const ReadFile& read, std::string path) {
    for (char& c : path)
        c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    std::vector<unsigned char> bytes;
    // a name read from a file must not lead out of the game's folders
    if (path.find("..") != std::string::npos || path.find(':') != std::string::npos ||
        !read(path, bytes))
        bytes.clear();
    return bytes;
}

// The base texture of a material the model names, looked for in the model's material folders;
// left empty when the material, its texture or a decodable picture is missing.
void load_texture(const ReadFile& read, const StudioMesh& mesh, const std::string& material,
                  RgbaImage& out) {
    std::string texture;
    const auto found = [&](const std::string& vmt_path) {
        texture = extract_vmt_basetexture(game_file(read, vmt_path));
        return !texture.empty();
    };
    bool any = false;
    for (std::size_t i = 0; i < mesh.material_dirs.size() && !any; ++i) {
        std::string dir = mesh.material_dirs[i];
        for (char& c : dir)
            if (c == '\\')
                c = '/';
        while (!dir.empty() && dir.front() == '/')
            dir.erase(dir.begin());
        if (!dir.empty() && dir.back() != '/')
            dir.push_back('/');
        any = found("materials/" + dir + material + ".vmt");
    }
    if (!any && !found("materials/" + material + ".vmt"))
        return;
    const auto vtf = game_file(read, "materials/" + texture + ".vtf");
    if (vtf.empty() || !decode_vtf(vtf, out, 512))
        out = {};
}
} // namespace

struct PlayerModel::State {
    std::string model; // the one in `mesh`, or the one that failed
    bool failed = false;
    StudioMesh mesh;
    std::vector<RgbaImage> textures; // one per material of the mesh
    std::size_t decoded = 0;         // how many of them were looked for so far
    std::vector<std::array<std::int32_t, 2>> bones;
    bool placed = false; // `nearest` is the model at `place`, projected by `projection`
    Placement place;
    Projection projection;
    std::vector<Sample> nearest; // 64 bytes a pixel of the picture
    bool drawn = false; // `shot` is what Pixels() shows, of this model
    Shot shot;
    int still = 0; // calls since a coarse picture's scene last changed
    std::vector<std::uint32_t> frame; // drawn here, then swapped in, so a failed draw leaves the picture whole
};

PlayerModel::PlayerModel() noexcept = default;
PlayerModel::~PlayerModel() = default;

bool PlayerModel::Update(const ReadFile& read, const std::string& model, const PlayerScene& scene,
                         int width, int height, float top, float bottom, float center) {
    constexpr float FARTHEST = 16384.0f; // a placement past this is a mistake, and would overflow the pixel math
    ready_ = false;
    failed_ = false;
    if (!read || width < 1 || height < 1 || width > MAX_PLAYER_SIZE || height > MAX_PLAYER_SIZE ||
        !(std::fabs(top) <= FARTHEST && std::fabs(bottom) <= FARTHEST &&
          std::fabs(center) <= FARTHEST && bottom - top >= 1.0f)) // a NaN fails these too
        return false;
    try {
        if (!state_)
            state_ = std::make_unique<State>();
        auto& s = *state_;
        if (s.model != model) {
            // The previous picture stays up while this model takes one step per call.
            s = State{};
            s.model = model;
            const auto mdl = game_file(read, model + ".mdl"), vvd = game_file(read, model + ".vvd"),
                       vtx = game_file(read, model + ".dx90.vtx");
            s.failed = mdl.empty() || vvd.empty() || vtx.empty() ||
                       !parse_studio_model(mdl, vvd, vtx, s.mesh);
            if (!s.failed) {
                s.textures.resize(s.mesh.materials.size());
                s.bones = studio_skeleton(s.mesh);
            }
            failed_ = s.failed;
            return false;
        }
        if (s.failed) {
            failed_ = true;
            return false;
        }
        if (s.decoded < s.textures.size()) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
            do {
                load_texture(read, s.mesh, s.mesh.materials[s.decoded], s.textures[s.decoded]);
                ++s.decoded;
            } while (s.decoded < s.textures.size() && std::chrono::steady_clock::now() < deadline);
            return false;
        }

        Shot shot{{std::isfinite(scene.yaw) ? std::fmod(scene.yaw, 360.0f) : 0.0f, width, height,
                   top, bottom, center},
                  scene};
        shot.scene.yaw = shot.scene.wallShare = 0.0f;
        shot.scene.held = false;
        if (scene.wallShare >= 0.0f) // false for a NaN
            shot.wall_row = std::clamp(
                std::int32_t(std::lround(top + std::min(scene.wallShare, 1.0f) * (bottom - top))), 0,
                height);
        ready_ = true;
        if (s.drawn && s.shot == shot)
            return false;
        // A scene that keeps changing (a colour or the turn dragged) is drawn at one sample a
        // pixel, a quarter of the work, so it keeps up with the mouse; the full picture follows
        // once it has held still for a few calls.
        if (s.drawn) {
            constexpr int SETTLED_CALLS = 6;
            Shot coarse = shot;
            coarse.place.samples = 1;
            if (!(s.shot == coarse)) {
                shot = coarse;
                s.still = 0;
            } else if (scene.held) { // a slow drag holds still between mouse steps: no full picture mid-drag
                s.still = 0;
                return false;
            } else if (++s.still < SETTLED_CALLS)
                return false;
        }
        if (!s.placed || !(s.place == shot.place)) {
            s.placed = false;
            s.projection = rasterize(s.mesh, shot.place, s.nearest);
            s.place = shot.place;
            s.placed = true;
        }
        const Projection& projection = s.projection;
        shade_picture(s.mesh, s.textures, shot, projection, s.nearest, s.frame);

        std::vector<PlayerLine> skeleton(s.bones.size());
        for (std::size_t i = 0; i < s.bones.size(); ++i) {
            const auto &a = s.mesh.bones[std::size_t(s.bones[i][0])],
                       &b = s.mesh.bones[std::size_t(s.bones[i][1])];
            projection.project(a.x, a.y, a.z, skeleton[i].x0, skeleton[i].y0);
            projection.project(b.x, b.y, b.z, skeleton[i].x1, skeleton[i].y1);
        }
        float left = 3e38f, right = -3e38f, high = 3e38f, low = -3e38f;
        for (const auto& v : s.mesh.vertices) {
            float x, y;
            projection.project(v.x, v.y, v.z, x, y);
            left = std::min(left, x);
            right = std::max(right, x);
            high = std::min(high, y);
            low = std::max(low, y);
        }
        pixels_.swap(s.frame);
        skeleton_.swap(skeleton);
        width_ = width;
        height_ = height;
        left_ = left;
        right_ = right;
        top_ = high;
        bottom_ = low;
        s.shot = shot;
        s.drawn = true;
        return true;
    } catch (...) { // out of memory: this model stays failed until another one was asked for
        if (state_ && state_->model == model)
            state_->failed = true;
        ready_ = false;
        failed_ = true;
        return false;
    }
}
} // namespace weaponview
