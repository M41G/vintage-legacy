#include "../Hooked.hpp"
#include "../../Features/Miscellaneous/Movement.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../Features/Miscellaneous/VisibilityOptimization.hpp"
#include "../../Features/Visuals/GrenadePrediction.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include "../../SDK/Displacement.hpp"

// The game slows the mouse by our zoomed FOV over the normal one, even with the zoom removed. Its HUD has a sensitivity
// factor that replaces that when it isn't 0: 1 is plain `sensitivity` at any zoom (checked in the 1.36.2.9 client.dll).
// Not zoom_sensitivity_ratio_mouse: that one is saved in the player's own game settings
void Hooked::ScopeSensitivity(bool same) {
	const auto load = Engine::Displacement.Function.m_MouseSensitivityFactor; // movss xmm1, [factor]
	if (load)
		**reinterpret_cast<float**>(load + 4) = same ? 1.f : 0.f;
}

void __fastcall Hooked::OverrideView(void* ECX, int EDX, CViewSetup* vsView) {
	g_Vars.globals.szLastHookCalled = XorStr("18");
	ScopeSensitivity(g_Vars.esp.same_scope_sensitivity && !g_Vars.globals.hackUnload);
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();

	bool bOk = g_Vars.globals.RenderIsReady && vsView && local && Interfaces::m_pEngine->IsInGame();

	if (bOk) {
		IGrenadePrediction::Get()->View();
		if (!local->IsDead()) {
			auto weapon = (C_WeaponCSBaseGun*)(local->m_hActiveWeapon().Get());
			if (weapon) {
				auto weapon_data = weapon->GetCSWeaponData();
				if (weapon_data.IsValid()) {
					if (local->m_bIsScoped()) {
						if (g_Vars.esp.remove_scope_zoom) {
							if (weapon->m_zoomLevel() == 2) {
								vsView->fov = 45.0f;
							}
							else {
								vsView->fov = g_Vars.esp.world_fov;
							}
						}
					}
					else {
						vsView->fov = g_Vars.esp.world_fov;
					}
				}
			}
		}
		if (local->IsDead())
			vsView->fov = g_Vars.esp.world_fov;
		Interfaces::Movement::Get()->ThirdPerson();
	}

	oOverrideView(ECX, vsView);
	if (vsView)
		g_Vars.globals.m_flViewFov = vsView->fov;
}

// Viewmodel in scope: the game hides the gun while a sniper is zoomed in ClientModeCSNormal::ShouldDrawViewModel (it
// compares our FOV with the default one, then reads the weapon's hide-when-zoomed setting). Scoped in first person with
// the option on, the gun stays drawn; everything else is the game's own answer
bool __fastcall Hooked::ShouldDrawViewModel(void* ECX, int EDX) {
	if (g_Vars.esp.viewmodel_in_scope && !Interfaces::m_pInput->m_fCameraInThirdPerson) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (local && !local->IsDead() && local->m_bIsScoped())
			return true;
	}
	return oShouldDrawViewModel(ECX);
}
