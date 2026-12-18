// Adapted from code a friend gave the owner, written for another menu (namespace skeet::ui there):
// the engine-independent half of its weapon preview widget. A weapon's own model and textures are
// read through a ReadFile, the chosen paint kit is composited onto them and the result is drawn by
// a software renderer. Pure file parsing and pixel math: no game SDK, no ImGui, no engine calls.
#pragma once
#include "vtf_image.hpp" // ReadFile
#include <cstdint>
#include <memory>
#include <vector>

namespace weaponview {
// The camera the friend's widget starts from and resets to, and the limits it keeps while dragging.
inline constexpr float START_YAW = -20.0f, START_PITCH = 8.0f, START_ZOOM = 1.0f; // degrees, degrees, factor
inline constexpr float MIN_PITCH = -80.0f, MAX_PITCH = 80.0f; // yaw is free and wraps at 360
inline constexpr float MIN_ZOOM = 0.45f, MAX_ZOOM = 2.4f; // closer, and the near end of the weapon passes the camera
inline constexpr float MAX_PAN_X = 0.45f, MAX_PAN_Y = 0.40f; // of the picture's width and height
inline constexpr float YAW_PER_PIXEL = 0.75f, PITCH_PER_PIXEL = 0.55f; // left drag
inline constexpr float ZOOM_STEP = 1.12f; // one wheel notch multiplies or divides the zoom by this
inline constexpr int   MAX_SIZE = 1024;   // largest width or height drawn

struct View {
    int   definition = 0;   // item definition index: 7 the AK-47, 500 the bayonet
    int   paintKit = 0;     // id in items_game.txt
    bool  painted = false;  // false, or a paint kit of 0: the weapon's own texture
    float wear = 0.0f;      // 0 the least worn the kit allows .. 1 the most (the friend's quality 100 .. 0)
    int   seed = 0;
    float yaw = START_YAW, pitch = START_PITCH, zoom = START_ZOOM;
    float panX = 0.0f, panY = 0.0f; // pixels
    bool  dragging = false; // while the mouse moves the view: drawn without supersampling, about 3x faster
};

class WeaponModel {
public:
    WeaponModel() noexcept;
    ~WeaponModel();
    WeaponModel(const WeaponModel&) = delete;
    WeaponModel& operator=(const WeaponModel&) = delete;

    // Call every frame the preview is shown. One bounded step a call: read the model (once per weapon;
    // the last four stay loaded), or composite about 2 ms of its finish, or draw it. True when
    // Pixels() changed. Nothing is thrown: a file that is missing or malformed, or memory running
    // out, ends in Failed().
    bool Update(const ReadFile& read, const View& view, int width, int height);

    // The last picture drawn, Width() * Height() pixels of 0xAARRGGBB with straight alpha (what
    // D3DFMT_A8R8G8B8 expects), transparent around the weapon. It stays up while the next one is
    // made, so its size and weapon can be a previous call's until Ready().
    const std::vector<std::uint32_t>& Pixels() const noexcept { return pixels_; }
    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }

    bool Ready() const noexcept { return ready_; }   // Pixels() shows the view of the last Update
    bool Failed() const noexcept { return failed_; } // that view's weapon cannot be drawn: show the 2D picture

private:
    struct Model3D;
    struct State;
    std::unique_ptr<State> state_;
    std::vector<std::uint32_t> pixels_;
    int width_ = 0, height_ = 0;
    bool ready_ = false, failed_ = false;
};
} // namespace weaponview
