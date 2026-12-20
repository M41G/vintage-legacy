#pragma once
#include <atomic>
#include <functional>
#include <vector>
#include <d3d9.h>
#include <windows.h>

// The DX9 host seam for the Vintage menu framework: the game-hook counterpart of
// vintage-menu's renderer.cpp. The game owns the device, the window and Present;
// this only drives ImGui around Panel::Draw against them.
namespace vintage::host
{
	// Once, from the first Present: ImGui context, Win32 + DX9 backends, Panel::Init.
	void Init(IDirect3DDevice9* device, HWND window);

	// Per Present, after the game's own drawing: one full ImGui frame with the panel.
	void Frame();

	// Around IDirect3DDevice9::Reset: drop and rebuild the DX9 backend's device objects.
	void BeforeReset();
	void AfterReset();

	// From the game's window procedure. True when the message belongs to the menu
	// and must not reach the game. gameTyping: game chat or console is open.
	bool WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, bool gameTyping);

	bool IsReady();

	// The unload handshake the DLL thread waits on (DllMain): set by Present once the renderer is released after the
	// menu, and by FrameStageNotify once a render frame has taken the weather, fog, shadow and rain overrides off
	inline std::atomic<bool> renderReleased{ false }, gameRestored{ false };

	// Decodes a PNG/JPG/BMP into a texture for the title-bar logo (replacing the last one); null on failure.
	void* LoadLogo(const wchar_t* path, int& width, int& height); // an ImTextureID; imgui.h isn't on every includer's path

	// Decodes image bytes (PNG/JPG/BMP) into a texture kept until Shutdown, its transparent border cut off and the
	// rest shown at half size; null on failure. For small pictures in the menu, such as a weapon's. An ImTextureID.
	void* LoadTrimmed(const unsigned char* data, unsigned size, int& width, int& height,
	                  const std::function<void(std::vector<unsigned char>& bgra, unsigned width, unsigned height)>& paint = {});

	// Frees a picture LoadTrimmed made, before Shutdown would (a skin picture replaced by another)
	void Release(void* picture);

	// A picture that changes: `pixels` (width * height, 0xAARRGGBB) written into `picture`, which is made, or made
	// again at a new size, as needed. Returns the picture to draw and to pass next time; null on failure.
	void* UpdatePicture(void* picture, const unsigned* pixels, int width, int height);

	// A cut-out picture (a figure on a transparent background) as the three textures a preview dresses it with,
	// all the picture's size and kept until Shutdown. ImTextureIDs; null until LoadCutout succeeds.
	struct Cutout
	{
		void* picture = nullptr; // the picture itself
		void* mask = nullptr;    // its shape in white: tinted, a flat colour over or around it
		void* rim = nullptr;     // the band inside its outline in white: tinted, a glow along its edge
		int   width = 0, height = 0;
	};
	bool LoadCutout(const unsigned char* data, unsigned size, Cutout& cutout);

	// Per Present while unloading: the first call stops the menu taking input, a later one releases its
	// DirectX objects and the ImGui context (a window message already inside it has returned by then).
	void Shutdown();
	bool Released();
	bool IsOpen();
	bool IsTyping();
	// the on-screen event log (colour runs: see hud::PushLog); any thread
	void PushLog(const char* text);
}
