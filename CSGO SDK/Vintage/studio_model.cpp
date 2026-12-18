// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there).
// Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#include "studio_model.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace weaponview {
namespace {
// Layouts of the game's studio files (CS:GO, studio version 49, vertex file 4, optimized mesh 7).
// All offsets inside the .mdl and .vtx are relative to the record that holds them.
constexpr std::uint32_t mdl_id = 0x54534449u, vvd_id = 0x56534449u; // "IDST", "IDSV"
constexpr std::int32_t mdl_version = 49, vvd_version = 4, vtx_version = 7;
constexpr std::int64_t bone_size = 216, body_part_size = 16, model_size = 148, mesh_size = 116,
                       vertex_size = 48, vtx_model_size = 8, vtx_lod_size = 12, vtx_mesh_size = 9,
                       vtx_group_size = 33, vtx_vertex_size = 9, vtx_strip_size = 35; // with CS:GO's topology fields
constexpr std::int64_t max_bones = 256, max_body_parts = 32, max_meshes = 64, max_groups = 64, max_strips = 64,
                       max_vertices = 200000, max_indices = 1 << 22;

// Reads from a file image with every access range-checked. The first failure sticks in `ok`, so a
// parser checks it once per section instead of after every field.
class Image {
public:
    explicit Image(std::span<const unsigned char> bytes) noexcept : bytes_(bytes) {}
    template <class T> T at(std::int64_t offset) noexcept {
        T value{};
        if (offset < 0 || std::uint64_t(offset) > bytes_.size() ||
            bytes_.size() - std::uint64_t(offset) < sizeof(T))
            ok = false;
        else
            std::memcpy(&value, bytes_.data() + offset, sizeof(T));
        return value;
    }
    // `count` records of `stride` bytes starting at `offset` lie inside the file.
    bool holds(std::int64_t offset, std::int64_t count, std::int64_t stride) noexcept {
        if (offset < 0 || count < 0 || std::uint64_t(offset) > bytes_.size() ||
            std::uint64_t(count) > (bytes_.size() - std::uint64_t(offset)) / std::uint64_t(stride))
            ok = false;
        return ok;
    }
    bool ok = true;

private:
    std::span<const unsigned char> bytes_;
};

bool read_bones(Image& m, StudioMesh& mesh) {
    const auto count = m.at<std::int32_t>(156), first = m.at<std::int32_t>(160);
    if (!m.ok || count < 0 || count > max_bones || !m.holds(first, count, bone_size))
        return false;
    mesh.bones.resize(std::size_t(count));
    for (std::int32_t i = 0; i < count; ++i) {
        const std::int64_t at = std::int64_t(first) + i * bone_size;
        auto& bone = mesh.bones[std::size_t(i)];
        const std::int64_t name = at + m.at<std::int32_t>(at);
        for (std::size_t c = 0; c + 1 < bone.name.size(); ++c) {
            const auto letter = m.at<char>(name + std::int64_t(c));
            if (!letter)
                break;
            bone.name[c] = letter;
        }
        bone.parent = m.at<std::int32_t>(at + 4);
        if (bone.parent < -1 || bone.parent >= count)
            return false;
        // poseToBone maps the model to the bone, so the bone's own bind position is -R^T t.
        float p[12];
        for (int k = 0; k < 12; ++k)
            p[k] = m.at<float>(at + 96 + 4 * k);
        bone.x = -(p[0] * p[3] + p[4] * p[7] + p[8] * p[11]);
        bone.y = -(p[1] * p[3] + p[5] * p[7] + p[9] * p[11]);
        bone.z = -(p[2] * p[3] + p[6] * p[7] + p[10] * p[11]);
    }
    return m.ok;
}

// The vertices of detail level 0, in the order the optimized mesh numbers them: the vertex file
// stores them once and a table of fixups says which ranges level 0 takes, in what order.
bool read_vertices(Image& v, StudioMesh& mesh) {
    const auto total = v.at<std::int32_t>(16), fixups = v.at<std::int32_t>(48),
               fixup_start = v.at<std::int32_t>(52), start = v.at<std::int32_t>(56);
    if (!v.ok || total <= 0 || total > max_vertices || fixups < 0 || fixups > 4096 ||
        !v.holds(fixup_start, fixups, 12) || !v.holds(start, total, vertex_size))
        return false;
    std::vector<std::int32_t> order;
    if (!fixups) {
        order.resize(std::size_t(total));
        std::iota(order.begin(), order.end(), 0);
    }
    for (std::int32_t f = 0; f < fixups; ++f) {
        const std::int64_t at = std::int64_t(fixup_start) + f * 12;
        const auto lod = v.at<std::int32_t>(at), source = v.at<std::int32_t>(at + 4),
                   count = v.at<std::int32_t>(at + 8);
        if (!v.ok || count < 0 || source < 0 || std::int64_t(source) + count > total ||
            std::int64_t(order.size()) + count > max_vertices)
            return false;
        if (lod >= 0)
            for (std::int32_t k = 0; k < count; ++k)
                order.push_back(source + k);
    }
    mesh.vertices.resize(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::int64_t at = std::int64_t(start) + std::int64_t(order[i]) * vertex_size;
        auto& vertex = mesh.vertices[i];
        vertex.x = v.at<float>(at + 16);
        vertex.y = v.at<float>(at + 20);
        vertex.z = v.at<float>(at + 24);
        vertex.nx = v.at<float>(at + 28);
        vertex.ny = v.at<float>(at + 32);
        vertex.nz = v.at<float>(at + 36);
        vertex.u = v.at<float>(at + 40);
        vertex.v = v.at<float>(at + 44);
        if (!std::isfinite(vertex.x + vertex.y + vertex.z + vertex.nx + vertex.ny + vertex.nz +
                           vertex.u + vertex.v))
            return false;
    }
    return v.ok;
}

void read_materials(Image& m, StudioMesh& mesh) {
    auto read_cstring = [&](std::int64_t offset) -> std::string {
        std::string out;
        for (std::int64_t c = 0; c < 192; ++c) {
            const auto ch = m.at<char>(offset + c);
            if (!m.ok || !ch)
                break;
            out.push_back(ch);
        }
        return out;
    };
    const auto tex_count = m.at<std::int32_t>(204), tex_offset = m.at<std::int32_t>(208);
    if (m.ok && tex_count > 0 && tex_count <= 128 && m.holds(tex_offset, tex_count, 64)) {
        mesh.materials.reserve(std::size_t(tex_count));
        for (std::int32_t i = 0; i < tex_count; ++i) {
            const std::int64_t entry = std::int64_t(tex_offset) + std::int64_t(i) * 64;
            const auto name_rel = m.at<std::int32_t>(entry);
            mesh.materials.push_back(read_cstring(entry + name_rel));
        }
    }
    m.ok = true;
    const auto dir_count = m.at<std::int32_t>(212), dir_offset = m.at<std::int32_t>(216);
    if (m.ok && dir_count > 0 && dir_count <= 32 && m.holds(dir_offset, dir_count, 4)) {
        mesh.material_dirs.reserve(std::size_t(dir_count));
        for (std::int32_t i = 0; i < dir_count; ++i) {
            const auto str_off = m.at<std::int32_t>(std::int64_t(dir_offset) + std::int64_t(i) * 4);
            mesh.material_dirs.push_back(read_cstring(str_off));
        }
    }
    m.ok = true;
}

// Triangles of the first model of every body part, from the optimized mesh at detail level 0. The
// .mdl says where each mesh's vertices start; the .vtx lists strips of indices into its own vertex
// array, whose entries name a vertex of that mesh.
bool read_triangles(Image& m, Image& t, StudioMesh& mesh) {
    const auto parts = m.at<std::int32_t>(232), first_part = m.at<std::int32_t>(236);
    const auto vtx_parts = t.at<std::int32_t>(28), vtx_first = t.at<std::int32_t>(32);
    if (!m.ok || !t.ok || parts <= 0 || parts > max_body_parts || vtx_parts != parts ||
        !m.holds(first_part, parts, body_part_size) || !t.holds(vtx_first, parts, vtx_model_size))
        return false;
    // every strip header costs a read even when empty; each cap alone allows 8M of them, so the whole model gets one budget
    constexpr std::int64_t max_strip_headers = 16384; // the game's largest model has a few hundred
    std::int64_t strip_headers = 0;
    for (std::int32_t p = 0; p < parts; ++p) {
        const std::int64_t part = std::int64_t(first_part) + p * body_part_size;
        if (m.at<std::int32_t>(part + 4) <= 0)
            continue; // a body part without models draws nothing
        const std::int64_t model = part + m.at<std::int32_t>(part + 12);
        if (!m.holds(model, 1, model_size))
            return false;
        const auto meshes = m.at<std::int32_t>(model + 72),
                   mesh_offset = m.at<std::int32_t>(model + 76),
                   vertex_byte = m.at<std::int32_t>(model + 84);
        if (!m.ok || meshes < 0 || meshes > max_meshes || vertex_byte < 0 ||
            vertex_byte % vertex_size || !m.holds(model + mesh_offset, meshes, mesh_size))
            return false;
        const std::int64_t vtx_part = std::int64_t(vtx_first) + p * vtx_model_size;
        if (t.at<std::int32_t>(vtx_part) <= 0)
            return false;
        const std::int64_t vtx_model = vtx_part + t.at<std::int32_t>(vtx_part + 4);
        if (!t.holds(vtx_model, 1, vtx_model_size) || t.at<std::int32_t>(vtx_model) <= 0)
            return false;
        const std::int64_t lod = vtx_model + t.at<std::int32_t>(vtx_model + 4);
        if (!t.holds(lod, 1, vtx_lod_size) || t.at<std::int32_t>(lod) != meshes)
            return false;
        const std::int64_t vtx_meshes = lod + t.at<std::int32_t>(lod + 4);
        if (!t.holds(vtx_meshes, meshes, vtx_mesh_size))
            return false;
        for (std::int32_t k = 0; k < meshes; ++k) {
            const std::int64_t mesh_at = model + mesh_offset + k * mesh_size;
            const auto material_id = std::uint16_t(std::clamp(m.at<std::int32_t>(mesh_at), 0, 65535));
            const std::int64_t base =
                std::int64_t(vertex_byte / vertex_size) + m.at<std::int32_t>(mesh_at + 12);
            const std::int64_t vtx_mesh = vtx_meshes + k * vtx_mesh_size;
            const auto groups = t.at<std::int32_t>(vtx_mesh);
            const std::int64_t group_first = vtx_mesh + t.at<std::int32_t>(vtx_mesh + 4);
            if (!t.ok || groups < 0 || groups > max_groups ||
                !t.holds(group_first, groups, vtx_group_size))
                return false;
            for (std::int32_t g = 0; g < groups; ++g) {
                const std::int64_t group = group_first + g * vtx_group_size;
                const auto vertex_count = t.at<std::int32_t>(group),
                           vertex_start = t.at<std::int32_t>(group + 4),
                           index_count = t.at<std::int32_t>(group + 8),
                           index_start = t.at<std::int32_t>(group + 12),
                           strip_count = t.at<std::int32_t>(group + 16),
                           strip_start = t.at<std::int32_t>(group + 20);
                // the game's models have at most 3 strips a group; a damaged count stalled the read for seconds
                strip_headers += std::max(strip_count, 0);
                if (!t.ok || strip_count > max_strips || strip_headers > max_strip_headers ||
                    !t.holds(group + vertex_start, vertex_count, vtx_vertex_size) ||
                    !t.holds(group + index_start, index_count, 2) ||
                    !t.holds(group + strip_start, strip_count, vtx_strip_size))
                    return false;
                // The vertex a strip index names, as an index into mesh.vertices.
                auto vertex = [&](std::int64_t index, std::uint32_t& out) {
                    const auto slot = t.at<std::uint16_t>(group + index_start + 2 * index);
                    if (slot >= vertex_count)
                        return false;
                    const auto id =
                        base + t.at<std::uint16_t>(group + vertex_start +
                                                   std::int64_t(slot) * vtx_vertex_size + 4);
                    if (!t.ok || id < 0 || id >= std::int64_t(mesh.vertices.size()))
                        return false;
                    out = std::uint32_t(id);
                    return true;
                };
                for (std::int32_t s = 0; s < strip_count; ++s) {
                    const std::int64_t strip = group + strip_start + s * vtx_strip_size;
                    const auto count = t.at<std::int32_t>(strip),
                               first = t.at<std::int32_t>(strip + 4);
                    const auto flags = t.at<std::uint8_t>(strip + 18);
                    if (!t.ok || count < 0 || first < 0 ||
                        std::int64_t(first) + count > index_count ||
                        std::int64_t(mesh.indices.size()) + std::int64_t(count) * 3 > max_indices)
                        return false;
                    const bool list = flags & 1, strip_of_triangles = flags & 2;
                    for (std::int32_t i = 0; i + 2 < count; i += list ? 3 : 1) {
                        if (!list && !strip_of_triangles)
                            break;
                        std::uint32_t a, b, c;
                        if (!vertex(first + i, a) || !vertex(first + i + 1, b) ||
                            !vertex(first + i + 2, c))
                            return false;
                        if (!list && (i & 1))
                            std::swap(a, b); // a strip alternates its winding
                        mesh.indices.insert(mesh.indices.end(), {a, b, c});
                        mesh.triangle_materials.push_back(material_id);
                    }
                }
            }
        }
    }
    return m.ok && t.ok;
}

bool parse(std::span<const unsigned char> mdl, std::span<const unsigned char> vvd,
           std::span<const unsigned char> vtx, StudioMesh& mesh) {
    Image m(mdl), v(vvd), t(vtx);
    // The three files must be the same compile of the same model.
    const auto checksum = m.at<std::int32_t>(8);
    if (m.at<std::uint32_t>(0) != mdl_id || m.at<std::int32_t>(4) != mdl_version ||
        v.at<std::uint32_t>(0) != vvd_id || v.at<std::int32_t>(4) != vvd_version ||
        v.at<std::int32_t>(8) != checksum || t.at<std::int32_t>(0) != vtx_version ||
        t.at<std::int32_t>(16) != checksum || !m.ok || !v.ok || !t.ok)
        return false;
    if (!read_bones(m, mesh) || !read_vertices(v, mesh) || !read_triangles(m, t, mesh) ||
        mesh.indices.empty())
        return false;
    read_materials(m, mesh);
    mesh.minimum = {mesh.vertices[0].x, mesh.vertices[0].y, mesh.vertices[0].z};
    mesh.maximum = mesh.minimum;
    for (const auto& vertex : mesh.vertices) {
        const float p[3] = {vertex.x, vertex.y, vertex.z};
        for (int a = 0; a < 3; ++a) {
            mesh.minimum[a] = std::min(mesh.minimum[a], p[a]);
            mesh.maximum[a] = std::max(mesh.maximum[a], p[a]);
        }
    }
    return true;
}
} // namespace

bool parse_studio_model(std::span<const unsigned char> mdl, std::span<const unsigned char> vvd,
                        std::span<const unsigned char> vtx, StudioMesh& mesh) {
    mesh = {};
    if (parse(mdl, vvd, vtx, mesh))
        return true;
    mesh = {};
    return false;
}

std::vector<std::array<std::int32_t, 2>> studio_skeleton(const StudioMesh& mesh) {
    static constexpr std::array<std::array<const char*, 2>, 22> pairs{{
        {"head_0", "neck_0"},           {"neck_0", "spine_3"},
        {"spine_3", "spine_2"},         {"spine_2", "spine_1"},
        {"spine_1", "spine_0"},         {"spine_0", "pelvis"},
        {"spine_3", "clavicle_L"},      {"clavicle_L", "arm_upper_L"},
        {"arm_upper_L", "arm_lower_L"}, {"arm_lower_L", "hand_L"},
        {"spine_3", "clavicle_R"},      {"clavicle_R", "arm_upper_R"},
        {"arm_upper_R", "arm_lower_R"}, {"arm_lower_R", "hand_R"},
        {"pelvis", "leg_upper_L"},      {"leg_upper_L", "leg_lower_L"},
        {"leg_lower_L", "ankle_L"},     {"ankle_L", "ball_L"},
        {"pelvis", "leg_upper_R"},      {"leg_upper_R", "leg_lower_R"},
        {"leg_lower_R", "ankle_R"},     {"ankle_R", "ball_R"},
    }};
    auto find = [&](const char* name) -> std::int32_t {
        for (std::size_t i = 0; i < mesh.bones.size(); ++i)
            if (!std::strncmp(mesh.bones[i].name.data(), name, mesh.bones[i].name.size()))
                return std::int32_t(i);
        return -1;
    };
    std::vector<std::array<std::int32_t, 2>> result;
    for (const auto& pair : pairs) {
        const auto a = find(pair[0]), b = find(pair[1]);
        if (a >= 0 && b >= 0)
            result.push_back({a, b});
    }
    return result;
}
} // namespace weaponview
