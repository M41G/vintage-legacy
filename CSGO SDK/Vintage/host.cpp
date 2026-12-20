#include <algorithm>
#include "host.hpp"
#include "bindings.hpp"

#include "menu.h"
#include "hud.h"
#include "hotkeys.h"
#include "pixels.hpp"

#include "imgui.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"
#include "../source.hpp"

#include <wincodec.h>
#include <cstring>
#include <atomic>
#include <mutex>
#include <vector>
#pragma comment(lib, "windowscodecs.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace vintage::host
{
	namespace
	{
		std::atomic<bool> ready = false; // read on the window thread too
		bool released = false;
		// ImGui isn't thread-safe: window messages queue input on the window thread while the frame, on the game's
		// render thread when it draws queued, takes them off the same queue. Held only around those two moments.
		// Recursive: the window procedure re-enters itself (a click's SetCapture / ReleaseCapture sends
		// WM_CAPTURECHANGED straight back into it), and locking a plain mutex twice on one thread throws, which
		// inside a window procedure killed the game (0xC000041D) on the first click on the menu
		std::recursive_mutex imguiInput;
		float appliedScale = 1.0f;
		IDirect3DDevice9* gameDevice = nullptr;

		// the backdrop: the back buffer copied full size (resolving any MSAA), then halved four times;
		// the panel draws the 1/16 copy stretched back up, several taps averaged, which is the blur
		IDirect3DTexture9* blurChain[5] = {};
		UINT blurWidth = 0, blurHeight = 0;
		IDirect3DTexture9* logoTexture = nullptr;
		// a logo replaced this frame: this frame's draw list still points at it, so it is released after the draw
		IDirect3DTexture9* retiredLogo = nullptr;
		std::vector<IDirect3DTexture9*> pictures; // LoadTrimmed's and LoadCutout's, kept until Shutdown

		void ReleaseBlur()
		{
			for (IDirect3DTexture9*& texture : blurChain)
				if (texture) {
					texture->Release();
					texture = nullptr;
				}
			blurWidth = blurHeight = 0;
		}

		ImTextureID CaptureBackdrop()
		{
			IDirect3DSurface9* backBuffer = nullptr;
			if (FAILED(gameDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
				return nullptr;
			D3DSURFACE_DESC desc;
			backBuffer->GetDesc(&desc);

			if (desc.Width != blurWidth || desc.Height != blurHeight) {
				ReleaseBlur();
				for (int level = 0; level < 5; ++level)
					if (FAILED(gameDevice->CreateTexture((std::max)(desc.Width >> level, 1u), (std::max)(desc.Height >> level, 1u), 1,
						D3DUSAGE_RENDERTARGET, desc.Format, D3DPOOL_DEFAULT, &blurChain[level], nullptr))) {
						ReleaseBlur();
						backBuffer->Release();
						return nullptr;
					}
				blurWidth = desc.Width;
				blurHeight = desc.Height;
			}

			IDirect3DSurface9* source = backBuffer;
			bool ok = true;
			for (IDirect3DTexture9* texture : blurChain) {
				IDirect3DSurface9* target = nullptr;
				ok = ok && SUCCEEDED(texture->GetSurfaceLevel(0, &target))
					&& SUCCEEDED(gameDevice->StretchRect(source, nullptr, target, nullptr, D3DTEXF_LINEAR));
				source->Release();
				source = target;
				if (!source)
					break;
			}
			if (source)
				source->Release();
			return ok ? static_cast<ImTextureID>(blurChain[4]) : nullptr;
		}

		bool IsKeyboardMessage(UINT message)
		{
			return message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN
				|| message == WM_SYSKEYUP || message == WM_CHAR;
		}

		bool IsMouseMessage(UINT message)
		{
			return message >= WM_MOUSEFIRST && message <= WM_MOUSELAST;
		}
	}

	void Init(IDirect3DDevice9* device, HWND window)
	{
		if (ready)
			return;

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();

		// config.cpp owns every saved setting; no imgui.ini
		ImGui::GetIO().IniFilename = nullptr;
		ImGui_ImplWin32_Init(window);
		ImGui_ImplDX9_Init(device);
		gameDevice = device;

		menu::SetBranding("VINTAGE", "0.1.0");
		menu::Panel::Get().Init(appliedScale);
		ready = true;
	}

	void Frame()
	{
		if (!ready)
			return;

		// fonts are baked per size, so a new scale rebuilds the atlas and the backend's font texture. So does a new
		// game resolution: the HUD's fonts follow the screen height, first measured from the desktop at injection
		static float fontsBuiltFor = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));
		const float displayHeight = ImGui::GetIO().DisplaySize.y; // last frame's: the atlas can only be rebuilt before NewFrame
		const bool  resized = displayHeight > 0.0f && displayHeight != fontsBuiltFor;
		const float wantedScale = menu::MenuScale();
		if (wantedScale != appliedScale || resized) {
			if (resized)
				fontsBuiltFor = displayHeight;
			ImGui_ImplDX9_InvalidateDeviceObjects();
			menu::Panel::Get().Rescale(wantedScale);
			appliedScale = wantedScale;
		}

		// before ImGui draws, so the copy is the game frame without the menu on it. Every frame: the indicator pills blur
		// it too. (Menu-only once, when capturing every frame broke drawing; that was the render target and colour-write
		// states the overlay draw now sets itself)
		const ImTextureID backdrop = menu::WantsBackdrop(IsOpen()) ? CaptureBackdrop() : nullptr;
		menu::SetBackdrop(backdrop);
		menu::SetHudBackdrop(backdrop ? static_cast<ImTextureID>(blurChain[2]) : nullptr); // the 1/4 copy: a light blur, about 5 px

		ImGui_ImplDX9_NewFrame();
		{
			std::lock_guard<std::recursive_mutex> lock(imguiInput);
			ImGui_ImplWin32_NewFrame();
			ImGui::NewFrame();
		}

		// the game hides the OS cursor in game, so ImGui draws its own while the panel is up
		ImGui::GetIO().MouseDrawCursor = IsOpen();


		menu::Panel::Get().Draw();
		menu::SyncToCheat();
		ImGui::Render();

		// the backend restores render states but sets neither the render target nor the colour-write / sRGB states: the
		// game leaves those differently with the console shut, and the overlay then drew masked or onto the wrong surface
		IDirect3DSurface9* gameTarget = nullptr;
		IDirect3DSurface9* backBuffer = nullptr;
		DWORD colorWrite = 0, srgbWrite = 0;
		gameDevice->GetRenderTarget(0, &gameTarget);
		gameDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
		gameDevice->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgbWrite);
		if (SUCCEEDED(gameDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
			gameDevice->SetRenderTarget(0, backBuffer);
		gameDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0xFFFFFFFF);
		gameDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

		ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

		gameDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, srgbWrite);
		gameDevice->SetRenderState(D3DRS_COLORWRITEENABLE, colorWrite);
		if (gameTarget) {
			gameDevice->SetRenderTarget(0, gameTarget);
			gameTarget->Release();
		}
		if (backBuffer)
			backBuffer->Release();
		if (retiredLogo) {
			retiredLogo->Release();
			retiredLogo = nullptr;
		}
	}

	void BeforeReset()
	{
		ReleaseBlur(); // D3DPOOL_DEFAULT: must go before Reset, rebuilt on the next open frame
		menu::SetBackdrop(nullptr);
		menu::SetHudBackdrop(nullptr);
		// also in the frame between Shutdown's two calls, when ready is already false but the backend still holds them
		if (ImGui::GetCurrentContext() && !released)
			ImGui_ImplDX9_InvalidateDeviceObjects();
	}

	namespace
	{
		// Decodes an image (PNG, JPG, BMP) to 32-bit BGRA with straight alpha: from a file when `path` is given, from
		// `data` otherwise. False when it will not decode or is wider or taller than MAX_IMAGE_SIDE.
		bool Decode(const wchar_t* path, const unsigned char* data, UINT size, std::vector<BYTE>& image, UINT& width, UINT& height)
		{
			constexpr UINT MAX_IMAGE_SIDE = 2048;

			const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED); // S_FALSE / RPC_E_CHANGED_MODE: COM already up on this thread
			IWICImagingFactory* factory = nullptr;
			IWICStream* stream = nullptr;
			IWICBitmapDecoder* decoder = nullptr;
			IWICBitmapFrameDecode* frame = nullptr;
			IWICFormatConverter* converter = nullptr;
			width = height = 0;
			bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
			if (ok && path)
				ok = SUCCEEDED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder));
			else if (ok)
				ok = SUCCEEDED(factory->CreateStream(&stream))
					&& SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(data), size)) // WIC only reads it
					&& SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
			ok = ok && SUCCEEDED(decoder->GetFrame(0, &frame))
				&& SUCCEEDED(factory->CreateFormatConverter(&converter))
				&& SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))
				&& SUCCEEDED(converter->GetSize(&width, &height))
				&& width > 0 && height > 0 && width <= MAX_IMAGE_SIDE && height <= MAX_IMAGE_SIDE;
			if (ok) {
				image.resize(size_t(width) * height * 4);
				ok = SUCCEEDED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(image.size()), image.data()));
			}

			if (converter) converter->Release();
			if (frame) frame->Release();
			if (decoder) decoder->Release();
			if (stream) stream->Release();
			if (factory) factory->Release();
			if (SUCCEEDED(com))
				CoUninitialize();
			return ok;
		}

		// A texture holding that image, or null. D3DPOOL_MANAGED survives a device Reset, so it needs no rebuilding.
		IDirect3DTexture9* Upload(const std::vector<BYTE>& image, UINT width, UINT height)
		{
			IDirect3DTexture9* texture = nullptr;
			if (!gameDevice || FAILED(gameDevice->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)))
				return nullptr;
			D3DLOCKED_RECT locked;
			if (FAILED(texture->LockRect(0, &locked, nullptr, 0))) {
				texture->Release();
				return nullptr;
			}
			// row by row: the texture's rows can be wider apart than the image's
			for (UINT row = 0; row < height; ++row)
				std::memcpy(static_cast<BYTE*>(locked.pBits) + size_t(locked.Pitch) * row, &image[size_t(row) * width * 4], size_t(width) * 4);
			texture->UnlockRect(0);
			return texture;
		}
	}

	void* LoadLogo(const wchar_t* path, int& width, int& height)
	{
		if (logoTexture) {
			if (retiredLogo)
				retiredLogo->Release();
			retiredLogo = logoTexture;
			logoTexture = nullptr;
		}
		width = height = 0;

		std::vector<BYTE> image;
		UINT w = 0, h = 0;
		if (!gameDevice || !Decode(path, nullptr, 0, image, w, h))
			return nullptr;
		logoTexture = Upload(image, w, h);
		if (!logoTexture)
			return nullptr;
		width = static_cast<int>(w);
		height = static_cast<int>(h);
		return static_cast<ImTextureID>(logoTexture);
	}

	bool LoadCutout(const unsigned char* data, unsigned size, Cutout& cutout)
	{
		constexpr unsigned RIM_REACH = 5; // pixels of the picture the rim fades over

		cutout = {};
		std::vector<BYTE> image;
		UINT w = 0, h = 0;
		if (!gameDevice || !Decode(nullptr, data, size, image, w, h))
			return false;

		std::vector<BYTE> alpha(size_t(w) * h);
		for (size_t pixel = 0; pixel < alpha.size(); ++pixel)
			alpha[pixel] = image[pixel * 4 + 3];
		const std::vector<BYTE> band = pixels::InnerEdge(alpha, w, h, RIM_REACH);
		std::vector<BYTE> mask(image.size(), 255), rim(image.size(), 255);
		for (size_t pixel = 0; pixel < alpha.size(); ++pixel) {
			mask[pixel * 4 + 3] = alpha[pixel];
			rim[pixel * 4 + 3]  = band[pixel];
		}

		IDirect3DTexture9* const textures[] = { Upload(image, w, h), Upload(mask, w, h), Upload(rim, w, h) };
		if (!textures[0] || !textures[1] || !textures[2]) {
			for (IDirect3DTexture9* texture : textures)
				if (texture)
					texture->Release();
			return false;
		}
		pictures.insert(pictures.end(), std::begin(textures), std::end(textures));
		cutout.picture = static_cast<ImTextureID>(textures[0]);
		cutout.mask    = static_cast<ImTextureID>(textures[1]);
		cutout.rim     = static_cast<ImTextureID>(textures[2]);
		cutout.width   = static_cast<int>(w);
		cutout.height  = static_cast<int>(h);
		return true;
	}

	void Release(void* picture)
	{
		const auto it = std::find(pictures.begin(), pictures.end(), static_cast<IDirect3DTexture9*>(picture));
		if (it == pictures.end())
			return;
		(*it)->Release();
		pictures.erase(it);
	}

	void* UpdatePicture(void* picture, const unsigned* pixels, int width, int height)
	{
		auto texture = static_cast<IDirect3DTexture9*>(picture);
		if (std::find(pictures.begin(), pictures.end(), texture) == pictures.end())
			texture = nullptr; // not one of ours (or already released)
		D3DSURFACE_DESC size{};
		const bool usable = gameDevice && pixels && width > 0 && height > 0;
		if (texture && (!usable || FAILED(texture->GetLevelDesc(0, &size)) || int(size.Width) != width || int(size.Height) != height)) {
			Release(texture);
			texture = nullptr;
		}
		if (!usable)
			return nullptr;
		if (!texture) {
			if (FAILED(gameDevice->CreateTexture(UINT(width), UINT(height), 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)))
				return nullptr;
			pictures.push_back(texture);
		}
		D3DLOCKED_RECT locked;
		if (FAILED(texture->LockRect(0, &locked, nullptr, 0)))
			return static_cast<ImTextureID>(texture); // keeps what it showed
		for (int row = 0; row < height; ++row)
			std::memcpy(static_cast<BYTE*>(locked.pBits) + size_t(locked.Pitch) * row, pixels + size_t(row) * width, size_t(width) * 4);
		texture->UnlockRect(0);
		return static_cast<ImTextureID>(texture);
	}

	void* LoadTrimmed(const unsigned char* data, unsigned size, int& width, int& height,
	                  const std::function<void(std::vector<unsigned char>&, unsigned, unsigned)>& paint)
	{
		width = height = 0;
		std::vector<BYTE> image;
		UINT w = 0, h = 0;
		if (!gameDevice || !Decode(nullptr, data, size, image, w, h))
			return nullptr;
		pixels::TrimAndHalve(image, w, h);
		if (paint)
			paint(image, w, h);
		IDirect3DTexture9* texture = Upload(image, w, h);
		if (!texture)
			return nullptr;
		pictures.push_back(texture);
		width = static_cast<int>(w);
		height = static_cast<int>(h);
		return static_cast<ImTextureID>(texture);
	}

	void AfterReset()
	{
		if (ready)
			ImGui_ImplDX9_CreateDeviceObjects();
	}

	bool WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, bool gameTyping)
	{
		if (!ready)
			return false;

		// hotkeys run while the panel is shut, so typing in game chat or the console must not
		// reach them; key-ups still pass, or a Hold bind held while chat opens would stick
		const bool keyDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN || message == WM_CHAR;
		if (gameTyping && !IsOpen() && keyDown)
			return false;

		std::lock_guard<std::recursive_mutex> lock(imguiInput); // held to the end: Shutdown destroys the context under it
		if (!ready || !ImGui::GetCurrentContext())
			return false;
		ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam);

		if (!IsOpen())
			return false;

		// releases always reach the game: its press may have gone through before the menu took focus (Ctrl+F to
		// search, or LMB held while opening the menu), and swallowing the release left the game holding the key
		const bool release = message == WM_KEYUP || message == WM_SYSKEYUP || message == WM_LBUTTONUP
			|| message == WM_RBUTTONUP || message == WM_MBUTTONUP || message == WM_XBUTTONUP;
		if (release)
			return false;

		// panel open: clicks and wheel belong to the menu, keys only while a text field has focus
		const ImGuiIO& io = ImGui::GetIO();
		// keys also while a keybind waits for one: with game input left on at the main menu and while dead, binding Esc
		// or E there also did the game's action (audit). Raw mouse input (m_rawinput 1) is WM_INPUT, not a mouse message
		return ((IsMouseMessage(message) || message == WM_INPUT) && io.WantCaptureMouse)
			|| (IsKeyboardMessage(message) && (io.WantTextInput || menu::hotkeys::IsCapturing()));
	}

	bool IsReady()
	{
		return ready;
	}

	void Shutdown()
	{
		if (ready) {
			ready = false;
			return;
		}
		if (released || !ImGui::GetCurrentContext())
			return;
		ReleaseBlur();
		if (logoTexture) {
			logoTexture->Release();
			logoTexture = nullptr;
		}
		if (retiredLogo) {
			retiredLogo->Release();
			retiredLogo = nullptr;
		}
		for (IDirect3DTexture9* picture : pictures)
			picture->Release();
		pictures.clear();
		std::lock_guard<std::recursive_mutex> lock(imguiInput); // the window thread may be inside the context
		ImGui_ImplDX9_Shutdown();
		ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();
		released = true;
	}

	bool Released()
	{
		return released || !ImGui::GetCurrentContext();
	}

	bool IsOpen()
	{
		return ready && menu::Panel::Get().IsOpen();
	}

	bool IsTyping()
	{
		return ready && ImGui::GetIO().WantTextInput;
	}

	void PushLog(const char* text)
	{
		menu::hud::PushLog(text);
	}
}
