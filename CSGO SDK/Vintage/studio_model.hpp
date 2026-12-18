// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there).
// Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace weaponview {
// Not native: one model of the game in its bind pose, read from the game's own studio files for the
// previews. The caller supplies the bytes of the .mdl, .vvd and .dx90.vtx files; nothing here
// touches the engine.
struct StudioMesh {
    struct Vertex {
        float x, y, z, nx, ny, nz;
        float u = 0.0f, v = 0.0f;
    };
    struct Bone {
        std::array<char, 32> name{};
        std::int32_t parent = -1;
        float x = 0, y = 0, z = 0; // bind pose position
    };
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // triangles, three per face
    std::vector<std::uint16_t> triangle_materials; // material index per triangle (indices.size() / 3)
    std::vector<std::string> materials; // texture names from .mdl
    std::vector<std::string> material_dirs; // cdtexture directories from .mdl
    std::vector<Bone> bones;
    std::array<float, 3> minimum{}, maximum{}; // bounds of the vertices
};

// The model space of these files has +Y up and faces +Z. Every offset and count in the three files
// is range-checked: any inconsistency returns false and leaves `mesh` empty. Only the first model
// of each body part is used, at the highest level of detail.
bool parse_studio_model(std::span<const unsigned char> mdl, std::span<const unsigned char> vvd,
                        std::span<const unsigned char> vtx, StudioMesh& mesh);

// The bone pairs a skeleton overlay joins (head, spine, arms, legs) as indices into mesh.bones.
// Pairs whose bones a model does not have are left out.
std::vector<std::array<std::int32_t, 2>> studio_skeleton(const StudioMesh& mesh);
} // namespace weaponview
