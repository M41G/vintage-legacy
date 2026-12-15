#include "host.hpp"
#include "bindings.hpp"

#include "menu.h"

#include "imgui.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"
#include "../source.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace vintage::host
{
	namespace
	{
		bool ready = false;
		bool released = false;
		float appliedScale = 1.0f;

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
		if (ready)
			ImGui_ImplDX9_InvalidateDeviceObjects();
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
