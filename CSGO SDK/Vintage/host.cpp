#include "host.hpp"
#include "bindings.hpp"

#include "menu.h"

#include "imgui.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"
#include "../source.hpp"

#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace vintage::host
{
	namespace
	{
		bool ready = false;
		bool released = false;
		float appliedScale = 1.0f;
		IDirect3DDevice9* gameDevice = nullptr;

		// the backdrop: the back buffer copied full size (resolving any MSAA), then halved four times;
		// the panel draws the 1/16 copy stretched back up, several taps averaged, which is the blur
		IDirect3DTexture9* blurChain[5] = {};
		UINT blurWidth = 0, blurHeight = 0;
		IDirect3DTexture9* logoTexture = nullptr;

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

		// fonts are baked per size, so a new scale rebuilds the atlas and the backend's font texture
		const float wantedScale = menu::MenuScale();
		if (wantedScale != appliedScale) {
			ImGui_ImplDX9_InvalidateDeviceObjects();
			menu::Panel::Get().Rescale(wantedScale);
			appliedScale = wantedScale;
		}

		// before ImGui draws, so the copy is the game frame without the menu on it. Menu only: capturing every frame
		// for the indicators broke the menu and HUD drawing
		menu::SetBackdrop(IsOpen() ? CaptureBackdrop() : nullptr);

		ImGui_ImplDX9_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();

		// the game hides the OS cursor in game, so ImGui draws its own while the panel is up
		ImGui::GetIO().MouseDrawCursor = IsOpen();

		// the watermark's user: our in-game name, kept after we leave the server
		player_info_t info;
		if (Interfaces::m_pEngine->IsInGame() && Interfaces::m_pEngine->GetPlayerInfo(Interfaces::m_pEngine->GetLocalPlayer(), &info))
			menu::SetUser(info.szName);

		menu::Panel::Get().Draw();
		menu::SyncToCheat();
		ImGui::Render();

		// the backend snapshots and restores DX9 state itself; no extra state block here
		ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
	}

	void BeforeReset()
	{
		ReleaseBlur(); // D3DPOOL_DEFAULT: must go before Reset, rebuilt on the next open frame
		menu::SetBackdrop(nullptr);
		if (ready)
			ImGui_ImplDX9_InvalidateDeviceObjects();
	}

	void* LoadLogo(const wchar_t* path, int& width, int& height)
	{
		if (logoTexture) {
			logoTexture->Release();
			logoTexture = nullptr;
		}
		width = height = 0;
		if (!gameDevice)
			return nullptr;

		const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED); // S_FALSE / RPC_E_CHANGED_MODE: COM already up on this thread
		IWICImagingFactory* factory = nullptr;
		IWICBitmapDecoder* decoder = nullptr;
		IWICBitmapFrameDecode* frame = nullptr;
		IWICFormatConverter* converter = nullptr;
		UINT w = 0, h = 0;
		bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
			&& SUCCEEDED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))
			&& SUCCEEDED(decoder->GetFrame(0, &frame))
			&& SUCCEEDED(factory->CreateFormatConverter(&converter))
			&& SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))
			&& SUCCEEDED(converter->GetSize(&w, &h))
			&& w > 0 && h > 0 && w <= 2048 && h <= 2048;

		// D3DPOOL_MANAGED survives a device Reset, so the logo needs no rebuilding
		D3DLOCKED_RECT locked;
		ok = ok && SUCCEEDED(gameDevice->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &logoTexture, nullptr))
			&& SUCCEEDED(logoTexture->LockRect(0, &locked, nullptr, 0));
		if (ok) {
			ok = SUCCEEDED(converter->CopyPixels(nullptr, locked.Pitch, locked.Pitch * h, static_cast<BYTE*>(locked.pBits)));
			logoTexture->UnlockRect(0);
		}

		if (converter) converter->Release();
		if (frame) frame->Release();
		if (decoder) decoder->Release();
		if (factory) factory->Release();
		if (SUCCEEDED(com))
			CoUninitialize();

		if (!ok) {
			if (logoTexture)
				logoTexture->Release();
			logoTexture = nullptr;
			return nullptr;
		}
		width = static_cast<int>(w);
		height = static_cast<int>(h);
		return static_cast<ImTextureID>(logoTexture);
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

		ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam);

		if (!IsOpen())
			return false;

		// panel open: clicks and wheel belong to the menu, keys only while a text field has focus
		const ImGuiIO& io = ImGui::GetIO();
		return (IsMouseMessage(message) && io.WantCaptureMouse)
			|| (IsKeyboardMessage(message) && io.WantTextInput);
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
}
