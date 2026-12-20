#include "../hooked.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/entity.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Displacement.hpp"
#include <intrin.h>
#include <algorithm>
#include <limits>

class RenderableInfo_t {
public:
	IClientRenderable* m_pRenderable;
	void* m_pAlphaProperty;
	int m_EnumCount;
	int m_nRenderFrame;
	unsigned short m_FirstShadow;
	unsigned short m_LeafList;
	short m_Area;
	uint16_t m_Flags;   // 0x0016
	uint16_t m_Flags2; // 0x0018
	Vector m_vecBloatedAbsMins;
	Vector m_vecBloatedAbsMaxs;
	Vector m_vecAbsMins;
	Vector m_vecAbsMaxs;
	int pad;
};
static_assert(sizeof(RenderableInfo_t) == 0x50, "InsertIntoTree indexes 0x50-byte entries (1.36.2.9)");

// Where each player was last put in the tree from: its render handle and our eye then. The game re-places a renderable
// only when its own bounds change, so a player standing still stayed tied to the leaves around where WE were
namespace {
	struct PlacedPlayer { bool valid = false; unsigned short handle = 0; Vector eye; };
	PlacedPlayer s_placed[65];
	uintptr_t s_leafSystem = 0;
}

// Once a frame (FrameStageNotify): a player placed from somewhere we've since moved 128 units away from is marked
// changed, so the game puts it in the tree again next frame, through the hook below, from where we are now.
// IClientLeafSystem::RenderableChanged is slot 15 in client.dll 1.36.2.9 (0x1022f1c0: sets the changed flag and adds
// the handle to the dirty list, under the leaf system's own lock)
void RefreshPlacedPlayers(bool wanted) {
	auto local = C_CSPlayer::GetLocalPlayer();
	if (!wanted || !s_leafSystem || !local || !g_Vars.globals.HackIsReady) {
		if (!g_Vars.globals.HackIsReady) {
			s_leafSystem = 0; // a new map makes a new tree
			for (auto& placed : s_placed)
				placed.valid = false;
		}
		return;
	}
	using RenderableChangedFn = void(__thiscall*)(void*, unsigned short);
	const Vector eye = local->GetEyePosition();
	for (int index = 1; index <= 64; ++index) {
		PlacedPlayer& placed = s_placed[index];
		if (!placed.valid || (placed.eye - eye).LengthSquared() < 128.f * 128.f)
			continue;
		auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(index);
		if (!entity || entity->IsDormant() || entity == local) {
			placed.valid = false;
			continue;
		}
		placed.valid = false; // set again when the game re-places it
		// the handle checked as the game checks it (RenderableChanged, 0x1022f216): in range, and not a freed slot, which
		// it marks by its first link pointing at itself and its second at the next free one
		const unsigned short handle = placed.handle;
		if (handle >= *(int*)(s_leafSystem + 0x28) || handle > *(int*)(s_leafSystem + 0x44))
			continue;
		auto info = (RenderableInfo_t*)(*(uintptr_t*)(s_leafSystem + 0x24) + handle * sizeof(RenderableInfo_t));
		const auto links = (const unsigned short*)((uintptr_t)info + 0x4C);
		if (links[0] == handle && links[1] != handle)
			continue;
		// marking it changed isn't enough: the recompute re-places it only when its bounds, rounded to 32 units, differ
		// from the stored ones (client.dll 0x1022dc93), and a still player's never do. NaN never compares equal
		info->m_vecBloatedAbsMins.x = std::numeric_limits<float>::quiet_NaN();
		(*reinterpret_cast<RenderableChangedFn**>(s_leafSystem))[15]((void*)s_leafSystem, handle);
	}
}

int __fastcall Hooked::ListLeavesInBox(void* ECX, void* EDX, Vector& mins, Vector& maxs, unsigned short* pList, int listMax) {
	g_Vars.globals.szLastHookCalled = XorStr("15");
	// Players behind thick walls sit in leaves the game doesn't draw from where we stand, so their model is never drawn
	// and behind-wall chams have nothing to draw on (the glow outline draws them itself, so only it showed). Called
	// from CClientLeafSystem::InsertIntoTree, a player also goes into the leaves around us, which are always drawn. Not
	// "the whole map": the engine lists at most 1024 leaves (engine.dll's walk), so on most maps that was only part of
	// it and could leave a player in plain sight in none we see. On with behind-wall chams, or Skip occlusion
	const bool wanted = g_Vars.esp.skip_occulusion || (g_Vars.esp.chams_enemy && g_Vars.esp.enemy_chams_xqz)
		|| (g_Vars.esp.chams_teammate && g_Vars.esp.team_chams_xqz);
	// every player insert is looked at, the feature on or off: each gets a record, so one placed while it was off (or
	// before we had a local player) is placed again once it's on, not only when he next moves
	if (!Engine::Displacement.Data.m_uListLeavesInBoxReturn
		|| uintptr_t(_ReturnAddress()) != Engine::Displacement.Data.m_uListLeavesInBoxReturn)
		return oListLeavesInBox(ECX, mins, maxs, pList, listMax);

	// InsertIntoTree's frame (1.36.2.9: push ebp; mov ebp, esp; and esp, ~7; sub esp, 0x924; push ebx/esi/edi):
	// `this` (the leaf system) at its esp + 0x10, its args (handle*, mins*, maxs*) at ebp + 8. ebp is the aligned esp
	// or 4 above it, so it is found by the mins/maxs pointers it holds
	const uintptr_t callerEsp = uintptr_t(_AddressOfReturnAddress()) + 4 + 16; // past our return address and 4 args
	const uintptr_t aligned = callerEsp + 12 + 0x924;
	const unsigned short* handle = nullptr;
	for (const uintptr_t frame : { aligned, aligned + 4 })
		if (*(Vector**)(frame + 0xC) == &mins && *(Vector**)(frame + 0x10) == &maxs) {
			handle = *(unsigned short**)(frame + 8);
			break;
		}
	const uintptr_t leafSystem = *(uintptr_t*)(callerEsp + 0x10);
	if (!handle || !leafSystem)
		return oListLeavesInBox(ECX, mins, maxs, pList, listMax);
	// its renderable: 0x50-byte entries at this + 0x24, the bounds just copied in (a check that this is the one)
	auto info = (RenderableInfo_t*)(*(uintptr_t*)(leafSystem + 0x24) + *handle * sizeof(RenderableInfo_t));
	if (!info || !info->m_pRenderable || info->m_vecBloatedAbsMins != mins || info->m_vecBloatedAbsMaxs != maxs)
		return oListLeavesInBox(ECX, mins, maxs, pList, listMax);

	auto base_entity = info->m_pRenderable->GetIClientUnknown()->GetBaseEntity();
	if (!base_entity || !base_entity->IsPlayer())
		return oListLeavesInBox(ECX, mins, maxs, pList, listMax);

	auto local = C_CSPlayer::GetLocalPlayer();
	const int own = oListLeavesInBox(ECX, mins, maxs, pList, listMax);
	if (base_entity == local)
		return own;
	// placed without the leaves around us (feature off, no local player yet): an eye far off, so the refresh places
	// him again as soon as it can. A full list stays as it is: placing him again would fill it again, every frame
	const bool extend = wanted && local && own < listMax;
	const Vector eye = wanted && local ? local->GetEyePosition() : Vector(FLT_MAX, FLT_MAX, FLT_MAX);
	if (const int index = base_entity->EntIndex(); index > 0 && index <= 64) {
		s_leafSystem = leafSystem;
		s_placed[index] = { true, *handle, eye };
	}
	if (!extend)
		return own;
	// around our eye, wide enough for the third person camera behind us
	Vector nearMins = eye - Vector(200.f, 200.f, 200.f), nearMaxs = eye + Vector(200.f, 200.f, 200.f);
	const int nearCount = oListLeavesInBox(ECX, nearMins, nearMaxs, pList + own, listMax - own);
	// each leaf once: a leaf both lists hold would take the player twice
	int count = own;
	for (int i = own; i < own + nearCount; ++i)
		if (std::find(pList, pList + own, pList[i]) == pList + own)
			pList[count++] = pList[i];
	return count;
}
