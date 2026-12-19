#include "../Hooked.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/sdk.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../Features/Rage/LagCompensation.hpp"
#include "../../Features/Rage/Resolver.hpp"

namespace Hooked
{
	void m_nSmokeEffectTickBegin(CRecvProxyData* pData, void* pStruct, void* pOut) {
		g_Vars.globals.szLastHookCalled = XorStr("28");

		if (!pData || !pStruct || !pOut)
			return;

		Interfaces::m_pDidSmokeEffectSwap->GetOriginalFunction()(pData, pStruct, pOut);
		if (g_Vars.esp.remove_smoke) {
			*reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(pOut) + 0x1) = true;
		}
	}

	// our own LBY exactly as the server sends it: CreateMove writes its prediction into the same field for the
	// animation, so the field alone can't tell the anti-aim where the server's LBY really is
	void RecvProxy_m_flLowerBodyYawTarget(CRecvProxyData* pData, void* pStruct, void* pOut) {
		if (!pData || !pStruct || !pOut)
			return;

		Interfaces::m_pLbySwap->GetOriginalFunction()(pData, pStruct, pOut);

		auto local = C_CSPlayer::GetLocalPlayer();
		if (local && pStruct == local)
			g_Vars.globals.m_flServerLby = pData->m_Value.m_Float;
		const int index = static_cast<C_BaseEntity*>(pStruct)->EntIndex();
		if (index > 0 && index < 65) {
			g_Vars.globals.m_flReceivedLby[index] = pData->m_Value.m_Float;
			g_Vars.globals.m_bReceivedLby[index] = true;
		}
	}

	void RecvProxy_m_flAbsYaw(CRecvProxyData* pData, void* pStruct, void* pOut) {
		g_Vars.globals.szLastHookCalled = XorStr("29");

		if (!pData || !pStruct || !pOut)
			return;

		Interfaces::m_pFlAbsYawSwap->GetOriginalFunction()(pData, pStruct, pOut);

		if (Interfaces::m_pEngine->IsConnected() && Interfaces::m_pEngine->IsInGame()) {
			CBaseHandle handle = *(CBaseHandle*)((uintptr_t)pStruct + Engine::Displacement.DT_CSRagdoll.m_hPlayer);
			if (handle.IsValid()) {
				auto player = (C_CSPlayer*)handle.Get();

				if (player) {
					auto lag_data = Engine::LagCompensation::Get()->GetLagData(player->EntIndex()).Xor();
					if (lag_data && lag_data->m_History.size()) {
						lag_data->m_bGotAbsYaw = true;
						lag_data->m_flAbsYawHandled = pData->m_Value.m_Float;
					}
				}
			}

			Interfaces::m_pFlAbsYawSwap->GetOriginalFunction()(pData, pStruct, pOut);
		}
	}

	void m_bClientSideAnimation(CRecvProxyData* pData, void* pStruct, void* pOut) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return Interfaces::m_bClientSideAnimationSwap->GetOriginalFunction()(pData, pStruct, pOut);

		auto player = (C_CSPlayer*)pStruct;

		if (player && player->IsPlayer() && !player->IsTeammate(local))
			*(int*)pOut = (g_Vars.globals.m_bUpdatingAnimations ? 1 : 0);
		else // teammates and every other animating entity get the server's value, or they can stop animating
			Interfaces::m_bClientSideAnimationSwap->GetOriginalFunction()(pData, pStruct, pOut);
	}

	void RecvProxy_PlaybackRate(CRecvProxyData* pData, void* pStruct, void* pOut) {
		g_Vars.globals.szLastHookCalled = XorStr("47");
		// PlaybackRate
		Interfaces::m_pPlaybackRateSwap->GetOriginalFunction()(pData, pStruct, pOut);

		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

		if (!LocalPlayer)
			return;

		auto pAnimOverlay = (C_AnimationLayer*)pStruct;
		if (pAnimOverlay) {
			auto player = (C_BasePlayer*)pAnimOverlay->m_pOwner;
			if (!player || player == LocalPlayer)
				return;

			auto& lag_data = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
			if (lag_data.Xor()) {
				lag_data->m_flRate = pAnimOverlay->m_flPlaybackRate;
				lag_data->m_bRateCheck = true;
			}
		}
	}
}
