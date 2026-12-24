#include "ShownModel.hpp"
#include "ShownModelMath.hpp"
#include "../../source.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/CVariables.hpp"
#include <cstdlib>
#include <string>

namespace {
	using ShownModelMath::Matrix;
	static_assert(sizeof(Matrix) == sizeof(matrix3x4_t) && ShownModelMath::MAX_BONES == MAXSTUDIOBONES);

	// for this frame only: a map change may unload them
	const model_t* s_model = nullptr;
	const model_t* s_bodyModel = nullptr; // our body's: the pick for the team we died on, whatever team we are on now

	const uint8_t* Bytes(const studiohdr_t* hdr) { return reinterpret_cast<const uint8_t*>(hdr); }

	const studiohdr_t* HeaderOf(const model_t* model) {
		constexpr int MODEL_STUDIO = 3;
		return model && model->type == MODEL_STUDIO ? Interfaces::m_pMDLCache->GetStudioHdr(model->studio) : nullptr;
	}

	// from the real model to the shown one, worked out again when either is another; null when they don't fit
	const ShownModelMath::BoneMap* MapFor(const studiohdr_t* real, const studiohdr_t* shown) {
		// the checksums too: after a map change another model can sit at the same address
		struct Key {
			const studiohdr_t* real;
			const studiohdr_t* shown;
			long realChecksum, shownChecksum;
			bool operator==(const Key&) const = default;
		};
		static Key s_key{};
		static ShownModelMath::BoneMap s_map;
		static bool s_fits = false;
		const Key key{ real, shown, real->checksum, shown->checksum };
		if (!(key == s_key)) {
			s_key = key;
			s_fits = ShownModelMath::MapBones(Bytes(real), Bytes(shown), s_map);
		}
		return s_fits ? &s_map : nullptr;
	}

	enum class Drawn { Other, Us, OurBody };

	C_BaseEntity* EntityOf(const ModelRenderInfo_t& info) {
		const auto unknown = info.pRenderable ? info.pRenderable->GetIClientUnknown() : nullptr;
		return unknown ? (C_BaseEntity*)unknown->GetBaseEntity() : nullptr;
	}

	Drawn WhoIs(C_BaseEntity* entity) {
		C_CSPlayer* const local = C_CSPlayer::GetLocalPlayer();
		if (!entity || !local)
			return Drawn::Other;
		if (entity == local)
			return Drawn::Us;
		const auto clientClass = entity->GetClientClass();
		return clientClass && clientClass->m_ClassID == ClassId_t::CCSRagdoll
			&& (C_CSPlayer*)((CBaseHandle*)(uintptr_t(entity) + Engine::Displacement.DT_CSRagdoll.m_hPlayer))->Get() == local ? Drawn::OurBody : Drawn::Other;
	}

	const model_t* ModelFor(Drawn who) {
		return who == Drawn::Us ? s_model : who == Drawn::OurBody ? s_bodyModel : nullptr;
	}

	// Asked for every frame, so the pointer never outlives a map: a model already loaded is only looked up (engine.dll
	// 0x10136640). One the map didn't bring is read here, once, a short hitch. No entry in the server's list of models
	// (PrecacheModel) and no model index: a draw call needs neither
	const model_t* PickFor(int team) {
		const int pick = ShownModelMath::Choose(team, g_Vars.esp.agent_t, g_Vars.esp.agent_ct);
		return pick ? Interfaces::m_pModelInfo->FindOrLoadModel((std::string(ShownModelMath::MODEL_FOLDER) + ShownModelMath::MODELS[pick] + ".mdl").c_str()) : nullptr;
	}

	// client.dll 1.36.2.9 (0x103ac460, matches once): the game's arms for a player model, found by its name; never null
	struct ArmConfig { const char* model; const char* skin; const char* gloves; const char* sleeves; const char* sleevesOverGloves; };
	const ArmConfig* ArmsOf(const model_t* model) {
		static const auto find = reinterpret_cast<const ArmConfig*(__fastcall*)(const char*)>(Memory::Scan(XorStr("client.dll"),
			XorStr("53 8B D9 56 57 85 DB 74 ? 33 FF 33 F6 0F 1F 00 FF B6")));
		return find ? find(model->szName) : nullptr;
	}
}

void ShownModel::Update(C_CSPlayer* local) {
	s_model = s_bodyModel = nullptr;
	if (!local)
		return;
	static int s_aliveTeam = 0; // noted with the changer off too: it can go on while we're dead
	if (!local->IsDead())
		s_aliveTeam = local->m_iTeamNum();
	if (!g_Vars.esp.agent_changer || g_Vars.globals.hackUnload || !Interfaces::m_pEngine->IsInGame())
		return;
	s_model = PickFor(local->m_iTeamNum());
	s_bodyModel = PickFor(s_aliveTeam);
}

bool ShownModel::Shown() {
	return s_model != nullptr;
}

bool ShownModel::Replace(DrawModelState_t& state, ModelRenderInfo_t& info, const matrix3x4_t* real, matrix3x4_t* bones) {
	if (!s_model && !s_bodyModel || !state.m_pStudioHdr)
		return false;
	const Drawn who = WhoIs(EntityOf(info));
	const model_t* const model = ModelFor(who);
	if (!model || info.pModel == model)
		return false;
	const studiohdr_t* const shown = HeaderOf(model);
	studiohwdata_t* const meshes = shown ? Interfaces::m_pMDLCache->GetHardwareData(model->studio) : nullptr;
	const auto* const map = meshes ? MapFor(state.m_pStudioHdr, shown) : nullptr;
	if (!map)
		return false;

	// A body's bones are only kept up to date where its own mesh needs them (client.dll 0x101997b7). The shown mesh can need
	// others, a thigh's twist bone say, which would stay where the player died: so all of them are asked for
	alignas(16) matrix3x4_t whole[MAXSTUDIOBONES];
	if (who == Drawn::OurBody) {
		if (!info.pRenderable->SetupBones(whole, MAXSTUDIOBONES, BONE_USED_BY_ANYTHING, Interfaces::m_pGlobalVars->curtime))
			return false;
		real = whole;
	}
	ShownModelMath::Pose(*map, reinterpret_cast<const Matrix*>(real), reinterpret_cast<Matrix*>(bones));
	state.m_pStudioHdr = const_cast<studiohdr_t*>(shown);
	state.m_pStudioHWData = meshes;
	state.m_decals = 0; // the blood was put on the real model's mesh
	info.pModel = model;
	if (info.skin >= shown->numskinfamilies)
		info.skin = 0;
	return true;
}

void ShownModel::MatchGloveSkin(const DrawModelState_t& state, ModelRenderInfo_t& info) {
	if (!s_model && !s_bodyModel || !state.m_pStudioHdr)
		return;
	C_BaseEntity* const entity = EntityOf(info);
	const auto clientClass = entity ? entity->GetClientClass() : nullptr;
	if (!clientClass)
		return;
	C_BaseEntity* wearer = nullptr;
	if (clientClass->m_ClassID == ClassId_t::CEconWearable)
		wearer = (C_BaseEntity*)entity->m_hOwnerEntity().Get();
	// a body wears the game's own copy of them: a CEconEntity with no owner, attached to it (client.dll 0x10362720)
	else if (clientClass->m_ClassID == ClassId_t::CEconEntity && WhoIs((C_BaseEntity*)entity->moveparent().Get()) == Drawn::OurBody)
		wearer = (C_BaseEntity*)entity->moveparent().Get();
	const model_t* const model = ModelFor(WhoIs(wearer));
	const studiohdr_t* const shown = HeaderOf(model);
	const CStudioHdr* const hdr = shown ? ((C_BaseAnimating*)wearer)->m_pStudioHdr() : nullptr;
	// the pick can't be shown on every model (Replace): then the server's own is drawn, and its gloves stay as they are
	if (!hdr || !hdr->_m_pStudioHdr || !MapFor(hdr->_m_pStudioHdr, shown))
		return;
	const ArmConfig* const arms = ArmsOf(model);
	if (!arms)
		return;
	const int skin = std::atoi(arms->skin);
	info.skin = skin < state.m_pStudioHdr->numskinfamilies ? skin : 0; // most gloves cover the skin, and have one
}

void ShownModel::PlaceAttachments(C_CSPlayer* local, uint8_t* slots, int count, int stride) {
	constexpr int ANGLES_COMPUTED = 0x4C; // bit 0, cleared with each new matrix (client.dll PutAttachment, 0x1019abf0)
	const CStudioHdr* const hdr = local->m_pStudioHdr();
	const studiohdr_t* const real = hdr ? hdr->_m_pStudioHdr : nullptr;
	const studiohdr_t* const shown = HeaderOf(s_model);
	auto& cache = local->m_CachedBoneData();
	if (!real || !shown || local->GetModel() == s_model || cache.Count() < real->numbones)
		return;
	const auto* const map = MapFor(real, shown);
	if (!map)
		return;

	Matrix bones[MAXSTUDIOBONES];
	ShownModelMath::Pose(*map, reinterpret_cast<const Matrix*>(cache.Base()), bones);
	for (int i = 0; i < count && i < real->numlocalattachments; ++i) {
		uint8_t* const slot = slots + i * stride;
		if (ShownModelMath::PlaceAttachment(Bytes(real), Bytes(shown), i, bones, *reinterpret_cast<Matrix*>(slot)))
			slot[ANGLES_COMPUTED] &= ~1;
	}
}
