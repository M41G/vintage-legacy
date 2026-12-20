#include "CChams.hpp"
#include "../../source.hpp"
#include <fstream>
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/IMaterialSystem.hpp"
#include "../../SDK/CVariables.hpp"
#include "../Rage/LagCompensation.hpp"
#include "../Game/SetupBones.hpp"
#include "../../Hooking/hooked.hpp"
#include "../../SDK/displacement.hpp"
#include "../Rage/ShotInformation.hpp"
#include "../Game/Prediction.hpp"

extern C_AnimationLayer FakeAnimLayers[13];

#pragma optimize( "", off )

namespace Interfaces
{
	enum ChamsMaterials {
		MATERIAL_OFF = 0,
		MATERIAL_FLAT = 1,
		MATERIAL_REGULAR,
		MATERIAL_GLOW,
		MATERIAL_OUTLINE,
		MATERIAL_SHINY,
		MATERIAL_METALLIC,
		MATERIAL_CRYSTAL,
	};

	// Turns a rendered skeleton about the player's origin by `degrees` of yaw: the same
	// pose, facing another way. Draws the local player where the server's LBY has them.
	void RotateBonesAboutZ(const matrix3x4_t* bones, matrix3x4_t* out, int count, const Vector& origin, float degrees) {
		const float radians = degrees * 3.14159265f / 180.0f;
		const float c = std::cos(radians), s = std::sin(radians);

		for (int i = 0; i < count; ++i) {
			const auto& in = bones[i].m;
			auto& rotated = out[i].m;

			for (int column = 0; column < 3; ++column) {
				rotated[0][column] = c * in[0][column] - s * in[1][column];
				rotated[1][column] = s * in[0][column] + c * in[1][column];
				rotated[2][column] = in[2][column];
			}

			const float x = in[0][3] - origin.x, y = in[1][3] - origin.y;
			rotated[0][3] = origin.x + c * x - s * y;
			rotated[1][3] = origin.y + s * x + c * y;
			rotated[2][3] = in[2][3];
		}
	}

	struct C_HitMatrixEntry {
		int ent_index;
		ModelRenderInfo_t info;
		DrawModelState_t state;
		matrix3x4_t pBoneToWorld[128] = { };
		float time;
		matrix3x4_t model_to_world;
	};

	class CChams : public IChams {
	public:
		void OnDrawModel(void* ECX, IMatRenderContext* MatRenderContext, DrawModelState_t& DrawModelState, ModelRenderInfo_t& RenderInfo, matrix3x4_t* pBoneToWorld) override;
		void DrawModel(void* ECX, IMatRenderContext* MatRenderContext, DrawModelState_t& DrawModelState, ModelRenderInfo_t& RenderInfo, matrix3x4_t* pBoneToWorld) override;
		bool GetBacktrackMatrix(C_CSPlayer* player, matrix3x4_t* out);
		void OnPostScreenEffects() override;
		bool IsVisibleScan(C_CSPlayer* player);	  virtual void AddHitmatrix(C_CSPlayer* player, matrix3x4_t* bones);

		CChams();
		~CChams();

		// OverrideMaterial on these texture indices only (OVERRIDE_SELECTIVE), and m_selectiveHide not drawn (-1: none)
		int m_selective[3] = {};
		int m_selectiveCount = 0;
		int m_selectiveHide[3] = {}; // and these not drawn in the pass
		int m_selectiveHideCount = 0;

		virtual bool CreateMaterials() {
			if (m_bInit)
				return true;
			// while setup keeps failing (a lookup coming back as the error material) this ran on every model draw: three
			// file writes and six lookups each time, hundreds a frame. Once a second at most; the files written once
			static float s_nextTry = 0.f;
			static bool s_filesWritten = false;
			const float now = Interfaces::m_pGlobalVars->realtime;
			if (now < s_nextTry && now > s_nextTry - 2.f)
				return false;
			s_nextTry = now + 1.f;

			m_matRegular = Interfaces::m_pMatSystem->FindMaterial(("debug/debugambientcube"), nullptr);
			m_matFlat = Interfaces::m_pMatSystem->FindMaterial(("debug/debugdrawflat"), nullptr);
			m_matGlow = Interfaces::m_pMatSystem->FindMaterial(("dev/glow_armsrace"), nullptr);

			if (!s_filesWritten)
			std::ofstream("csgo\\materials\\pdr_shine.vmt") << R"#("VertexLitGeneric"
			{
					"$basetexture" "vgui/white_additive"
					"$ignorez"      "0"
					"$phong"        "1"
					"$BasemapAlphaPhongMask"        "1"
					"$phongexponent" "15"
					"$normalmapalphaenvmask" "1"
					"$envmap"       "env_cubemap"
					"$envmaptint"   "[0.6 0.6 0.6]"
					"$phongboost"   "[0.6 0.6 0.6]"
					"phongfresnelranges"   "[0.5 0.5 1.0]"
					"$nofog"        "1"
					"$model"        "1"
					"$nocull"       "0"
					"$selfillum"    "1"
					"$halflambert"  "1"
					"$znearer"      "0"
					"$flat"         "1"
			}
			)#";

			m_matShiny = Interfaces::m_pMatSystem->FindMaterial(XorStr("pdr_shine"), TEXTURE_GROUP_MODEL);

			if (!s_filesWritten)
			std::ofstream("csgo\\materials\\pdr_metallic.vmt") << R"#("VertexLitGeneric"
			{
					"$basetexture"   "vgui/white"
					"$envmap"        "env_cubemap"
					"$envmaptint"    "[1 1 1]"
					"$envmapfresnel" "1"
					"$phong"         "1"
					"$phongexponent" "25"
					"$phongboost"    "3"
					"$model"         "1"
					"$halflambert"   "1"
					"$nofog"         "1"
			}
			)#";
			m_matMetallic = Interfaces::m_pMatSystem->FindMaterial(XorStr("pdr_metallic"), TEXTURE_GROUP_MODEL);

			if (!s_filesWritten)
			std::ofstream("csgo\\materials\\pdr_crystal.vmt") << R"#("VertexLitGeneric"
			{
					"$basetexture" "vgui/white_additive"
					"$bumpmap"     "models/weapons/customization/materials/origamil_camo"
					"$model"       "1"
					"$nofog"       "1"
			}
			)#";
			m_matCrystal = Interfaces::m_pMatSystem->FindMaterial(XorStr("pdr_crystal"), TEXTURE_GROUP_MODEL);
			s_filesWritten = true;

			if (!m_matRegular || m_matRegular == nullptr || m_matRegular->IsErrorMaterial())
				return false;

			if (!m_matFlat || m_matFlat == nullptr || m_matFlat->IsErrorMaterial())
				return false;

			if (!m_matGlow || m_matGlow == nullptr || m_matGlow->IsErrorMaterial())
				return false;

			if (!m_matShiny || m_matShiny == nullptr || m_matShiny->IsErrorMaterial())
				return false;

			// the new looks are optional: a missing one falls back to Material (OverrideMaterial)
			if (m_matMetallic && m_matMetallic->IsErrorMaterial())
				m_matMetallic = nullptr;
			if (m_matCrystal && m_matCrystal->IsErrorMaterial())
				m_matCrystal = nullptr;

			// one reference each, held for good: without it SetMaterialVarFlag could crash after a config load. It was
			// taken on every override (several per player per frame) and never released, until the count wrapped
			for (IMaterial* material : { m_matRegular, m_matFlat, m_matGlow, m_matShiny, m_matMetallic, m_matCrystal })
				if (material)
					material->IncrementReferenceCount();

			m_bInit = true;
			return true;
		}

	private:
		void OverrideMaterial(bool ignoreZ, int type, const FloatColor& rgba, float glow_mod = 0, bool wf = false, const FloatColor& pearlescence_clr = FloatColor(1.f, 1.f, 1.f, 1.f), float pearlescence = 30.f, float shine = 100.f); // defaults: Shiny on rows with no shine sliders

		bool m_bInit = false;
		IMaterial* m_matFlat = nullptr;
		IMaterial* m_matRegular = nullptr;
		IMaterial* m_matGlow = nullptr;
		IMaterial* m_matShiny = nullptr;
		IMaterial* m_matMetallic = nullptr;
		IMaterial* m_matCrystal = nullptr;

		std::vector<C_HitMatrixEntry> m_Hitmatrix;
	};

	Encrypted_t<IChams> IChams::Get() {
		static CChams instance;
		return &instance;
	}

	CChams::CChams() {

	}

	CChams::~CChams() {

	}

	void CChams::OnPostScreenEffects() {
		auto pLocal = C_CSPlayer::GetLocalPlayer();

		if (!g_Vars.globals.HackIsReady || !Interfaces::m_pEngine->IsConnected() || !Interfaces::m_pEngine->IsInGame() || !pLocal) {
			m_Hitmatrix.clear();
			return;
		}

		if (m_Hitmatrix.empty())
			return;

		if (!Interfaces::m_pStudioRender.IsValid())
			return;

		auto ctx = Interfaces::m_pMatSystem->GetRenderContext();

		if (!ctx)
			return;

		auto DrawModelRebuild = [&](C_HitMatrixEntry it) -> void {
			if (!g_Vars.r_drawmodelstatsoverlay)
				return;

			DrawModelResults_t results;
			DrawModelInfo_t info;
			ColorMeshInfo_t* pColorMeshes = NULL;
			info.m_bStaticLighting = false;
			info.m_pStudioHdr = it.state.m_pStudioHdr;
			info.m_pHardwareData = it.state.m_pStudioHWData;
			info.m_Skin = it.info.skin;
			info.m_Body = it.info.body;
			info.m_HitboxSet = it.info.hitboxset;
			info.m_pClientEntity = (IClientRenderable*)it.state.m_pRenderable;
			info.m_Lod = it.state.m_lod;
			info.m_pColorMeshes = pColorMeshes;

			bool bShadowDepth = (it.info.flags & STUDIO_SHADOWDEPTHTEXTURE) != 0;

			// Don't do decals if shadow depth mapping...
			info.m_Decals = bShadowDepth ? STUDIORENDER_DECAL_INVALID : it.state.m_decals;

			// Sets up flexes
			float* pFlexWeights = NULL;
			float* pFlexDelayedWeights = NULL;

			int overlayVal = g_Vars.r_drawmodelstatsoverlay->GetInt();
			int drawFlags = it.state.m_drawFlags;

			if (bShadowDepth) {
				drawFlags |= STUDIORENDER_DRAW_OPAQUE_ONLY;
				drawFlags |= STUDIORENDER_SHADOWDEPTHTEXTURE;
			}

			if (overlayVal && !bShadowDepth) {
				drawFlags |= STUDIORENDER_DRAW_GET_PERF_STATS;
			}

			Interfaces::m_pStudioRender->DrawModel(&results, &info, it.pBoneToWorld, pFlexWeights, pFlexDelayedWeights, it.info.origin, drawFlags);
			Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr);
		};

		auto it = m_Hitmatrix.begin();
		while (it != m_Hitmatrix.end()) {
			// expiry first, so an entry that can't be drawn still goes. It fades over its whole life, as the server's
			// sv_showlagcompensation boxes do, gone at its expire time
			const float life = (std::max)(g_Vars.esp.hitmatrix_time, 0.1f);
			const float alpha = (std::min)(1.f, (it->time - Interfaces::m_pGlobalVars->realtime) / life); // capped: the slider can drop mid-fade
			if (alpha <= 0.0f) {
				it = m_Hitmatrix.erase(it);
				continue;
			}

			// the entry points at its own matrix, and the vector moves entries when it grows or erases
			it->info.pModelToWorld = &it->model_to_world;
			it->state.m_pModelToWorld = &it->model_to_world;
			if (!it->state.m_pRenderable || !it->state.m_pStudioHdr || !it->state.m_pStudioHWData || !it->info.pRenderable || !it->info.pModel) {
				++it;
				continue;
			}

			// a ghost of the pose we shot at: a faint body and a glowing rim in the shot chams colour, seen through walls
			auto body = g_Vars.esp.hitmatrix_color;
			body.a *= alpha * 0.25f;
			OverrideMaterial(true, MATERIAL_FLAT, body);
			DrawModelRebuild(*it);

			auto rim = g_Vars.esp.hitmatrix_color;
			rim.a *= alpha;
			OverrideMaterial(true, MATERIAL_GLOW, rim, 4.0f);
			DrawModelRebuild(*it);

			++it;
		}
	}

	void CChams::AddHitmatrix(C_CSPlayer* player, matrix3x4_t* bones) {
		if (!player || !bones)
			return;

		// checked before adding: an entry that couldn't be drawn was never erased either
		auto renderable = player->GetClientRenderable();
		if (!renderable)
			return;
		auto model = player->GetModel();
		if (!model)
			return;
		auto hdr = *(studiohdr_t**)(player->m_pStudioHdr());
		if (!hdr)
			return;

		auto& hit = m_Hitmatrix.emplace_back();

		std::memcpy(hit.pBoneToWorld, bones, std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));
		hit.time = Interfaces::m_pGlobalVars->realtime + g_Vars.esp.hitmatrix_time;

		static int m_nSkin = SDK::Memory::FindInDataMap(player->GetPredDescMap(), XorStr("m_nSkin"));
		static int m_nBody = SDK::Memory::FindInDataMap(player->GetPredDescMap(), XorStr("m_nBody"));

		hit.info.origin = player->GetAbsOrigin();
		hit.info.angles = player->GetAbsAngles();

		hit.state.m_pStudioHdr = hdr;
		hit.state.m_pStudioHWData = Interfaces::m_pMDLCache->GetHardwareData(model->studio);
		hit.state.m_pRenderable = renderable;
		hit.state.m_drawFlags = 0;

		hit.info.pRenderable = renderable;
		hit.info.pModel = model;
		hit.info.pLightingOffset = nullptr;
		hit.info.pLightingOrigin = nullptr;
		hit.info.hitboxset = player->m_nHitboxSet();
		hit.info.skin = *(int*)(uintptr_t(player) + m_nSkin);
		hit.info.body = *(int*)(uintptr_t(player) + m_nBody);
		hit.info.entity_index = player->m_entIndex;
		hit.info.instance = Memory::VCall<ModelInstanceHandle_t(__thiscall*)(void*) >(renderable, 30u)(renderable);
		hit.info.flags = 0x1;

		hit.info.pModelToWorld = &hit.model_to_world;
		hit.state.m_pModelToWorld = &hit.model_to_world;

		hit.model_to_world.AngleMatrix(hit.info.angles, hit.info.origin);
	}

	void CChams::OverrideMaterial(bool ignoreZ, int type, const FloatColor& rgba, float glow_mod, bool wf, const FloatColor& pearlescence_clr, float pearlescence, float shine) {
		IMaterial* material = nullptr;

		switch (type) {
		case MATERIAL_OFF: break;
		case MATERIAL_FLAT:
			material = m_matFlat; break;
		case MATERIAL_REGULAR:
			material = m_matRegular; break;
		case MATERIAL_GLOW:
		case MATERIAL_OUTLINE:
			material = m_matGlow; break;
		case MATERIAL_SHINY:
			material = m_matShiny; break;
		case MATERIAL_METALLIC:
			material = m_matMetallic ? m_matMetallic : m_matRegular; break;
		case MATERIAL_CRYSTAL:
			material = m_matCrystal ? m_matCrystal : m_matRegular; break;
		}

		if (!material) {
			Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr);
			return;
		}

		material->SetMaterialVarFlag(MATERIAL_VAR_IGNOREZ, ignoreZ);
		material->SetMaterialVarFlag(MATERIAL_VAR_WIREFRAME, wf);

		if (type == MATERIAL_GLOW) {
			auto tint = material->FindVar(XorStr("$envmaptint"), nullptr);
			if (tint)
				tint->SetVecValue(rgba.r,
					rgba.g,
					rgba.b);

			auto alpha = material->FindVar(XorStr("$alpha"), nullptr);
			if (alpha)
				alpha->SetFloatValue(rgba.a);

			auto envmap = material->FindVar(XorStr("$envmapfresnelminmaxexp"), nullptr);
			if (envmap)
				envmap->SetVecValue(0.f, 1.f, glow_mod);
		}
		else if (type == MATERIAL_OUTLINE) {
			auto tint = material->FindVar(XorStr("$envmaptint"), nullptr);
			if (tint)
				tint->SetVecValue(rgba.r,
					rgba.g,
					rgba.b);

			auto alpha = material->FindVar(XorStr("$alpha"), nullptr);
			if (alpha)
				alpha->SetFloatValue(rgba.a);

			auto envmap = material->FindVar(XorStr("$envmapfresnelminmaxexp"), nullptr);
			if (envmap)
				envmap->SetVecValue(0.f, 1.f, 8.0f);
		}
		else if (type == MATERIAL_SHINY) {
			material->AlphaModulate(rgba.a);
			material->ColorModulate(rgba.r, rgba.g, rgba.b);

			auto tint = material->FindVar(XorStr("$envmaptint"), nullptr);
			if (tint)
				tint->SetVecValue(pearlescence_clr.r * (pearlescence / 100.f),
					pearlescence_clr.g * (pearlescence / 100.f),
					pearlescence_clr.b * (pearlescence / 100.f));

			auto envmap = material->FindVar(XorStr("$phongboost"), nullptr);
			if (envmap)
				envmap->SetVecValue(shine / 100.f, shine / 100.f, shine / 100.f);
		}
		else if (type == MATERIAL_METALLIC) {
			material->AlphaModulate(rgba.a);
			material->ColorModulate(rgba.r, rgba.g, rgba.b);

			// reflections take the chams colour too, so it reads as tinted chrome
			auto tint = material->FindVar(XorStr("$envmaptint"), nullptr);
			if (tint)
				tint->SetVecValue(rgba.r, rgba.g, rgba.b);
		}
		else {
			material->AlphaModulate(
				rgba.a);

			material->ColorModulate(
				rgba.r,
				rgba.g,
				rgba.b);
		}

		// on chosen textures only (m_selective: the glove's, not the arm skin in the same model), else on the whole model
		if (m_selectiveCount || m_selectiveHideCount) {
			Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr);
			for (int i = 0; i < m_selectiveCount; ++i)
				Interfaces::m_pStudioRender->ForcedMaterialOverride(material, 3, m_selective[i]);
			for (int i = 0; i < m_selectiveHideCount; ++i) // NULL for a texture: that mesh isn't drawn in this pass
				Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr, 3, m_selectiveHide[i]);
		}
		else
			Interfaces::m_pStudioRender->ForcedMaterialOverride(material);
	}

	void CChams::DrawModel(void* ECX, IMatRenderContext* MatRenderContext, DrawModelState_t& DrawModelState, ModelRenderInfo_t& RenderInfo, matrix3x4_t* pBoneToWorld) {
		if (!Interfaces::m_pStudioRender.IsValid())
			goto end;

		if (!CreateMaterials())
			goto end;

		//if( !g_Vars.esp.chams_enabled )
		//	goto end_func;

		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || !Interfaces::m_pEngine->IsInGame())
			goto end;

		static float pulse_alpha = 0.f;
		static bool change_alpha = false;

		if (pulse_alpha <= 0.f)
			change_alpha = true;
		else if (pulse_alpha >= 255.f)
			change_alpha = false;

		pulse_alpha = change_alpha ? pulse_alpha + 0.05f : pulse_alpha - 0.05f;

		// STUDIO_SHADOWDEPTHTEXTURE(used for shadows)
		if (RenderInfo.flags & 0x40000000
			|| !RenderInfo.pRenderable
			|| !RenderInfo.pRenderable->GetIClientUnknown()) {
			goto end;
		}

		// already have forced material ( glow outline ) 
		if (g_Vars.globals.m_bInPostScreenEffects
			|| !pBoneToWorld
			|| !RenderInfo.pModel
			//|| RenderInfo.flags == 0x40100001 
			) {
			goto end;
		}

		auto entity = (C_CSPlayer*)(RenderInfo.pRenderable->GetIClientUnknown()->GetBaseEntity());
		if (!entity)
			goto end;

		auto client_class = entity->GetClientClass();
		if (!client_class)
			goto end;

		if (!client_class->m_ClassID)
			goto end;

		if (client_class->m_ClassID == ClassId_t::CBaseAnimating) {
			if (g_Vars.esp.remove_sleeves && strstr(DrawModelState.m_pStudioHdr->szName, XorStr("sleeve")) != nullptr)
				return;
		}

		auto InvalidateMaterial = [&]() -> void {
			Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr);
			m_selectiveCount = m_selectiveHideCount = 0;
		};

		if (g_Vars.esp.chams_attachments) {
			if (client_class->m_ClassID == ClassId_t::CBaseWeaponWorldModel || client_class->m_ClassID == ClassId_t::CBreakableProp) {
				if (!entity)
					goto end;

				// ???
				if (entity->m_nModelIndex() >= 67000000)
					goto end;

				if (client_class->m_ClassID == ClassId_t::CBreakableProp) {
					if (!entity->moveparent().IsValid())
						goto end;
				}

				if (client_class->m_ClassID == ClassId_t::CBaseWeaponWorldModel) {
					if (!entity->m_hCombatWeaponParent().IsValid())
						goto end;
				}

				C_BaseEntity* owner = nullptr;
				if (client_class->m_ClassID == ClassId_t::CBaseWeaponWorldModel) {
					// a valid handle can still resolve to nothing (stale serial): check before reading its owner
					auto parent = (C_CSPlayer*)entity->m_hCombatWeaponParent().Get();
					owner = parent ? (C_CSPlayer*)parent->m_hOwnerEntity().Get() : nullptr;
				}
				else
					owner = (C_CSPlayer*)entity->moveparent().Get();

				if (owner) {
					if (g_Vars.esp.chams_attachments) {
						if (owner->EntIndex() != local->EntIndex())
							goto end;
					}
				}

				int material = g_Vars.esp.attachments_chams_mat;

				OverrideMaterial(false, material, g_Vars.esp.attachments_chams_color, 0.f);
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

				if (g_Vars.esp.chams_attachments_outline) {
					OverrideMaterial(false, MATERIAL_GLOW, g_Vars.esp.chams_attachments_outline_color, std::clamp<float>((100.0f - g_Vars.esp.chams_attachments_outline_value) * 0.2f, 1.f, 20.f), g_Vars.esp.chams_attachments_outline_wireframe);
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				}

				InvalidateMaterial();
				return;
			}
		}

		if (client_class->m_ClassID == ClassId_t::CPredictedViewModel) {
			// the weapon in hand can carry its own chams from the skin changer; what it leaves at 0 follows the global ones
			const CVariables::skin_changer_data* own = nullptr;
			if (const auto weapon = (C_BaseAttributableItem*)((C_BaseViewModel*)entity)->m_hWeapon().Get()) {
				const int definition = weapon->m_Item().m_iItemDefinitionIndex(); // a knife reads as the knife chosen
				for (size_t i = 0; i < g_Vars.m_skin_changer.Size() && !own; ++i)
					if (g_Vars.m_skin_changer[i]->m_definition_index == definition)
						own = g_Vars.m_skin_changer[i];
			}
			const bool ownModel = own && own->m_chams_material > 0, ownOverlay = own && own->m_chams_overlay > 0;
			const bool model   = ownModel ? own->m_chams_material > 1 : g_Vars.esp.chams_weapon;
			const bool overlay = ownOverlay ? own->m_chams_overlay > 1 : g_Vars.esp.chams_weapon && g_Vars.esp.chams_weapon_outline;
			if (!model && !overlay)
				goto end;

			if (model)
				OverrideMaterial(false, ownModel ? own->m_chams_material - 1 : g_Vars.esp.weapon_chams_mat,
				                 ownModel ? own->m_chams_color : g_Vars.esp.weapon_chams_color, 0.f);
			Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

			if (overlay) {
				OverrideMaterial(false, MATERIAL_GLOW, ownOverlay ? own->m_overlay_color : g_Vars.esp.chams_weapon_outline_color,
				                 std::clamp<float>((100.0f - (ownOverlay ? own->m_overlay_strength : g_Vars.esp.chams_weapon_outline_value)) * 0.2f, 1.f, 20.f),
				                 ownOverlay ? own->m_chams_overlay == 3 : g_Vars.esp.chams_weapon_outline_wireframe);
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
			}

			InvalidateMaterial();
			return;
		}
		else if (client_class->m_ClassID == ClassId_t::CBaseAnimating) {
			// the first-person arms: the glove model among them can carry the skin changer's glove chams, as a weapon does;
			// what those leave at 0 (and the bare arms and sleeves) follow the hands chams
			// first-person arm models. A glove model (v_glove_*) is one piece holding the bare arm skin ("bare_arm_*"
			// textures) beside the glove: Arm chams go on the arm skin only, the skin changer's glove chams on the glove
			// only (OVERRIDE_SELECTIVE per texture). Sleeves and other arm models take Arm chams whole
			const char* name = Interfaces::m_pModelInfo->GetModelName(RenderInfo.pModel);
			const bool gloveModel = name && std::strstr(name, "glove");
			const CVariables::skin_changer_data* own = nullptr;
			const auto& skins = g_Vars.m_global_skin_changer;
			if (gloveModel && skins.m_active && skins.m_glove_changer)
				for (size_t i = 0; i < g_Vars.m_skin_changer.Size() && !own; ++i)
					if (g_Vars.m_skin_changer[i]->m_definition_index == skins.m_gloves_idx)
						own = g_Vars.m_skin_changer[i];

			int gloveTextures[3], gloveCount = 0, armTexture = -1;
			if (gloveModel) {
				const auto* hdr = DrawModelState.m_pStudioHdr;
				const int skin = RenderInfo.skin > 0 && RenderInfo.skin < hdr->numskinfamilies ? RenderInfo.skin : 0;
				const auto* table = (const short*)(uintptr_t(hdr) + hdr->skinindex) + skin * hdr->numskinref;
				for (int slot = 0; slot < hdr->numskinref && slot < hdr->numtextures; ++slot) {
					const auto texture = uintptr_t(hdr) + hdr->textureindex + slot * 0x40; // mstudiotexture_t: name index first
					if (std::strstr((const char*)(texture + *(int*)texture), "bare_arm")) {
						if (armTexture < 0)
							armTexture = table[slot];
					}
					else if (gloveCount < 3)
						gloveTextures[gloveCount++] = table[slot];
				}
			}
			const bool split = gloveCount > 0;
			const int arm[1] = { armTexture };
			const int armCount = armTexture >= 0 ? 1 : 0;
			// the chams on these textures only, those not drawn (-: the rest in their own look)
			const auto select = [&](const int* on, int onCount, const int* hide, int hideCount) {
				std::copy(on, on + onCount, m_selective);
				m_selectiveCount = onCount;
				std::copy(hide, hide + hideCount, m_selectiveHide);
				m_selectiveHideCount = hideCount;
			};
			const auto unselect = [&]() { m_selectiveCount = m_selectiveHideCount = 0; };

			const bool armReachable = !split || armCount; // a glove model without arm skin (full gloves) has none
			const bool gloveChams = own && own->m_chams_material > 1, gloveGlow = own && own->m_chams_overlay > 1;
			const bool armChams = g_Vars.esp.chams_hands && armReachable;
			const bool armGlow = g_Vars.esp.chams_hands && g_Vars.esp.chams_hands_outline && armReachable;
			if (!gloveChams && !armChams && !gloveGlow && !armGlow)
				goto end;

			const auto armMaterial = [&]() { OverrideMaterial(false, g_Vars.esp.hands_chams_mat, g_Vars.esp.hands_chams_color, 0.f); };
			const auto gloveMaterial = [&]() { OverrideMaterial(false, own->m_chams_material - 1, own->m_chams_color, 0.f); };
			// A selective pass draws the meshes it doesn't override with the model's plain materials, not the glove skin the
			// game generated for this entity (the glove came out chrome under Arm chams: its plain material is black with an
			// envmap). So the model is drawn in its own look first, then each part's chams over it, the other part hidden
			if (!split) {
				if (armChams)
					armMaterial();
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
			}
			else {
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				if (gloveChams) {
					select(gloveTextures, gloveCount, arm, armCount), gloveMaterial();
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				}
				if (armChams) {
					select(arm, armCount, gloveTextures, gloveCount), armMaterial();
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				}
			}
			unselect();
			Interfaces::m_pStudioRender->ForcedMaterialOverride(nullptr); // the glows below start from the plain state

			// the glows, each on its own part, depth-tested: an overlay with ignore-Z drew the hand through the gun
			if (split && gloveGlow) {
				select(gloveTextures, gloveCount, arm, armCount);
				OverrideMaterial(false, MATERIAL_GLOW, own->m_overlay_color, std::clamp<float>((100.0f - own->m_overlay_strength) * 0.2f, 1.f, 20.f),
				                 own->m_chams_overlay == 3);
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				unselect();
			}
			if (armGlow) {
				if (split)
					select(arm, armCount, gloveTextures, gloveCount);
				OverrideMaterial(false, MATERIAL_GLOW, g_Vars.esp.chams_hands_outline_color,
				                 std::clamp<float>((100.0f - g_Vars.esp.chams_hands_outline_value) * 0.2f, 1.f, 20.f), g_Vars.esp.chams_hands_outline_wireframe);
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				unselect();
			}

			InvalidateMaterial();
			return;
		}
		else if (entity && entity->IsPlayer() && !entity->IsDormant() && !entity->IsDead() && entity->m_entIndex >= 1 && entity->m_entIndex <= Interfaces::m_pGlobalVars->maxClients || entity->GetClientClass()->m_ClassID == ClassId_t::CCSRagdoll) {
			bool is_local_player = false, is_enemy = false, is_teammate = false;
			if (entity->EntIndex() == local->EntIndex())
				is_local_player = true;
			else if (entity->m_iTeamNum() != local->m_iTeamNum())
				is_enemy = true;
			else
				is_teammate = true;

			if (entity == local) {
				if (g_Vars.esp.blur_in_scoped && Interfaces::m_pInput->CAM_IsThirdPerson()) {
					if (local && !local->IsDead() && local->m_bIsScoped()) {
						Interfaces::m_pRenderView->SetBlend(g_Vars.esp.blur_in_scoped_value / 100.f);
					}
				}
			}

			bool ragdoll = entity->GetClientClass()->m_ClassID == ClassId_t::CCSRagdoll;
			// bodies draw as the game draws them: every branch below skipped them, so no body was ever shown
			if (ragdoll) {
				InvalidateMaterial();
				Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				return;
			}

			auto vis = is_teammate ? g_Vars.esp.team_chams_color_vis : g_Vars.esp.enemy_chams_color_vis;
			auto xqz = is_teammate ? g_Vars.esp.team_chams_color_xqz : g_Vars.esp.enemy_chams_color_xqz;
			bool should_xqz = is_teammate ? g_Vars.esp.team_chams_xqz : g_Vars.esp.enemy_chams_xqz;
			bool should_vis = is_teammate ? g_Vars.esp.team_chams_vis : g_Vars.esp.enemy_chams_vis;
			if (is_local_player) {
				//set local player ghost chams
				static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
				bool invalid = g_GameRules && Engine::GameRulesBool(0x20) || (entity->m_fFlags() & (1 << 6));

				// ghost: this frame's pose turned to the fake (the sent yaw enemies see) or to the server's
				// LBY, drawn first so the real model sits on top; skipped while the two line up
				const bool ghostIsLby = g_Vars.esp.chams_ghost_mode == 1;
				const float ghostTarget = ghostIsLby ? entity->m_flLowerBodyYawTarget() : g_Vars.globals.m_FakeAngles.y;
				// turned by the head's yaw (the anim state's eye yaw), not the feet's (abs yaw): the head sits up to 58 off
				// the feet while the LBY breaker runs, and the ghost's head landed that far from the fake, on the real's side
				const auto* ghostState = entity->m_PlayerAnimState();
				// (LBY mode turns by the feet as before: the LBY is where the feet settle, not the head)
				const float shownEyeYaw = ghostState && !ghostIsLby ? ghostState->m_flEyeYaw : entity->GetAbsAngles().y;
				const float ghostYaw = Math::AngleNormalize(ghostTarget - shownEyeYaw);
				const bool ghostHasData = ghostIsLby || g_Vars.antiaim.enabled;
				CStudioHdr* studioHdr = entity->m_pStudioHdr();
				if (g_Vars.esp.chams_ghost && ghostHasData && !invalid && pBoneToWorld && studioHdr && std::abs(ghostYaw) >= 1.0f) {
					constexpr int MAX_BONES = 128;
					matrix3x4_t ghost[MAX_BONES];
					const int boneCount = std::min(studioHdr->_m_pStudioHdr->numbones, MAX_BONES);
					RotateBonesAboutZ(pBoneToWorld, ghost, boneCount, entity->GetAbsOrigin(), ghostYaw);

					OverrideMaterial(false, g_Vars.esp.chams_desync_mat, g_Vars.esp.chams_desync_color);
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, ghost);

					if (g_Vars.esp.chams_ghost_outline) {
						OverrideMaterial(false, MATERIAL_GLOW, g_Vars.esp.chams_ghost_outline_color,
							std::clamp<float>((100.0f - g_Vars.esp.chams_ghost_outline_value) * 0.2f, 1.f, 20.f), g_Vars.esp.chams_ghost_outline_wireframe);
						Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, ghost);
					}

					InvalidateMaterial();
				}

				//set local player chams
				if (g_Vars.esp.chams_local) {
					OverrideMaterial(false, g_Vars.esp.chams_local_mat, g_Vars.esp.chams_local_color, 0.f, false,
						g_Vars.esp.chams_local_pearlescence_color, g_Vars.esp.chams_local_pearlescence, g_Vars.esp.chams_local_shine);

					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

					if (g_Vars.esp.chams_local_outline) {
						OverrideMaterial(false, MATERIAL_GLOW, g_Vars.esp.chams_local_outline_color,
							std::clamp<float>((100.0f - g_Vars.esp.chams_local_outline_value) * 0.2f, 1.f, 20.f), g_Vars.esp.chams_local_outline_wireframe);

						Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
					}
				}
				else {
					OverrideMaterial(false, 0, vis);
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				}

				InvalidateMaterial();
				return;
			}
			else if (is_enemy) {
				auto data = Engine::LagCompensation::Get()->GetLagData(entity->m_entIndex);
				if (data.IsValid()) {
					if (g_Vars.esp.chams_history) {
						// start from begin
						matrix3x4_t out[128];
						if (CChams::GetBacktrackMatrix(entity, out)) {
							OverrideMaterial(true, g_Vars.esp.chams_history_mat, g_Vars.esp.chams_history_color);
							Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, out);

							if (g_Vars.esp.chams_history_outline) {
								OverrideMaterial(true, MATERIAL_GLOW, g_Vars.esp.chams_history_outline_color, std::clamp<float>((100.0f - g_Vars.esp.chams_history_outline_value) * 0.2f, 1.f, 20.f));
								Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, out);
							}

							InvalidateMaterial();
						}
					}
				}
				//set enemy chams
				if (g_Vars.esp.chams_enemy) {
					if (!ragdoll) {
						int material = g_Vars.esp.enemy_chams_mat;

						if (should_xqz) {
							OverrideMaterial(true, material, xqz, 0.f, false,
								g_Vars.esp.chams_enemy_pearlescence_color, g_Vars.esp.chams_enemy_pearlescence, g_Vars.esp.chams_enemy_shine);
							Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

							InvalidateMaterial();
						}

						if (should_vis) {
							OverrideMaterial(false, material, vis, 0.f, false,
								g_Vars.esp.chams_enemy_pearlescence_color, g_Vars.esp.chams_enemy_pearlescence, g_Vars.esp.chams_enemy_shine);
							Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

							InvalidateMaterial();
						}

						if (g_Vars.esp.chams_enemy_outline) {
							OverrideMaterial(true, MATERIAL_GLOW, g_Vars.esp.chams_enemy_outline_color,
								std::clamp<float>((100.0f - g_Vars.esp.chams_enemy_outline_value) * 0.2f, 1.f, 20.f), g_Vars.esp.chams_enemy_outline_wireframe);

							Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);

							InvalidateMaterial();
						}
					}
				}
				else {
					if (!ragdoll) {
						InvalidateMaterial();
						Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
					}
				}

				InvalidateMaterial();
				return;
			}
			else if (is_teammate) {

				if (!ragdoll) {
					InvalidateMaterial();
					Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
				}
				return;
			}
		}
	end:
		local = C_CSPlayer::GetLocalPlayer();

		if (!Interfaces::m_pEngine->IsInGame() || !Interfaces::m_pEngine->IsConnected() || !local)
			return;
		else {
			Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
			return;
		}

	end_func:
		Hooked::oDrawModelExecute(ECX, MatRenderContext, DrawModelState, RenderInfo, pBoneToWorld);
		return;

	}

	void CChams::OnDrawModel(void* ECX, IMatRenderContext* MatRenderContext, DrawModelState_t& DrawModelState, ModelRenderInfo_t& RenderInfo, matrix3x4_t* pBoneToWorld) {

	}

	bool CChams::GetBacktrackMatrix(C_CSPlayer* entity, matrix3x4_t* out) {
		if (!entity)
			return false;

		auto data = Engine::LagCompensation::Get()->GetLagData(entity->m_entIndex);
		if (data.IsValid()) {
			// start from begin
			for (auto it = data->m_History.begin(); it != data->m_History.end(); ++it) {
				if (it->player != entity)
					break;

				std::pair< Engine::C_LagRecord*, Engine::C_LagRecord* > last;
				if (Engine::LagCompensation::Get()->IsRecordInBounds(*it, 0.2f, -1, false) && it + 1 != data->m_History.end() && !Engine::LagCompensation::Get()->IsRecordInBounds(*(it + 1), 0.2f, -1, false))
					last = std::make_pair(&*(it + 1), &*it);

				if (!last.first || !last.second)
					continue;

				if (!Interfaces::m_pPrediction->GetUnpredictedGlobals())
					continue;

				const auto& FirstInvalid = last.first;
				const auto& LastInvalid = last.second;

				if (!LastInvalid || !FirstInvalid)
					continue;

				if (LastInvalid->m_flSimulationTime - FirstInvalid->m_flSimulationTime > 0.5f)
					continue;

				//		if( ( FirstInvalid->m_vecOrigin - entity->m_vecOrigin( ) ).Length( ) < 0.1f )
				//			return false;

				const auto NextOrigin = LastInvalid->m_vecOrigin;
				const auto curtime = Interfaces::m_pPrediction->GetUnpredictedGlobals()->curtime;

				const float span = LastInvalid->m_flSimulationTime - FirstInvalid->m_flSimulationTime;
				if (span <= 0.f)
					return false; // equal simtimes: dividing by it made every bone NaN

				auto flDelta = 1.f - (curtime - LastInvalid->m_flInterpolateTime) / span;
				if (flDelta < 0.f || flDelta > 1.f)
					LastInvalid->m_flInterpolateTime = curtime;

				flDelta = 1.f - (curtime - LastInvalid->m_flInterpolateTime) / span;

				const auto lerp = Math::Interpolate(NextOrigin, FirstInvalid->m_vecOrigin, std::clamp(flDelta, 0.f, 1.f));

				matrix3x4_t ret[128];
				memcpy(ret, FirstInvalid->m_BoneMatrix, sizeof(matrix3x4_t[128]));

				for (size_t i{ }; i < 128; ++i) {
					const auto matrix_delta = Math::MatrixGetOrigin(FirstInvalid->m_BoneMatrix[i]) - FirstInvalid->m_vecOrigin;
					Math::MatrixSetOrigin(matrix_delta + lerp, ret[i]);
				}

				memcpy(out, ret, sizeof(matrix3x4_t[128]));
				return true;
			}
		}
		return false; // no record pair crossed the limit (short history): fell off the end, drawing garbage bones
	}
}

#pragma optimize( "", on )