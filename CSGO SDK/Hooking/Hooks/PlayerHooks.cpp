#include "../Hooked.hpp"
#include "../../SDK/sdk.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Features/Miscellaneous/SkinChanger.hpp"
#include "../../Features/Rage/LagCompensation.hpp"
#include <intrin.h>

#include "../../Utils/Threading/threading.h"

ClientClass* CCSPlayerClass;
CreateClientClassFn oCreateCCSPlayer;
std::map< int, Hooked::PlayerHook > Hooked::player_hooks;

namespace Hooked
{
	void __fastcall PostDataUpdate(uintptr_t ecx, void* edx, int updateType);

	// The hooks kept for the player at `index`, null when there are none. player_hooks[index] made an empty entry
	// for an index it didn't know, and calling an original through that read a null table
	static PlayerHook* HooksOf(int index) {
		const auto found = player_hooks.find(index);
		return found == player_hooks.end() ? nullptr : &found->second;
	}

	void __fastcall DoExtraBonesProccesing(C_CSPlayer* ecx, void* edx, CStudioHdr* hdr, Vector* pos, Quaternion* rotations, matrix3x4_t* transforma, void* bone_list, void* ik_context) {
		g_Vars.globals.szLastHookCalled = XorStr("22");
		//printf( "debp called\n" );

		PlayerHook* hook = HooksOf(ecx->m_entIndex);
		if (!hook)
			return;

		using Fn = void(__thiscall*)(C_CSPlayer*, CStudioHdr*, Vector*, Quaternion*, matrix3x4_t*, void*, void*);
		auto _do_extra_bone_processing = hook->clientHook.VCall< Fn >(197);

		if (ecx->m_fEffects() & 8)
			return;

		auto animState = ecx->m_PlayerAnimState();

		if (!animState)
			return _do_extra_bone_processing(ecx, hdr, pos, rotations, transforma, bone_list, ik_context);

		const auto backup_tickcount = *reinterpret_cast<int32_t*>(animState + 8);
		*reinterpret_cast<int32_t*>(animState + 8) = 0;
		_do_extra_bone_processing(ecx, hdr, pos, rotations, transforma, bone_list, ik_context);
		*reinterpret_cast<int32_t*>(animState + 8) = backup_tickcount;
	}

	Hooked::PlayerHook::~PlayerHook() {
		clientHook.Destroy();
		renderableHook.Destroy();
		networkableHook.Destroy();
	}

	void Hooked::PlayerHook::SetHooks() {
		networkableHook.Hook(hkEntityRelease, 1);
		networkableHook.Hook(PostDataUpdate, 7);
		renderableHook.Hook(hkSetupBones, 13);
		//clientHook.Hook( DoExtraBonesProccesing, 197 );
	}

	bool __fastcall hkSetupBones(uintptr_t ecx, void* edx, matrix3x4_t* matrix, int bone_count, int bone_mask, float time) {
		if (!ecx)
			return false;

		auto player = reinterpret_cast<C_BasePlayer*>(ecx - 0x4);
		if (!player)
			return false;

		PlayerHook* hook = HooksOf(player->m_entIndex);
		if (!hook)
			return false;

		using SetupBonesFn = bool(__thiscall*)(uintptr_t, matrix3x4_t*, int, int, float);
		auto oSetupBones = hook->renderableHook.VCall< SetupBonesFn >(13);

		C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();

		if (!pLocal)
			return false;

		if (player->EntIndex() != pLocal->EntIndex()) {
			auto ret = oSetupBones(ecx, matrix, bone_count, bone_mask, time);
			return ret;
		}

		if (matrix) {
			if (bone_count < player->m_CachedBoneData().Count())
				return false;

			std::memcpy(matrix, player->m_CachedBoneData().Base(), sizeof(matrix3x4_t) * player->m_CachedBoneData().Count());
		}

		return true;
	}

	void __fastcall hkEntityRelease(uintptr_t ecx, void* edx) {
		g_Vars.globals.szLastHookCalled = XorStr("24");
		auto entity = reinterpret_cast<C_BaseEntity*>(ecx - 0x8);

		PlayerHook* hook = HooksOf(entity->m_entIndex);
		if (!hook)
			return; // no original to call: the entity leaks rather than the game crashing

		using Fn = void(__thiscall*)(uintptr_t);
		auto orig = hook->networkableHook.VCall< Fn >(1);

		player_hooks.erase(entity->m_entIndex);

		orig(ecx);
	}

	void __fastcall PostDataUpdate(uintptr_t ecx, void* edx, int updateType) {
		g_Vars.globals.szLastHookCalled = XorStr("25");
		auto entity = reinterpret_cast<C_CSPlayer*>(ecx - 0x8);

		PlayerHook* hook = HooksOf(entity->m_entIndex);
		if (!hook)
			return;

		using Fn = void(__thiscall*)(uintptr_t, int);
		auto orig = hook->networkableHook.VCall< Fn >(7);

		auto local = C_CSPlayer::GetLocalPlayer();

		if (local == entity)
			ISkinChanger::Get()->OnNetworkUpdate(true);

		orig(ecx, updateType);

		if (local == entity)
			ISkinChanger::Get()->OnNetworkUpdate(false);
	}

	IClientNetworkable* hkCreateCCSPlayer(int entnum, int serialNum) {
		g_Vars.globals.szLastHookCalled = XorStr("26");
		auto entity = (IClientNetworkable*)oCreateCCSPlayer(entnum, serialNum);

		auto& new_hook = player_hooks[entnum];
		new_hook.clientHook.Create((void*)((uintptr_t)entity - 0x8));
		new_hook.renderableHook.Create((void*)((uintptr_t)entity - 0x4));
		new_hook.networkableHook.Create(entity);
		new_hook.SetHooks();
		return entity;
	}
}
