#include "../Hooked.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Vintage/host.hpp"

HRESULT __stdcall Hooked::Reset(IDirect3DDevice9* pDevice, D3DPRESENT_PARAMETERS* pPresentationParameters) {
	g_Vars.globals.szLastHookCalled = XorStr("31");

	Render::DirectX::invalidate();
	vintage::host::BeforeReset();
	auto ret = oReset(pDevice, pPresentationParameters);

	if (ret == D3D_OK) {
		if (Render::DirectX::initialized) // not after unload released it
			Render::DirectX::restore(pDevice); // init would add the fonts to the list a second time
		vintage::host::AfterReset();
	}

	return ret;
}
