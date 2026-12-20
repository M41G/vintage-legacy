// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there):
// the engine-independent half of its weapon preview widget (model tables, orientation, software
// renderer, model loading and incremental painting). Pure file parsing and pixel math.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "weapon_model.hpp"
#include "studio_model.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <string>
#include <string_view>

namespace weaponview {
namespace {
struct FallbackModelPath {
    std::int32_t definition;
    const char* path;
};
constexpr FallbackModelPath fallback_models[] = {
    {1, "models/weapons/w_pist_deagle_dropped"},
    {2, "models/weapons/w_pist_elite_dropped"},
    {3, "models/weapons/w_pist_fiveseven_dropped"},
    {4, "models/weapons/w_pist_glock18_dropped"},
    {7, "models/weapons/w_rif_ak47_dropped"},
    {8, "models/weapons/w_rif_aug_dropped"},
    {9, "models/weapons/w_snip_awp_dropped"},
    {10, "models/weapons/w_rif_famas_dropped"},
    {11, "models/weapons/w_snip_g3sg1_dropped"},
    {13, "models/weapons/w_rif_galilar_dropped"},
    {14, "models/weapons/w_mach_m249_dropped"},
    {16, "models/weapons/w_rif_m4a1_dropped"},
    {17, "models/weapons/w_smg_mac10_dropped"},
    {19, "models/weapons/w_smg_p90_dropped"},
    {23, "models/weapons/w_smg_mp5sd_dropped"},
    {24, "models/weapons/w_smg_ump45_dropped"},
    {25, "models/weapons/w_shot_xm1014_dropped"},
    {26, "models/weapons/w_smg_bizon_dropped"},
    {27, "models/weapons/w_shot_mag7_dropped"},
    {28, "models/weapons/w_mach_negev_dropped"},
    {29, "models/weapons/w_shot_sawedoff_dropped"},
    {30, "models/weapons/w_pist_tec9_dropped"},
    {31, "models/weapons/w_eq_taser"},
    {32, "models/weapons/w_pist_hkp2000_dropped"},
    {33, "models/weapons/w_smg_mp7_dropped"},
    {34, "models/weapons/w_smg_mp9_dropped"},
    {35, "models/weapons/w_shot_nova_dropped"},
    {36, "models/weapons/w_pist_p250_dropped"},
    {38, "models/weapons/w_snip_scar20_dropped"},
    {39, "models/weapons/w_rif_sg556_dropped"},
    {40, "models/weapons/w_snip_ssg08_dropped"},
    {42, "models/weapons/w_knife_default_ct_dropped"},
    {59, "models/weapons/w_knife_default_t_dropped"},
    {60, "models/weapons/w_rif_m4a1_s_dropped"},
    {61, "models/weapons/w_pist_223_dropped"},
    {63, "models/weapons/w_pist_cz_75_dropped"},
    {64, "models/weapons/w_pist_revolver_dropped"},
    {500, "models/weapons/w_knife_bayonet_dropped"},
    {503, "models/weapons/w_knife_css_dropped"},
    {505, "models/weapons/w_knife_flip_dropped"},
    {506, "models/weapons/w_knife_gut_dropped"},
    {507, "models/weapons/w_knife_karam_dropped"},
    {508, "models/weapons/w_knife_m9_bay_dropped"},
    {509, "models/weapons/w_knife_tactical_dropped"},
    {512, "models/weapons/w_knife_falchion_advanced_dropped"},
    {514, "models/weapons/w_knife_survival_bowie_dropped"},
    {515, "models/weapons/w_knife_butterfly_dropped"},
    {516, "models/weapons/w_knife_push_dropped"},
    {517, "models/weapons/w_knife_cord_dropped"},
    {518, "models/weapons/w_knife_canis_dropped"},
    {519, "models/weapons/w_knife_ursus_dropped"},
    {520, "models/weapons/w_knife_gypsy_jackknife_dropped"},
    {521, "models/weapons/w_knife_outdoor_dropped"},
    {522, "models/weapons/w_knife_stiletto_dropped"},
    {523, "models/weapons/w_knife_widowmaker_dropped"},
    {525, "models/weapons/w_knife_skeleton_dropped"},
    {5027, "models/weapons/w_models/arms/w_glove_bloodhound"},
    {5030, "models/weapons/w_models/arms/w_glove_sporty"},
    {5031, "models/weapons/w_models/arms/w_glove_slick"},
    {5032, "models/weapons/w_models/arms/w_glove_handwrap_leathery"},
    {5033, "models/weapons/w_models/arms/w_glove_motorcycle"},
    {5034, "models/weapons/w_models/arms/w_glove_specialist"},
    {5035, "models/weapons/w_models/arms/w_glove_bloodhound_hydra"},
};

// 5028 and 5029, the game's own gloves, have no model here and keep their 2D picture.
bool is_glove(std::int32_t definition) noexcept {
    return definition >= 5027 && definition <= 5035;
}

// Canonical materials/models/weapons/customization/<name>/<name>_masks.vtf folder per item def.
const char* weapon_customization_name(std::int32_t definition) noexcept {
    switch (definition) {
    case 1:
        return "pist_deagle";
    case 2:
        return "pist_elite";
    case 3:
        return "pist_fiveseven";
    case 4:
        return "pist_glock18";
    case 7:
        return "rif_ak47";
    case 8:
        return "rif_aug";
    case 9:
        return "snip_awp";
    case 10:
        return "rif_famas";
    case 11:
        return "snip_g3sg1";
    case 13:
        return "rif_galilar";
    case 14:
        return "mach_m249para";
    case 16:
        return "rif_m4a1";
    case 17:
        return "smg_mac10";
    case 19:
        return "smg_p90";
    case 23:
        return "smg_mp5sd";
    case 24:
        return "smg_ump45";
    case 25:
        return "shot_xm1014";
    case 26:
        return "smg_bizon";
    case 27:
        return "shot_mag7";
    case 28:
        return "mach_negev";
    case 29:
        return "shot_sawedoff";
    case 30:
        return "pist_tec9";
    case 32:
        return "pist_hkp2000";
    case 33:
        return "smg_mp7";
    case 34:
        return "smg_mp9";
    case 35:
        return "shot_nova";
    case 36:
        return "pist_p250";
    case 38:
        return "snip_scar20";
    case 39:
        return "rif_sg556";
    case 40:
        return "snip_ssg08";
    case 42:
        return "knife_ct";
    case 59:
        return "knife_t";
    case 60:
        return "rif_m4a1_s";
    case 61:
        return "pist_223";
    case 63:
        return "pist_cz_75";
    case 64:
        return "pist_revolver";
    case 500:
        return "knife_bayonet";
    case 503:
        return "knife_css";
    case 505:
        return "knife_flip";
    case 506:
        return "knife_gut";
    case 507:
        return "knife_karam";
    case 508:
        return "knife_m9_bay";
    case 509:
        return "knife_tactical";
    case 512:
        return "knife_falchion_advanced";
    case 514:
        return "knife_survival_bowie";
    case 515:
        return "knife_butterfly";
    case 516:
        return "knife_push";
    case 517:
        return "knife_cord";
    case 518:
        return "knife_canis";
    case 519:
        return "knife_ursus";
    case 520:
        return "knife_gypsy_jack";
    case 521:
        return "knife_outdoor";
    case 522:
        return "knife_stiletto";
    case 523:
        return "knife_widowmaker";
    case 525:
        return "knife_skeleton";
    default:
        return nullptr;
    }
}

std::string lower_copy(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool is_overlay_or_sticker_material(std::string_view name) {
    const auto low = lower_copy(name);
    return low.find("sticker") != std::string::npos || low.find("decal") != std::string::npos ||
           low.find("stattrak") != std::string::npos || low.find("uid") != std::string::npos ||
           low.find("digit") != std::string::npos || low.find("muzzle") != std::string::npos;
}

bool is_unpainted_accessory_material(std::string_view name) {
    const auto low = lower_copy(name);
    return low.find("scope") != std::string::npos || low.find("lens") != std::string::npos ||
           low.find("glass") != std::string::npos || low.find("sight") != std::string::npos ||
           low.find("optic") != std::string::npos || low.find("shell") != std::string::npos ||
           low.find("bullet") != std::string::npos || low.find("ammo") != std::string::npos ||
           low.find("holster") != std::string::npos || low.find("strap") != std::string::npos ||
           low.find("sling") != std::string::npos;
}

struct Vec3 {
    float x, y, z;
};
float dot3(Vec3 a, Vec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 norm3(Vec3 v) noexcept {
    const float len = std::sqrt(dot3(v, v));
    return len > 1e-6f ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0.0f, 0.0f, 1.0f};
}
float clamp01(float v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

// A glove's world model holds both hands about 38 units apart; one (x < 0) fills the preview. Split by position,
// not material: some models put triangles of both hands in one material. Unused vertices go too, as
// orient_weapon_mesh frames the model by all of them.
void keep_one_hand(StudioMesh& mesh) {
    std::vector<std::uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::vector<StudioMesh::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint16_t> materials;
    for (std::size_t t = 0; t < mesh.triangle_materials.size(); ++t) {
        const std::uint32_t* tri = &mesh.indices[t * 3];
        if (mesh.vertices[tri[0]].x >= 0.0f || mesh.vertices[tri[1]].x >= 0.0f || mesh.vertices[tri[2]].x >= 0.0f)
            continue;
        for (int k = 0; k < 3; ++k) {
            auto& slot = remap[tri[k]];
            if (slot == UINT32_MAX) {
                slot = std::uint32_t(vertices.size());
                vertices.push_back(mesh.vertices[tri[k]]);
            }
            indices.push_back(slot);
        }
        materials.push_back(mesh.triangle_materials[t]);
    }
    mesh.vertices = std::move(vertices);
    mesh.indices = std::move(indices);
    mesh.triangle_materials = std::move(materials);
    mesh.minimum = {1e30f, 1e30f, 1e30f};
    mesh.maximum = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : mesh.vertices) {
        const float p[3] = {v.x, v.y, v.z};
        for (int a = 0; a < 3; ++a) {
            mesh.minimum[a] = std::min(mesh.minimum[a], p[a]);
            mesh.maximum[a] = std::max(mesh.maximum[a], p[a]);
        }
    }
}

// Normalizes a weapon mesh into preview space: centered at origin, unit half-extent,
// longest axis along X, height along Y, thinnest axis along Z so side profile faces camera.
void orient_weapon_mesh(StudioMesh& mesh) {
    if (mesh.vertices.empty())
        return;
    const float cx = 0.5f * (mesh.minimum[0] + mesh.maximum[0]);
    const float cy = 0.5f * (mesh.minimum[1] + mesh.maximum[1]);
    const float cz = 0.5f * (mesh.minimum[2] + mesh.maximum[2]);
    const float ex = std::max(1e-4f, mesh.maximum[0] - mesh.minimum[0]);
    const float ey = std::max(1e-4f, mesh.maximum[1] - mesh.minimum[1]);
    const float ez = std::max(1e-4f, mesh.maximum[2] - mesh.minimum[2]);

    // Determine permutation so thinnest axis -> Z (depth), longest -> X (width), middle -> Y (height).
    int ax_x = 0, ax_y = 1, ax_z = 2;
    float sign_x = 1.0f, sign_y = 1.0f, sign_z = 1.0f;
    if (ey <= ex && ey <= ez) {
        // Source Z-up convention: Y is thickness, X/Z form side profile.
        if (ex >= ez) {
            ax_x = 0;
            ax_y = 2;
            ax_z = 1;
            sign_z = -1.0f;
        } else {
            ax_x = 2;
            ax_y = 0;
            ax_z = 1;
        }
    } else if (ex <= ey && ex <= ez) {
        // Maya Y-up with barrel along Z: X is thickness.
        if (ez >= ey) {
            ax_x = 2;
            ax_y = 1;
            ax_z = 0;
            sign_z = -1.0f;
        } else {
            ax_x = 1;
            ax_y = 2;
            ax_z = 0;
        }
    } else {
        // Maya Y-up with barrel along X: Z is thickness.
        if (ex >= ey) {
            ax_x = 0;
            ax_y = 1;
            ax_z = 2;
        } else {
            ax_x = 1;
            ax_y = 0;
            ax_z = 2;
            sign_z = -1.0f;
        }
    }

    float max_radius = 1e-4f;
    for (auto& v : mesh.vertices) {
        const float p[3] = {v.x - cx, v.y - cy, v.z - cz};
        const float n[3] = {v.nx, v.ny, v.nz};
        v.x = p[ax_x] * sign_x;
        v.y = p[ax_y] * sign_y;
        v.z = p[ax_z] * sign_z;
        v.nx = n[ax_x] * sign_x;
        v.ny = n[ax_y] * sign_y;
        v.nz = n[ax_z] * sign_z;
        max_radius = std::max(max_radius, std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
    }
    const float inv_r = 1.0f / max_radius;
    mesh.minimum = {1e30f, 1e30f, 1e30f};
    mesh.maximum = {-1e30f, -1e30f, -1e30f};
    for (auto& v : mesh.vertices) {
        v.x *= inv_r;
        v.y *= inv_r;
        v.z *= inv_r;
        mesh.minimum[0] = std::min(mesh.minimum[0], v.x);
        mesh.minimum[1] = std::min(mesh.minimum[1], v.y);
        mesh.minimum[2] = std::min(mesh.minimum[2], v.z);
        mesh.maximum[0] = std::max(mesh.maximum[0], v.x);
        mesh.maximum[1] = std::max(mesh.maximum[1], v.y);
        mesh.maximum[2] = std::max(mesh.maximum[2], v.z);
    }
}

struct WeaponCameraKey {
    float yaw = 0, pitch = 0, zoom = 1, pan_x = 0, pan_y = 0;
    std::int32_t width = 0, height = 0;
    std::int32_t supersample = 1;
    std::int32_t paintkit = 0;
    bool paint_enabled = false;
    std::int32_t quality = 100;
    std::int32_t seed = 0;
    bool operator==(const WeaponCameraKey&) const = default;
};

struct MaterialTexture {
    RgbaImage base;
    RgbaImage mask;
    RgbaImage pos;
    RgbaImage surface;
    RgbaImage ao; // only its alpha is used: where no paint goes
    RgbaImage composited;
    float obj_scale = 1.0f;
    float uv_scale = 1.0f;
    bool skip = false;
    bool paintable = true;
};

void sample_tex_bilinear(const RgbaImage& img, float u, float v, float out_rgb[3]) noexcept {
    if (!std::isfinite(u + v))
        u = v = 0.0f;
    u -= std::floor(u);
    v -= std::floor(v);
    const float fx = u * float(img.width) - 0.5f;
    const float fy = v * float(img.height) - 0.5f;
    const auto x0 = std::int32_t(std::floor(fx));
    const auto y0 = std::int32_t(std::floor(fy));
    const float tx = fx - float(x0);
    const float ty = fy - float(y0);
    const auto wrap = [](std::int32_t i, std::int32_t n) noexcept {
        const auto m = i % n;
        return m < 0 ? m + n : m;
    };
    const auto wx0 = wrap(x0, img.width), wx1 = wrap(x0 + 1, img.width);
    const auto wy0 = wrap(y0, img.height), wy1 = wrap(y0 + 1, img.height);
    const std::uint32_t c00 = img.pixels[std::size_t(wy0) * img.width + wx0];
    const std::uint32_t c10 = img.pixels[std::size_t(wy0) * img.width + wx1];
    const std::uint32_t c01 = img.pixels[std::size_t(wy1) * img.width + wx0];
    const std::uint32_t c11 = img.pixels[std::size_t(wy1) * img.width + wx1];
    constexpr float inv255 = 1.0f / 255.0f;
    for (int ch = 0; ch < 3; ++ch) {
        const int shift = ch * 8;
        const float v00 = float((c00 >> shift) & 255u);
        const float v10 = float((c10 >> shift) & 255u);
        const float v01 = float((c01 >> shift) & 255u);
        const float v11 = float((c11 >> shift) & 255u);
        const float top = v00 + (v10 - v00) * tx;
        const float bot = v01 + (v11 - v01) * tx;
        out_rgb[ch] = (top + (bot - top) * ty) * inv255;
    }
}

void render_weapon_3d(const StudioMesh& mesh, const std::vector<MaterialTexture>& textures,
                      bool use_composited, float specular_boost, float shininess,
                      bool metallic_spec, float metal_tint, const WeaponCameraKey& cam,
                      std::vector<std::uint32_t>& out_bgra) {
    const std::int32_t w = cam.width, h = cam.height;
    out_bgra.assign(std::size_t(w) * std::size_t(h), 0u);
    if (w <= 0 || h <= 0 || mesh.vertices.empty() || mesh.indices.size() < 3)
        return;

    const std::int32_t ss = cam.supersample >= 2 ? 2 : 1;
    const std::int32_t rw = w * ss, rh = h * ss;
    const float ry = cam.yaw * 0.0174532925f;
    const float rp = cam.pitch * 0.0174532925f;
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cp = std::cos(rp), sp = std::sin(rp);

    // Camera distance & perspective focal length.
    const float cam_dist = 2.85f / std::clamp(cam.zoom, 0.4f, 3.5f);
    const float fov_scale = float(std::min(rw, rh)) * 1.48f;
    const float half_w = float(rw) * 0.5f + cam.pan_x * float(ss);
    const float half_h = float(rh) * 0.5f + cam.pan_y * float(ss);

    struct ProjVert {
        float sx, sy, inv_z, z_view;
        float u_over_z, v_over_z;
        Vec3 n;
        bool valid;
    };
    std::vector<ProjVert> verts(mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& v = mesh.vertices[i];
        // Rotate yaw around Y, then pitch around X.
        const float x1 = v.x * cy + v.z * sy;
        const float y1 = v.y;
        const float z1 = -v.x * sy + v.z * cy;
        const float x2 = x1;
        const float y2 = y1 * cp - z1 * sp;
        const float z2 = y1 * sp + z1 * cp;

        const float nx1 = v.nx * cy + v.nz * sy;
        const float ny1 = v.ny;
        const float nz1 = -v.nx * sy + v.nz * cy;
        const float nx2 = nx1;
        const float ny2 = ny1 * cp - nz1 * sp;
        const float nz2 = ny1 * sp + nz1 * cp;

        const float depth_z = cam_dist - z2;
        if (depth_z <= 0.15f) {
            verts[i].valid = false;
            continue;
        }
        const float inv_z = 1.0f / depth_z;
        verts[i] = {half_w + x2 * fov_scale * inv_z,
                    half_h - y2 * fov_scale * inv_z,
                    inv_z,
                    depth_z,
                    v.u * inv_z,
                    v.v * inv_z,
                    {nx2, ny2, nz2},
                    true};
    }

    struct Sample {
        float depth = 1e30f;
        float u = 0, v = 0;
        Vec3 n{};
        std::uint16_t mat = 0;
        bool hit = false;
    };
    std::vector<Sample> buf(std::size_t(rw) * std::size_t(rh));

    const std::size_t tri_count = mesh.indices.size() / 3;
    for (std::size_t t = 0; t < tri_count; ++t) {
        const std::uint16_t mat_id =
            t < mesh.triangle_materials.size() ? mesh.triangle_materials[t] : 0;
        if (mat_id < textures.size() && textures[mat_id].skip)
            continue;
        const auto ia = mesh.indices[t * 3], ib = mesh.indices[t * 3 + 1],
                   ic = mesh.indices[t * 3 + 2];
        if (ia >= verts.size() || ib >= verts.size() || ic >= verts.size())
            continue;
        const auto &a = verts[ia], &b = verts[ib], &c = verts[ic];
        if (!a.valid || !b.valid || !c.valid)
            continue;
        const float area = (b.sx - a.sx) * (c.sy - a.sy) - (b.sy - a.sy) * (c.sx - a.sx);
        if (std::fabs(area) < 1e-4f)
            continue;
        const std::int32_t x0 = std::max(0, std::int32_t(std::floor(std::min({a.sx, b.sx, c.sx})))),
                           x1 = std::min(rw - 1,
                                         std::int32_t(std::ceil(std::max({a.sx, b.sx, c.sx})))),
                           y0 = std::max(0, std::int32_t(std::floor(std::min({a.sy, b.sy, c.sy})))),
                           y1 = std::min(rh - 1,
                                         std::int32_t(std::ceil(std::max({a.sy, b.sy, c.sy}))));
        if (x0 > x1 || y0 > y1)
            continue;
        const float inv_area = 1.0f / area;
        for (std::int32_t y = y0; y <= y1; ++y) {
            const float py = float(y) + 0.5f;
            for (std::int32_t x = x0; x <= x1; ++x) {
                const float px = float(x) + 0.5f;
                const float w0 = ((b.sx - px) * (c.sy - py) - (b.sy - py) * (c.sx - px)) * inv_area;
                const float w1 = ((c.sx - px) * (a.sy - py) - (c.sy - py) * (a.sx - px)) * inv_area;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                    continue;
                const float inv_z = w0 * a.inv_z + w1 * b.inv_z + w2 * c.inv_z;
                if (inv_z <= 0.0f)
                    continue;
                const float z = 1.0f / inv_z;
                auto& dst = buf[std::size_t(y) * std::size_t(rw) + std::size_t(x)];
                if (z >= dst.depth)
                    continue;
                dst.depth = z;
                dst.u = (w0 * a.u_over_z + w1 * b.u_over_z + w2 * c.u_over_z) * z;
                dst.v = (w0 * a.v_over_z + w1 * b.v_over_z + w2 * c.v_over_z) * z;
                dst.n = {w0 * a.n.x + w1 * b.n.x + w2 * c.n.x, w0 * a.n.y + w1 * b.n.y + w2 * c.n.y,
                         w0 * a.n.z + w1 * b.n.z + w2 * c.n.z};
                dst.mat = mat_id;
                dst.hit = true;
            }
        }
    }

    constexpr float EXPOSURE = 1.30f, LIFT_GAMMA = 0.78f; // brightness, then a curve that opens the shadows
    // Studio 3-point lighting: warm key from upper-left, soft cool fill from right, subtle rim.
    const Vec3 key_dir = norm3({-0.42f, 0.68f, 0.60f});
    const Vec3 fill_dir = norm3({0.72f, -0.12f, 0.68f});
    const Vec3 rim_dir = norm3({0.10f, 0.55f, -0.82f});
    const Vec3 half_vec = norm3({key_dir.x, key_dir.y, key_dir.z + 1.0f});

    const float inv_ss2 = 1.0f / float(ss * ss);
    const auto lift = [](float lit) { return std::pow(clamp01(lit * EXPOSURE), LIFT_GAMMA); };
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            float acc_r = 0.0f, acc_g = 0.0f, acc_b = 0.0f, acc_a = 0.0f;
            for (std::int32_t sy_i = 0; sy_i < ss; ++sy_i) {
                for (std::int32_t sx_i = 0; sx_i < ss; ++sx_i) {
                    const auto& s = buf[std::size_t(y * ss + sy_i) * std::size_t(rw) +
                                        std::size_t(x * ss + sx_i)];
                    if (!s.hit)
                        continue;
                    Vec3 n = norm3(s.n);
                    if (n.z < 0.0f)
                        n = {-n.x, -n.y, -n.z};
                    float albedo[3]{0.26f, 0.27f, 0.30f};
                    if (s.mat < textures.size()) {
                        const auto& mt = textures[s.mat];
                        const RgbaImage* tex =
                            (use_composited && mt.paintable && !mt.composited.empty())
                                ? &mt.composited
                                : (!mt.base.empty() ? &mt.base : nullptr);
                        if (tex)
                            sample_tex_bilinear(*tex, s.u, s.v, albedo);
                    }
                    const float ndl_key = std::max(0.0f, dot3(n, key_dir));
                    const float ndl_fill = std::max(0.0f, dot3(n, fill_dir));
                    const float ndl_rim = std::max(0.0f, dot3(n, rim_dir));
                    const float rim_edge = std::pow(1.0f - clamp01(n.z), 2.5f);
                    const float spec =
                        std::pow(std::max(0.0f, dot3(n, half_vec)), shininess) * specular_boost;
                    const float diff = 0.50f + 0.80f * ndl_key + 0.38f * ndl_fill;
                    const float rim = (0.14f + 0.22f * ndl_rim) * rim_edge;
                    // Metal paints (anodized, patina): the game tints the reflections by the albedo
                    // (phongalbedoboost), so a dark red or teal reflects a vivid red or teal.
                    const float sr = metallic_spec ? spec * clamp01(albedo[0] * metal_tint) : spec;
                    const float sg = metallic_spec ? spec * clamp01(albedo[1] * metal_tint) : spec;
                    const float sb = metallic_spec ? spec * clamp01(albedo[2] * metal_tint) : spec;
                    // Lifted for the menu's dark background: the game's own reflections, which this has
                    // none of, are what keep dark metal from sinking into it there.
                    acc_r += lift(albedo[0] * diff + sr + rim * 0.85f);
                    acc_g += lift(albedo[1] * diff + sg + rim * 0.90f);
                    acc_b += lift(albedo[2] * diff + sb + rim * 1.00f);
                    acc_a += 1.0f;
                }
            }
            if (acc_a <= 0.0f)
                continue;
            const float alpha = acc_a * inv_ss2;
            const float inv_a = 1.0f / acc_a;
            const auto b8 = [](float val) noexcept {
                return std::uint32_t(std::clamp(int(std::lround(clamp01(val) * 255.0f)), 0, 255));
            };
            // Upload format is D3DFMT_A8R8G8B8 (0xAARRGGBB).
            out_bgra[std::size_t(y) * std::size_t(w) + std::size_t(x)] =
                (b8(alpha) << 24) | (b8(acc_r * inv_a) << 16) | (b8(acc_g * inv_a) << 8) |
                b8(acc_b * inv_a);
        }
    }
}

// What a finish is made from; `quality` is the friend's 0..100 scale, 100 the least worn.
struct Paint {
    std::int32_t paintkit = 0;
    bool paint_enabled = false;
    std::int32_t quality = 100;
    std::int32_t seed = 0;
};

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

} // namespace

struct WeaponModel::Model3D {
    std::int32_t loaded_definition = -1;
    bool failed = false;
    StudioMesh mesh;
    std::vector<MaterialTexture> materials;
    std::int32_t baked_paintkit = -1;
    std::int32_t baked_quality = -1;
    std::int32_t baked_seed = -1;
    bool baked_enabled = false;
    float specular_boost = 0.28f;
    float shininess = 24.0f;
    bool metallic_spec = false;
    float metal_tint = 1.0f; // gain of the albedo that tints a metal paint's reflections
    bool glove = false;
    bool bare_glove = false; // a glove with no glove finish: its own material is black, so it shows its 2D picture

    // A finish costs 20-45 ms to composite, so update_paint does it a couple of milliseconds at a
    // time; this is where the job stands between two frames.
    bool painting = false;
    PaintKitInfo job_kit_storage{};
    const PaintKitInfo* job_kit = nullptr;
    RgbaImage job_pattern;
    bool job_has_pattern = false, job_painted_first = false;
    std::size_t job_material = 0;
    std::int32_t job_row = 0;
    GloveKit job_glove; // a glove's materials share one UV sheet: painted once, then given to each
    RgbaImage job_sheet;

    // True when it read the files and decoded the textures this call (about 10 ms), false when the
    // model was already loaded.
    bool load_definition(const ReadFile& read, std::int32_t definition) {
        if (loaded_definition == definition)
            return false;
        loaded_definition = definition;
        failed = false;
        mesh = {};
        materials.clear();
        baked_paintkit = -1;
        baked_quality = -1;
        baked_seed = -1;
        baked_enabled = false;
        painting = false;
        job_pattern = {};
        job_glove = {};
        job_sheet = {};
        glove = is_glove(definition);
        bare_glove = false;

        std::vector<std::string> candidates;
        for (const auto& entry : fallback_models)
            if (entry.definition == definition) {
                candidates.emplace_back(entry.path);
                std::string base(entry.path);
                if (base.size() >= 8 && base.compare(base.size() - 8, 8, "_dropped") == 0) {
                    base.resize(base.size() - 8);
                    candidates.push_back(std::move(base));
                }
            }

        bool parsed = false;
        for (const auto& base : candidates) {
            const auto mdl = game_file(read, base + ".mdl");
            if (mdl.empty())
                continue;
            const auto vvd = game_file(read, base + ".vvd");
            const auto vtx = game_file(read, base + ".dx90.vtx");
            if (vvd.empty() || vtx.empty())
                continue;
            if (parse_studio_model(mdl, vvd, vtx, mesh)) {
                parsed = true;
                break;
            }
        }
        if (parsed && glove)
            keep_one_hand(mesh);
        if (!parsed || mesh.indices.empty()) {
            failed = true;
            return true;
        }
        orient_weapon_mesh(mesh);

        // Load material base textures & optional customization paint masks.
        materials.resize(mesh.materials.size());
        for (std::size_t i = 0; i < mesh.materials.size(); ++i) {
            auto& mt = materials[i];
            const auto& mat_name = mesh.materials[i];
            mt.skip = is_overlay_or_sticker_material(mat_name);
            mt.paintable = !mt.skip && !is_unpainted_accessory_material(mat_name);
            if (glove) { // the other hand's materials have no triangles left; the bare arm keeps its own texture
                const auto& used = mesh.triangle_materials;
                mt.skip = std::find(used.begin(), used.end(), std::uint16_t(i)) == used.end();
                mt.paintable = !mt.skip && lower_copy(mat_name).find("glove") != std::string::npos;
            }
            if (mt.skip)
                continue;

            std::string base_tex;
            auto try_vmt = [&](const std::string& vmt_path) -> bool {
                const auto vmt = game_file(read, vmt_path);
                if (vmt.empty())
                    return false;
                base_tex = extract_vmt_basetexture(vmt);
                return !base_tex.empty();
            };

            bool found_vmt = false;
            for (const auto& dir : mesh.material_dirs) {
                std::string d = dir;
                for (char& c : d)
                    if (c == '\\')
                        c = '/';
                while (!d.empty() && d.front() == '/')
                    d.erase(d.begin());
                if (!d.empty() && d.back() != '/')
                    d.push_back('/');
                if (try_vmt("materials/" + d + mat_name + ".vmt")) {
                    found_vmt = true;
                    break;
                }
            }
            if (!found_vmt)
                found_vmt = try_vmt("materials/" + mat_name + ".vmt");
            if (found_vmt && !base_tex.empty()) {
                const auto vtf = game_file(read, "materials/" + base_tex + ".vtf");
                if (!vtf.empty())
                    (void)decode_vtf(vtf, mt.base, 512);
                // Load CS:GO customization maps (_masks, _pos, _surface) & weapon size scales.
                auto try_vtf = [&](const std::string& path, RgbaImage& dst, std::int32_t dim) {
                    const auto data = game_file(read, path);
                    return !data.empty() && decode_vtf(data, dst, dim);
                };
                bool got_mask = false;
                if (const char* cname = weapon_customization_name(definition)) {
                    const std::string c(cname);
                    const std::string prefix =
                        "materials/models/weapons/customization/" + c + "/" + c;
                    got_mask = try_vtf(prefix + "_masks.vtf", mt.mask, 256);
                    if (mt.paintable) {
                        (void)try_vtf(prefix + "_pos.vtf", mt.pos, 256);
                        (void)try_vtf(prefix + "_surface.vtf", mt.surface, 256);
                        (void)try_vtf(prefix + "_ao.vtf", mt.ao, 256);
                        const auto cust_vmt = game_file(read, prefix + ".vmt");
                        if (!cust_vmt.empty()) {
                            mt.obj_scale =
                                extract_vmt_float(cust_vmt, "$previewweaponobjscale", 1.0f);
                            mt.uv_scale =
                                extract_vmt_float(cust_vmt, "$previewweaponuvscale", 1.0f);
                        }
                    }
                }
                if (!got_mask)
                    got_mask = try_vtf("materials/" + base_tex + "_masks.vtf", mt.mask, 256);
                if (!got_mask) {
                    const auto slash = base_tex.rfind('/');
                    if (slash != std::string::npos && slash > 0) {
                        const auto prev = base_tex.rfind('/', slash - 1);
                        const auto folder =
                            base_tex.substr(prev == std::string::npos ? 0 : prev + 1,
                                            slash - (prev == std::string::npos ? 0 : prev + 1));
                        if (!folder.empty())
                            got_mask = try_vtf("materials/models/weapons/customization/" + folder +
                                                   "/" + folder + "_masks.vtf",
                                               mt.mask, 256);
                    }
                }
                if (!got_mask) {
                    const auto slash = base_tex.rfind('/');
                    const auto short_name =
                        slash != std::string::npos ? base_tex.substr(slash + 1) : base_tex;
                    (void)try_vtf("materials/models/weapons/customization/" + short_name + "/" +
                                      short_name + "_masks.vtf",
                                  mt.mask, 256);
                }
            }
        }
        // Ensure at least one material is marked paintable if none matched.
        bool any_paintable = false;
        for (const auto& mt : materials)
            if (mt.paintable)
                any_paintable = true;
        if (!any_paintable && !materials.empty())
            materials[0].paintable = true;
        return true;
    }

    // True while the paint is being made (the textures are not all in place yet, so the model must
    // not be drawn) and the frame has spent its share; false once the paint matches the view.
    bool update_paint(const ReadFile& read, const Paint& view) {
        const bool want = view.paint_enabled && view.paintkit > 0;
        if (baked_enabled != want || baked_paintkit != view.paintkit ||
            baked_quality != view.quality || baked_seed != view.seed)
            return start_paint_job(read, want, view); // a new finish, or another one mid-job
        if (!painting)
            return false;
        constexpr std::int32_t band = 16; // rows composited between two looks at the clock
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
        if (glove) {
            do {
                const auto rows = composite_glove_skin(job_glove, baked_quality, baked_seed, job_sheet, job_row,
                                                       job_row + band);
                job_row += band;
                if (job_row >= rows) {
                    // the sheet is shared: copied into all but the last painted material, moved into that one
                    RgbaImage* last = nullptr;
                    for (auto& mt : materials) {
                        mt.composited = {};
                        if (!mt.skip && mt.paintable) {
                            if (last)
                                *last = job_sheet;
                            last = &mt.composited;
                        }
                    }
                    if (last)
                        *last = std::move(job_sheet);
                    painting = false;
                    job_glove = {};
                    job_sheet = {};
                }
            } while (painting && std::chrono::steady_clock::now() < deadline);
            return true;
        }
        bool worked = false;
        while (job_material < materials.size()) {
            auto& mt = materials[job_material];
            const bool paints =
                !mt.skip && mt.paintable && !(job_kit->only_first_material && job_painted_first);
            std::int32_t rows = 0;
            if (paints) {
                rows = composite_weapon_skin(mt.base, mt.mask.empty() ? nullptr : &mt.mask,
                                             *job_kit, job_has_pattern ? &job_pattern : nullptr,
                                             baked_quality, baked_seed, mt.composited,
                                             mt.pos.empty() ? nullptr : &mt.pos,
                                             mt.surface.empty() ? nullptr : &mt.surface,
                                             mt.ao.empty() ? nullptr : &mt.ao, mt.obj_scale,
                                             mt.uv_scale, job_row, job_row + band);
                worked = worked || rows > 0;
            } else
                mt.composited = {};
            job_row += band;
            if (job_row >= rows) { // this material is done
                job_painted_first = job_painted_first || paints;
                ++job_material;
                job_row = 0;
            }
            if (std::chrono::steady_clock::now() >= deadline)
                break;
        }
        if (job_material >= materials.size()) {
            painting = false;
            job_pattern = {};
        }
        return worked || painting; // a slice that only skipped materials is not the end of the job
    }

    // Takes the view's parameters, sets the look of the finish and, when there is something to
    // composite, leaves a job running (true). Nothing to composite: the paint is ready (false).
    bool start_paint_job(const ReadFile& read, bool want, const Paint& view) {
        painting = false;
        job_pattern = {};
        job_glove = {};
        job_sheet = {};
        bare_glove = glove;
        baked_enabled = want;
        baked_paintkit = view.paintkit;
        baked_quality = view.quality;
        baked_seed = view.seed;
        specular_boost = 0.26f;
        shininess = 24.0f;
        metallic_spec = false;
        metal_tint = 1.0f;

        if (!want) {
            for (auto& mt : materials)
                mt.composited = {};
            return false;
        }
        const auto* kit = find_paintkit_info(read, view.paintkit);
        if (!kit) {
            for (auto& mt : materials)
                mt.composited = {};
            return false;
        }
        if (glove) {
            if (!load_glove_kit(read, *kit, job_glove))
                return false;
            bare_glove = false;
            specular_boost = 0.15f; // cloth and leather: a low, broad sheen
            shininess = 12.0f;
            job_row = 0;
            painting = true;
            return true;
        }
        // Metal finishes (anodized, patina) get albedo-tinted specular highlights, broad and strong
        // as measured against the game's own skin images; the tint gain follows phongalbedoboost.
        metallic_spec = (kit->style == 4 || kit->style == 5 || kit->style == 6 || kit->style == 8);
        if (metallic_spec) {
            specular_boost = 0.7f;
            shininess = std::clamp(kit->phong_exponent, 3.0f, 64.0f);
            metal_tint = std::clamp(1.0f + kit->phong_albedo_boost * 0.045f, 1.0f, 5.0f);
        } else if (kit->style == 9) {
            specular_boost = std::clamp(0.32f + kit->phong_intensity * 0.45f, 0.25f, 0.75f);
            shininess = std::clamp(kit->phong_exponent, 14.0f, 96.0f);
        } else {
            specular_boost = std::clamp(0.16f + kit->phong_intensity * 0.28f, 0.12f, 0.45f);
            shininess = std::clamp(kit->phong_exponent, 8.0f, 64.0f);
        }
        job_kit_storage = *kit;
        job_kit = &job_kit_storage;
        job_has_pattern = load_paintkit_pattern(read, *kit, job_pattern, 512);
        job_painted_first = false;
        job_material = 0;
        job_row = 0;
        painting = true;
        return true;
    }
};

// The last few weapon models (most recently shown first) and what the picture on screen shows.
struct WeaponModel::State {
    std::vector<std::unique_ptr<Model3D>> models;
    std::int32_t definition = -1;
    WeaponCameraKey cam{};
    std::vector<std::uint32_t> frame; // drawn here, then swapped in, so a failed draw leaves the picture whole
};

WeaponModel::WeaponModel() noexcept = default;
WeaponModel::~WeaponModel() = default;

bool WeaponModel::Update(const ReadFile& read, const View& view, int width, int height) {
    ready_ = false;
    failed_ = false;
    if (!read || width < 1 || height < 1 || width > MAX_SIZE || height > MAX_SIZE)
        return false;
    Model3D* current = nullptr;
    try {
        if (!state_)
            state_ = std::make_unique<State>();
        // Switching weapons must not stall the frame: the models of the last few weapons stay
        // loaded, and a new one takes one heavy step per call (read it, composite a few
        // milliseconds of its finish, draw it) while the previous picture stays up.
        auto& models = state_->models;
        const auto found = std::find_if(models.begin(), models.end(), [&](const auto& model) {
            return model->loaded_definition == view.definition;
        });
        if (found == models.end()) {
            models.insert(models.begin(), std::make_unique<Model3D>());
            if (models.size() > 4)
                models.pop_back();
        } else
            std::rotate(models.begin(), found, found + 1);
        current = models.front().get();
        auto& m = *current;
        bool stepped = m.load_definition(read, view.definition);
        if (m.failed || m.mesh.vertices.empty()) {
            failed_ = true;
            return false;
        }
        // A view from the menu's own state, but a NaN must not reach the rasterizer.
        const auto within = [](float value, float low, float high, float fallback) noexcept {
            return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
        };
        const Paint paint{view.paintKit, view.painted,
                          std::int32_t(std::lround((1.0f - within(view.wear, 0.0f, 1.0f, 0.0f)) * 100.0f)),
                          view.seed};
        stepped = stepped || m.update_paint(read, paint);
        if (m.bare_glove) {
            failed_ = true;
            return false;
        }
        if (stepped)
            return false;
        const float limit_x = float(width) * MAX_PAN_X, limit_y = float(height) * MAX_PAN_Y;
        const WeaponCameraKey cam{std::isfinite(view.yaw) ? std::fmod(view.yaw, 360.0f) : START_YAW,
                                  within(view.pitch, MIN_PITCH, MAX_PITCH, START_PITCH),
                                  within(view.zoom, MIN_ZOOM, MAX_ZOOM, START_ZOOM),
                                  within(view.panX, -limit_x, limit_x, 0.0f),
                                  within(view.panY, -limit_y, limit_y, 0.0f),
                                  width,
                                  height,
                                  view.dragging ? 1 : 2,
                                  paint.paintkit,
                                  paint.paint_enabled,
                                  paint.quality,
                                  paint.seed};
        ready_ = true;
        if (state_->definition == view.definition && state_->cam == cam)
            return false;
        render_weapon_3d(m.mesh, m.materials, paint.paint_enabled && paint.paintkit > 0,
                         m.specular_boost, m.shininess, m.metallic_spec, m.metal_tint, cam,
                         state_->frame);
        pixels_.swap(state_->frame);
        width_ = width;
        height_ = height;
        state_->definition = view.definition;
        state_->cam = cam;
        return true;
    } catch (...) { // out of memory: this weapon shows its 2D picture until it leaves the cache
        if (current)
            current->failed = true;
        ready_ = false;
        failed_ = true;
        return false;
    }
}
} // namespace weaponview
