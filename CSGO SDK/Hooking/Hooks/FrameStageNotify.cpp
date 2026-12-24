

#include "../Hooked.hpp"
#include "../../Features/Game/Prediction.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include "../../SDK/sdk.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../Features/Visuals/EventLogger.hpp"
#include "../../Features/Visuals/GrenadePrediction.hpp"
#include "../../Features/Visuals/ESP.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Vintage/host.hpp"

// unloading: a render start (weather, fog, shadows, rain alpha) has run since; the render end (tint, sky,
// viewmodel FOV in Miscellaneous::Main) then completes the restore
static bool s_unloadRenderStartRan = false;

void RefreshPlacedPlayers(bool wanted); // ListLeavesInBox.cpp
#include "../../Features/Visuals/ExtendedEsp.hpp"
#include "../../Features/Miscellaneous/SkinChanger.hpp"
#include "../../Features/Miscellaneous/Movement.hpp"
#include "../../Features/Miscellaneous/ServerPose.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/Exploits.hpp"
#include "../../Features/Miscellaneous/Miscellaneous.hpp"
#include "../../Features/Game/SetupBones.hpp"
#include "../../Features/Rage/LagCompensation.hpp"
#include "../../Utils/Threading/threading.h"
#include "../../Features/Rage/AnimationSystem.hpp"
#include "../../Features/Rage/ShotInformation.hpp"
#include "../../Features/Rage/CommandLimit.hpp"
#include "../../Features/Rage/Resolver.hpp"
#include "../../Features/Rage/PlayerList.hpp"
#include "../../Features/Rage/TickbaseShift.hpp"
#include "../../Utils/LogSystem.hpp"
#include "../../Features/Miscellaneous/BulletBeamTracer.hpp"
#include "../../Features/Rage/TickbaseShift.hpp"
#include "../../Features/Visuals/CChams.hpp"
#include "../../Features/Visuals/NadeHelper.hpp"
#include "../../Features/Visuals/ShownPose.hpp"
#include "../../Features/Visuals/ShownModel.hpp"
#include "../../Features/Miscellaneous/WeatherController.hpp"

namespace {
	// Sun shadows (cascaded shadow maps) through the engine's own cl_csm_ cvars: rot_override points the sun our
	// way (x = height above the horizon, y = direction), max_shadow_dist sets how far shadows draw. The map's
	// distance is saved first and put back, with the override off, when this is turned off.
	// off: turned off in the menu, or unloading (the overrides would outlast us until the game restarts)
	void ApplyShadows(bool off) {
		static bool active = false;
		static float savedDistance = -1.f, lastPitch = -1e9f, lastYaw = -1e9f, lastDistance = -1e9f;
		if (!g_Vars.cl_csm_rot_override || !g_Vars.cl_csm_rot_x || !g_Vars.cl_csm_rot_y || !g_Vars.cl_csm_max_shadow_dist)
			return;

		if (off || !g_Vars.esp.shadow_override) {
			if (active) {
				g_Vars.cl_csm_rot_override->SetValue(0);
				if (savedDistance >= 0.f)
					g_Vars.cl_csm_max_shadow_dist->SetValueFloat(savedDistance);
				active = false;
				lastPitch = lastYaw = lastDistance = -1e9f;
			}
			return;
		}

		if (!active) {
			savedDistance = g_Vars.cl_csm_max_shadow_dist->GetFloat();
			g_Vars.cl_csm_rot_override->SetValue(1);
			active = true;
		}
		if (g_Vars.esp.shadow_pitch != lastPitch)
			g_Vars.cl_csm_rot_x->SetValueFloat(lastPitch = g_Vars.esp.shadow_pitch);
		if (g_Vars.esp.shadow_yaw != lastYaw)
			g_Vars.cl_csm_rot_y->SetValueFloat(lastYaw = g_Vars.esp.shadow_yaw);
		if (g_Vars.esp.shadow_distance != lastDistance)
			g_Vars.cl_csm_max_shadow_dist->SetValueFloat(lastDistance = g_Vars.esp.shadow_distance);
	}

	// World fog through the engine's own fog cvars: fog_override makes it ignore the map's fog controller, so this
	// works on every map, including ones that have none. Written only when a value changes; turning it off hands
	// fog back to the map. Set from code (cheat-flagged cvars only refuse the console).
	void ApplyFog(bool off) {
		static bool active = false;
		static int lastStart = -1, lastEnd = -1, lastDensity = -1;
		static int64_t lastColour = -1;
		static int saved3dSky = 1, savedEnable = 0;
		static float savedHdrScale = 1.f;
		if (!g_Vars.fog_override || !g_Vars.fog_enable || !g_Vars.fog_start || !g_Vars.fog_end || !g_Vars.fog_maxdensity || !g_Vars.fog_color)
			return;

		if (off || !g_Vars.esp.fog_effect) {
			if (active) {
				// back to the player's own values, not defaults
				g_Vars.fog_override->SetValue(0);
				g_Vars.r_3dsky->SetValue(saved3dSky);
				g_Vars.fog_enable->SetValue(savedEnable);
				if (g_Vars.fog_hdrcolorscale)
					g_Vars.fog_hdrcolorscale->SetValueFloat(savedHdrScale);
				active = false;
				lastStart = lastEnd = lastDensity = -1;
				lastColour = -1;
			}
			return;
		}

		const int start = std::max(g_Vars.esp.fog_start, 0);
		const int end = std::max(g_Vars.esp.fog_distance, start + 1);
		const int density = int(std::clamp(g_Vars.esp.fog_density, 0.f, 100.f));
		const auto channel = [](float v) { return int(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
		const int r = channel(g_Vars.esp.fog_color.r), g = channel(g_Vars.esp.fog_color.g), b = channel(g_Vars.esp.fog_color.b);
		const uint32_t colour = uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16);

		if (!active) {
			saved3dSky = g_Vars.r_3dsky->GetInt();
			savedEnable = g_Vars.fog_enable->GetInt();
			if (g_Vars.fog_hdrcolorscale)
				savedHdrScale = g_Vars.fog_hdrcolorscale->GetFloat();
			g_Vars.fog_override->SetValue(1);
			g_Vars.fog_enable->SetValue(1);
			// with HDR the colour is multiplied by this scale, which otherwise comes from the map's fog controller
			// (0 or missing on many maps), so every colour rendered black
			if (g_Vars.fog_hdrcolorscale)
				g_Vars.fog_hdrcolorscale->SetValue(1);
			g_Vars.r_3dsky->SetValue(0); // the 3D skybox draws without this fog
			active = true;
		}
		if (start != lastStart)
			g_Vars.fog_start->SetValue(lastStart = start);
		if (end != lastEnd)
			g_Vars.fog_end->SetValue(lastEnd = end);
		if (density != lastDensity) {
			char text[16];
			snprintf(text, sizeof(text), "%.2f", density / 100.f);
			g_Vars.fog_maxdensity->SetValue(text);
			lastDensity = density;
		}
		if (int64_t(colour) != lastColour) {
			char text[32];
			snprintf(text, sizeof(text), "%d %d %d", r, g, b);
			g_Vars.fog_color->SetValue(text);
			lastColour = colour;
		}
	}
}

#ifdef DEV
//#define SERVER_HITBOXES
#endif

#ifdef DEBUG_SHOOTING
extern bool debugShoot;
#endif

float WorldExposure = 0.0f;
float ModelAmbient = 0.0f;
float BloomScale = 0.0f;

extern bool MoveJitter;
extern Vector JitterOrigin;

float RenderViewOffsetZ = 0.0f;

bool RestoreData = false;
Vector org_backup, vel_backup;

#ifdef SERVER_HITBOXES
void draw_server_hitboxes(int index) {
	if (g_Vars.globals.m_iServerType != 8)
		return;

	auto get_player_by_index = [](int index) -> C_CSPlayer* { //i dont need this shit func for anything else so it can be lambda
		typedef C_CSPlayer* (__fastcall* player_by_index)(int);
		static auto player_index = reinterpret_cast<player_by_index>(Memory::Scan(XorStr("server.dll"), XorStr("85 C9 7E 2A A1")));

		if (!player_index)
			return false;

		return player_index(index);
	};

	static auto fn = Memory::Scan(XorStr("server.dll"), XorStr("55 8B EC 81 EC ? ? ? ? 53 56 8B 35 ? ? ? ? 8B D9 57 8B CE"));
	auto duration = -1.f;
	PVOID entity = nullptr;

	entity = get_player_by_index(index);

	if (!entity)
		return;

	__asm {
		pushad
		movss xmm1, duration
		push 0 // 0 - colored, 1 - blue
		mov ecx, entity
		call fn
		popad
	}
}
#endif

namespace Hooked
{
	enum PostProcessParameterNames_t
	{
		PPPN_FADE_TIME = 0,
		PPPN_LOCAL_CONTRAST_STRENGTH,
		PPPN_LOCAL_CONTRAST_EDGE_STRENGTH,
		PPPN_VIGNETTE_START,
		PPPN_VIGNETTE_END,
		PPPN_VIGNETTE_BLUR_STRENGTH,
		PPPN_FADE_TO_BLACK_STRENGTH,
		PPPN_DEPTH_BLUR_FOCAL_DISTANCE,
		PPPN_DEPTH_BLUR_STRENGTH,
		PPPN_SCREEN_BLUR_STRENGTH,
		PPPN_FILM_GRAIN_STRENGTH,

		POST_PROCESS_PARAMETER_COUNT
	};

	struct PostProcessParameters_t
	{
		PostProcessParameters_t()
		{
			memset(m_flParameters, 0, sizeof(m_flParameters));
			m_flParameters[PPPN_VIGNETTE_START] = 0.8f;
			m_flParameters[PPPN_VIGNETTE_END] = 1.1f;
		}

		float m_flParameters[POST_PROCESS_PARAMETER_COUNT];
	};

	void __fastcall FrameStageNotify(void* ecx, void* edx, ClientFrameStage_t stage) {
		ShownPose::Hide(); // first, and on every stage: drawing is over at RENDER_END, and nothing after it may see the shown bones
		// read once: Present sets it on the render thread, and two reads in one call could disagree (weather left up
		// while the unload was signalled as done)
		const bool unloading = g_Vars.globals.hackUnload;
		g_Vars.globals.szLastHookCalled = XorStr("9");
		static bool s_playersHooked = false;
		if (!s_playersHooked && !unloading) {
			Interfaces::HookPlayers();
			s_playersHooked = true;
		}
		if (!Interfaces::m_pEngine->IsConnected()) { // a new server measures its own tick limit
			Engine::g_serverCommandLimit = 16;
			Engine::g_commandProbe.pending = false;
			Engine::g_commandLimitCandidate = 0;
			Engine::g_commandLimitCeiling = 17;
			Engine::g_commandLimitAgreements = 0;
			Engine::g_commandLimitLastUp = 0;
			Engine::C_ShotInformation::Get()->m_Shapshots.clear(); // the last server's shots never answer on this one
			ISkinChanger::Get()->Reset();
			g_Vars.globals.m_flServerLby = 0.f; // the last server's: an LBY of 0 may never be sent on this one
		}
		// the resolver's memory of each player: user ids start over on a new server, so index and id can both match the
		// last one's. The clears inside the lag compensation only run in game
		if (!Interfaces::m_pEngine->IsInGame())
			Engine::LagCompensation::Get()->ClearLagData();
		if (stage == FRAME_NET_UPDATE_START)
			ServerPose::OnSnapshotStart();
		else if (stage == FRAME_NET_UPDATE_POSTDATAUPDATE_START)
			ServerPose::OnSnapshotRead();
		auto local = C_CSPlayer::GetLocalPlayer();
		if (stage == FRAME_RENDER_START || stage == FRAME_NET_UPDATE_END)
			ISkinChanger::Get()->HoldView(stage == FRAME_RENDER_START);
		if (stage == FRAME_RENDER_START) {
			nade::SkipDraw();
			ShownModel::Update(local);
		}
		// our third-person glove shown, the player model's own gloves hidden for the frame, given back at its end
		if (stage == FRAME_RENDER_START || stage == FRAME_RENDER_END)
			ISkinChanger::Get()->ThirdPersonGloves(stage == FRAME_RENDER_START);

		static auto mat_postprocess_enable = Interfaces::m_pCvar->FindVar(XorStr("mat_postprocess_enable"));

		// paranoic af
		g_Vars.globals.HackIsReady = local
			&& Interfaces::m_pEngine->IsInGame()
			&& Interfaces::m_pClientState->m_nDeltaTick() > 0
			&& local->m_flSpawnTime() > 0.f;

		// hack.
		if (!g_Vars.globals.HackIsReady) {
			Interfaces::IChams::Get()->OnPostScreenEffects();
			//g_TickbaseController.bExploiting = false;

			Engine::WeatherController::Get()->ResetWeather();
			g_Vars.globals.bCreatedRain = false;
			g_Vars.globals.KnifeDroppable = false; // a new server or map: learned again
			g_Vars.globals.KnifeDropProbe = 0;
		}

		// post-processing removal: the player's own mat_postprocess_enable and vignette blur are saved when it turns on
		// and put back when it turns off or we unload (it used to force 1 every frame, and never restored the blur)
		{
			static bool removed = false;
			static int savedEnable = 1;
			static float savedBlur = 0.f;
			static auto* params = [] {
				const auto found = (uintptr_t)Memory::Scan(XorStr("client.dll"), XorStr("0F 11 05 ? ? ? ? 0F 10 87"));
				return found ? *reinterpret_cast<PostProcessParameters_t**>(found + 3) : nullptr;
			}();
			const bool want = g_Vars.esp.remove_post_proccesing && !unloading;
			if (want) {
				if (!removed) {
					savedEnable = mat_postprocess_enable->GetInt();
					if (params)
						savedBlur = params->m_flParameters[PPPN_VIGNETTE_BLUR_STRENGTH];
					removed = true;
				}
				if (mat_postprocess_enable->GetInt() != 0)
					mat_postprocess_enable->SetValue(0);
				if (params)
					params->m_flParameters[PPPN_VIGNETTE_BLUR_STRENGTH] = 0.f;
			}
			else if (removed) {
				mat_postprocess_enable->SetValue(savedEnable);
				if (params)
					params->m_flParameters[PPPN_VIGNETTE_BLUR_STRENGTH] = savedBlur;
				removed = false;
			}
		}

		// scope blur and lens dirt: switched here, every frame in menus too, so an unload anywhere puts them back
		{
			static int shown = -1; // -1 unknown, 0 hidden, 1 drawn
			const int want = g_Vars.esp.remove_scope_blur && !unloading ? 0 : 1;
			if (want != shown) {
				for (const char* name : { "dev/scope_bluroverlay", "models/weapons/shared/scope/scope_lens_dirt",
				                          "dev/blurfilterx_nohdr", "dev/blurfiltery_nohdr" })
					if (auto* material = Interfaces::m_pMatSystem->FindMaterial(name, XorStr(TEXTURE_GROUP_OTHER)))
						material->SetMaterialVarFlag(MATERIAL_VAR_NO_DRAW, want == 0);
				shown = want;
			}
		}

		// wireframe fire: the molotov's flame materials; set again after each map load, which can reload them
		{
			static int wireframe = -1; // -1 unknown, 0 solid, 1 wireframe
			static bool wasReady = false;
			if (g_Vars.globals.HackIsReady && !wasReady)
				wireframe = -1;
			wasReady = g_Vars.globals.HackIsReady;
			const int want = g_Vars.esp.wireframe_fire && !unloading ? 1 : 0;
			if (want != wireframe) {
				for (const char* name : { "particle/fire_burning_character/fire_env_fire_depthblend_oriented",
				                          "particle/fire_burning_character/fire_burning_character",
				                          "particle/fire_explosion_1/fire_explosion_1_oriented",
				                          "particle/fire_explosion_1/fire_explosion_1_bright",
				                          "particle/fire_burning_character/fire_burning_character_depthblend",
				                          "particle/fire_burning_character/fire_env_fire_depthblend" })
					if (auto* material = Interfaces::m_pMatSystem->FindMaterial(name, XorStr(TEXTURE_GROUP_PARTICLE)))
						material->SetMaterialVarFlag(MATERIAL_VAR_WIREFRAME, want == 1);
				wireframe = want;
			}
		}

		// rain alpha (set in game, below) and radius (WeatherController): their change callbacks are muted while we set
		// them; values and callbacks go back on unload
		{
			struct SavedCvar { ConVar* cvar; float value; int callbacks; };
			const auto save = [](ConVar* cvar) { return SavedCvar{ cvar, cvar->GetFloat(), cvar->fnChangeCallback.m_Size }; };
			static const SavedCvar saved[] = { save(g_Vars.r_rainalpha), save(g_Vars.r_RainRadius) };
			if (unloading) {
				for (const SavedCvar& rain : saved) {
					if (rain.cvar->GetFloat() != rain.value)
						rain.cvar->SetValueFloat(rain.value);
					rain.cvar->fnChangeCallback.m_Size = rain.callbacks;
				}
			}
		}

		// unloading: fog and sun shadow overrides come off wherever we are (below only runs in game)
		if (unloading) {
			ApplyFog(true);
			ApplyShadows(true);
		}

		// cache random values cuz valve random system cause performance issues
		if (!g_Vars.globals.RandomInit) {
			// the game's own 256 spread seeds, in its order: RandomSeed(seed + 1), then the inaccuracy roll and
			// angle, then the spread roll and angle. The old table reused one roll for both and kept 50 low and
			// 77 high rolls (plus an unwritten all-zero slot), so hit chance read too low
			for (int seed = 0; seed < 256; ++seed) {
				RandomSeed(seed + 1);
				auto& entry = g_Vars.globals.SpreadRandom[seed];
				entry.flRand1 = RandomFloat(0.0f, 1.0f);
				entry.flRandPi1 = RandomFloat(0.0f, 6.2831855f);
				entry.flRand2 = RandomFloat(0.0f, 1.0f);
				entry.flRandPi2 = RandomFloat(0.0f, 6.2831855f);
			}
			g_Vars.globals.RandomInit = true;
		}

		if (stage == FRAME_RENDER_START && Interfaces::m_pEngine->IsConnected() && local) {
			ApplyFog(unloading);
			ApplyShadows(unloading);

			if (!unloading) {
				if (g_Vars.r_rainalpha->fnChangeCallback.m_Size != 0)
					g_Vars.r_rainalpha->fnChangeCallback.m_Size = 0;
				if (g_Vars.r_rainalpha->GetFloat() != g_Vars.esp.weather_alpha * 0.01f)
					g_Vars.r_rainalpha->SetValueFloat(g_Vars.esp.weather_alpha * 0.01f);
			}

			for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
				auto player = C_CSPlayer::GetPlayerByIndex(i);

				if (!local)
					continue;

				if (!player || player->IsDead())
					continue;

				if (player == local || player->IsTeammate(local))
					continue;

				player_info_t player_info;
				if (!Interfaces::m_pEngine->GetPlayerInfo(i, &player_info))
					continue;

				auto lagData = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
				if (!lagData.IsValid() || lagData->m_History.empty())
					continue;

				player->SetAbsOrigin(player->m_vecOrigin());
				// only ever set: writing false with Radar off hid every enemy the server had marked spotted. The offset
				// comes from the game's own table (it was a hard-coded 0x93D)
				static const int spotted = Engine::PropManager::Instance()->GetOffset(XorStr("DT_BaseEntity"), XorStr("m_bSpotted"));
				if (g_Vars.misc.ingame_radar && spotted > 0)
					*(bool*)(uintptr_t(player) + spotted) = true;
			}
		}

		if (stage == FRAME_RENDER_START) {
			// behind-wall chams: players placed in the tree from where we no longer are get placed again
			RefreshPlacedPlayers(g_Vars.esp.skip_occulusion || (g_Vars.esp.chams_enemy && g_Vars.esp.enemy_chams_xqz)
				|| (g_Vars.esp.chams_teammate && g_Vars.esp.team_chams_xqz));

			if (g_Vars.globals.HackIsReady) {
				static bool bShouldCall = false;
				static int lastWeather = 0;
				const int weather = unloading ? 0 : g_Vars.esp.weather;
				// a type change rebuilds the entity: tear the old one down first
				if (bShouldCall && (!weather || weather != lastWeather)) {
					Engine::WeatherController::Get()->ResetWeather();
					bShouldCall = false;
				}
				lastWeather = weather;

				if (!bShouldCall && weather) {
					g_Vars.globals.bCreatedRain = false;
					bShouldCall = true;
				}

				if (bShouldCall) {
					Engine::WeatherController::Get()->UpdateWeather();
				}
			}
			// unloading: this frame's weather reset, and the fog, shadow and rain-alpha restores above, have run
			if (unloading)
				s_unloadRenderStartRan = true;

			if (g_Vars.esp.remove_smoke) {
				static auto smoke_count = *reinterpret_cast<uintptr_t*>(Engine::Displacement.DT_SmokeGrenadeProjectile.m_nSmokeCount);
				if (smoke_count)
					*reinterpret_cast<int*>(smoke_count) = 0;
			}

			static bool bReset = false;
			if (g_Vars.esp.ambient_ligtning && !unloading) {
				bReset = false;
				if (g_Vars.mat_ambient_light_r->GetFloat() != g_Vars.esp.ambient_ligtning_color.r)
					g_Vars.mat_ambient_light_r->SetValueFloat(g_Vars.esp.ambient_ligtning_color.r);

				if (g_Vars.mat_ambient_light_g->GetFloat() != g_Vars.esp.ambient_ligtning_color.g)
					g_Vars.mat_ambient_light_g->SetValueFloat(g_Vars.esp.ambient_ligtning_color.g);

				if (g_Vars.mat_ambient_light_b->GetFloat() != g_Vars.esp.ambient_ligtning_color.b)
					g_Vars.mat_ambient_light_b->SetValueFloat(g_Vars.esp.ambient_ligtning_color.b);
			}
			else {
				if (!bReset) {
					g_Vars.mat_ambient_light_r->SetValueFloat(0.f);
					g_Vars.mat_ambient_light_g->SetValueFloat(0.f);
					g_Vars.mat_ambient_light_b->SetValueFloat(0.f);
					bReset = true;
				}
			}
		}

		static QAngle qAimPunch, qViewPunch;
		static QAngle* qpAimPunch = nullptr, * qpViewPunch = nullptr;
		if (g_Vars.globals.HackIsReady) {
			static float networkedCycle = 0.f;
			static float animationTime = 0.f;

			RenderViewOffsetZ = local->m_vecViewOffset().z;

			auto viewModel = local->m_hViewModel();

			// m_flAnimTime : 0x260
			if (viewModel) {
				// onetap.su
				if (stage == FRAME_NET_UPDATE_POSTDATAUPDATE_START && g_Vars.globals.UnknownCycleFix && *(float*)(uintptr_t(viewModel.Get()) + Engine::Displacement.DT_BaseAnimating.m_flCycle) == 0.0f) {
					*(float*)(uintptr_t(viewModel.Get()) + Engine::Displacement.DT_BaseAnimating.m_flCycle) = networkedCycle;
					*(float*)(uintptr_t(viewModel.Get()) + Engine::Displacement.DT_BaseEntity.m_flAnimTime) = animationTime;
					g_Vars.globals.UnknownCycleFix = false;
				}

				networkedCycle = *(float*)(uintptr_t(viewModel.Get()) + Engine::Displacement.DT_BaseAnimating.m_flCycle);
				animationTime = *(float*)(uintptr_t(viewModel.Get()) + Engine::Displacement.DT_BaseEntity.m_flAnimTime);
			}

			if (stage == FRAME_RENDER_START && Interfaces::m_pEngine->IsConnected()) {


#ifdef SERVER_HITBOXES
				if (Interfaces::m_pInput->CAM_IsThirdPerson())
					draw_server_hitboxes(local->EntIndex());
#endif

				auto aim_punch = local->m_aimPunchAngle() * g_Vars.weapon_recoil_scale->GetFloat() * g_Vars.view_recoil_tracking->GetFloat();
				if (g_Vars.esp.remove_recoil_shake)
					local->pl().v_angle -= local->m_viewPunchAngle() /*+ aim_punch*/;

				if (g_Vars.esp.remove_recoil_punch)
					local->pl().v_angle -= aim_punch;

				local->pl().v_angle.Normalize();

				if (g_Vars.esp.remove_flash)
					local->m_flFlashDuration() = 0.0f;


				// only while the camera is really in third person: "Off while holding a grenade" puts it in first
				// person with the setting still on, and our own view then took the anti-aim angles (looking at the floor)
				if (g_Vars.misc.third_person && g_Vars.misc.third_person_bind.enabled && Interfaces::m_pInput->CAM_IsThirdPerson()) {
					Interfaces::m_pPrediction->SetLocalViewAngles(g_Vars.globals.RegularAngles);
				}
			}


			// fix netvar compression
			auto& prediction = Engine::Prediction::Instance();
			if (Interfaces::m_pEngine->IsInGame())
				prediction.OnFrameStageNotify(stage);
		}
		else {
			g_Vars.globals.RenderIsReady = false;
		}

		if (stage == FRAME_RENDER_END) {
			static bool IsConnected = false;

			if (Interfaces::m_pEngine->IsConnected() && !IsConnected) {
				if (!_stricmp(Interfaces::m_pEngine->GetNetChannelInfo()->GetAddress(), XorStr("loopback")))
					g_Vars.globals.server_adress = XorStr("Local server");
				else
					g_Vars.globals.server_adress = Interfaces::m_pEngine->GetNetChannelInfo()->GetAddress();

				IsConnected = true;
			}

			if (!Interfaces::m_pEngine->IsConnected())
				IsConnected = false;

			if (Interfaces::m_pEngine->IsConnected()) {
				static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
				if (g_GameRules && Engine::GameRulesBool(0x75)) {
					g_Vars.globals.server_adress = XorStr("Valve server");

					if (g_Vars.game_type->GetInt() == 0) { // classic
						g_Vars.globals.m_iServerType = 1;
						if (g_Vars.game_mode->GetInt() == 0) {
							g_Vars.globals.m_iGameMode = 1; // casual
						}
						else if (g_Vars.game_mode->GetInt() == 1) {
							g_Vars.globals.m_iGameMode = 2; // competitive
						}
						else if (g_Vars.game_mode->GetInt() == 2) {
							g_Vars.globals.m_iGameMode = 3; // scrimcomp2v2
						}
						else if (g_Vars.game_mode->GetInt() == 3) {
							g_Vars.globals.m_iGameMode = 4; // scrimcomp5v5
						}
					}
					else if (g_Vars.game_type->GetInt() == 1) { // gungame
						g_Vars.globals.m_iServerType = 2;
						if (g_Vars.game_mode->GetInt() == 0) {
							g_Vars.globals.m_iGameMode = 1; // gungameprogressive
						}
						else if (g_Vars.game_mode->GetInt() == 1) {
							g_Vars.globals.m_iGameMode = 2; // gungametrbomb
						}
						else if (g_Vars.game_mode->GetInt() == 2) {
							g_Vars.globals.m_iGameMode = 3; // deathmatch
						}
					}
					else if (g_Vars.game_type->GetInt() == 2) { //training
						g_Vars.globals.m_iServerType = 3;
						g_Vars.globals.m_iGameMode = 0;
					}
					else if (g_Vars.game_type->GetInt() == 3) { //custom
						g_Vars.globals.m_iServerType = 4;
						g_Vars.globals.m_iGameMode = 0;
					}
					else if (g_Vars.game_type->GetInt() == 4) { //cooperative
						g_Vars.globals.m_iServerType = 5;
						g_Vars.globals.m_iGameMode = 0;
					}
					else if (g_Vars.game_type->GetInt() == 5) { //skirmish
						g_Vars.globals.m_iServerType = 6;
						g_Vars.globals.m_iGameMode = 0;
					}
					else if (g_Vars.game_type->GetInt() == 6) { //freeforall ( danger zone )
						g_Vars.globals.m_iServerType = 7;
						g_Vars.globals.m_iGameMode = 0;
					}
				}
				else {
					// onetap way
					if (!_stricmp(Interfaces::m_pEngine->GetNetChannelInfo()->GetAddress(), XorStr("loopback")))
						g_Vars.globals.m_iServerType = 8; // local server
					else
						g_Vars.globals.m_iServerType = 9; // no valve server
				}
			}
			else
				g_Vars.globals.m_iServerType = -1; // no connected

			if (!unloading) { // in menus too: a change made on the way out still gets saved
				players::Update();
				nade::Flush();
			}

			Interfaces::Miscellaneous::Get()->Main();
			// the last restores (world tint, sky, viewmodel FOV) ran just now: the DLL thread may take the hooks out
			if (unloading && s_unloadRenderStartRan && !vintage::host::gameRestored) {
				ISkinChanger::Get()->ReleaseGloves(); // on this thread: the unload thread would race the entity list
				Interfaces::RestoreGameState(); // player hooks, glow, event listeners: the same race
				players::Flush();
				nade::Flush(true);
				vintage::host::gameRestored = true;
			}

			if (g_Vars.esp.beam_enabled && g_Vars.globals.HackIsReady && g_Vars.globals.RenderIsReady && g_Vars.esp.beam_type == 1)
				IBulletBeamTracer::Get()->Main();

			if (g_Vars.globals.HackIsReady)
				g_Vars.globals.RenderIsReady = true;
		}

		// m_flAnimTime : 0x260
		if (g_Vars.globals.HackIsReady) {
			static float m_flCycle = 0.0f;
			static float m_flAnimTime = 0.f;

			auto viewModel = local->m_hViewModel().Get();

			if (viewModel) {
				static auto cycle_offset = Memory::FindInDataMap(local->GetPredDescMap(), XorStr("m_flCycle"));
				static auto anim_time_offset = Memory::FindInDataMap(local->GetPredDescMap(), XorStr("m_flAnimTime"));

				// onetap.su
				if (stage == FRAME_NET_UPDATE_POSTDATAUPDATE_START) {
					*(float*)(uintptr_t(local) + cycle_offset) = m_flCycle;
					*(float*)(uintptr_t(local) + anim_time_offset) = m_flAnimTime;
				}

				m_flCycle = *(float*)(uintptr_t(local) + cycle_offset);
				m_flAnimTime = *(float*)(uintptr_t(local) + anim_time_offset);
			}
		}

		if (g_Vars.globals.HackIsReady) {
			if (stage == FRAME_NET_UPDATE_END && Interfaces::m_pEngine->IsConnected()) {

				// where the server has us after a packet of ours, against our prediction: the miss reasons and the shot
				// report's "origin:" line. Before Start(): the shot it judges can be one this very snapshot answers
				if (auto* us = C_CSPlayer::GetLocalPlayer())
					for (SentPacket& packet : g_sentPackets)
						if (!packet.answered && packet.command && packet.command == Interfaces::m_pClientState->m_nCommandAck()) {
							packet.answered = true;
							packet.answeredAt = Interfaces::m_pGlobalVars->realtime;
							packet.error = us->m_vecOrigin() - packet.origin;
							packet.modifier = us->m_flVelocityModifier();
							ServerPose::OnAnswer(packet);
						}
				Engine::C_ShotInformation::Get()->Start();


				Engine::AnimationSystem::Get()->CollectData();
				Engine::AnimationSystem::Get()->Update();
				Threading::FinishQueue(true);
				Engine::LagCompensation::Get()->Update();

				// fix issues when players we are spectating scope in
				if (local && local->m_iObserverMode() == 5) {
					local->m_iFOV() = 90.f;
				}
			}
		}

		oFrameStageNotify(ecx, stage);

		if (stage == FRAME_NET_UPDATE_END) {
			Hooked::CL_FireEvents();
			if (Interfaces::m_pEngine->IsConnected())
				ISkinChanger::Get()->OnNetUpdateEnd();

			// tick limit: the packet a probe recorded has been run. Its commands should have moved our tickbase by as many;
			// any shortfall is commands the server didn't run (CommandLimit.hpp). Not connected: back to the default
			auto& probe = Engine::g_commandProbe;
			auto* probeLocal = C_CSPlayer::GetLocalPlayer();
			const int probeAck = Interfaces::m_pClientState->m_nCommandAck();
			// judged only on the snapshot that acknowledges exactly its command: later commands (a double tap charge, a
			// respawn's tickbase reset) muddy the count, and a stale probe after a level change never comes due (audit)
			if (probe.pending && (probeAck > probe.command || probeAck < probe.command - 256))
				probe.pending = false;
			if (probe.pending && probeLocal && probeAck == probe.command) {
				probe.pending = false;
				const int shortfall = probe.tickbase + 1 + (probeAck - probe.command) - probeLocal->m_nTickBase();
				const int before = Engine::g_serverCommandLimit;
				Engine::g_serverCommandLimit = Engine::UpdateCommandLimit(before, probe.sent, shortfall, Engine::g_commandLimitCandidate,
					&Engine::g_commandLimitCeiling, &Engine::g_commandLimitAgreements, &Engine::g_commandLimitLastUp);
				if (Engine::g_serverCommandLimit != before && g_Vars.misc.resolver_debug && g_Vars.misc.debug_exploits) {
					char line[160];
					snprintf(line, sizeof(line), "[tick limit] this server runs at most %d of our commands per packet: chokes capped at %d (was %d)",
						Engine::g_serverCommandLimit, Engine::MaxChoke(), (std::clamp)(before - 2, 1, 14));
					PrintDebugLine(line, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
				}
			}

			// double tap check: once the server has processed a shift, the tickbase it networks
			// for the next command must equal the one we pinned; any difference is a bad pin
			auto local = C_CSPlayer::GetLocalPlayer();
			const int acked = Interfaces::m_pClientState->m_nCommandAck();
			if (g_DoubleTap.checkPending && local && acked >= g_DoubleTap.checkCommand - 1) {
				g_DoubleTap.checkPending = false;

				if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_exploits) {
					const int expected = g_DoubleTap.checkTickbase + (acked + 1 - g_DoubleTap.checkCommand);
					const int off = local->m_nTickBase() - expected;
					DoubleTapLog("server answer: acked cmd %d (checking from %d), networked tickbase %d, expected %d, off %+d",
						acked, g_DoubleTap.checkCommand, local->m_nTickBase(), expected, off);
					char line[192];
					const char* mode = g_DoubleTap.checkRan ? "teleport" : "skipped-extras shift";
					// air jump: did the server land us and send us back up (rising = it jumped)
					if (g_DoubleTap.checkAirJump)
						snprintf(line, sizeof(line), "[doubletap] air jump: server moved us %.0f units across, %+.0f up, now %s at %+.0f u/s vertical",
							(local->m_vecOrigin() - g_DoubleTap.shotOrigin).Length2D(), local->m_vecOrigin().z - g_DoubleTap.shotOrigin.z,
							local->m_vecVelocity().z > 100.f ? "JUMPED, rising" : (local->m_fFlags() & FL_ONGROUND) ? "on the ground (no jump)" : "falling (never landed)",
							local->m_vecVelocity().z);
					// teleport is judged by distance: the server clock-corrects its tickbase either way
					else if (g_DoubleTap.checkRan)
						snprintf(line, sizeof(line), "[doubletap] teleport: server moved us %.0f units from where we shot (tickbase off %+d is the server's clock correction)",
							(local->m_vecOrigin() - g_DoubleTap.shotOrigin).Length2D(), off);
					else if (off == 0)
						snprintf(line, sizeof(line), "[doubletap] OK: server ran the %s (tickbase %d as expected)", mode, local->m_nTickBase());
					// a skipped-extras shift never lands on the pin: the server clock-corrects us back, but it ran the shot that
					// many ticks in its past, so the gun is ready again early (logs: AK second shot 2 commands after, -11 here).
					// Judged by the SECOND SHOT line, not this
					else
						snprintf(line, sizeof(line), "[doubletap] shift: server clock-corrected us %+d ticks from the pin (normal: the shot ran in its past; "
							"see SECOND SHOT for how soon the next bullet went)", off);
					PrintDebugLine(line, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
				}
			}
		}
	}

	void __fastcall View_Render(void* ecx, void* edx, vrect_t* rect) {
		oView_Render(ecx, rect);
	}
}