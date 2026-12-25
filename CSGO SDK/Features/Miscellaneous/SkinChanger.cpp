#include "SkinChanger.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "KitParser.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include <algorithm>
#include <vector>
#include <memory.h>
#include "../../SDK/Valve/recv_swap.hpp"
#include "../../Utils/FnvHash.hpp"
#include "../../SDK/displacement.hpp"
#include "../Visuals/EventLogger.hpp"
#include "../../Utils/LogSystem.hpp"

static auto is_knife(const int i) -> bool {
	return (i >= WEAPON_KNIFE_BAYONET && i < GLOVE_STUDDED_BLOODHOUND) || i == WEAPON_KNIFE_T || i == WEAPON_KNIFE_CT;
}

static CHandle< C_BaseCombatWeapon > glove_handle{ };
// the third-person glove: a second client-only wearable, never in m_hMyWearables, so the first-person one is untouched
static CHandle< C_BaseCombatWeapon > glove3p_handle{ };

// A client-only CEconWearable at the next free index (the class found by name, as Fatality 2018 does), m_index -1
// (client.dll + 0x64: never dormant, so it draws though the server never sends it). Null when there's no room
static C_BaseAttributableItem* CreateClientWearable(CBaseHandle& handle, int slot) {
	static const auto create = []() -> CreateClientClassFn {
		for (auto clazz = Interfaces::m_pClient->GetAllClasses(); clazz; clazz = clazz->m_pNext)
			if (clazz->m_pNetworkName && !strcmp(clazz->m_pNetworkName, XorStr("CEconWearable")))
				return (CreateClientClassFn)clazz->m_pCreateFn;
		return nullptr;
	}();
	// its own slot (CVariables.hpp: our gloves above the weather), or if a server entity has reached it, the highest free
	// one below Vintage's reserved ones. Never "highest + 1": with the weather at the top that was 2048, no slot at all,
	// and no glove was ever made (logs: "highest entity 2047" with the weather on)
	int entry = slot;
	if (Interfaces::m_pEntList->GetClientEntity(entry))
		for (entry = SLOT_VINTAGE_BELOW; entry > 0 && Interfaces::m_pEntList->GetClientEntity(entry); --entry) {}
	if (!create || entry <= Interfaces::m_pEngine->GetMaxClients())
		return nullptr;
	const auto serial = 0xA00 + rand() % 0x600; // never 0
	create(entry, serial);
	auto wearable = static_cast<C_BaseAttributableItem*>(Interfaces::m_pEntList->GetClientEntity(entry));
	if (!wearable)
		return nullptr;
	handle = CBaseHandle(entry | (serial << 16));
	return wearable; // m_index -1 is the caller's, after it has placed the entity (the order the working glove had)
}

// client.dll 1.36.2.9 (all verified to match once):
// C_EconEntity::InitializeAttributes (this = the entity): reads the fallback paint kit, seed, wear and StatTrak into the
// item's attributes (set-or-add, safe to repeat) and builds its skin materials if it has none yet
static void InitializeAttributes(C_BaseEntity* entity) {
	static auto fn = reinterpret_cast<void(__thiscall*)(void*)>(Memory::Scan(XorStr("client.dll"),
		XorStr("55 8B EC 83 E4 F8 83 EC 0C 53 56 8B F1 8B 86")));
	if (fn)
		fn(entity);
}

// The player's view model arm config (player + 0x39D8): with it null, the next think rebuilds the first-person arms from
// the glove in m_hMyWearables[0] (C_BaseViewModel::UpdateAllViewmodelAddons), so a new glove shows without a full update
static void RebuildArms(C_CSPlayer* local) {
	static const auto at = Memory::Scan(XorStr("client.dll"), XorStr("83 BF ? ? ? ? 00 0F 85 ? ? ? ? 6A 00 FF 35"));
	if (at && local)
		*(void**)(uintptr_t(local) + *(int*)(at + 2)) = nullptr;
}

// Third-person gloves (client.dll 1.36.2.9): the glove entity draws its own world model bone-merged to us, as the game
// does for a real glove; first person takes the item's v_ model from the schema instead, so one entity serves both
static void FollowEntity(C_BaseEntity* entity, C_BaseEntity* parent) {
	static auto fn = reinterpret_cast<void(__thiscall*)(void*, void*, bool)>(Memory::Scan(XorStr("client.dll"),
		XorStr("55 8B EC 51 8B 45 08 56 8B F1 85 C0 0F 84 ? ? ? ? 6A 00 50 E8 ? ? ? ? 80 7D 0C 00")));
	if (fn)
		fn(entity, parent, true);
}

static void StopFollowingEntity(C_BaseEntity* entity) {
	static auto fn = reinterpret_cast<void(__thiscall*)(void*)>(Memory::Scan(XorStr("client.dll"),
		XorStr("56 6A 00 6A 00 8B F1 E8 ? ? ? ? 83 A6 ? ? ? ? FE")));
	if (fn)
		fn(entity);
}

static void UpdateVisibility(C_BaseEntity* entity) {
	static auto fn = reinterpret_cast<void(__thiscall*)(void*)>(Memory::Scan(XorStr("client.dll"),
		XorStr("55 8B EC 83 E4 F8 83 EC 24 53 56 57 8B F9 8D B7")));
	if (fn)
		fn(entity);
}

static void SetHidden(C_BaseEntity* entity, bool hidden) {
	int& effects = entity->m_fEffects();
	if (bool(effects & EF_NODRAW) == hidden)
		return;
	effects ^= EF_NODRAW;
	UpdateVisibility(entity);
}

// A glove's third-person model, -1 when there is none or this server hasn't loaded it
static int WorldModelIndex(int glove) {
	const auto world = k_glove_world_models.find(glove);
	return world == k_glove_world_models.end() || world->second.empty() ? -1 : Interfaces::m_pModelInfo->GetModelIndex(world->second.c_str());
}

// client.dll 1.36.2.9 (0x38DEF0, matches once): drops a weapon's pending first-person skin texture for one material slot.
// They finish some frames later and aren't checked against newer ones, so an older skin could land last and stay
static void CancelPendingTexture(const CBaseHandle& weapon, int slot) {
	static auto fn = reinterpret_cast<void(__stdcall*)(int, int)>(Memory::Scan(XorStr("client.dll"),
		XorStr("55 8B EC 51 53 8B 1D ? ? ? ? 83 EB 01 0F 88")));
	if (fn)
		fn(weapon.ToInt(), slot);
}

static void CancelPendingTextures(C_BaseAttributableItem* weapon) {
	for (int slot = 0; slot < reinterpret_cast<C_BaseCombatWeapon*>(weapon)->m_CustomMaterials().Count(); ++slot)
		CancelPendingTexture(weapon->GetRefEHandle(), slot);
}

// What a weapon's look is built from. Compared before and after our values are written: item ID -1 alone doesn't mean
// painted with these (a server plugin sends -1 too, and ours stays on a dropped weapon whose skin then changes)
struct SkinValues {
	int idHigh, definition, paintKit, seed;
	float wear;
	int statTrak;
};

static constexpr bool NeedsRepaint(const SkinValues& before, const SkinValues& now) {
	return before.idHigh != -1 || before.definition != now.definition || before.paintKit != now.paintKit
		|| before.seed != now.seed || before.wear != now.wear
		|| (before.statTrak < 0 && now.statTrak >= 0); // a counter to add; a new count alone needs no repaint
}
static_assert(NeedsRepaint({ 0, 7, 38, 1, 0.1f, -1 }, { -1, 7, 38, 1, 0.1f, -1 }), "the server's item");
static_assert(!NeedsRepaint({ -1, 7, 38, 1, 0.1f, 5 }, { -1, 7, 38, 1, 0.1f, 5 }), "already ours: never every packet");
static_assert(NeedsRepaint({ -1, 7, 38, 1, 0.1f, -1 }, { -1, 7, 44, 1, 0.1f, -1 }), "a plugin's kit, or changed while dropped");
static_assert(NeedsRepaint({ -1, 42, 0, 0, 0.1f, -1 }, { -1, 508, 0, 0, 0.1f, -1 }), "another knife model");
static_assert(NeedsRepaint({ -1, 7, 38, 1, 0.1f, -1 }, { -1, 7, 38, 1, 0.1f, 0 }), "StatTrak turned on");
static_assert(!NeedsRepaint({ -1, 7, 38, 1, 0.1f, 5 }, { -1, 7, 38, 1, 0.1f, 6 }), "a kill");
static_assert(!NeedsRepaint({ -1, 7, 38, 1, 0.1f, 5 }, { -1, 7, 38, 1, 0.1f, -1 }), "StatTrak off: the full update's job");

static SkinValues ValuesOf(C_BaseAttributableItem* weapon) {
	auto& item = weapon->m_Item();
	return { int(item.m_iItemIDHigh()), int(item.m_iItemDefinitionIndex()), int(item.m_nFallbackPaintKit()),
		int(item.m_nFallbackSeed()), item.m_flFallbackWear(), int(item.m_nFallbackStatTrak()) };
}

// Overwrites one of the item's attributes, by definition and raw value; false when it doesn't have it. The list is at
// item + 0x234 (elements at +4, count at +0x10, 0x18 apiece: definition u16 at +4, value at +8). The StatTrak digits
// read the kill count every frame, so writing that one shows next frame, no repaint
constexpr int ATTRIBUTE_PAINT_KIT = 6, ATTRIBUTE_SEED = 7, ATTRIBUTE_WEAR = 8, ATTRIBUTE_KILLS = 80; // items_game.txt
static bool SetAttribute(C_BaseAttributableItem* weapon, int definition, uint32_t value) {
	const uintptr_t list = uintptr_t(weapon) + Engine::Displacement.DT_BaseAttributableItem.m_Item + 0x234;
	const auto elements = *(uint8_t**)(list + 4);
	const int count = *(int*)(list + 0x10);
	for (int i = 0; elements && i < count && i < 64; ++i)
		if (*(uint16_t*)(elements + i * 0x18 + 4) == definition) {
			*(uint32_t*)(elements + i * 0x18 + 8) = value;
			return true;
		}
	return false;
}

// Takes a weapon's or glove's paint off, so the game builds it again from the fallback values
static void ClearSkin(C_BaseAttributableItem* weapon) {
	const auto releaseAll = [](CUtlVector<IRefCounted*>& list) {
		for (int i = 0; i < list.Count(); ++i)
			if (list.Element(i))
				list.Element(i)->unreference();
		list.RemoveAll();
	};
	CancelPendingTextures(weapon);
	// InitializeAttributes writes only values above 0 and removes none: without this, back to 0 kept the old skin or seed
	for (const int attribute : { ATTRIBUTE_PAINT_KIT, ATTRIBUTE_SEED, ATTRIBUTE_WEAR })
		SetAttribute(weapon, attribute, 0);
	releaseAll(reinterpret_cast<C_BaseCombatWeapon*>(weapon)->m_CustomMaterials()); // C_BaseAnimating's (+0x9DC): a glove has it too
	releaseAll(weapon->m_Item().m_CustomMaterials());
	releaseAll(weapon->m_Item().m_VisualsDataProcessors());
}

class CSkinChanger : public ISkinChanger {
public:
	void Create() override;
	void Destroy() override;
	void OnNetworkUpdate(bool start = true) override;
	void HoldView(bool renderStart) override;
	void OnKill(const char* weapon, int victim) override;
	void OnNetUpdateEnd() override;
	void Reset() override;
	void ThirdPersonGloves(bool renderStart) override;
	void ReleaseGloves() override;
private:
	void ThirdPersonGlove(C_CSPlayer* local, C_BaseAttributableItem* glove);
	void ReleaseThirdPersonGlove();
	void PostDataUpdateStart(C_CSPlayer* local);
	void EraseOverrideIfExistsByIndex(const int definition_index);
	void ApplyConfigOnAttributableItem(C_BaseAttributableItem* item, CVariables::skin_changer_data* config, const unsigned xuid_low);
	void GloveChanger(C_CSPlayer* local);
	void MatchKnifeWorldModels(C_CSPlayer* local);
	void RefreshSkin(C_BaseAttributableItem* weapon);
	static void SequenceProxyFn(CRecvProxyData* proxy_data_const, void* entity, void* output);
	void DoSequenceRemapping(CRecvProxyData* data, C_BaseViewModel* entity);
	int GetNewAnimation(const uint32_t model, const int sequence, C_BaseViewModel* viewModel);
	CVariables::skin_changer_data* GetDataFromIndex(int idx);

	std::unordered_map< std::string_view, std::string_view > m_icon_overrides;
	RecvPropHook::Shared m_sequence_hook = nullptr;

	float lastSkinUpdate = 0.0f;
	float lastGloveUpdate = 0.0f;
	// a skin unticked: only the server has the weapon's own values, so that one still takes a full update
	bool needFullUpdate = false;
	// the changer or the knife model turned off gives the game's own weapons back: that too takes a full update
	bool lastActive = false;
	int lastKnife = 0;
	// weapons whose values changed this update (picked up, bought, re-created, the menu): repainted at its end
	struct FreshWeapon {
		CBaseHandle handle;
		int idHigh;   // as it was before we wrote ours
		bool applied; // it wears our skin
		bool repaint; // false: only first seen, for the debug line
	};
	std::vector<FreshWeapon> freshWeapons;
	std::vector<CBaseHandle> loggedWeapons; // [skins]: the ones that had their line
	// a kill counted on this weapon's StatTrak: its counter is redrawn at the end of the update (by handle: an index
	// can mean another entity after a map change)
	CBaseHandle statTrakWeapon{};
	// the default knife we gave another model: the only one whose sequences GetNewAnimation knows how to remap
	CBaseHandle swappedKnife{};
	// the third-person glove: whether ours wears its world model (attached to us), is drawn, and the player model's
	// m_nBody we replaced for this frame (-1: none)
	bool gloveAttached = false;
	int armsRebuildIn = 0; // updates until the arms are rebuilt again after the third-person glove was made
	bool serverGloveSkinned = false; // the glove in m_hMyWearables[0] is the server's and wears our values
	int savedBody = -1;

	// the full update that applies a skin re-creates our player and copies the server's eye angles (anti-aim
	// pitch) into the view: keep the view from just before the update that does it
	float viewKeepUntil = 0.0f;
	QAngle viewHeld;
	bool viewHeldSet = false;
};

ISkinChanger* ISkinChanger::Get() {
	static CSkinChanger instance;
	return &instance;
}

void CSkinChanger::Create() {
	auto& pPropManager = Engine::PropManager::Instance();

	RecvProp* prop = nullptr;
	pPropManager->GetProp(XorStr("DT_BaseViewModel"), XorStr("m_nSequence"), &prop);
	m_sequence_hook = std::make_shared<RecvPropHook>(prop, &SequenceProxyFn);
}

void CSkinChanger::Destroy() {
	m_sequence_hook->Unhook();
	m_sequence_hook.reset();
}

// not from Destroy: that runs on the unload thread while the game's thread may be using the gloves (FrameStageNotify
// calls this in the unloading frame, where the weather goes too)
void CSkinChanger::ReleaseGloves() {
	ReleaseThirdPersonGlove();
	if (auto local = C_CSPlayer::GetLocalPlayer(); local && serverGloveSkinned)
		if (auto glove = (C_BaseEntity*)local->m_hMyWearables()[0].Get())
			SetHidden(glove, false); // hidden behind ours
	if (auto glove = glove_handle.Get()) {
		if (auto networkable = glove->GetClientNetworkable()) {
			networkable->SetDestroyedOnRecreateEntities();
			networkable->Release();
		}
		RebuildArms(C_CSPlayer::GetLocalPlayer()); // the arms back to the game's gloves, not ours left on them
	}
	glove_handle.Set(nullptr);
}

// The full update recreates the local player, and the new one takes the view the server holds, which is the angle our
// anti-aim sent, not where we look. It can land in any entity's update, so the whole network update is watched: the
// view noted at the last render start (after our own mouse input) is put back while the window after a skin change lasts.
void CSkinChanger::HoldView(bool renderStart) {
	if (!Interfaces::m_pEngine->IsInGame()) {
		viewHeldSet = false;
		return;
	}
	QAngle now;
	Interfaces::m_pEngine->GetViewAngles(now);
	const bool holding = viewHeldSet && Interfaces::m_pGlobalVars->realtime < viewKeepUntil;
	if (renderStart) {
		// a snap that landed outside the network update (StatTrak toggles showed it): the view jumped onto the angles the
		// server holds for us (our anti-aim) since the last frame. Only that is put back, so mouse movement still counts
		auto local = C_CSPlayer::GetLocalPlayer();
		const QAngle eye = local ? local->m_angEyeAngles() : QAngle();
		const auto within = [](const QAngle& a, const QAngle& b, float within) {
			return std::fabs(a.x - b.x) < within && std::fabs(Math::AngleNormalize(a.y - b.y)) < within;
		};
		if (holding && local && within(now, eye, 1.f) && !within(now, viewHeld, 5.f)) {
			Interfaces::m_pEngine->SetViewAngles(viewHeld);
			return;
		}
		viewHeld = now;
		viewHeldSet = true;
		return;
	}
	// the network update: only a jump onto our server angles is undone, so the mouse keeps working through the window
	auto local = C_CSPlayer::GetLocalPlayer();
	if (holding && local) {
		const QAngle eye = local->m_angEyeAngles();
		const bool onEye = std::fabs(now.x - eye.x) < 1.f && std::fabs(Math::AngleNormalize(now.y - eye.y)) < 1.f;
		const bool moved = std::fabs(now.x - viewHeld.x) >= 5.f || std::fabs(Math::AngleNormalize(now.y - viewHeld.y)) >= 5.f;
		if (onEye && moved)
			Interfaces::m_pEngine->SetViewAngles(viewHeld);
	}
}

void CSkinChanger::OnNetworkUpdate(bool start) {
	auto& global = g_Vars.m_global_skin_changer;

	auto local = C_CSPlayer::GetLocalPlayer();
	if (!local)
		return;

	if (!start) {
		if (needFullUpdate && Interfaces::m_pGlobalVars->realtime - lastSkinUpdate >= 0.5f) {
			// a skin just taken off could still land on the plain gun; the ones that stay are painted again after the update
			for (int i = 0; i < 48; ++i)
				if (auto weapon = (C_BaseAttributableItem*)local->m_hMyWeapons()[i].Get(); weapon && weapon->m_Item().m_iItemIDHigh() == -1)
					CancelPendingTextures(weapon);
			// a full update (cl_fullupdate): the server resends our weapons and PostDataUpdate applies their skins
			Interfaces::m_pClientState->m_nDeltaTick() = -1;
			viewKeepUntil = Interfaces::m_pGlobalVars->realtime + 2.0f;
			needFullUpdate = global.m_update_skins = false;
			lastSkinUpdate = Interfaces::m_pGlobalVars->realtime;
		}

		// [gloves]: every check between the menu's glove and the first-person arms, every 2 seconds
		static float nextGloveLog = 0.f;
		if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_gloves && Interfaces::m_pGlobalVars->realtime >= nextGloveLog) {
			nextGloveLog = Interfaces::m_pGlobalVars->realtime + 2.f;
			const auto wearables = local->m_hMyWearables();
			const auto* config = GetDataFromIndex(global.m_gloves_idx);
			const char* model = k_weapon_info.count(global.m_gloves_idx) ? k_weapon_info.at(global.m_gloves_idx).model : nullptr;
			char line[400];
			snprintf(line, sizeof(line),
				"[gloves] changer on %d, gloves on %d, glove %d, update pending %d (%.1f s since the last) | config %d, enabled %d"
				" | model %s loaded %d | our glove %d, wearable[0] %d (ours %d) | dead %d, highest entity %d",
				int(global.m_active), int(global.m_glove_changer), global.m_gloves_idx, int(global.m_update_gloves),
				Interfaces::m_pGlobalVars->realtime - lastGloveUpdate, config != nullptr, config && config->m_enabled,
				model ? model : "none", model && Interfaces::m_pModelInfo->GetModelIndex(model) != -1,
				glove_handle.Get() ? glove_handle.GetEntryIndex() : -1, wearables && wearables[0].IsValid() ? wearables[0].GetEntryIndex() : -1, // (its EntIndex is the -1 we set)
				wearables && wearables[0] == glove_handle, int(local->IsDead()), Interfaces::m_pEntList->GetHighestEntityIndex());
			PrintDebugLine(line, Color(180, 160, 255));
			ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
		}

		if ((!global.m_active || !global.m_glove_changer) || global.m_update_gloves) {
			ReleaseThirdPersonGlove(); // also made over a glove the server gave, where glove_handle is empty
			auto glove = glove_handle.Get();
			if (glove) {
				auto networkable = glove->GetClientNetworkable();
				if (networkable) {
					networkable->SetDestroyedOnRecreateEntities();
					networkable->Release();
				}

				glove_handle.Set(nullptr);
				RebuildArms(local); // back to the default gloves (or the new ones, made next update)
			}

			const auto glove_config = GetDataFromIndex(global.m_gloves_idx);
			if ((global.m_update_gloves && Interfaces::m_pGlobalVars->realtime - lastGloveUpdate >= 0.5f) || (glove_config && !glove_config->m_enabled && glove_config->m_executed)) {
				// the glove was released above; GloveChanger makes the new one next update and rebuilds the arms
				if (global.m_update_gloves)
					lastGloveUpdate = Interfaces::m_pGlobalVars->realtime;

				global.m_update_gloves = false;

				if (glove_config)
					glove_config->m_executed = false;
			}
		}
		else if (local && global.m_glove_changer) {
			GloveChanger(local);
		}
		return;
	}

	if ((lastActive && !global.m_active) || (lastKnife && !global.m_knife_idx))
		needFullUpdate = true;
	lastActive = global.m_active;
	lastKnife = global.m_knife_idx;
	if (serverGloveSkinned && (!global.m_active || !global.m_glove_changer)) {
		needFullUpdate = true; // the server's glove gets its own values back
		serverGloveSkinned = false;
	}

	if (!global.m_active)
		return;

	PostDataUpdateStart(local);
}

void CSkinChanger::PostDataUpdateStart(C_CSPlayer* local) {
	if (!local)
		return;

	const auto local_index = local->EntIndex();

	player_info_t player_info;
	if (!Interfaces::m_pEngine->GetPlayerInfo(local_index, &player_info))
		return;

	auto& global = g_Vars.m_global_skin_changer;

	// Handle weapon configs
	{
		auto weapons = local->m_hMyWeapons();
		for (int i = 0; i < 48; ++i) {
			auto weapon = (C_BaseAttributableItem*)weapons[i].Get();
			if (!weapon)
				continue;

			auto& definition_index = weapon->m_Item().m_iItemDefinitionIndex();

			auto idx = is_knife(definition_index) ? global.m_knife_idx : definition_index;
			const auto active_conf = GetDataFromIndex(idx);
			// only with the changer on and the weapon's "Custom skin" ticked (a knife also when another knife model is
			// picked). It used to apply every saved skin, ticked or not, and forced paint kit 0 on the rest, which
			// stripped skins a server plugin gives. Unticking one takes a full update to give the game's values back.
			// Ticked with no skin picked (and no StatTrak) is nothing to apply either
			const bool apply = active_conf && global.m_active
				&& ((active_conf->m_enabled && (active_conf->m_paint_kit || active_conf->m_stat_trak_on))
					|| (is_knife(definition_index) && global.m_knife_idx != 0));
			const SkinValues before = ValuesOf(weapon);
			bool repaint = false;
			if (apply) {
				ApplyConfigOnAttributableItem(weapon, active_conf, player_info.xuid_low);
				active_conf->m_executed = true;
				const SkinValues now = ValuesOf(weapon);
				repaint = NeedsRepaint(before, now);
				if (!repaint && now.statTrak >= 0 && now.statTrak != before.statTrak)
					SetAttribute(weapon, ATTRIBUTE_KILLS, uint32_t(now.statTrak));
			}
			else if (active_conf && active_conf->m_executed) {
				// unticked: only a weapon still wearing our values (ours: item ID -1 and our account) needs the server's
				// back. A newly bought one doesn't, so no hitch; one we skinned, dropped and picked up again does
				active_conf->m_executed = false;
				active_conf->m_stat_trak_written = false; // the full update below takes its counter too
				if (weapon->m_Item().m_iItemIDHigh() == -1 && unsigned(weapon->m_Item().m_iAccountID()) == player_info.xuid_low)
					needFullUpdate = true;
				EraseOverrideIfExistsByIndex(definition_index);
			}
			else {
				EraseOverrideIfExistsByIndex(definition_index);
			}
			const CBaseHandle handle = weapon->GetRefEHandle();
			if (repaint || (g_Vars.misc.resolver_debug && g_Vars.misc.debug_skins
				&& std::find(loggedWeapons.begin(), loggedWeapons.end(), handle) == loggedWeapons.end()))
				freshWeapons.push_back({ handle, before.idHigh, apply, repaint });
		}
	}
	const auto view_model = (C_BaseViewModel*)local->m_hViewModel().Get();
	if (!view_model)
		return;

	const auto view_model_weapon = (C_BaseAttributableItem*)view_model->m_hWeapon().Get();
	if (!view_model_weapon)
		return;

	auto idx = view_model_weapon->m_Item().m_iItemDefinitionIndex();
	if (k_weapon_info.count(idx) > 0) {
		const auto override_info = k_weapon_info.at(idx);
		const auto override_model_index = Interfaces::m_pModelInfo->GetModelIndex(override_info.model);
		view_model->m_nModelIndex() = override_model_index;
	}
}

// The third-person model of each knife we gave another definition. The game copies a weapon's skin onto its world model
// at every update until both have as many materials, and a skin made for our knife never fits the server's model: it
// failed each time ("Failed to set custom material for 'knife_m9_bay' ... w_knife_default_t.mdl"). So whether the knife
// is in hand or not, and by SetModelIndex, which changes the model at once (writing the index waited for an update)
void CSkinChanger::MatchKnifeWorldModels(C_CSPlayer* local) {
	for (int i = 0; i < 48; ++i) {
		const auto weapon = (C_BaseAttributableItem*)local->m_hMyWeapons()[i].Get();
		if (!weapon || weapon->m_Item().m_iItemIDHigh() != -1 || !is_knife(weapon->m_Item().m_iItemDefinitionIndex()))
			continue;
		const auto info = k_weapon_info.find(weapon->m_Item().m_iItemDefinitionIndex());
		const auto world = weapon->m_hWeaponWorldModel().Get();
		if (!world || info == k_weapon_info.end() || !info->second.model)
			continue;
		std::string name = info->second.model;
		if (const auto prefix = name.rfind("/v_"); prefix != std::string::npos)
			name[prefix + 1] = 'w';
		const int index = Interfaces::m_pModelInfo->GetModelIndex(name.c_str());
		if (index != -1 && world->GetModel() != Interfaces::m_pModelInfo->GetModel(index))
			world->SetModelIndex(index);
	}
}

void CSkinChanger::EraseOverrideIfExistsByIndex(const int definition_index) {
	if (k_weapon_info.count(definition_index) <= 0)
		return;

	// We have info about the item not needed to be overridden
	const auto& original_item = k_weapon_info.at(definition_index);
	auto& icon_override_map = m_icon_overrides;

	if (!original_item.icon)
		return;

	const auto override_entry = icon_override_map.find(original_item.icon);

	// We are overriding its icon when not needed
	if (override_entry != end(icon_override_map))
		icon_override_map.erase(override_entry); // Remove the leftover override
}

void CSkinChanger::ApplyConfigOnAttributableItem(C_BaseAttributableItem* attribute, CVariables::skin_changer_data* config, const unsigned xuid_low) {
	if (!attribute)
		return;

	auto& item = attribute->m_Item();
	auto& global = g_Vars.m_global_skin_changer;

	// Force fallback values to be used.
	item.m_iItemIDHigh() = -1;

	// Set the owner of the weapon to our lower XUID. (fixes StatTrak)
	item.m_iAccountID() = xuid_low;

	// "Custom skin" off on a knife with another model picked: that model, plain
	item.m_nFallbackPaintKit() = !config->m_enabled ? 0
		: config->m_filter_paint_kits ? config->m_paint_kit : skin_kits[config->m_paint_kit_no_filter].id;

	item.m_nFallbackSeed() = int(config->m_seed);

	item.m_iEntityQuality() = 0;

	if (config->m_enabled && config->m_stat_trak_on) {
		item.m_nFallbackStatTrak() = std::clamp(int(config->m_stat_trak), 0, 999999); // six digits on the weapon
		config->m_stat_trak_written = true;

		item.m_iEntityQuality() = 9;
	}
	else {
		// no counter: the game only removes one already built with the weapon, so turning ours off takes a full update
		// (only ours: a server plugin's counter would bring the full update back every time)
		if (config->m_stat_trak_written)
			needFullUpdate = true, config->m_stat_trak_written = false;
		item.m_nFallbackStatTrak() = -1;
	}

	if (!config->m_custom_name.empty())
		strncpy_s(item.m_szCustomName(), config->m_custom_name.c_str(), _TRUNCATE);

	item.m_flFallbackWear() = config->m_wear;

	// The weapon list colours a slot by C_EconItemView::GetRarity, which only finds a fallback paint kit once the item's
	// attributes are rebuilt: a picked-up gun showed white while a knife (rare by definition) showed red. Its first test
	// is a rarity override at item + 0x20C (-1 unless set; client.dll 1.36.2.9), so set the skin's rarity there: the
	// game's own sum, definition + kit - 1, is the kit's for a gun and stays 6 for a knife. -1 (none) for no paint
	if (Engine::Displacement.DT_BaseAttributableItem.m_iItemDefinitionIndex - Engine::Displacement.DT_BaseAttributableItem.m_Item == 0x1D8) {
		const int kitId = item.m_nFallbackPaintKit();
		const auto kit = std::find_if(all_skins.begin(), all_skins.end(), [kitId](const paint_kit& k) { return k.id == kitId; });
		const int kitRarity = kitId && kit != all_skins.end() ? kit->rarity : 0;
		*(int*)((uintptr_t)attribute + Engine::Displacement.DT_BaseAttributableItem.m_Item + 0x20C) =
			kitRarity <= 0 ? -1 : is_knife(item.m_iItemDefinitionIndex()) ? 6 : std::min(kitRarity, 7);
	}

	auto& definition_index = item.m_iItemDefinitionIndex();

	auto& icon_override_map = m_icon_overrides;

	bool knife = is_knife(definition_index);

	int definition_override = 0;

	if (knife) {
		definition_override = global.m_knife_idx;

		item.m_iEntityQuality() = 3;
	}
	else if (config->m_definition_index >= GLOVE_STUDDED_BLOODHOUND && config->m_definition_index <= GLOVE_HYDRA)
		definition_override = global.m_gloves_idx;

	if (definition_override && definition_override != definition_index) // We need to override defindex
	{
		// We have info about what we gonna override it to
		if (k_weapon_info.count(definition_override) > 0) {
			const auto replacement_item = &k_weapon_info.at(definition_override);

			// Set the weapon model index -- required for paint kits to work on replacement items after the 29/11/2016 update.
			auto idx = Interfaces::m_pModelInfo->GetModelIndex(replacement_item->model);
			if (idx == -1) // not precached on this server: keep the game's own item and model
				return;

			const auto old_definition_index = definition_index;

			// a glove the server gave is the one on our body: its world model there, as the v_ one has none of the
			// player's bones to follow. First person takes the v_ model from the item definition
			if (!knife && attribute != (C_BaseAttributableItem*)glove_handle.Get())
				idx = WorldModelIndex(definition_override);

			item.m_iItemDefinitionIndex() = definition_override;
			if (idx != -1)
				attribute->SetModelIndex(idx);
			if (old_definition_index == WEAPON_KNIFE_T || old_definition_index == WEAPON_KNIFE_CT)
				swappedKnife = attribute->GetRefEHandle();

			auto networkable = attribute->GetClientNetworkable();
			if (networkable) {
				networkable->PreDataUpdate(0);
			}

			// We didn't override 0, but some actual weapon, that we have data for
			if (old_definition_index) {
				if (k_weapon_info.count(old_definition_index) > 0) {
					const auto original_item = &k_weapon_info.at(old_definition_index);
					if (original_item->icon && replacement_item->icon)
						icon_override_map[original_item->icon] = replacement_item->icon;
				}
			}
		}
	}
	else {
		EraseOverrideIfExistsByIndex(definition_index);
	}

	config->m_executed = false;
}

void CSkinChanger::GloveChanger(C_CSPlayer* local) {
	if (!local || g_Vars.globals.hackUnload) // unloading: ReleaseGloves took them, none made again before the unhook
		return;

	const auto local_index = local->EntIndex();

	player_info_t player_info;
	if (!Interfaces::m_pEngine->GetPlayerInfo(local_index, &player_info))
		return;

	auto& global = g_Vars.m_global_skin_changer;

	// Handle glove config
	{
		const auto wearables = local->m_hMyWearables();

		const auto glove_config = GetDataFromIndex(global.m_gloves_idx);

		if (!glove_config || global.m_gloves_idx == 0 || !wearables) {
			return;
		}

		auto glove = (C_BaseAttributableItem*)wearables[0].Get();

		if (!glove) {
			// Try to get our last created glove
			const auto our_glove = (C_BaseAttributableItem*)glove_handle.Get();
			if (our_glove) // Our glove still exists
			{
				wearables[0] = glove_handle;
				glove = our_glove;
			}
		}

		if (local->IsDead()) {
			// dead: our gloves go (only ours: a glove the server sent is its to free, or its next update finds none)
			ReleaseThirdPersonGlove();
			if (auto ours = (C_BaseAttributableItem*)glove_handle.Get()) {
				auto networkable = ours->GetClientNetworkable();
				if (networkable) {
					networkable->SetDestroyedOnRecreateEntities();
					networkable->Release();
				}
			}

			return;
		}

		// We don't have a glove, but we should
		bool just_created = false;

		// a glove model this server hasn't loaded: the game would fall back to its own, so make none
		if (!glove && (k_weapon_info.count(global.m_gloves_idx) == 0
			|| Interfaces::m_pModelInfo->GetModelIndex(k_weapon_info.at(global.m_gloves_idx).model) == -1))
			return;

		if (!glove) {
			CBaseHandle handle;
			glove = CreateClientWearable(handle, SLOT_GLOVE);
			if (!glove)
				return;

			Vector new_pos = Vector{ 10000.0f, 10000.0f, 10000.f };
			glove->SetAbsOrigin(new_pos);

			wearables[0] = handle;

			// Let's store it in case we somehow lose it.
			glove_handle = wearables[0];

			just_created = true;
		}

		glove_config->m_executed = true;
		if (glove) {
			// m_index -1 marks our client-only glove; a glove the server sent keeps its index (it's only re-skinned)
			serverGloveSkinned = glove != (C_BaseAttributableItem*)glove_handle.Get();
			if (!serverGloveSkinned)
				*(int*)((uintptr_t)glove + 0x64) = -1;
			const SkinValues before = ValuesOf(glove);
			ApplyConfigOnAttributableItem(glove, glove_config, player_info.xuid_low);
			if (serverGloveSkinned && NeedsRepaint(before, ValuesOf(glove))) {
				// the game reads the values only when the glove is created: read them again, and queue its creation update,
				// which gives the glove its new materials
				ClearSkin(glove);
				InitializeAttributes(glove);
				if (auto networkable = glove->GetClientNetworkable())
					networkable->PreDataUpdate(0);
				RebuildArms(local);
			}
			if (just_created) {
				// the wearable attaches to its owner's view model on its creation update, only with an owner and initialized
				glove->m_hOwnerEntity() = local->GetRefEHandle();
				*(bool*)&glove->m_Item().m_bInitialized() = true;
				InitializeAttributes(glove); // its paint: PreDataUpdate only queues, the materials come from here
				RebuildArms(local);
			}
			ThirdPersonGlove(local, glove);
			if (serverGloveSkinned)
				SetHidden(glove, gloveAttached); // ours is on the body: not both
			// its creation update may take our first-person arms down (it clears the view model's arms of the glove slot
			// before deciding it isn't initialized): rebuild them from our glove once that update has run
			if (armsRebuildIn > 0 && --armsRebuildIn == 0)
				RebuildArms(local);

			// what the first-person arms check (client.dll 1.36.2.9 ShouldShowWearable / AddViewmodelArmModel): the glove in
			// m_hMyWearables[0], not a bot (player + 0xB896), its v_ model loaded; and the arm config the rebuild nulls
			static float nextLog = 0.f;
			if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_gloves && Interfaces::m_pGlobalVars->realtime >= nextLog) {
				nextLog = Interfaces::m_pGlobalVars->realtime + 2.f;
				static const auto armConfigAt = Memory::Scan(XorStr("client.dll"), XorStr("83 BF ? ? ? ? 00 0F 85 ? ? ? ? 6A 00 FF 35"));
				const auto wearables = local->m_hMyWearables();
				const char* model = k_weapon_info.count(glove->m_Item().m_iItemDefinitionIndex())
					? k_weapon_info.at(glove->m_Item().m_iItemDefinitionIndex()).model : "?";
				char line[400];
				snprintf(line, sizeof(line),
					"[gloves] ours %d (index %d), wearable[0] is ours %d | item %d, ID high %d, initialized %d, owner ours %d, kit %d"
					" | v_ model %s loaded %d, entity model %d | bot flag %d, arm config %p",
					glove_handle.GetEntryIndex(), *(int*)((uintptr_t)glove + 0x64), wearables && wearables[0] == glove_handle,
					int(glove->m_Item().m_iItemDefinitionIndex()), glove->m_Item().m_iItemIDHigh(),
					int(*(bool*)&glove->m_Item().m_bInitialized()), glove->m_hOwnerEntity() == local->GetRefEHandle(),
					glove->m_Item().m_nFallbackPaintKit(), model, Interfaces::m_pModelInfo->GetModelIndex(model) != -1,
					glove->m_nModelIndex(), int(*(uint8_t*)(uintptr_t(local) + 0xB896)),
					armConfigAt ? *(void**)(uintptr_t(local) + *(int*)(armConfigAt + 2)) : nullptr);
				PrintDebugLine(line, Color(180, 160, 255));
				ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
			}
		}
	}
}

// The third-person glove (client.dll 1.36.2.9; the game's ragdoll glove copy does the same): a second wearable wearing
// the glove's world model, bone-merged to us. Giving the first-person glove that model and parent put the default
// gloves back on the first-person arms (the user, 2026-12-20), so this one is separate and never initialized
// (m_bInitialized 0: its creation update then skips attaching to our view model, which would take the arms over),
// and its paint is copied from the first-person glove once that one has its materials
void CSkinChanger::ThirdPersonGlove(C_CSPlayer* local, C_BaseAttributableItem* glove) {
	auto& global = g_Vars.m_global_skin_changer;
	const auto& sourceMaterials = *(uintptr_t*)(uintptr_t(glove) + 0x9D8 + 0x10); // its material list's count (+0x9E8)
	auto third = (C_BaseAttributableItem*)glove3p_handle.Get();
	if (!third) {
		gloveAttached = false;
		if (!sourceMaterials)
			return;
		const int model = WorldModelIndex(global.m_gloves_idx);
		if (model == -1)
			return;
		CBaseHandle handle;
		third = CreateClientWearable(handle, SLOT_GLOVE_THIRD);
		if (!third)
			return;
		*(int*)((uintptr_t)third + 0x64) = -1;
		glove3p_handle = handle;
		third->SetModelIndex(model);
		if (auto networkable = third->GetClientNetworkable())
			networkable->PreDataUpdate(0);
		third->m_hOwnerEntity() = local->GetRefEHandle();
		FollowEntity(third, local);
		third->m_fEffects() |= 0x80; // EF_BONEMERGE_FASTCULL
		// skin tone from the owner's arm config: renderable (+4) vfunc 38, GetSkin
		const auto renderable = uintptr_t(third) + 4;
		*(int*)(uintptr_t(third) + Engine::Displacement.DT_BaseAnimating.m_nSkin) =
			(*(int(__thiscall**)(void*))(*(uintptr_t*)renderable + 38 * 4))((void*)renderable);
		gloveAttached = true;
		armsRebuildIn = 2;
	}
	// the paint: the first-person glove's materials (its list's vfunc 3 copies them, reference-counted). Every update,
	// as the game swaps that glove's materials in later on its own
	if (sourceMaterials) {
		const auto source = uintptr_t(glove) + 0x9D8;
		(*(void(__thiscall**)(void*, void*))(*(uintptr_t*)source + 0xC))((void*)source, (void*)(uintptr_t(third) + 0x9D8));
	}
}

void CSkinChanger::ReleaseThirdPersonGlove() {
	if (auto third = (C_BaseEntity*)glove3p_handle.Get()) {
		StopFollowingEntity(third);
		if (auto networkable = third->GetClientNetworkable()) {
			networkable->SetDestroyedOnRecreateEntities();
			networkable->Release();
		}
	}
	glove3p_handle.Set(nullptr);
	gloveAttached = false;
}

void CSkinChanger::ThirdPersonGloves(bool renderStart) {
	auto local = C_CSPlayer::GetLocalPlayer();
	if (!renderStart) {
		if (local && savedBody >= 0)
			*(int*)(uintptr_t(local) + Engine::Displacement.DT_BaseAnimating.m_nBody) = savedBody;
		savedBody = -1;
		return;
	}
	auto glove = (C_BaseEntity*)glove3p_handle.Get(); // the third-person one: the first-person glove is never touched
	if (!local || !glove || !gloveAttached)
		return;
	// drawn only in thirdperson: wearables have no first-person hide of their own (ShouldDraw doesn't ask)
	const bool show = gloveAttached && !local->IsDead() && Interfaces::m_pInput->CAM_IsThirdPerson();
	SetHidden(glove, !show);
	if (!show)
		return;
	// the player model's own gloves off for this frame: its "gloves" bodygroup's blank (model 1; studio is part 0, so
	// m_nBody 1). The server sends 0 and prediction resets it each packet, so it's set per frame and given back at its end
	const auto* hdr = Interfaces::m_pModelInfo->GetStudiomodel(local->GetModel());
	if (!hdr || hdr->numbodyparts != 2)
		return;
	const auto part = uintptr_t(hdr) + hdr->bodypartindex + 16; // mstudiobodyparts_t: name index, models, base, index
	if (std::strcmp((const char*)(part + *(int*)part), "gloves") != 0 || *(int*)(part + 4) < 2)
		return;
	int& body = *(int*)(uintptr_t(local) + Engine::Displacement.DT_BaseAnimating.m_nBody);
	savedBody = body;
	body = *(int*)(part + 8); // the part's base: model 1 of it
}

// After the whole network update (FRAME_NET_UPDATE_END): every weapon in it has had its own creation pass by now, so the
// repaints below run once, on finished weapons. (The local player's PostDataUpdate, where the values are written, runs
// before the weapons after it in the packet are created.)
void CSkinChanger::OnNetUpdateEnd() {
	auto& global = g_Vars.m_global_skin_changer;
	auto local = C_CSPlayer::GetLocalPlayer();
	const auto entity = [](CBaseHandle handle) {
		return (C_BaseAttributableItem*)Interfaces::m_pEntList->GetClientEntityFromHandle(handle);
	};
	// client.dll 1.36.2.9: the item view's definition index sits 0x1D8 past m_Item; if not, the layout differs and the
	// material lists aren't where we think, so changes fall back to the full update
	const bool layoutKnown = Engine::Displacement.DT_BaseAttributableItem.m_iItemDefinitionIndex
		- Engine::Displacement.DT_BaseAttributableItem.m_Item == 0x1D8;
	if (local && global.m_active && global.m_knife_idx)
		MatchKnifeWorldModels(local); // before the game copies skins onto world models (render start)
	if (!local || needFullUpdate) {
		freshWeapons.clear();
		statTrakWeapon = CBaseHandle{};
		return;
	}

	// a kill on a StatTrak weapon: its count was raised and written into it (OnKill)
	if (statTrakWeapon.IsValid() && layoutKnown)
		if (auto weapon = entity(statTrakWeapon); weapon && weapon->m_Item().m_iItemIDHigh() == -1
			&& !SetAttribute(weapon, ATTRIBUTE_KILLS, uint32_t(weapon->m_Item().m_nFallbackStatTrak())))
			InitializeAttributes(weapon); // no counter on it yet: add one from the fallback value
	statTrakWeapon = CBaseHandle{};

	// The menu's change: the weapons it changed are in freshWeapons, in this update or the next (the menu can store it
	// after this one's values were written), so nothing is repainted from here
	if (global.m_update_skins && !(global.m_update_gloves && global.m_glove_changer)) {
		viewKeepUntil = Interfaces::m_pGlobalVars->realtime + 2.0f; // any apply can recreate state that resets the view
		if (!layoutKnown)
			needFullUpdate = true;
		global.m_update_skins = false;
	}
	// rebuilt from the values written at the update's start, as the game does for a new weapon. No full update, no
	// hitch, no view snap
	for (const FreshWeapon& fresh : freshWeapons) {
		auto weapon = entity(fresh.handle);
		if (!weapon)
			continue;
		const bool repaint = fresh.repaint && layoutKnown;
		if (repaint)
			RefreshSkin(weapon);

		// [skins]: one line for each weapon when it is first seen, and for each repaint
		if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_skins) {
			if (std::find(loggedWeapons.begin(), loggedWeapons.end(), fresh.handle) == loggedWeapons.end())
				loggedWeapons.push_back(fresh.handle);
			const SkinValues now = ValuesOf(weapon);
			char line[200];
			snprintf(line, sizeof(line), "[skins] item %d (entity %d) | ours %d, kit %d, seed %d | ID high before %d | repainted %d, materials %d",
				now.definition, fresh.handle.GetEntryIndex(), int(fresh.applied), now.paintKit, now.seed, fresh.idHigh, int(repaint),
				reinterpret_cast<C_BaseCombatWeapon*>(weapon)->m_CustomMaterials().Count());
			PrintDebugLine(line, Color(180, 160, 255));
			ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
		}
	}
	freshWeapons.clear();
}

// A new server (or none): last session's switches and pending work mean nothing there. Changes made in the main menu
// are taken as they are, not as "turned off" (that forced a full update on joining)
void CSkinChanger::Reset() {
	lastActive = g_Vars.m_global_skin_changer.m_active;
	lastKnife = g_Vars.m_global_skin_changer.m_knife_idx;
	needFullUpdate = false;
	serverGloveSkinned = false;
	freshWeapons.clear();
	loggedWeapons.clear();
	statTrakWeapon = CBaseHandle{};
	swappedKnife = CBaseHandle{};
	glove3p_handle.Set(nullptr); // the engine dropped the entities with the connection
	gloveAttached = false;
}

void CSkinChanger::OnKill(const char* killWeapon, int victim) {
	auto& global = g_Vars.m_global_skin_changer;
	auto local = C_CSPlayer::GetLocalPlayer();
	if (!global.m_active || !local)
		return;
	auto weapon = (C_BaseAttributableItem*)local->m_hActiveWeapon().Get();
	if (!weapon || !killWeapon)
		return;
	// not a teammate
	if (auto* dead = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(victim); !dead || dead->m_iTeamNum() == local->m_iTeamNum())
		return;
	// the weapon that killed, not whatever is in hand by the time the event arrives (a grenade's kill, a quick switch).
	// The event names the server's item ("ssg08", "usp_silencer", "knife_t"): our knife model is ours alone, so any knife
	const int definition = weapon->m_Item().m_iItemDefinitionIndex();
	if (is_knife(definition)) {
		if (!std::strstr(killWeapon, "knife") && !std::strstr(killWeapon, "bayonet"))
			return;
	}
	else {
		const auto item = std::find_if(weapon_skins.begin(), weapon_skins.end(), [definition](const auto& i) { return i.id == definition; });
		if (item == weapon_skins.end() || std::strcmp(item->name.data() + (std::strncmp(item->name.data(), "weapon_", 7) ? 0 : 7), killWeapon))
			return;
	}
	auto* config = GetDataFromIndex(is_knife(definition) ? global.m_knife_idx : definition);
	if (!config || !config->m_enabled || !config->m_stat_trak_on)
		return;
	config->m_stat_trak = float(std::min(int(config->m_stat_trak) + 1, 999999));
	// written now too: the event can come after this update's start, where the config is written into the weapon
	weapon->m_Item().m_nFallbackStatTrak() = int(config->m_stat_trak);
	statTrakWeapon = weapon->GetRefEHandle();
	global.m_kills_changed = true;
}

// Rebuild one weapon's skin from the fallback values already written into it, the way the game builds a new weapon's:
// its own and its item's material lists released and emptied, then the CREATED updates. client.dll 1.36.2.9:
// C_WeaponCSBase::PostDataUpdate(CREATED) runs InitializeAttributes, which reads the fallback paint kit, seed, wear and
// StatTrak and rebuilds the item's materials only while its list is empty; OnDataChanged(CREATED) copies them onto
// the weapon only while m_bCustomMaterialInitialized is false and its own list is empty. (Fatality 2018 has the same
// steps, commented out.)
void CSkinChanger::RefreshSkin(C_BaseAttributableItem* weapon) {
	ClearSkin(weapon);
	reinterpret_cast<C_BaseCombatWeapon*>(weapon)->m_bCustomMaterialInitialized() = false;
	if (auto networkable = weapon->GetClientNetworkable()) {
		networkable->PostDataUpdate(0); // DATA_UPDATE_CREATED
		networkable->OnDataChanged(0);
	}
}

void CSkinChanger::SequenceProxyFn(CRecvProxyData* proxy_data_const, void* entity, void* output) {
	auto skins = (CSkinChanger*)Get();
	if (skins && skins->m_sequence_hook) {
		auto original_fn = skins->m_sequence_hook->GetOriginalFunction();

		// Remove the constness from the proxy data allowing us to make changes.
		const auto proxy_data = const_cast<CRecvProxyData*>(proxy_data_const);

		const auto view_model = static_cast<C_BaseViewModel*>(entity);

		skins->DoSequenceRemapping(proxy_data, view_model);

		// Call the original function with our edited data.
		original_fn(proxy_data_const, entity, output);
	}
}

void CSkinChanger::DoSequenceRemapping(CRecvProxyData* data, C_BaseViewModel* entity) {
	auto local = C_CSPlayer::GetLocalPlayer();
	if (!local || local->IsDead())
		return;

	const auto owner = entity->m_hOwner().Get();
	if (owner != local)
		return;

	const auto view_model_weapon = entity->m_hWeapon().Get();
	if (!view_model_weapon)
		return;

	// only a knife we swapped in: the remap assumes the default knife's sequences, and shifted a real one a server gives
	const auto& global = g_Vars.m_global_skin_changer;
	if (!global.m_active || !global.m_knife_idx || view_model_weapon->GetRefEHandle() != swappedKnife)
		return;

	auto idx = view_model_weapon->m_Item().m_iItemDefinitionIndex();
	if (k_weapon_info.count(idx) <= 0)
		return;

	const auto weapon_info = &k_weapon_info.at(idx);

	if (weapon_info) {
		const auto override_model = weapon_info->model;

		auto& sequence = data->m_Value.m_Int;
		sequence = GetNewAnimation(hash_32_fnv1a_const(override_model), sequence, entity);
	}
}

int CSkinChanger::GetNewAnimation(const uint32_t model, const int sequence, C_BaseViewModel* viewModel) {

	// This only fixes if the original knife was a default knife.
	// The best would be having a function that converts original knife's sequence
	// into some generic enum, then another function that generates a sequence
	// from the sequences of the new knife. I won't write that.
	enum ESequence {
		SEQUENCE_DEFAULT_DRAW = 0,
		SEQUENCE_DEFAULT_IDLE1 = 1,
		SEQUENCE_DEFAULT_IDLE2 = 2,
		SEQUENCE_DEFAULT_LIGHT_MISS1 = 3,
		SEQUENCE_DEFAULT_LIGHT_MISS2 = 4,
		SEQUENCE_DEFAULT_HEAVY_MISS1 = 9,
		SEQUENCE_DEFAULT_HEAVY_HIT1 = 10,
		SEQUENCE_DEFAULT_HEAVY_BACKSTAB = 11,
		SEQUENCE_DEFAULT_LOOKAT01 = 12,

		SEQUENCE_BUTTERFLY_DRAW = 0,
		SEQUENCE_BUTTERFLY_DRAW2 = 1,
		SEQUENCE_BUTTERFLY_LOOKAT01 = 13,
		SEQUENCE_BUTTERFLY_LOOKAT03 = 15,

		SEQUENCE_FALCHION_IDLE1 = 1,
		SEQUENCE_FALCHION_HEAVY_MISS1 = 8,
		SEQUENCE_FALCHION_HEAVY_MISS1_NOFLIP = 9,
		SEQUENCE_FALCHION_LOOKAT01 = 12,
		SEQUENCE_FALCHION_LOOKAT02 = 13,

		SEQUENCE_DAGGERS_IDLE1 = 1,
		SEQUENCE_DAGGERS_LIGHT_MISS1 = 2,
		SEQUENCE_DAGGERS_LIGHT_MISS5 = 6,
		SEQUENCE_DAGGERS_HEAVY_MISS2 = 11,
		SEQUENCE_DAGGERS_HEAVY_MISS1 = 12,

		SEQUENCE_BOWIE_IDLE1 = 1,
	};

	auto random_sequence = [](const int low, const int high) -> int {
		return rand() % (high - low + 1) + low;
	};

	// Hashes for best performance.
	switch (model) {
	case hash_32_fnv1a_const(("models/weapons/v_knife_butterfly.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_DRAW:
			return random_sequence(SEQUENCE_BUTTERFLY_DRAW, SEQUENCE_BUTTERFLY_DRAW2);
		case SEQUENCE_DEFAULT_LOOKAT01:
			return random_sequence(SEQUENCE_BUTTERFLY_LOOKAT01, SEQUENCE_BUTTERFLY_LOOKAT03);
		default:
			return sequence + 1;
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_falchion_advanced.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_IDLE2:
			return SEQUENCE_FALCHION_IDLE1;
		case SEQUENCE_DEFAULT_HEAVY_MISS1:
			return random_sequence(SEQUENCE_FALCHION_HEAVY_MISS1, SEQUENCE_FALCHION_HEAVY_MISS1_NOFLIP);
		case SEQUENCE_DEFAULT_LOOKAT01:
			return random_sequence(SEQUENCE_FALCHION_LOOKAT01, SEQUENCE_FALCHION_LOOKAT02);
		case SEQUENCE_DEFAULT_DRAW:
		case SEQUENCE_DEFAULT_IDLE1:
			return sequence;
		default:
			return sequence - 1;
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_push.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_IDLE2:
			return SEQUENCE_DAGGERS_IDLE1;
		case SEQUENCE_DEFAULT_LIGHT_MISS1:
		case SEQUENCE_DEFAULT_LIGHT_MISS2:
			return random_sequence(SEQUENCE_DAGGERS_LIGHT_MISS1, SEQUENCE_DAGGERS_LIGHT_MISS5);
		case SEQUENCE_DEFAULT_HEAVY_MISS1:
			return random_sequence(SEQUENCE_DAGGERS_HEAVY_MISS2, SEQUENCE_DAGGERS_HEAVY_MISS1);
		case SEQUENCE_DEFAULT_HEAVY_HIT1:
		case SEQUENCE_DEFAULT_HEAVY_BACKSTAB:
		case SEQUENCE_DEFAULT_LOOKAT01:
			return sequence + 3;
		case SEQUENCE_DEFAULT_DRAW:
		case SEQUENCE_DEFAULT_IDLE1:
			return sequence;
		default:
			return sequence + 2;
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_survival_bowie.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_DRAW:
		case SEQUENCE_DEFAULT_IDLE1:
			return sequence;
		case SEQUENCE_DEFAULT_IDLE2:
			return SEQUENCE_BOWIE_IDLE1;
		default:
			return sequence - 1;
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_ursus.mdl")):
	case hash_32_fnv1a_const(("models/weapons/v_knife_skeleton.mdl")):
	case hash_32_fnv1a_const(("models/weapons/v_knife_outdoor.mdl")):
	case hash_32_fnv1a_const(("models/weapons/v_knife_canis.mdl")):
	case hash_32_fnv1a_const(("models/weapons/v_knife_cord.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_DRAW:
			return random_sequence(SEQUENCE_BUTTERFLY_DRAW, SEQUENCE_BUTTERFLY_DRAW2);
		case SEQUENCE_DEFAULT_LOOKAT01:
			return random_sequence(SEQUENCE_BUTTERFLY_LOOKAT01, 14);
		default:
			return sequence + 1;
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_stiletto.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_LOOKAT01:
			return random_sequence(12, 13);
		}
	}
	case hash_32_fnv1a_const(("models/weapons/v_knife_widowmaker.mdl")):
	{
		switch (sequence) {
		case SEQUENCE_DEFAULT_LOOKAT01:
			return random_sequence(14, 15);
		}
	}

	default:
		return sequence;
	}
}

CVariables::skin_changer_data* CSkinChanger::GetDataFromIndex(int idx) {
	auto& skin_data = g_Vars.m_skin_changer;
	for (size_t i = 0u; i < skin_data.Size(); ++i) {
		auto skin = skin_data[i];
		if (skin->m_definition_index == idx)
			return skin;
	}
	return nullptr;
}

