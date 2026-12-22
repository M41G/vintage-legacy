// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there):
// its software render of a player model for the chams and glow preview. The model and its textures
// are read through a ReadFile and drawn in the bind pose. Pure file parsing and pixel math: no game
// SDK, no ImGui, no engine calls.
#pragma once
#include "vtf_image.hpp" // ReadFile
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace weaponview {
// The look of one chams pass. Colours are 0xAABBGGRR, as the friend has them (ImGui's ImU32).
// `material` keeps the friend's numbers:
//   0 Default   lit colour                      4 Glow      lit colour, `secondary` along the silhouette
//   1 Solid     flat colour, no lighting        5 Bubble    see-through, `secondary` bright at the edge
//   2 Shaded    lit, `secondary` highlight      6 Original  the model's own textures, tinted by `color`
//   3 Metallic  `secondary` reflected
// Shaded: a lower secondary alpha is a tighter highlight. Metallic: a lower secondary alpha keeps
// the reflection to the edges.
struct PlayerPass {
    bool enabled = false;
    int  material = 0;
    std::uint32_t color = 0xFFFFFFFFu, secondary = 0xFFFFFFFFu;
    float shine = 0.5f;     // Shaded: how bright the phong highlight is (the menu's shine, 0..1)
    float rimWidth = 2.5f;  // Glow: the falloff power of the rim, lower is wider (the menu's glow strength)
    float glowFill = 0.0f;  // Glow: how much of it reaches the middle of the body, 0..1
    bool operator==(const PlayerPass&) const = default;
};

struct PlayerScene {
    float yaw = 0; // degrees around the vertical axis: 0 faces the viewer, positive turns the model's front to the viewer's right
    PlayerPass visible, occluded; // neither enabled: the model as the game shows it, own textures, lit
    float wallShare = -1; // share of the model's height, from the top, where a wall starts; below 0 no wall.
                          // Behind the wall only `occluded` is drawn, nothing when it is off.
    bool glow = false;
    std::uint32_t glowColor = 0; // 0xAABBGGRR
    int  glowStyle = 0; // 0 Default (halo), 1 Rim Glow 3D, 2 Edge Highlight, 3 Pulse (drawn still), 4 Full bloom
    bool held = false;  // the mouse is down, so more changes are coming: drawn coarse until it is let go (not part of the scene)
    bool operator==(const PlayerScene&) const = default;
};

struct PlayerLine {
    float x0, y0, x1, y1;
};

inline constexpr int MAX_PLAYER_SIZE = 1024; // largest width or height drawn

// How far the glow reaches past the silhouette, in pixels, in a picture `height` rows high (18 at
// 470). Leave this much between the model and each edge of the picture, or the glow is cut there.
constexpr int GlowMargin(int height) noexcept { return 2 * (std::max)(2, height / 50); }

class PlayerModel {
public:
    PlayerModel() noexcept;
    ~PlayerModel();
    PlayerModel(const PlayerModel&) = delete;
    PlayerModel& operator=(const PlayerModel&) = delete;

    // Call every frame the preview is shown. One bounded step a call: read the model (.mdl, .vvd,
    // .dx90.vtx), or decode its materials' base textures (as many as fit in about 5 ms, the rest on
    // later calls), or draw it when the scene, size or placement changed. True when Pixels() changed.
    // `model` is a game path without extension, "models/player/custom_player/legacy/tm_phoenix".
    // The model's head lands on row `top`, its feet on row `bottom`, its vertical axis on column
    // `center`. Nothing is thrown: a file that is missing or malformed, or memory running out, ends
    // in Failed(), and that model is not read again until another one was asked for.
    // Until destroyed it holds the model, its textures (512 pixels a side at most, about 5 MB for a
    // player) and 72 bytes per pixel of the picture (10 MB at 300 x 470).
    bool Update(const ReadFile& read, const std::string& model, const PlayerScene& scene,
                int width, int height, float top, float bottom, float center);

    // The last picture drawn, Width() * Height() pixels of 0xAARRGGBB with straight alpha (what
    // D3DFMT_A8R8G8B8 expects), transparent around the model. It stays up while the next one is made.
    const std::vector<std::uint32_t>& Pixels() const noexcept { return pixels_; }
    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }

    bool Ready() const noexcept { return ready_; }   // Pixels() shows what the last Update asked for
    bool Failed() const noexcept { return failed_; } // that Update's model cannot be drawn

    // Of the picture last drawn, in its pixels: the box around the whole model at this yaw (the
    // glow and the wall do not change it) ...
    float Left() const noexcept { return left_; }
    float Top() const noexcept { return top_; }
    float Right() const noexcept { return right_; }
    float Bottom() const noexcept { return bottom_; }
    // ... and the bones a skeleton overlay joins (head, spine, arms, legs), one line a pair.
    const std::vector<PlayerLine>& Skeleton() const noexcept { return skeleton_; }

private:
    struct State;
    std::unique_ptr<State> state_;
    std::vector<std::uint32_t> pixels_;
    std::vector<PlayerLine> skeleton_;
    int width_ = 0, height_ = 0;
    float left_ = 0, top_ = 0, right_ = 0, bottom_ = 0;
    bool ready_ = false, failed_ = false;
};
} // namespace weaponview
