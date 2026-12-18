#include "../Hooked.hpp"
#include "../../Features/Miscellaneous/Movement.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../Features/Miscellaneous/VisibilityOptimization.hpp"
#include "../../Features/Visuals/GrenadePrediction.hpp"
#include "../../SDK/Classes/PropManager.hpp"

void __fastcall Hooked::OverrideView(void* ECX, int EDX, CViewSetup* vsView) {
	g_Vars.globals.szLastHookCalled = XorStr("18");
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
		// fake duck: our own view stays at standing height, where the shots come from, not bobbing with the duck cycle. In
		// third person too: set before the original, which builds the third-person camera from this eye (as Fatality does)
		if (g_Vars.globals.FakeDucking && !local->IsDead())
			vsView->origin.z = local->GetAbsOrigin().z + 64.f;
	}

	oOverrideView(ECX, vsView);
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
