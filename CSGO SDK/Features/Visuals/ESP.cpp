#include "Esp.hpp"
#include "../../SDK/Classes/entity.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../Renderer/Render.hpp"
#include "../Rage/Autowall.h"
#include "Hitmarker.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include "../Rage/LagCompensation.hpp"
#include "EventLogger.hpp"
#include "../../Utils/InputSys.hpp"
#include "../Rage/Ragebot.hpp"
#include <minwindef.h>
#include "../../Utils/Math.h"
#include "../../SDK/RayTracer.h"
#include "../../SDK/displacement.hpp"
#include "CChams.hpp"
#include "../../Vintage/menu/indicators.h"
#include "GrenadePrediction.hpp"
#include "NadeHelper.hpp"
#include "BombSites.hpp"
#include "EspFlags.hpp"
#include <fstream>
#include <initializer_list>
#include "../Rage/TickbaseShift.hpp"
#include "ExtendedEsp.hpp"
#include "ScopeLinesMath.hpp"
#include "../Game/Prediction.hpp"
#include <sstream>
#include <ctime>
//#include "../Rage/AnimationSystem.hpp"

#include "../Miscellaneous/Movement.hpp"

#include <iomanip>

extern Vector AutoPeekPos;

struct BBox_t {
	int x, y, w, h;
};

class CEsp : public IEsp {
public:
	void PenetrateCrosshair(Vector2D center);
	void DrawAntiAimIndicator() override;
	void DrawZeusDistance();
	void ScopeLines(bool scoped);
	void NetInfo();
	void Main() override;
	void SetAlpha(int idx) override;
	float GetAlpha(int idx) override;
	void AddSkeletonMatrix(C_CSPlayer* player, matrix3x4_t* bones) override;
private:
	struct IndicatorsInfo_t {
		IndicatorsInfo_t() {

		}

		IndicatorsInfo_t(const char* m_szName,
			int m_iPrioirity,
			bool m_bLoading,
			float m_flLoading,
			FloatColor m_Color) {
			this->m_szName = m_szName;
			this->m_iPrioirity = m_iPrioirity;
			this->m_bLoading = m_bLoading;
			this->m_flLoading = m_flLoading;
			this->m_Color = m_Color;
		}

		const char* m_szName = "";
		int m_iPrioirity = -1;
		bool m_bLoading = false;
		float m_flLoading = 0.f;
		FloatColor m_Color = FloatColor(0, 0, 0, 255);
	};

	std::vector< IndicatorsInfo_t > m_vecTextIndicators;

	struct EspData_t {
		C_CSPlayer* player;
		bool bEnemy;
		Vector2D head_pos;
		Vector2D feet_pos;
		Vector origin;
		BBox_t bbox;
		player_info_t info;
	};

	EspData_t m_Data;
	C_CSPlayer* m_LocalPlayer = nullptr;
	C_CSPlayer* m_LocalObserved = nullptr;

	int storedTick = 0;
	int crouchedTicks[65];
	float m_flAlpha[65];

	float lastTime = 0.0f;
	int oldframecount = 0;
	int curfps = 0;

	bool Begin(C_CSPlayer* player);
	bool ValidPlayer(C_CSPlayer* player);
	void AmmoBar(C_CSPlayer* player, BBox_t bbox);
	void DrawBox(BBox_t bbox, const FloatColor& clr, C_CSPlayer* player);
	void DrawHealthBar(C_CSPlayer* player, BBox_t bbox);
	void DrawInfo(C_CSPlayer* player, BBox_t bbox, player_info_t player_info);
	void DrawBottomInfo(C_CSPlayer* player, BBox_t bbox, player_info_t player_info);
	void DrawName(C_CSPlayer* player, BBox_t bbox, player_info_t player_info);
	void DrawSkeleton(C_CSPlayer* player);
	void DrawHitSkeleton();
	bool GetBBox(C_BaseEntity* player, Vector2D screen_points[], BBox_t& outRect);
	void Offscreen();
	void OverlayInfo();
	void Indicators();
	void BloomEffect();
	bool IsFakeDucking(C_CSPlayer* player) {
		if (!player)
			return false;

		float duckamount = player->m_flDuckAmount();
		if (!duckamount) {
			crouchedTicks[player->EntIndex()] = 0;
			return false;
		}

		float duckspeed = player->m_flDuckSpeed();
		if (!duckspeed) {
			crouchedTicks[player->EntIndex()] = 0;
			return false;
		}

		if (storedTick != Interfaces::m_pGlobalVars->tickcount) {
			crouchedTicks[player->EntIndex()]++;
			storedTick = Interfaces::m_pGlobalVars->tickcount;
		}

		if (int(duckspeed) == 8 && duckamount <= 0.9f && duckamount > 0.01
			&& (player->m_fFlags() & FL_ONGROUND) && (crouchedTicks[player->EntIndex()] >= 5))
			return true;
		else
			return false;
	};

	C_Window m_SpecList = { Vector2D(g_Vars.esp.spec_window_x, g_Vars.esp.spec_window_y), Vector2D(180, 10), 1 };

	void SpectatorList(bool window = false);

	struct C_HitMatrixEntry {
		float m_flTime = 0.0f;               // when the hold ends and the 1 s fade starts
		const model_t* m_pModel = nullptr;  // the model, not the player: they may disconnect while it shows
		matrix3x4_t pBoneToWorld[128] = { };
	};

	std::vector<C_HitMatrixEntry> m_Hitmatrix;
};

void CEsp::AddSkeletonMatrix(C_CSPlayer* player, matrix3x4_t* bones) {
	if (!g_Vars.esp.hitskeleton || !player || !bones || !player->GetModel())
		return;

	C_HitMatrixEntry& info = m_Hitmatrix.emplace_back();
	info.m_flTime = Interfaces::m_pGlobalVars->realtime + g_Vars.esp.hitskeleton_time;
	info.m_pModel = player->GetModel();
	std::memcpy(info.pBoneToWorld, bones, std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));
}

void CEsp::BloomEffect() {
	static bool props = false;

	static ConVar* r_modelAmbientMin = Interfaces::m_pCvar->FindVar(XorStr("r_modelAmbientMin"));

	for (int i = 0; i < Interfaces::m_pEntList->GetHighestEntityIndex(); i++) {
		C_BaseEntity* pEntity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(i);

		if (!pEntity)
			continue;

		if (pEntity->GetClientClass()->m_ClassID == 69) {
			auto pToneMap = (CEnvTonemapContorller*)pEntity;
			if (pToneMap) {
				*pToneMap->m_bUseCustomAutoExposureMin() = true;
				*pToneMap->m_bUseCustomAutoExposureMax() = true;

				*pToneMap->m_flCustomAutoExposureMin() = 0.2f;
				*pToneMap->m_flCustomAutoExposureMax() = 0.2f;
				*pToneMap->m_flCustomBloomScale() = 10.1f;

				r_modelAmbientMin->SetValue(g_Vars.esp.model_brightness);
			}
		}

		if (pEntity->GetClientClass()->m_ClassID == CPrecipitation) {
			auto pToneMap = pEntity;
			if (pToneMap) {

			}
		}
	}
}

bool CEsp::Begin(C_CSPlayer* player) {
	m_Data.player = player;
	m_Data.bEnemy = player->m_iTeamNum() != m_LocalPlayer->m_iTeamNum();
	m_LocalObserved = (C_CSPlayer*)m_LocalPlayer->m_hObserverTarget().Get();

	player_info_t player_info;
	if (!Interfaces::m_pEngine->GetPlayerInfo(player->EntIndex(), &player_info))
		return false;

	m_Data.info = player_info;

	if (!m_Data.bEnemy)
		return false;

	Vector2D points[8];
	return GetBBox(player, points, m_Data.bbox);
}

bool CEsp::ValidPlayer(C_CSPlayer* player) {
	if (!player)
		return false;

	int idx = player->EntIndex();

	if (player->IsDead()) {
		m_flAlpha[idx] = 0.f;
		return false;
	}

	static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
	if (Engine::GameRulesBool(0x20)) {
		if (player->IsDormant()) {
			m_flAlpha[idx] = 0.f;
		}
		return false;
	}
	if (player->IsDormant()) {
		if (m_flAlpha[idx] < 0.6f) {
			m_flAlpha[idx] -= (1.0f / 1.0f) * Interfaces::m_pGlobalVars->frametime;
			m_flAlpha[idx] = std::clamp(m_flAlpha[idx], 0.f, 0.6f);
		}
		else {
			// held at its last spot: 1.0 down to 0.6 took 8 s, now 13 s (5 s longer), then the quick fade out
			m_flAlpha[idx] -= (0.4f / 13.f) * Interfaces::m_pGlobalVars->frametime;
		}
	}
	else {
		m_flAlpha[idx] += (1.0f / 0.2f) * Interfaces::m_pGlobalVars->frametime;
		m_flAlpha[idx] = std::clamp(m_flAlpha[idx], 0.f, 1.f);
	}

	return (m_flAlpha[idx] > 0.f);
}

int fps() {
	static float m_Framerate = 0.f;

	// Move rolling average
	m_Framerate = 0.9 * m_Framerate + (1.0 - 0.9) * Interfaces::m_pGlobalVars->absoluteframetime;

	if (m_Framerate <= 0.0f)
		m_Framerate = 1.0f;

	return (int)(1.0f / m_Framerate);
}

void CEsp::Indicators() {
	auto pLocal = C_CSPlayer::GetLocalPlayer();
	if (!pLocal)
		return;

	// title in the state colour, then a short value in grey (or valueColor)
	struct Indicator_t { const char* id; bool enabled; Color color; std::string title, desc; Color valueColor = Color(175, 178, 186, 255); float progress = -1.f; Color titleColor = Color(0, 0, 0, 0); };
	const Color white(220, 220, 220, 255), green(137, 255, 145, 255), red(248, 149, 140, 255), grey(140, 140, 140, 255);
	std::vector<Indicator_t> list;
	char buf[96];

	// bomb: while it's planted, then time to explode, its damage to us and any defuse
	{
		static const auto armedTime = Engine::PropManager::Instance()->GetOffset(XorStr("DT_WeaponC4"), XorStr("m_fArmedTime"));
		static const auto startedArming = Engine::PropManager::Instance()->GetOffset(XorStr("DT_WeaponC4"), XorStr("m_bStartedArming"));
		static const auto bombDefused = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_bBombDefused"));
		static const auto bombDefuser = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_hBombDefuser"));
		static const auto defuseCountDown = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_flDefuseCountDown"));
		static const auto defuseLength = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_flDefuseLength"));
		static ConVar* mp_c4timer = Interfaces::m_pCvar->FindVar(XorStr("mp_c4timer"));
		const float now = Interfaces::m_pGlobalVars->curtime;

		Indicator_t bomb{ "bomb", false, white };
		// The site whose centre is nearer a position, by the game's naming, turned round when the letters painted on
		// the map say otherwise (BombSites.hpp: de_dust2_old's nav names no sites, so the game's A and B, and its
		// radar, came out backwards). Worked out once a map, when the site centres have arrived
		static std::string siteMap;
		static bool sitesSwapped = false;
		auto resource = *Interfaces::m_pPlayerResource.Xor();
		const char* level = Interfaces::m_pEngine->GetLevelName(); // "maps/de_dust2_old.bsp"
		if (resource && level && siteMap != level) {
			const Vector a = resource->GetBombsiteCenter(false), b = resource->GetBombsiteCenter(true);
			if (!a.IsZero() || !b.IsZero()) {
				siteMap = level;
				const float centreA[3] = { a.x, a.y, a.z }, centreB[3] = { b.x, b.y, b.z };
				std::vector<bombsites::Letter> letters;
				sitesSwapped = bombsites::ParseLetters(bombsites::ReadLumps(std::string(Interfaces::m_pEngine->GetGameDirectory()) + "\\" + level), letters)
					&& bombsites::Swapped(letters, centreA, centreB);
			}
		}
		const auto siteOf = [&](const Vector& origin) {
			const bool nearB = resource && (origin - resource->GetBombsiteCenter(true)).Length() < (origin - resource->GetBombsiteCenter(false)).Length();
			return nearB != sitesSwapped ? "B" : "A";
		};
		for (int i = 1; i <= Interfaces::m_pEntList->GetHighestEntityIndex(); ++i) {
			auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(i);
			if (!entity || entity->IsDormant() || !entity->GetClientClass())
				continue;
			const uintptr_t base = uintptr_t(entity);

			if (entity->GetClientClass()->m_ClassID == ClassId_t::CC4 && *(bool*)(base + startedArming)) {
				// the ring fills over the 3 s plant
				const float remaining = std::max(*(float*)(base + armedTime) - now, 0.f);
				snprintf(buf, sizeof(buf), "%.1fs", remaining);
				char title[24];
				snprintf(title, sizeof(title), "PLANTING %s", siteOf(entity->GetAbsOrigin()));
				bomb = { "bomb", true, Color(255, 200, 40), title, buf };
				bomb.progress = std::clamp(1.f - remaining / 3.f, 0.f, 1.f);
			}
			else if (entity->GetClientClass()->m_ClassID == ClassId_t::CPlantedC4 && !*(bool*)(base + bombDefused)) {
				const float left = ((C_PlantedC4*)entity)->m_flC4Blow() - now;
				if (left <= 0.f)
					continue;

				const Vector origin = entity->GetAbsOrigin();
				const char* site = siteOf(origin);
				snprintf(buf, sizeof(buf), "%s  %.1fs", site, left);
				const Color danger(255, 90, 90);

				// the game's blast: 500 damage falling off with a 1750 radius (sigma = radius / 3), then armor
				const float distance = (origin - pLocal->WorldSpaceCenter()).Length();
				constexpr float sigma = 1750.f / 3.f;
				const int damage = int(CSGO_Armor(500.f * std::exp(-distance * distance / (2.f * sigma * sigma)), pLocal->m_ArmorValue()));
				const bool lethal = !pLocal->IsDead() && damage >= pLocal->m_iHealth();

				// the pill's colour is the share of our health the blast takes: green, yellow, orange, red at fatal.
				// The site and time stay off-white like the other pills' titles; the HUD eases the colour as it moves
				// dead or spectating there's no health to measure against: the pill stays green and shows no damage
				const float share = pLocal->IsDead() ? 0.f : std::clamp(float(damage) / float(std::max(pLocal->m_iHealth(), 1)), 0.f, 1.f);
				constexpr int stops[4][3] = { { 90, 220, 120 }, { 240, 215, 70 }, { 255, 150, 50 }, { 255, 90, 90 } };
				const float at = share * 3.f;
				const int from = std::min(int(at), 2);
				const float t = at - float(from);
				const auto lerp = [&](int channel) { return int(float(stops[from][channel]) + float(stops[from + 1][channel] - stops[from][channel]) * t + 0.5f); };
				const Color heat(lerp(0), lerp(1), lerp(2));
				bomb = { "bomb", true, heat, buf };
				bomb.titleColor = Color(220, 220, 220, 255);
				const float fuse = mp_c4timer ? std::max(mp_c4timer->GetFloat(), 1.f) : 40.f;
				bomb.progress = std::clamp(left / fuse, 0.f, 1.f);

				auto defuser = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntityFromHandle(*(CBaseHandle*)(base + bombDefuser));
				if (defuser) {
					// defusing: the ring drains with the defuse instead, green in time, red too late
					const float defuse = std::max(*(float*)(base + defuseCountDown) - now, 0.f);
					const float length = defuseLength ? *(float*)(base + defuseLength) : 10.f;
					snprintf(buf, sizeof(buf), "DEFUSE  %.1fs", defuse);
					bomb.title = buf;
					bomb.color = defuse <= left ? Color(90, 220, 120) : danger;
					bomb.progress = std::clamp(defuse / std::max(length, 1.f), 0.f, 1.f);
					snprintf(buf, sizeof(buf), defuse <= left ? "in time" : "too late");
				}
				else if (damage <= 0 || pLocal->IsDead()) {
					buf[0] = 0;
				}
				else if (lethal) {
					snprintf(buf, sizeof(buf), "fatal");
					bomb.valueColor = Color(255, 138, 138, 255);
				}
				else {
					snprintf(buf, sizeof(buf), "-%d HP", damage);
				}
				bomb.desc = buf;
			}
		}
		bomb.enabled &= g_Vars.esp.indicator_bomb;
		list.push_back(bomb);
	}

	const bool brokeLC = g_Vars.globals.bBrokeLC;
	list.push_back({ "lc", !(pLocal->m_fFlags() & FL_ONGROUND) && g_Vars.esp.indicator_breaklc, brokeLC ? green : red, "LC",
		brokeLC ? "broken" : "" });

	// green when the LBY is more than 35 from our real head: an LBY resolver then shoots where the head isn't. Measured on
	// the LBY the server last sent us, against the real the anti-aim gives choked ticks. It used to compare our LBY
	// guess with the sent tick's yaw, which is the fake: an LBY sitting on the fake (what a breaker wants) showed red
	const QAngle& real = g_Vars.globals.m_angLastReal;
	const bool haveReal = g_Vars.antiaim.enabled && (real.x != 0.f || real.y != 0.f);
	const float lbyDelta = std::abs(Math::AngleNormalize(g_Vars.globals.m_flServerLby - (haveReal ? real.y : g_Vars.globals.RegularAngles.y)));
	// the anti-aim's own timer, on the same clock (tickbase); the old one only ticked on packet starts
	const float untilUpdate = g_Vars.globals.m_flNextLbyUpdate - TICKS_TO_TIME(pLocal->m_nTickBase());
	snprintf(buf, sizeof(buf), "%.1fs", untilUpdate);
	// the countdown only shows on a cycle that started above 0.3 s: moving, LBY updates every 0.22 s and the
	// line would just flicker "0.2s"; standing (1.1 s cycles) it shows the whole way down to the flick
	static float cycleStart = 0.f, lastUntil = 0.f;
	if (untilUpdate > lastUntil + 0.05f)
		cycleStart = untilUpdate;
	lastUntil = untilUpdate;
	const bool showCountdown = untilUpdate > 0.f && untilUpdate < 2.f && cycleStart > 0.3f;
	list.push_back({ "lby", g_Vars.esp.indicator_lby, lbyDelta > 35.f ? green : red, "LBY", showCountdown ? buf : "" });

	static const char* sides[] = { "LEFT", "BACK", "RIGHT" };
	const int side = g_Vars.globals.manual_aa;
	list.push_back({ "side", g_Vars.esp.indicator_side && side >= 0 && side <= 2, white, side >= 0 && side <= 2 ? sides[side] : "", "" });

	const int damage = g_Vars.globals.OverrideMinDmgAmount;
	snprintf(buf, sizeof(buf), damage > 100 ? "HP+%d" : "%d", damage > 100 ? damage - 100 : damage);
	list.push_back({ "dmg", g_Vars.rage.key_dmg_override.enabled && g_Vars.globals.OverridingMinDmg && g_Vars.esp.indicator_dmg, white, "DMG", buf });

	// double tap, teleport (slow guns) or ideal tick (teleport back to the auto peek start)
	const int charged = g_DoubleTap.charged;
	if (!g_DoubleTap.weaponOk)
		snprintf(buf, sizeof(buf), "no gun");
	else
		snprintf(buf, sizeof(buf), "%d/%d", charged, DoubleTap_t::ChargeLimit());
	list.push_back({ "dt", g_Vars.rage.exploit && g_Vars.rage.double_tap_bind.enabled && g_Vars.esp.indicator_exploits,
		!g_DoubleTap.weaponOk ? grey : charged >= DoubleTap_t::ChargeLimit() ? white : red,
		"DOUBLE TAP", buf });

	// hide shots hands a charged tick shift its shot: that one is sent on purpose
	const bool tickShiftShot = g_Vars.rage.exploit && g_Vars.rage.double_tap_bind.enabled && charged > 0;
	list.push_back({ "hs", g_Vars.rage.hide_shots && g_Vars.esp.indicator_exploits, tickShiftShot ? grey : white,
		"HIDE SHOTS", tickShiftShot ? "double tap" : "" });

	list.push_back({ "baim", g_Vars.rage.prefer_body.enabled && g_Vars.esp.indicator_baim, white, "BODY AIM", "" });



	// the real and fake arrows round the crosshair: both yaws as the camera sees them
	{
		QAngle view;
		Interfaces::m_pEngine->GetViewAngles(view);
		const bool shown = g_Vars.esp.aa_arrows && g_Vars.antiaim.enabled && !pLocal->IsDead();
		menu::SetArrows(Math::AngleNormalize(g_Vars.globals.m_angLastReal.y - view.y), Math::AngleNormalize(g_Vars.globals.m_FakeAngles.y - view.y), shown);
	}

	// dead or spectating, only the bomb's pill is ours to show; the rest are published off, which fades them out
	if (pLocal->IsDead())
		for (auto& ind : list)
			if (std::strcmp(ind.id, "bomb") != 0)
				ind.enabled = false;

	// drawn by the menu's HUD (ImGui: anti-aliased); here they only become rows
	std::string GetWeaponIcon(const int id);
	const auto pack = [](Color c) { return unsigned(c.r()) | unsigned(c.g()) << 8 | unsigned(c.b()) << 16 | unsigned(c.a()) << 24; };
	std::vector<menu::IndicatorRow> rows(list.size());
	for (size_t i = 0; i < list.size(); ++i) {
		auto& ind = list[i];
		auto& row = rows[i];
		snprintf(row.id, sizeof(row.id), "%s", ind.id);
		snprintf(row.title, sizeof(row.title), "%s", ind.title.c_str());
		snprintf(row.value, sizeof(row.value), "%s", ind.desc.c_str());
		const std::string id = ind.id;
		if (id == "bomb")
			snprintf(row.glyph, sizeof(row.glyph), "%s", GetWeaponIcon(WEAPON_C4).c_str());
		row.color = pack(ind.color);
		row.valueColor = pack(ind.valueColor);
		row.enabled = ind.enabled;
		row.progress = ind.progress;
		row.titleColor = ind.titleColor.a() ? pack(ind.titleColor) : 0;
	}
	menu::SetIndicators(rows.data(), int(rows.size()));
}

namespace menu { void SetSpectators(const char* const* names, int count, bool shown); void SetUser(const char* name); void SetPing(int milliseconds); } // Vintage/menu/menu.h

void CEsp::SpectatorList(bool window) {

	std::vector< std::string > spectators{ "" };
	int h = Render::Engine::esp.m_size.m_height;
	C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();

	for (int i{ 1 }; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
		C_CSPlayer* player = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(i);
		if (!player)
			continue;

		if (player == pLocal)
			continue;

		if (player->IsDormant())
			continue;

		if (player->m_iHealth() > 0)
			continue;

		if (player->m_hObserverTarget() != pLocal)
			continue;

		player_info_t info;
		if (!Interfaces::m_pEngine->GetPlayerInfo(i, &info))
			continue;

		spectators.push_back(std::string(info.szName).substr(0, 24));
	}

	// drawn by the menu's HUD, in the keybind list's style
	const char* names[16] = {};
	int count = 0;
	for (size_t i = 1; i < spectators.size() && count < 16; ++i)
		names[count++] = spectators[i].c_str();
	menu::SetSpectators(names, count, true);


}

// lol
bool IsAimingAtPlayerThroughPenetrableWall(C_CSPlayer* local, C_WeaponCSBaseGun* pWeapon) {
	auto weaponInfo = pWeapon->GetCSWeaponData();
	if (!weaponInfo.IsValid())
		return -1.0f;

	QAngle view_angles;
	Interfaces::m_pEngine->GetViewAngles(view_angles);

	Autowall::C_FireBulletData data;

	data.m_Player = local;
	data.m_TargetPlayer = nullptr;
	data.m_bPenetration = true;
	data.m_vecStart = local->GetEyePosition();
	data.m_vecDirection = view_angles.ToVectors();
	data.m_vecDirection.Normalize();
	data.m_flMaxLength = 8192.f; // a range, not the direction's length (that was 1, so falloff used the trace fraction)
	data.m_WeaponData = weaponInfo.Xor();
	data.m_flCurrentDamage = static_cast<float>(weaponInfo->m_iWeaponDamage);

	return Autowall::FireBullets(&data) >= 1.f;
}

float GetPenetrationDamage(C_CSPlayer* local, C_WeaponCSBaseGun* pWeapon) {
	auto weaponInfo = pWeapon->GetCSWeaponData();
	if (!weaponInfo.IsValid())
		return -1.0f;

	Autowall::C_FireBulletData data;

	data.m_iPenetrationCount = 4;
	data.m_Player = local;
	data.m_TargetPlayer = nullptr;

	QAngle view_angles;
	Interfaces::m_pEngine->GetViewAngles(view_angles);
	data.m_vecStart = local->GetEyePosition();
	data.m_vecDirection = view_angles.ToVectors();
	data.m_vecDirection.Normalize();
	data.m_flMaxLength = 8192.f; // a range, not the direction's length (that was 1, so falloff used the trace fraction)
	data.m_WeaponData = weaponInfo.Xor();
	data.m_flTraceLength = 0.0f;

	data.m_flCurrentDamage = static_cast<float>(weaponInfo->m_iWeaponDamage);

	CTraceFilter filter;
	filter.pSkip = local;

	Vector end = data.m_vecStart + data.m_vecDirection * weaponInfo->m_flWeaponRange;

	Autowall::TraceLine(data.m_vecStart, end, MASK_SHOT_HULL | CONTENTS_HITBOX, &filter, &data.m_EnterTrace);
	Autowall::ClipTraceToPlayers(data.m_vecStart, end + data.m_vecDirection * 40.0f, MASK_SHOT_HULL | CONTENTS_HITBOX, &filter, &data.m_EnterTrace);
	if (data.m_EnterTrace.fraction == 1.f)
		return -1.0f;

	data.m_flTraceLength += data.m_flMaxLength * data.m_EnterTrace.fraction;
	if (data.m_flMaxLength != 0.0f && data.m_flTraceLength >= data.m_flMaxLength)
		return data.m_flCurrentDamage;

	data.m_flCurrentDamage *= powf(weaponInfo->m_flRangeModifier, data.m_flTraceLength * 0.002f);
	data.m_EnterSurfaceData = Interfaces::m_pPhysSurface->GetSurfaceData(data.m_EnterTrace.surface.surfaceProps);

	C_BasePlayer* hit_player = static_cast<C_BasePlayer*>(data.m_EnterTrace.hit_entity);
	bool can_do_damage = (data.m_EnterTrace.hitgroup >= Hitgroup_Head && data.m_EnterTrace.hitgroup <= Hitgroup_Gear);
	bool hit_target = !data.m_TargetPlayer || hit_player == data.m_TargetPlayer;
	if (can_do_damage && hit_player && hit_player->EntIndex() <= Interfaces::m_pGlobalVars->maxClients && hit_player->EntIndex() > 0 && hit_target) {
		if (pWeapon && pWeapon->m_iItemDefinitionIndex() == WEAPON_ZEUS)
			return (data.m_flCurrentDamage * 0.9f);

		if (pWeapon->m_iItemDefinitionIndex() == WEAPON_ZEUS) {
			data.m_EnterTrace.hitgroup = Hitgroup_Generic;
		}

		data.m_flCurrentDamage = Autowall::ScaleDamage((C_CSPlayer*)hit_player, data.m_flCurrentDamage, weaponInfo->m_flArmorRatio, data.m_EnterTrace.hitgroup);
		return data.m_flCurrentDamage;
	};

	if (data.m_flTraceLength > 3000.0f && weaponInfo->m_flPenetration > 0.f || 0.1f > data.m_EnterSurfaceData->game.flPenetrationModifier)
		return -1.0f;

	if (Autowall::HandleBulletPenetration(&data))
		return -1.0f;

	return data.m_flCurrentDamage;
};

void CEsp::PenetrateCrosshair(Vector2D center) {
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!local || local->IsDead())
		return;

	C_WeaponCSBaseGun* pWeapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
	if (!pWeapon)
		return;

	if (!pWeapon->GetCSWeaponData().IsValid())
		return;

	auto type = pWeapon->GetCSWeaponData().Xor()->m_iWeaponType;

	if (type == WEAPONTYPE_KNIFE || type == WEAPONTYPE_C4 || type == WEAPONTYPE_GRENADE)
		return;

	// two full autowall runs: only when the penetration crosshair is on (they ran every frame regardless)
	if (!g_Vars.esp.autowall_crosshair)
		return;
	g_Vars.globals.m_nPenetrationDmg = (int)GetPenetrationDamage(local, pWeapon);
	g_Vars.globals.m_bAimAtEnemyThruWallOrVisibleLoool = IsAimingAtPlayerThroughPenetrableWall(local, pWeapon);
	Color color = g_Vars.globals.m_bAimAtEnemyThruWallOrVisibleLoool ? (Color(0, 30, 225, 210)) : (g_Vars.globals.m_nPenetrationDmg >= 1 ? Color(0, 255, 0, 210) : Color(255, 0, 0, 210));

	if (g_Vars.esp.autowall_crosshair) {
		Render::Engine::RectFilled(center - 1, { 3, 3 }, Color(0, 0, 0, 125));
		Render::Engine::RectFilled(Vector2D(center.x, center.y - 1), Vector2D(1, 3), color);
		Render::Engine::RectFilled(Vector2D(center.x - 1, center.y), Vector2D(3, 1), color);
	}
}

void CEsp::DrawAntiAimIndicator() {
	if (!g_Vars.antiaim.manual || !Interfaces::m_pEngine->IsInGame())
		return;

	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!local || local->IsDead())
		return;

	//if( g_Vars.globals.manual_aa == -1 )
	//	return;

	bool bLeft = false, bRight = false, bBack = false;
	switch (g_Vars.globals.manual_aa) {
	case 0:
		bLeft = true;
		bRight = false;
		bBack = false;
		break;
	case 1:
		bLeft = false;
		bRight = false;
		bBack = true;
		break;
	case 2:
		bLeft = false;
		bRight = true;
		bBack = false;
		break;
	}

	Color color = g_Vars.antiaim.manual_color.ToRegularColor();

	float alpha = floor(sin(Interfaces::m_pGlobalVars->realtime * 4) * (color.RGBA[3] / 2 - 1) + color.RGBA[3] / 2);

	color.RGBA[3] = alpha;

	// Polygon points aka arrows
	auto ScreenSize = Render::GetScreenSize();
	int x = ScreenSize.x / 2;
	int y = ScreenSize.y / 2;

	if (bLeft) {
		Render::Engine::RectFilled(x - 50, y - 10, 1, 21, color);
		Render::Engine::RectFilled(x - 51, y - 10 + 1, 1, 19, color);
		Render::Engine::RectFilled(x - 52, y - 10 + 2, 1, 17, color);
		Render::Engine::RectFilled(x - 53, y - 10 + 3, 1, 15, color);
		Render::Engine::RectFilled(x - 54, y - 10 + 4, 1, 13, color);
		Render::Engine::RectFilled(x - 55, y - 10 + 5, 1, 11, color);
		Render::Engine::RectFilled(x - 56, y - 10 + 6, 1, 9, color);
		Render::Engine::RectFilled(x - 57, y - 10 + 7, 1, 7, color);
		Render::Engine::RectFilled(x - 58, y - 10 + 8, 1, 5, color);
		Render::Engine::RectFilled(x - 59, y - 10 + 9, 1, 3, color);
		Render::Engine::RectFilled(x - 60, y - 10 + 10, 1, 1, color);
	}
	else {
		Render::Engine::RectFilled(x - 50, y - 10, 1, 21, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 51, y - 10 + 1, 1, 19, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 52, y - 10 + 2, 1, 17, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 53, y - 10 + 3, 1, 15, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 54, y - 10 + 4, 1, 13, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 55, y - 10 + 5, 1, 11, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 56, y - 10 + 6, 1, 9, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 57, y - 10 + 7, 1, 7, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 58, y - 10 + 8, 1, 5, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 59, y - 10 + 9, 1, 3, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 60, y - 10 + 10, 1, 1, { 0, 0, 0, 125 });
	}

	if (bRight) {
		Render::Engine::RectFilled(x + 50, y - 10, 1, 21, color);
		Render::Engine::RectFilled(x + 51, y - 10 + 1, 1, 19, color);
		Render::Engine::RectFilled(x + 52, y - 10 + 2, 1, 17, color);
		Render::Engine::RectFilled(x + 53, y - 10 + 3, 1, 15, color);
		Render::Engine::RectFilled(x + 54, y - 10 + 4, 1, 13, color);
		Render::Engine::RectFilled(x + 55, y - 10 + 5, 1, 11, color);
		Render::Engine::RectFilled(x + 56, y - 10 + 6, 1, 9, color);
		Render::Engine::RectFilled(x + 57, y - 10 + 7, 1, 7, color);
		Render::Engine::RectFilled(x + 58, y - 10 + 8, 1, 5, color);
		Render::Engine::RectFilled(x + 59, y - 10 + 9, 1, 3, color);
		Render::Engine::RectFilled(x + 60, y - 10 + 10, 1, 1, color);
	}
	else {
		Render::Engine::RectFilled(x + 50, y - 10, 1, 21, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 51, y - 10 + 1, 1, 19, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 52, y - 10 + 2, 1, 17, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 53, y - 10 + 3, 1, 15, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 54, y - 10 + 4, 1, 13, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 55, y - 10 + 5, 1, 11, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 56, y - 10 + 6, 1, 9, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 57, y - 10 + 7, 1, 7, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 58, y - 10 + 8, 1, 5, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 59, y - 10 + 9, 1, 3, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x + 60, y - 10 + 10, 1, 1, { 0, 0, 0, 125 });
	}
	if (bBack) {
		Render::Engine::RectFilled(x - 10, y + 50, 21, 1, color);
		Render::Engine::RectFilled(x - 10 + 1, y + 51, 19, 1, color);
		Render::Engine::RectFilled(x - 10 + 2, y + 52, 17, 1, color);
		Render::Engine::RectFilled(x - 10 + 3, y + 53, 15, 1, color);
		Render::Engine::RectFilled(x - 10 + 4, y + 54, 13, 1, color);
		Render::Engine::RectFilled(x - 10 + 5, y + 55, 11, 1, color);
		Render::Engine::RectFilled(x - 10 + 6, y + 56, 9, 1, color);
		Render::Engine::RectFilled(x - 10 + 7, y + 57, 7, 1, color);
		Render::Engine::RectFilled(x - 10 + 8, y + 58, 5, 1, color);
		Render::Engine::RectFilled(x - 10 + 9, y + 59, 3, 1, color);
		Render::Engine::RectFilled(x - 10 + 10, y + 60, 1, 1, color);
	}
	else {
		Render::Engine::RectFilled(x - 10, y + 50, 21, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 1, y + 51, 19, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 2, y + 52, 17, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 3, y + 53, 15, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 4, y + 54, 13, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 5, y + 55, 11, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 6, y + 56, 9, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 7, y + 57, 7, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 8, y + 58, 5, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 9, y + 59, 3, 1, { 0, 0, 0, 125 });
		Render::Engine::RectFilled(x - 10 + 10, y + 60, 1, 1, { 0, 0, 0, 125 });
	}
}

void CEsp::DrawZeusDistance() {
	if (!g_Vars.esp.zeus_distance)
		return;

	C_CSPlayer* pLocalPlayer = C_CSPlayer::GetLocalPlayer();

	if (!pLocalPlayer || pLocalPlayer->IsDead())
		return;

	C_WeaponCSBaseGun* pWeapon = (C_WeaponCSBaseGun*)pLocalPlayer->m_hActiveWeapon().Get();

	if (!pWeapon)
		return;

	auto pWeaponInfo = pWeapon->GetCSWeaponData();
	if (!pWeaponInfo.IsValid())
		return;

	if (!(pWeapon->m_iItemDefinitionIndex() == WEAPON_ZEUS))
		return;

	auto collision = pLocalPlayer->m_Collision();
	Vector eyePos = pLocalPlayer->GetAbsOrigin() + (collision->m_vecMins + collision->m_vecMaxs) * 0.5f;

	float flBestDistance = FLT_MAX;
	C_CSPlayer* pBestPlayer = nullptr;

	for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; i++) {

		C_CSPlayer* player = (C_CSPlayer*)(Interfaces::m_pEntList->GetClientEntity(i));

		if (!player || player == pLocalPlayer || player->IsTeammate(pLocalPlayer) || player->IsDead() || player->IsDormant())
			continue;

		float Dist = pLocalPlayer->m_vecOrigin().Distance(player->m_vecOrigin());

		if (Dist < flBestDistance) {
			flBestDistance = Dist;
			pBestPlayer = player;
		}
	}

	auto GetZeusRange = [&](C_CSPlayer* player) -> float {
		const float RangeModifier = 0.00490000006f, MaxDamage = 500.f;
		return (log(player->m_iHealth() / MaxDamage) / log(RangeModifier)) / 0.002f;
	};

	float flRange = 0.f;
	if (pBestPlayer) {
		flRange = GetZeusRange(pBestPlayer);
	}

	const int accuracy = 360;
	const float step = DirectX::XM_2PI / accuracy;
	for (float a = 0.0f; a < DirectX::XM_2PI; a += step) {
		float a_c, a_s, as_c, as_s;
		DirectX::XMScalarSinCos(&a_s, &a_c, a);
		DirectX::XMScalarSinCos(&as_s, &as_c, a + step);

		Vector startPos = Vector(a_c * flRange + eyePos.x, a_s * flRange + eyePos.y, eyePos.z);
		Vector endPos = Vector(as_c * flRange + eyePos.x, as_s * flRange + eyePos.y, eyePos.z);

		Ray_t ray;
		CGameTrace tr;
		CTraceFilter filter = CTraceFilter();
		filter.pSkip = pLocalPlayer;

		ray.Init(eyePos, startPos);
		Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &tr);

		auto frac_1 = tr.fraction;
		Vector2D start2d;
		if (!WorldToScreen(tr.endpos, start2d))
			continue;

		ray.Init(eyePos, endPos);
		Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &tr);

		Vector2D end2d;

		if (!WorldToScreen(tr.endpos, end2d))
			continue;

		Render::Engine::Line(start2d, end2d, g_Vars.esp.zeus_distance_color.ToRegularColor());
	}
}

std::string GetWeaponIcon(const int id);

// the timer badge shared by fire and smoke: a dark disc with the grenade icon, a ring that drains with the time left,
// and the seconds under it
static void DrawTimerBadge(const Vector2D& at, int weaponId, float share, float timeLeft, const Color& ring) {
	const std::string icon = GetWeaponIcon(weaponId);
	const auto iconSize = Render::Engine::cs.size(icon);
	const float radius = std::max(iconSize.m_width, iconSize.m_height) * 0.5f + 5.f;
	Render::Engine::SmoothCircle(at.x, at.y, radius, Color(26, 26, 30, 210));
	share = std::clamp(share, 0.f, 1.f);
	const int arcSegments = std::max(1, int(32 * share));
	for (int k = 0; k < arcSegments; ++k) {
		const float a0 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * k / arcSegments;
		const float a1 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * (k + 1) / arcSegments;
		for (float r : { radius + 1.f, radius + 2.f })
			Render::Engine::Line(Vector2D(at.x + std::cos(a0) * r, at.y + std::sin(a0) * r),
				Vector2D(at.x + std::cos(a1) * r, at.y + std::sin(a1) * r), ring);
	}
	Render::Engine::cs.string(at.x, at.y - iconSize.m_height * 0.5f, Color(255, 255, 255, 230), icon, Render::Engine::ALIGN_CENTER);

	char label[16];
	snprintf(label, sizeof(label), "%.1fs", timeLeft);
	Render::Engine::segoe.string(at.x, at.y + radius + 4.f, Color(255, 255, 255, 220), label, Render::Engine::ALIGN_CENTER);
}

// a burning molotov drawn from its real flames: one rounded outline around them all, standing a little wider than
// the fire, a fill that brightens toward that edge, and a badge with the molotov icon, a ring that drains as it
// burns out, and the time
static void DrawInferno(C_BaseEntity* inferno, bool harmful, bool incendiary, float timeLeft) {
	static const auto fireCount = Engine::PropManager::Instance()->GetOffset(XorStr("DT_Inferno"), XorStr("m_fireCount"));
	static const auto fireX = Engine::PropManager::Instance()->GetOffset(XorStr("DT_Inferno"), XorStr("m_fireXDelta"));
	static const auto fireY = Engine::PropManager::Instance()->GetOffset(XorStr("DT_Inferno"), XorStr("m_fireYDelta"));
	static const auto fireZ = Engine::PropManager::Instance()->GetOffset(XorStr("DT_Inferno"), XorStr("m_fireZDelta"));
	static const auto burning = Engine::PropManager::Instance()->GetOffset(XorStr("DT_Inferno"), XorStr("m_bFireIsBurning"));
	// The outline marks where your feet are safe, not where the flames are: fire hurts once your body touches a flame,
	// and your body reaches 16 units round your feet. At 42 (the flames' own reach) players took damage standing
	// outside the line (screenshot: burning a body-width past it), so the flames' reach plus the body, rounded up
	constexpr float FLAME_RADIUS = 60.f;
	constexpr int DIRECTIONS = 64, SMOOTHING = 4;

	const uintptr_t base = uintptr_t(inferno);
	const Vector origin = inferno->GetAbsOrigin();
	const int count = std::clamp(*(int*)(base + fireCount), 0, 100);

	std::vector<Vector> flames;
	for (int i = 0; i < count; ++i) {
		if (*(bool*)(base + burning + i))
			flames.emplace_back(origin + Vector(float(*(int*)(base + fireX + i * 4)), float(*(int*)(base + fireY + i * 4)), float(*(int*)(base + fireZ + i * 4))));
	}
	if (flames.empty())
		return;

	Color theme = Render::Engine::Theme();
	Color fill = harmful ? Color(theme.r(), theme.g(), theme.b(), 70) : Color(210, 210, 210, 40);
	Color edge = harmful ? Color(theme.r(), theme.g(), theme.b(), 235) : Color(220, 220, 220, 160);
	Color hiddenEdge(edge.r(), edge.g(), edge.b(), 70);

	auto local = C_CSPlayer::GetLocalPlayer();
	const Vector eye = local ? local->GetEyePosition() : Vector();
	// fire we can't see from here (round a corner, behind a wall) isn't painted over the wall
	const auto visible = [&](const Vector& point) {
		CTraceFilterWorldOnly filter;
		CGameTrace trace;
		Interfaces::m_pEngineTrace->TraceRay(Ray_t(eye, point + Vector(0.f, 0.f, 6.f)), MASK_SOLID_BRUSHONLY, &filter, &trace);
		return trace.fraction > 0.97f;
	};
	// points right by the camera project far off the screen and streak across it
	const auto project = [&](const Vector& world, Vector2D& screen) {
		return (world - eye).Length() > 48.f && WorldToScreen(world, screen);
	};

	Vector centre;
	std::vector<Point2> discs;
	for (const auto& flame : flames) {
		centre += flame;
		discs.push_back({ flame.x, flame.y });
	}
	centre /= float(flames.size());

	// the outline: one point per direction, at the height of the flame that reaches furthest that way
	std::vector<int> owners;
	const auto reach = BlobOutline(discs, { centre.x, centre.y }, FLAME_RADIUS, DIRECTIONS, SMOOTHING, &owners);
	const Vector middleWorld = centre + Vector(0.f, 0.f, 2.f);
	std::vector<Vector> corners;
	for (int k = 0; k < DIRECTIONS; ++k) {
		const float angle = DirectX::XM_2PI * k / DIRECTIONS;
		corners.emplace_back(centre.x + std::cos(angle) * reach[k], centre.y + std::sin(angle) * reach[k],
			(owners[k] >= 0 ? flames[owners[k]].z : centre.z) + 2.f);
	}

	// The fill, brighter toward the edge so it blends into the line: the whole area faint, then two bands inside
	// the outline, each over the last. Filled only while the middle of the fire is in view: it has no per-part
	// visibility
	Vector2D middle;
	if (visible(centre) && project(middleWorld, middle)) {
		constexpr float BANDS[] = { 0.f, 0.72f, 0.88f }; // where each layer starts, as a share of the way out
		const Color layer(fill.r(), fill.g(), fill.b(), fill.a() / 2);
		for (const float start : BANDS) {
			Vector2D innerA, outerA;
			bool aOk = false;
			for (int k = 0; k <= DIRECTIONS; ++k) {
				const Vector& corner = corners[k % DIRECTIONS];
				Vector2D innerB, outerB;
				const bool bOk = project(corner, outerB) && (start == 0.f || project(middleWorld + (corner - middleWorld) * start, innerB));
				if (aOk && bOk) {
					if (start == 0.f)
						Render::Engine::FilledTriangle(middle, outerA, outerB, layer);
					else {
						Render::Engine::FilledTriangle(innerA, outerA, outerB, layer);
						Render::Engine::FilledTriangle(innerA, outerB, innerB, layer);
					}
				}
				innerA = innerB, outerA = outerB, aOk = bOk;
			}
		}
	}

	// the line, with a soft glow either side; faint where a wall hides it
	Vector2D previous;
	bool previousOk = false, previousSeen = false;
	for (int k = 0; k <= DIRECTIONS; ++k) {
		const Vector& corner = corners[k % DIRECTIONS];
		Vector2D current;
		const bool currentOk = project(corner, current), currentSeen = currentOk && visible(corner);
		if (previousOk && currentOk) {
			Color line = previousSeen && currentSeen ? edge : hiddenEdge;
			for (const float offset : { -2.f, 2.f })
				Render::Engine::Line(previous + Vector2D(0.f, offset), current + Vector2D(0.f, offset), Color(line.r(), line.g(), line.b(), line.a() / 6));
			for (const float offset : { -1.f, 1.f })
				Render::Engine::Line(previous + Vector2D(0.f, offset), current + Vector2D(0.f, offset), Color(line.r(), line.g(), line.b(), line.a() / 2));
			Render::Engine::Line(previous, current, line);
		}
		previous = current, previousOk = currentOk, previousSeen = currentSeen;
	}

	Vector2D badge;
	if (!project(centre, badge))
		return;
	DrawTimerBadge(badge, incendiary ? WEAPON_FIREBOMB : WEAPON_MOLOTOV, timeLeft / C_Inferno::GetExpiryTime(), timeLeft, edge);
}

// a smoke: its 120-unit cloud as a soft disc on the ground with an outline, and the same timer badge as fire
static void DrawSmoke(C_BaseEntity* smoke, float timeLeft) {
	constexpr float RADIUS = 120.f;
	constexpr int SEGMENTS = 32;
	const Vector origin = smoke->GetAbsOrigin();
	auto local = C_CSPlayer::GetLocalPlayer();
	const Vector eye = local ? local->GetEyePosition() : Vector();
	// points right by the camera project far off the screen and streak across it
	const auto project = [&](const Vector& world, Vector2D& screen) {
		return (world - eye).Length() > 48.f && WorldToScreen(world, screen);
	};

	const Color fill(200, 215, 230, 22), edge(200, 215, 230, 200);
	Vector2D middle, previous;
	const bool middleOk = project(origin + Vector(0.f, 0.f, 5.f), middle);
	bool previousOk = false;
	for (int k = 0; k <= SEGMENTS; ++k) {
		const float angle = DirectX::XM_2PI * k / SEGMENTS;
		Vector2D current;
		const bool currentOk = project(origin + Vector(std::cos(angle) * RADIUS, std::sin(angle) * RADIUS, 5.f), current);
		if (previousOk && currentOk) {
			if (middleOk)
				Render::Engine::FilledTriangle(middle, previous, current, fill);
			Render::Engine::Line(previous, current, edge);
		}
		previous = current;
		previousOk = currentOk;
	}

	Vector2D badge;
	if (project(origin + Vector(0.f, 0.f, 40.f), badge))
		DrawTimerBadge(badge, WEAPON_SMOKE, timeLeft / C_SmokeGrenadeProjectile::GetExpiryTime(), timeLeft, edge);
}

static int EspPercent();

// "Gradient lines" scope effect: grows in while scoped and out after, at the speed slider's percent per second
void CEsp::ScopeLines(bool scoped) {
	static float grow = 0.f, spread = 0.f;
	const float frameTime = Interfaces::m_pGlobalVars->absoluteframetime;
	const bool on = g_Vars.esp.remove_scope && g_Vars.esp.remove_scope_type == 1;
	grow = std::clamp(grow + (on && scoped ? 1.f : -1.f) * frameTime * g_Vars.esp.scope_line_speed / 100.f, 0.f, 1.f);
	if (!on || grow <= 0.f)
		return;

	const Vector2D screen = Render::GetScreenSize();
	// the cone (the same spread + inaccuracy hit chance uses) in pixels: Source's fov is 4:3 horizontal, so the
	// screen's half height spans tan(fov / 2) * 0.75
	float target = 0.f;
	if (g_Vars.esp.scope_line_spread) {
		const float cone = Engine::Prediction::Instance()->GetSpread() + Engine::Prediction::Instance()->GetInaccuracy();
		target = screen.y * 0.5f * std::tan(cone) / (std::tan(DEG2RAD(g_Vars.globals.m_flViewFov) * 0.5f) * 0.75f);
	}
	spread += (target - spread) * std::min(1.f, frameTime * 12.f);

	Engine::ScopeLineRect lines[4];
	Engine::ScopeLineRects(int(screen.x / 2), int(screen.y / 2), g_Vars.esp.scope_line_gap, int(spread),
		int(g_Vars.esp.scope_line_length * grow), g_Vars.esp.scope_line_thickness, lines);
	FloatColor& inner = g_Vars.esp.scope_line_inner;
	FloatColor& outer = g_Vars.esp.scope_line_outer;
	for (const auto& line : lines) {
		// two fades over each other make the gradient: the inner colour fading out, the outer one fading in
		const int innerAlpha = int(inner.a * 255.f), outerAlpha = int(outer.a * 255.f);
		Interfaces::m_pSurface->DrawSetColor(inner.ToRegularColor().OverrideAlpha(255));
		Interfaces::m_pSurface->DrawFilledRectFade(line.x, line.y, line.x + line.w, line.y + line.h,
			line.innerAtStart ? innerAlpha : 0, line.innerAtStart ? 0 : innerAlpha, line.horizontal);
		Interfaces::m_pSurface->DrawSetColor(outer.ToRegularColor().OverrideAlpha(255));
		Interfaces::m_pSurface->DrawFilledRectFade(line.x, line.y, line.x + line.w, line.y + line.h,
			line.innerAtStart ? 0 : outerAlpha, line.innerAtStart ? outerAlpha : 0, line.horizontal);
	}
}

// the net info bar's numbers, read here on the game's thread and drawn by the HUD (Vintage/menu/hud.cpp)
void CEsp::NetInfo() {
	menu::NetInfoValues values;
	INetChannelInfo* netChannel = Interfaces::m_pEngine->GetNetChannelInfo();
	values.shown = g_Vars.esp.net_info && netChannel && !m_LocalPlayer->IsDead();
	const int frames = fps(); // every paint, so its rolling average stays current
	if (values.shown) {
		float frameTime = 0.f, deviation = 0.f, startDeviation = 0.f;
		netChannel->GetRemoteFramerate(&frameTime, &deviation, &startDeviation);
		values.ping = int(netChannel->GetAvgLatency(FLOW_OUTGOING) * 1000.f + 0.5f);
		values.fps = frames;
		values.variance = startDeviation * 1000.f;
		values.speed = int(m_LocalPlayer->m_vecVelocity().Length2D());
		Color color = g_Vars.esp.net_info_color.ToRegularColor();
		values.color = unsigned(color.r()) | unsigned(color.g()) << 8 | unsigned(color.b()) << 16 | unsigned(color.a()) << 24;
	}
	menu::SetNetInfo(values);
}

void CEsp::Main() {
	Render::Engine::SyncScreen();
	Render::Engine::ScaleEspFonts(EspPercent());
	if (g_Vars.esp.spec_window_enabled)
		SpectatorList(true);
	else
		menu::SetSpectators(nullptr, 0, false);

	// the watermark's ping and the menu's user, read here on the game's thread: the overlay draws on the render
	// thread, where the net channel can be freed under it on a disconnect
	{
		INetChannelInfo* netChannel = Interfaces::m_pEngine->IsInGame() ? Interfaces::m_pEngine->GetNetChannelInfo() : nullptr;
		menu::SetPing(netChannel ? static_cast<int>(netChannel->GetAvgLatency(FLOW_OUTGOING) * 1000.0f + 0.5f) : -1);
		player_info_t info;
		if (Interfaces::m_pEngine->IsInGame() && Interfaces::m_pEngine->GetPlayerInfo(Interfaces::m_pEngine->GetLocalPlayer(), &info))
			menu::SetUser(info.szName);
	}

	m_LocalPlayer = C_CSPlayer::GetLocalPlayer();
	// one publish per paint, never clear-then-refill: the overlay copies on the render thread and would catch the empty list
	if (!g_Vars.globals.HackIsReady || !m_LocalPlayer || !Interfaces::m_pEngine->IsInGame()) {
		menu::SetIndicators(nullptr, 0);
		menu::SetArrows(0.f, 0.f, false);
		menu::SetNetInfo({});
		m_Hitmatrix.clear(); // the last map's positions and models
	}
	if (!g_Vars.globals.HackIsReady || !m_LocalPlayer || !Interfaces::m_pEngine->IsInGame())
		return;

	auto* activeGun = (C_WeaponCSBaseGun*)m_LocalPlayer->m_hActiveWeapon().Get();
	const bool sniperScoped = activeGun && activeGun->GetCSWeaponData().IsValid()
		&& activeGun->GetCSWeaponData()->m_iWeaponType == WEAPONTYPE_SNIPER_RIFLE && m_LocalPlayer->m_bIsScoped();
	if (g_Vars.esp.remove_scope && g_Vars.esp.remove_scope_type == 0 && sniperScoped) {
		Interfaces::m_pSurface->DrawSetColor(Color(0, 0, 0, 255));
		Vector2D center = Render::GetScreenSize();
		Interfaces::m_pSurface->DrawLine(center.x / 2, 0, center.x / 2, center.y);
		Interfaces::m_pSurface->DrawLine(0, center.y / 2, center.x, center.y / 2);

	}
	ScopeLines(sniperScoped);
	NetInfo();

	Indicators(); // dead too: the rows go out switched off (the bomb's stays), so the pills fade instead of vanishing

	// a damage number at each place we hit an enemy: every hit keeps its own, so two quick hits show two numbers
	if (g_Vars.esp.visualize_damage && Interfaces::m_pPrediction->GetUnpredictedGlobals()) {
		std::vector<Hitmarkers::Hitmarkers_t> hits;
		{
			std::lock_guard<std::mutex> guard(Hitmarkers::m_hitmarkerLock); // copies, not references into the shared list
			hits = Hitmarkers::m_vecWorldHitmarkers;
		}
		// held 0.5 s, then fades over 1 s while drifting up 30 px; timed off the clock, not per frame
		constexpr float HOLD = 0.5f, FADE = 1.0f, RISE = 30.0f;
		const float now = Interfaces::m_pPrediction->GetUnpredictedGlobals()->curtime;
		float previousTime = -1.f;
		int stacked = 0;
		for (const auto& info : hits) {
			if (info.m_flDamage <= 0.f)
				continue;
			const float age = now - info.m_flTime;
			const float alpha = std::clamp(1.0f - (age - HOLD) / FADE, 0.0f, 1.0f);
			// age < 0: the hit is from before a map change (curtime restarted), not a fresh one
			if (alpha <= 0.0f || age < 0.0f)
				continue;
			// hits from the same moment (double tap) rise together: the later one sits a line higher
			stacked = std::fabs(info.m_flTime - previousTime) < 0.15f ? stacked + 1 : 0;
			previousTime = info.m_flTime;

			Vector2D vecPos;
			if (!WorldToScreen(Vector(info.m_flPosX, info.m_flPosY, info.m_flPosZ), vecPos))
				continue;
			const float rise = RISE * std::clamp(age / (HOLD + FADE), 0.0f, 1.0f);
			const std::string text = std::to_string(int(info.m_flDamage));
			auto vecTextSize = Render::Engine::name_bold.size(text);
			Vector2D vecRenderPos = vecPos - Vector2D(vecTextSize.m_width / 2, 8 + vecTextSize.m_height * (1 + stacked) + rise);
			Render::Engine::name_bold.string(vecRenderPos.x, vecRenderPos.y, Color(info.m_uColor).OverrideAlpha(int(255 * alpha)), text);
		}
	}

	if (!g_Vars.esp.esp_enable)
		return;

	OverlayInfo();

	static float auto_peek_radius = 0.f;
	bool condition = g_Vars.misc.autopeek && g_Vars.misc.autopeek_visualise && !AutoPeekPos.IsZero() && g_Vars.misc.autopeek_bind.enabled;
	float multiplier = static_cast<float>((1.0f / 0.05f) * Interfaces::m_pGlobalVars->frametime);
	if (condition) {
		auto_peek_radius += multiplier * (1.0f - auto_peek_radius);
	}
	else {
		// makes the animation end faster
		// if we dont do dis ther is like a 1.f radius circle for like 1 second
		if (auto_peek_radius > 0.01f)
			auto_peek_radius += multiplier * (0.0f - auto_peek_radius);
		else
			auto_peek_radius = 0.0f;
	}

	auto_peek_radius = std::clamp(auto_peek_radius, 0.f, 1.0f);

	// fixes the fadeout disappearing rlly fast
	static Vector last_autopeek_pos = AutoPeekPos;
	if (!AutoPeekPos.IsZero()) {
		last_autopeek_pos = AutoPeekPos;
	}

	if (auto_peek_radius > 0.f) {
		//* 0.4f
		Render::Engine::WorldCircle(AutoPeekPos.IsZero() ? last_autopeek_pos : AutoPeekPos, 15.f * auto_peek_radius,
			g_Vars.misc.autopeek_color.ToRegularColor(), g_Vars.misc.autopeek_color.ToRegularColor().OverrideAlpha(g_Vars.misc.autopeek_color.ToRegularColor().a() * 0.4f, true));
	}

	DrawZeusDistance();

	Vector2D points[8];
	Vector2D center;


	if (g_Vars.esp.hitskeleton)
		DrawHitSkeleton();

	for (int i = 0; i <= Interfaces::m_pEntList->GetHighestEntityIndex(); ++i) {
		auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(i);

		if (!entity)
			continue;

		if (!entity->GetClientClass() /*|| !entity->GetClientClass( )->m_ClassID*/)
			continue;

		if (g_Vars.esp.nades) {
			// a grenade in the air: its icon on it and its name under it, no badge
			{
				const int classId = entity->GetClientClass()->m_ClassID;
				int weapon = 0;
				const char* name = nullptr;
				if (classId == CBaseCSGrenadeProjectile) {
					const model_t* model = entity->GetModel();
					studiohdr_t* hdr = model ? Interfaces::m_pModelInfo->GetStudiomodel(model) : nullptr;
					const bool flash = hdr && strstr(hdr->szName, "flash");
					weapon = flash ? WEAPON_FLASHBANG : WEAPON_HEGRENADE;
					name = flash ? "FLASH" : "NADE";
				}
				else if (classId == CMolotovProjectile) {
					weapon = WEAPON_MOLOTOV;
					name = "MOLLY";
				}
				else if (classId == CSmokeGrenadeProjectile && ((C_SmokeGrenadeProjectile*)entity)->m_nSmokeEffectTickBegin() <= 0) {
					weapon = WEAPON_SMOKE;
					name = "SMOKE";
				}
				else if (classId == CDecoyProjectile) {
					weapon = WEAPON_DECOY;
					name = "DECOY";
				}
				Vector2D at;
				if (name && !entity->IsDormant() && WorldToScreen(entity->GetAbsOrigin(), at)) {
					const std::string icon = GetWeaponIcon(weapon);
					const auto size = Render::Engine::cs_small.size(icon);
					Render::Engine::cs_small.string(at.x, at.y - size.m_height, Color(255, 255, 255, 235), icon, Render::Engine::ALIGN_CENTER);
					Render::Engine::pixel_reg.string(at.x, at.y + 1.f, Color(235, 235, 235, 220), name, Render::Engine::ALIGN_CENTER);
				}
			}

			if (entity->GetClientClass()->m_ClassID == CInferno) {
				auto thrower = (C_CSPlayer*)entity->m_hOwnerEntity().Get();
				const float timeLeft = ((C_Inferno*)entity)->m_flSpawnTime() + C_Inferno::GetExpiryTime() - Interfaces::m_pGlobalVars->curtime;
				// teammates' fire only burns us with friendly fire on; our own always can
				const bool harmful = !thrower || thrower == m_LocalPlayer || !thrower->IsTeammate(m_LocalPlayer)
					|| (g_Vars.mp_friendlyfire && g_Vars.mp_friendlyfire->GetInt() != 0);
				if (timeLeft > 0.05f)
					DrawInferno(entity, harmful, thrower && thrower->m_iTeamNum() == TEAM_CT, timeLeft);
			}

			C_SmokeGrenadeProjectile* pSmokeEffect = reinterpret_cast<C_SmokeGrenadeProjectile*>(entity);
			if (pSmokeEffect->GetClientClass()->m_ClassID == CSmokeGrenadeProjectile && pSmokeEffect->m_nSmokeEffectTickBegin() > 0) {
				const float timeLeft = TICKS_TO_TIME(pSmokeEffect->m_nSmokeEffectTickBegin()) + C_SmokeGrenadeProjectile::GetExpiryTime()
					- Interfaces::m_pGlobalVars->curtime;
				if (timeLeft > 0.05f)
					DrawSmoke(entity, timeLeft);
			}
		}

		auto player = ToCSPlayer(entity);

		if (ValidPlayer(player) && i <= 64) {
			g_Vars.globals.m_vecTextInfo[i].clear();

			if (Begin(player)) {
				// a dormant player's ESP is all grey: no colour on anything we can't currently see
				Render::Engine::greyscale = player->IsDormant() || IExtendedEsp::Get()->Heard(i);
				if (g_Vars.esp.skeleton)
					DrawSkeleton(player);

				if (g_Vars.esp.box)
					DrawBox(m_Data.bbox, g_Vars.esp.box_color, player);

				if (g_Vars.esp.health)
					DrawHealthBar(player, m_Data.bbox);

				DrawInfo(player, m_Data.bbox, m_Data.info);

				if (g_Vars.esp.name)
					DrawName(player, m_Data.bbox, m_Data.info);

				if (g_Vars.esp.draw_ammo_bar || g_Vars.esp.draw_lby_bar)
					AmmoBar(player, m_Data.bbox);

				DrawBottomInfo(player, m_Data.bbox, m_Data.info);
				Render::Engine::greyscale = false;
			}
		}


		// fog is set through the engine's fog_ cvars (ApplyFog in FrameStageNotify), which works on maps with no
		// fog controller too; the controller itself has nothing to draw
		if (entity->GetClientClass()->m_ClassID == CFogController)
			continue;

		// ground items fade from 300 to 810 units away, measured from whoever we watch while dead (as Fatality 2018).
		// Not while free roaming: that keeps the last target, far from the camera
		Vector viewpoint = m_LocalPlayer->GetAbsOrigin();
		if (m_LocalPlayer->IsDead()) {
			const int mode = m_LocalPlayer->m_iObserverMode();
			auto watched = (C_BasePlayer*)m_LocalPlayer->m_hObserverTarget().Get();
			if (watched && (mode == 2 || mode == 4 || mode == 5)) // freeze cam, in-eye, chase
				viewpoint = watched->GetAbsOrigin();
		}
		const float distance = viewpoint.Distance(entity->m_vecOrigin());
		const float initial_alpha = (255.f - std::clamp(distance - 300.f, 0.f, 510.f) * 0.5f) * 0.70588235294f;

		// one bar under a ground item's label: dark track, filled part, centred on x
		// sizes follow the ESP text scale: fixed pixels put the name over its bar at 150% and up
		const float k = std::max(1.f, EspPercent() / 100.f); // the fonts never go under their 100% size
		const auto bar = [k](float x, float y, float width, float fill, Color color, float alpha) {
			const float inner = std::max(2.f, std::round(2.f * k));
			Render::Engine::RectFilled(Vector2D(x - width * 0.5f - 1.f, y), Vector2D(width + 2.f, inner + 2.f), FloatColor(0.f, 0.f, 0.f, alpha / 255.f * 0.58f).ToRegularColor());
			Render::Engine::RectFilled(Vector2D(x - width * 0.5f, y + 1.f), Vector2D(width * std::clamp(fill, 0.f, 1.f), inner), color.OverrideAlpha(static_cast<int>(alpha)));
		};
		const float BAR_WIDTH = 50.f * k;

		if (!_strcmpi(entity->GetClientClass()->m_pNetworkName, (XorStr("CPlantedC4")))) {
			auto bomb_entity = (C_PlantedC4*)entity;
			static ConVar* mp_c4timer = Interfaces::m_pCvar->FindVar(XorStr("mp_c4timer"));
			static const auto bombDefuser = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_hBombDefuser"));
			static const auto defuseCountDown = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_flDefuseCountDown"));
			static const auto defuseLength = Engine::PropManager::Instance()->GetOffset(XorStr("DT_PlantedC4"), XorStr("m_flDefuseLength"));

			const float now = Interfaces::m_pGlobalVars->curtime;
			const float left = bomb_entity->m_flC4Blow() - now;
			Vector2D at;
			if (g_Vars.esp.draw_c4_bar && g_Vars.globals.bBombActive && left > 0.f && WorldToScreen(bomb_entity->GetAbsOrigin(), at)) {
				Color color = g_Vars.esp.c4_color.ToRegularColor();
				char text[32];
				snprintf(text, sizeof(text), XorStr("C4  %.1fs"), left);
				Render::Engine::segoe.string(at.x, at.y - 12.f * k, color.OverrideAlpha(222), text, Render::Engine::ALIGN_CENTER);
				bar(at.x, at.y, BAR_WIDTH, left / mp_c4timer->GetFloat(), color, 222.f);

				// being defused: how far along, green once it will finish before the blast, red when it won't
				const uintptr_t base = uintptr_t(entity);
				if (*(int*)(base + bombDefuser) != -1) {
					const float length = std::max(*(float*)(base + defuseLength), 0.01f);
					const float defuseLeft = std::max(*(float*)(base + defuseCountDown) - now, 0.f);
					Color defuseColor = defuseLeft <= left ? Color(90, 220, 110) : Color(235, 70, 70);
					snprintf(text, sizeof(text), XorStr("defusing %.1fs"), defuseLeft);
					bar(at.x, at.y + 6.f * k, BAR_WIDTH, 1.f - defuseLeft / length, defuseColor, 222.f);
					Render::Engine::segoe.string(at.x, at.y + 12.f * k, defuseColor.OverrideAlpha(222), text, Render::Engine::ALIGN_CENTER);
				}
			}
			continue;
		}

		if (g_Vars.esp.draw_c4_bar && entity->m_hOwnerEntity() == -1 && entity->GetClientClass()->m_ClassID == CC4) {
			Vector2D out;
			if (WorldToScreen(entity->GetAbsOrigin(), out))
				Render::Engine::segoe.string(out.x, out.y - 6.f * k, g_Vars.esp.c4_color.ToRegularColor().OverrideAlpha(222), XorStr("BOMB"), Render::Engine::ALIGN_CENTER);
			continue;
		}

		if ((g_Vars.esp.dropped_weapons || g_Vars.esp.dropped_weapons_ammo) && initial_alpha > 0.f) {
			if (!entity->IsWeapon() || entity->m_hOwnerEntity() != -1 || entity->GetClientClass()->m_ClassID == CC4
				|| entity->GetClientClass()->m_ClassID == CPlantedC4)
				continue;

			auto weapon = reinterpret_cast<C_WeaponCSBaseGun*>(entity);
			Vector2D out;
			if (!weapon->m_iItemDefinitionIndex() || !WorldToScreen(weapon->GetAbsOrigin(), out))
				continue;
			auto weapondata = weapon->GetCSWeaponData();
			if (!weapondata.IsValid())
				continue;

			std::wstring localized = Interfaces::m_pLocalize->Find(weapondata->m_szHudName);
			std::string name{ localized.begin(), localized.end() };
			std::transform(name.begin(), name.end(), name.begin(), ::toupper);
			if (name.empty())
				continue;

			// the name centred on the weapon, its magazine as a fixed-width bar under it (as Fatality 2018)
			Color color = g_Vars.esp.dropped_weapons_color.ToRegularColor();
			if (g_Vars.esp.dropped_weapons)
				Render::Engine::segoe.string(out.x, out.y - 6.f * k, color.OverrideAlpha(static_cast<int>(initial_alpha)), name, Render::Engine::ALIGN_CENTER);

			const int maxClip = weapondata->m_iMaxClip;
			if (g_Vars.esp.dropped_weapons_ammo && maxClip > 0 && weapon->m_iClip1() >= 0) {
				const int clip = weapon->m_iClip1();
				bar(out.x, out.y + 6.f * k, BAR_WIDTH, float(clip) / float(maxClip), color, initial_alpha);
				if (clip < maxClip)
					Render::Engine::pixel_reg.string(out.x + BAR_WIDTH * 0.5f + 4.f * k, out.y + 3.f * k, Color::White().OverrideAlpha(static_cast<int>(initial_alpha)), std::to_string(clip));
			}
		}
	}
}

void CEsp::SetAlpha(int idx) {
	if (idx >= 1 && idx <= 64)
		m_flAlpha[idx] = 0.f;
}

float CEsp::GetAlpha(int idx) {
	return m_flAlpha[idx];
}

#include "../Rage/Resolver.hpp"
// the ESP size slider on top of the screen scale (1 at 1080 lines), so the ESP keeps its size on any resolution
static int EspPercent() {
	return std::clamp(int(std::round(g_Vars.esp.esp_scale * Render::Engine::UiScale())), 50, 300); // the fonts' range
}

// ESP sizes follow the text scale, so bars and gaps keep their proportions to the text
static int Px(int pixels) {
	return std::max(1, int(std::round(pixels * EspPercent() / 100.f)));
}

// from 150% the small text is the pixel font (Render.cpp); the name joins it so the two match
static bool PixelEsp() {
	return (EspPercent() + 50) / 100 >= 2;
}

// The ESP editor's layout (the Players preview; CVariables layout_*): an element's offset from its usual place, in
// screen pixels, and its size
struct Layout { int dx, dy; float grow; };
static Layout LayoutOf(int x, int y, int size) {
	const float scale = Render::Engine::UiScale();
	return { int(std::round(x * scale)), int(std::round(y * scale)), std::clamp(size, 50, 200) / 100.f };
}

// One element's own font at its size, made again only when that size changes (the surface keeps every font made)
struct SizedFont { int key = 0; Render::Engine::Font font; };
static Render::Engine::Font& PixelSized(SizedFont& slot, float grow, int* line = nullptr) {
	const int multiple = std::max(1, int((EspPercent() * grow + 50.f) / 100.f));
	if (slot.key != multiple) {
		slot.font = Render::Engine::PixelFont(multiple);
		slot.key = multiple;
	}
	if (line)
		*line = Render::Engine::PixelLine(multiple, slot.font);
	return slot.font;
}
static Render::Engine::Font& FaceSized(SizedFont& slot, const char* face, int base, int weight, float grow) {
	const int size = std::max(1, int(std::round(base * EspPercent() / 100.f * grow)));
	const int key = size * 2 + (weight == FW_BOLD ? 1 : 0);
	if (slot.key != key) {
		slot.font = Render::Engine::Font(face, size, weight, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
		slot.key = key;
	}
	return slot.font;
}
static int Thick(float grow) { return std::max(1, int(std::round(Px(2) * grow))); } // a bar's thickness at its size

void CEsp::AmmoBar(C_CSPlayer* player, BBox_t bbox) {
	if (!player)
		return;

	C_WeaponCSBaseGun* pWeapon = (C_WeaponCSBaseGun*)player->m_hActiveWeapon().Get();

	if (!pWeapon)
		return;

	auto pWeaponData = pWeapon->GetCSWeaponData();
	if (!pWeaponData.IsValid())
		return;

	int index = 0;
	const Layout ammoAt = LayoutOf(g_Vars.esp.layout_ammo_x, g_Vars.esp.layout_ammo_y, g_Vars.esp.layout_ammo_size);
	const Layout lbyAt = LayoutOf(g_Vars.esp.layout_lby_x, g_Vars.esp.layout_lby_y, g_Vars.esp.layout_lby_size);

	if (g_Vars.esp.draw_ammo_bar) {
		auto animLayer = player->m_AnimOverlay().Element(1);
		if (animLayer.m_pOwner && pWeaponData->m_iWeaponType != WEAPONTYPE_GRENADE && pWeaponData->m_iWeaponType != WEAPONTYPE_KNIFE && pWeaponData->m_iWeaponType != WEAPONTYPE_C4) {
			index += Thick(ammoAt.grow) + Px(4);

			auto activity = player->GetSequenceActivity(animLayer.m_nSequence);

			int current = pWeapon->m_iClip1();
			int max = pWeaponData->m_iMaxClip;
			bool reloading = activity == 967 && animLayer.m_flWeight != 0.f;
			int reload_percentage = reloading ? std::ceil(100 * animLayer.m_flCycle) : 100;
			float scale;

			// check for reload.
			if (reloading)
				scale = animLayer.m_flCycle;

			// not reloading.
			// make the division of 2 ints produce a float instead of another int.
			else
				scale = max != -1 ? (float)current / max : 1.f;

			// relative to bar.
			int bar = (int)std::round((bbox.w - 2) * scale);

			// draw.
			// a 1 px outline round a bar that scales (see the health bar)
			const int thick = Thick(ammoAt.grow), barX = bbox.x + ammoAt.dx, barY = bbox.y + bbox.h + Px(3) + ammoAt.dy;
			Render::Engine::RectFilled(barX, barY - 1, bbox.w, thick + 2, Color(0, 0, 0, 180 * this->m_flAlpha[player->EntIndex()]));

			Color clr = g_Vars.esp.ammo_color.ToRegularColor();
			clr.RGBA[3] *= this->m_flAlpha[player->EntIndex()];

			Render::Engine::RectFilled(barX + 1, barY, bar, thick, clr);

			// less then a 5th of the bullets left.
			if (current < max || reloading) {
				static SizedFont ammoFont;
				PixelSized(ammoFont, ammoAt.grow).string(barX + bar, bbox.y + bbox.h + ammoAt.dy, Color(255, 255, 255, 180 * this->m_flAlpha[player->EntIndex()]), std::to_string(reloading ? reload_percentage : current).append(reloading ? XorStr("%") : XorStr("")), Render::Engine::ALIGN_CENTER);
			}
		}
	}

	auto local = C_CSPlayer::GetLocalPlayer();

	if (g_Vars.esp.draw_lby_bar && !local->IsDead() && Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates) {
		int current = pWeapon->m_iClip1();
		int max = pWeaponData->m_iMaxClip;
		float scale;

		float flUpdateTime = Engine::g_ResolverData[player->EntIndex()].m_LbyTimer.due - player->m_flAnimationTime();

		// check for pred.
		scale = (1.1f - flUpdateTime) / 1.1f;

		// relative to bar.
		int bar = std::clamp((int)std::round((bbox.w - 2) * scale), 0, bbox.w - 2);

		// draw.
		const int thick = Thick(lbyAt.grow), barX = bbox.x + lbyAt.dx, barY = bbox.y + bbox.h + Px(2) + index + lbyAt.dy;
		Render::Engine::RectFilled(barX, barY, bbox.w, thick + 2, Color(0, 0, 0, 180 * this->m_flAlpha[player->EntIndex()]));

		Color clr = g_Vars.esp.lby_color.ToRegularColor();
		clr.RGBA[3] *= this->m_flAlpha[player->EntIndex()];

		Render::Engine::RectFilled(barX + 1, barY + 1, bar, thick, clr);
	}
}

void CEsp::DrawBox(BBox_t bbox, const FloatColor& clr, C_CSPlayer* player) {
	if (!player)
		return;

	auto color = clr;
	color.a *= (m_flAlpha[player->EntIndex()]);

	FloatColor outline = FloatColor(0.0f, 0.0f, 0.0f, color.a * 0.68f);
	//if( g_Vars.esp.box_type == 0 ) {
	Render::Engine::Rect(bbox.x - 1, bbox.y - 1, bbox.w + 2, bbox.h + 2, Color(0, 0, 0, 180 * m_flAlpha[player->EntIndex()]));
	Render::Engine::Rect(bbox.x + 1, bbox.y + 1, bbox.w - 2, bbox.h - 2, Color(0, 0, 0, 180 * m_flAlpha[player->EntIndex()]));
	Render::Engine::Rect(bbox.x, bbox.y, bbox.w, bbox.h, color.ToRegularColor());
	//}
}

void CEsp::DrawHealthBar(C_CSPlayer* player, BBox_t bbox) {
	int y = bbox.y + 1;
	int h = bbox.h - 2;

	// servers that go above 100 hp..
	int hp = std::min(100, player->m_iHealth());

	// calculate hp bar color: a soft red at 0 hp fading to green at full
	const float t = std::clamp(hp / 100.f, 0.f, 1.f);
	const int r = int(254 + (120 - 254) * t);
	const int g = int(50 + (225 - 50) * t);
	const int b = int(81 + (80 - 81) * t);

	// get hp bar height.
	int fill = (int)std::round(hp * h / 100.f);

	// a 1 px outline round a bar that scales: scaling and rounding both widths made the dark border grow
	// faster than the bar (6 px of black round a 3 px bar at 1600 lines)
	const Layout at = LayoutOf(g_Vars.esp.layout_health_x, g_Vars.esp.layout_health_y, g_Vars.esp.layout_health_size);
	const int bar = Thick(at.grow), barX = bbox.x - Px(4) - bar + at.dx;
	y += at.dy;
	Render::Engine::RectFilled(barX - 1, y - 1, bar + 2, h + 2, Color(10, 10, 10, 180 * GetAlpha(player->EntIndex())));

	// render actual bar.
	Render::Engine::RectFilled(barX, y + h - fill, bar, fill, g_Vars.esp.health_override ? g_Vars.esp.health_color.ToRegularColor().OverrideAlpha(210 * GetAlpha(player->EntIndex()), true)
		: Color(r, g, b, 210 * GetAlpha(player->EntIndex())));

	// show the number once they have taken a real hit
	static SizedFont numberFont;
	auto& number = PixelSized(numberFont, at.grow);
	if (hp < 93)
		number.string(barX + bar / 2, y + (h - fill) - number.m_size.m_height / 2, Color(255, 255, 255, 200 * GetAlpha(player->EntIndex())), std::to_string(hp), Render::Engine::ALIGN_CENTER);
}

void CEsp::DrawInfo(C_CSPlayer* player, BBox_t bbox, player_info_t player_info) {
	auto animState = player->m_PlayerAnimState();
	if (!animState)
		return;

	auto color = FloatColor(0, 150, 255, (int)(180 * m_flAlpha[player->EntIndex()]));
	color.a *= m_flAlpha[player->EntIndex()];

	// each flag's colour and nickname from its settings (right-click a flag in the Players preview), at the ESP's flag
	// opacity and this player's fade; the text rules live in EspFlags.hpp, shared with the preview
	const auto flagColor = [&](const FloatColor& setting) {
		FloatColor out = setting;
		out.a *= 180.f / 255.f * m_flAlpha[player->EntIndex()];
		return out;
	};
	const auto flagText = [](espflags::Flag flag, const std::string& value = "") {
		return espflags::Text(flag, g_Vars.globals.esp_flag_names[flag], value);
	};
	const auto& esp = g_Vars.esp;

	auto anim_data = Engine::AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
	auto lag_data = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);


	if (player->m_bIsScoped() && g_Vars.esp.draw_scoped)
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_zoom), flagText(espflags::ZOOM));

	if (g_Vars.esp.draw_money)
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_money), flagText(espflags::MONEY, std::to_string(player->m_iAccount())));

	if (g_Vars.esp.draw_armor && player->m_ArmorValue() > 0) {
		std::string name = player->m_bHasHelmet() ? XorStr("HK") : XorStr("K");
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_kevlar), flagText(espflags::KEVLAR, name));
	}

	if (g_Vars.esp.draw_defusing && player->m_bHasDefuser()) {
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(FloatColor(105, 218, 204, (int)(180 * m_flAlpha[player->EntIndex()])), XorStr("KIT"));
	}

	if (g_Vars.esp.draw_flashed && player->m_flFlashDuration() > 1.f)
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_flashed), flagText(espflags::FLASHED));

	if (g_Vars.esp.draw_defusing && player->m_bIsDefusing()) {
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_defusing), flagText(espflags::DEFUSING));
	}




	int ping = round((*Interfaces::m_pPlayerResource.Xor())->GetPlayerPing(player->EntIndex()));



	if (ping > 50)
	{

		float ping_percent = std::clamp(ping, 0, 750) / 750.f;

		Color ping_flag(255, 255 - ((ping_percent) * 255), 255 - ((ping_percent) * 255));


		ping_flag.RGBA[3] = (int)(180 * m_flAlpha[player->EntIndex()]);

		FloatColor Ping_Flag_Last = FloatColor(ping_flag.RGBA[0], ping_flag.RGBA[1], ping_flag.RGBA[2], ping_flag.RGBA[3]);
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(Ping_Flag_Last, "" + std::to_string(ping) + " ms");
	}


	if (g_Vars.esp.draw_distance) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (local && !local->IsDead()) {
			auto round_to_multiple = [&](int in, int multiple) {
				const auto ratio = static_cast<double>(in) / multiple;
				const auto iratio = std::lround(ratio);
				return static_cast<int>(iratio * multiple);
			};

			float distance = local->m_vecOrigin().Distance(player->m_vecOrigin());

			auto meters = distance * 0.0254f;
			auto feet = meters * 3.281f;

			g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_distance),
				flagText(espflags::DISTANCE, std::to_string(round_to_multiple(feet, 5))));
		}
	}

	auto weapons = player->m_hMyWeapons();
	for (size_t i = 0; i < 48; ++i) {
		auto weapon_handle = weapons[i];
		if (!weapon_handle.IsValid())
			continue; // dropped weapons leave gaps; stopping at the first one missed the bomb flag

		auto weapon = (C_BaseCombatWeapon*)weapon_handle.Get();
		if (!weapon)
			continue;

		auto definition_index = weapon->m_Item().m_iItemDefinitionIndex();

		if (definition_index == WEAPON_C4 && g_Vars.esp.draw_bombc4)
			g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_bomb), flagText(espflags::BOMB));
	}

	auto pWeapon = (C_WeaponCSBaseGun*)player->m_hActiveWeapon().Get();
	if (g_Vars.esp.draw_grenade_pin && pWeapon) {
		auto pWeaponData = pWeapon->GetCSWeaponData();
		if (pWeaponData.IsValid()) {
			if (pWeaponData->m_iWeaponType == WEAPONTYPE_GRENADE && pWeapon->m_bPinPulled()) {
				g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_pin), flagText(espflags::PIN));
			}
		}
	}


	// the ragebot's current target: its hit chance, and whether the shot it would take kills
	const bool isRageTarget = g_Vars.globals.m_iRageTarget == player->EntIndex()
		&& Interfaces::m_pGlobalVars->realtime - g_Vars.globals.m_flRageTargetTime < 0.25f;
	if (isRageTarget && g_Vars.esp.draw_lethal && g_Vars.globals.m_flRageTargetDamage >= player->m_iHealth())
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_lethal), flagText(espflags::LETHAL));
	if (isRageTarget && g_Vars.esp.draw_hitchance)
		g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(esp.flag_color_hitchance),
			flagText(espflags::HITCHANCE, std::to_string(int(g_Vars.globals.m_flRageTargetHitchance))));

	auto local = C_CSPlayer::GetLocalPlayer();
	if (!local->IsDead() && anim_data && lag_data.IsValid() && g_Vars.esp.draw_resolver) {
		if (!anim_data->m_AnimationRecord.empty()) {
			auto current = &anim_data->m_AnimationRecord.front();
			if (current) {
				// how sure the resolver is about this one, red (a guess, missed) to green (seen: shot, LBY update, moving),
				// pulsing more the less sure it is. This colour replaces the flag's colour setting
				float sure = 0.6f;
				switch (current->m_iResolverMode) {
				case Engine::RESOLVE_SHOT: case Engine::RESOLVE_LBY_UPDATE: case Engine::RESOLVE_WALK: sure = 1.0f; break;
				case Engine::RESOLVE_NONE: sure = 0.85f; break;
				case Engine::RESOLVE_AIR: case Engine::RESOLVE_LAST_LBY: case Engine::RESOLVE_PATTERN: sure = 0.7f; break;
				default: sure = 0.4f; break; // stand, freestand, fake walk, brute force: guesses
				}
				// the current mode's own misses: another mode's (an old air miss) say nothing about this guess
				int misses = lag_data->m_iMissedShots;
				switch (current->m_iResolverMode) {
				case Engine::RESOLVE_WALK: misses = (std::min)(lag_data->m_iMissedShotsWalk, 2); break; // a guess slot, not a count
				case Engine::RESOLVE_LBY_UPDATE: misses = lag_data->m_iMissedShotsLBY; break; // stand misses count in m_iMissedShots
				case Engine::RESOLVE_FREESTAND: misses = lag_data->m_iMissedShotsFreestand; break;
				case Engine::RESOLVE_LAST_LBY: misses = lag_data->m_iMissedShotsLastmove; break;
				case Engine::RESOLVE_BRUTEFORCE: misses = lag_data->m_iMissedShotsBrute; break;
				case Engine::RESOLVE_AIR: misses = lag_data->m_iMissedShotsAir; break;
				case Engine::RESOLVE_FAKEWALK: misses = lag_data->m_iMissedShotsFakewalk; break;
				default: break;
				}
				sure = std::clamp(sure - 0.2f * misses, 0.0f, 1.0f);
				const float pulse = 1.0f - (1.0f - sure) * 0.4f * (0.5f + 0.5f * std::sin(Interfaces::m_pGlobalVars->realtime * 6.0f));
				const float red = sure < 0.5f ? 1.0f : 1.0f - (sure - 0.5f) * 1.2f, green = sure < 0.5f ? 0.25f + sure * 1.5f : 1.0f;
				FloatColor read(red * pulse, green * pulse, 0.25f * pulse, 1.0f);
				g_Vars.globals.m_vecTextInfo[player->EntIndex()].emplace_back(flagColor(read), flagText(espflags::RESOLVER, current->m_resolver_mode2));
			}
		}
	}

	const Layout at = LayoutOf(g_Vars.esp.layout_flags_x, g_Vars.esp.layout_flags_y, g_Vars.esp.layout_flags_size);
	static SizedFont flagFont;
	int line = 0;
	auto& font = PixelSized(flagFont, at.grow, &line);
	int i = 0;
	// shortest first, so the column reads as a tidy step down; equal lengths keep their Flags order
	auto& flags = g_Vars.globals.m_vecTextInfo[player->EntIndex()];
	std::stable_sort(flags.begin(), flags.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
	for (auto text : flags) {
		font.string(bbox.x + bbox.w + Px(3) + at.dx, bbox.y + i + at.dy, text.first.ToRegularColor(), text.second.c_str());
		i += line;
	}
}

std::map<int, char> weapon_icons = {
	{ WEAPON_DEAGLE, 'A' },
	{ WEAPON_ELITE, 'B' },
	{ WEAPON_FIVESEVEN, 'C' },
	{ WEAPON_GLOCK, 'D' },
	{ WEAPON_P2000, 'E' },
	{ WEAPON_P250, 'F' },
	{ WEAPON_USPS, 'G' },
	{ WEAPON_TEC9, 'H' },
	{ WEAPON_CZ75A, 'I' },
	{ WEAPON_REVOLVER, 'J' },
	{ WEAPON_MAC10, 'K' },
	{ WEAPON_UMP45, 'L' },
	{ WEAPON_BIZON, 'M' },
	{ WEAPON_MP7, 'N' },
	{ WEAPON_MP9, 'O' },
	{ WEAPON_P90, 'P' },
	{ WEAPON_GALIL, 'Q' },
	{ WEAPON_FAMAS, 'R' },
	{ WEAPON_M4A4, 'S' },
	{ WEAPON_M4A1S, 'T' },
	{ WEAPON_AUG, 'U' },
	{ WEAPON_SG553, 'V' },
	{ WEAPON_AK47, 'W' },
	{ WEAPON_G3SG1, 'X' },
	{ WEAPON_SCAR20, 'Y' },
	{ WEAPON_AWP, 'Z' },
	{ WEAPON_SSG08, 'a' },
	{ WEAPON_XM1014, 'b' },
	{ WEAPON_SAWEDOFF, 'c' },
	{ WEAPON_MAG7, 'd' },
	{ WEAPON_NOVA, 'e' },
	{ WEAPON_NEGEV, 'f' },
	{ WEAPON_M249, 'g' },
	{ WEAPON_ZEUS, 'h' },
	{ WEAPON_KNIFE_T, 'i' },
	{ WEAPON_KNIFE_CT, 'j' },
	{ WEAPON_KNIFE_FALCHION, '0' },
	{ WEAPON_KNIFE_BAYONET, '1' },
	{ WEAPON_KNIFE_FLIP, '2' },
	{ WEAPON_KNIFE_GUT, '3' },
	{ WEAPON_KNIFE_KARAMBIT, '4' },
	{ WEAPON_KNIFE_M9_BAYONET, '5' },
	{ WEAPON_KNIFE_HUNTSMAN, '6' },
	{ WEAPON_KNIFE_BOWIE, '7' },
	{ WEAPON_KNIFE_BUTTERFLY, '8' },
	{ WEAPON_FLASHBANG, 'k' },
	{ WEAPON_HEGRENADE, 'l' },
	{ WEAPON_SMOKE, 'm' },
	{ WEAPON_MOLOTOV, 'n' },
	{ WEAPON_DECOY, 'o' },
	{ WEAPON_FIREBOMB, 'p' },
	{ WEAPON_C4, 'q' },
};

std::string GetWeaponIcon(const int id) {
	auto search = weapon_icons.find(id);
	if (search != weapon_icons.end())
		return std::string(&search->second, 1);

	return "";
}

std::string GetLocalizedName(CCSWeaponInfo* wpn_data) {
	if (!wpn_data)
		return XorStr("ERROR");

	return Math::WideToMultiByte(Interfaces::m_pLocalize->Find(wpn_data->m_szHudName));
}

void CEsp::DrawBottomInfo(C_CSPlayer* player, BBox_t bbox, player_info_t player_info) {
	auto pWeapon = (C_WeaponCSBaseGun*)(player->m_hActiveWeapon().Get());
	auto color = g_Vars.esp.weapon_color.ToRegularColor().OverrideAlpha(180, true);
	color.RGBA[3] *= m_flAlpha[player->EntIndex()];

	auto color_icon = g_Vars.esp.weapon_icon_color.ToRegularColor().OverrideAlpha(180, true);
	color_icon.RGBA[3] *= m_flAlpha[player->EntIndex()];

	if (!pWeapon)
		return;

	auto pWeaponData = pWeapon->GetCSWeaponData();
	if (!pWeaponData.IsValid())
		return;

	const auto& esp = g_Vars.esp;
	const Layout ammoAt = LayoutOf(esp.layout_ammo_x, esp.layout_ammo_y, esp.layout_ammo_size);
	const Layout lbyAt = LayoutOf(esp.layout_lby_x, esp.layout_lby_y, esp.layout_lby_size);
	const Layout weaponAt = LayoutOf(esp.layout_weapon_x, esp.layout_weapon_y, esp.layout_weapon_size);
	const Layout iconAt = LayoutOf(esp.layout_icon_x, esp.layout_icon_y, esp.layout_icon_size);

	// under the bars, which are as tall as their sizes make them (AmmoBar)
	float i = float(Px(2));
	if (esp.draw_ammo_bar && (pWeaponData->m_iWeaponType != WEAPONTYPE_GRENADE && pWeaponData->m_iWeaponType != WEAPONTYPE_KNIFE && pWeaponData->m_iWeaponType != WEAPONTYPE_C4))
		i += Thick(ammoAt.grow) + Px(4);
	if (esp.draw_lby_bar && Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates)
		i += Thick(lbyAt.grow) + Px(4);

	// the weapon's name, then its icon under it, as the Players preview draws them; each moved and sized on its own
	if (esp.weapon) {
		std::string name{ GetLocalizedName(pWeaponData.Xor()) };
		std::transform(name.begin(), name.end(), name.begin(), ::toupper);
		static SizedFont weaponFont;
		auto& font = PixelSized(weaponFont, weaponAt.grow);
		font.string(bbox.x + bbox.w / 2 + weaponAt.dx, int((bbox.y + bbox.h - 2) + i) + weaponAt.dy, color, name, Render::Engine::ALIGN_CENTER);
		i += font.m_size.m_height;
	}
	if (esp.weapon_icon) {
		static SizedFont iconFont;
		auto& font = FaceSized(iconFont, XorStr("WeaponIcons"), 14, FW_NORMAL, iconAt.grow);
		font.string(bbox.x + bbox.w / 2 + iconAt.dx, int(bbox.y + bbox.h + i) + iconAt.dy, color_icon, GetWeaponIcon(pWeapon->m_iItemDefinitionIndex()),
			Render::Engine::ALIGN_CENTER);
	}
}

void CEsp::DrawName(C_CSPlayer* player, BBox_t bbox, player_info_t player_info) {
	// players who change their name to fill the buffer: cut it short
	// (a unicode name could overflow a fixed size compare)
	std::string name{ std::string(player_info.szName).substr(0, 24) };

	//#if defined (DEV)
	//	name.append( XorStr( " (" ) ).append( std::to_string( player->m_entIndex ) ).append( XorStr( ")" ) );
	//#endif

	Color clr = g_Vars.esp.name_color.ToRegularColor().OverrideAlpha(180, true);
	clr.RGBA[3] *= m_flAlpha[player->EntIndex()];

	const Layout at = LayoutOf(g_Vars.esp.layout_name_x, g_Vars.esp.layout_name_y, g_Vars.esp.layout_name_size);
	static SizedFont nameFont;
	auto& font = PixelEsp() ? PixelSized(nameFont, at.grow)
		: FaceSized(nameFont, XorStr("Segoe UI"), 13, g_Vars.esp.name_bold ? FW_BOLD : FW_NORMAL, at.grow);
	// its own height, not the flag font's: the two differ, and at larger ESP scales the name sat on the box
	font.string(bbox.x + bbox.w / 2 + at.dx, bbox.y - font.m_size.m_height - 1 + at.dy, clr, name, Render::Engine::ALIGN_CENTER);

}

void CEsp::DrawSkeleton(C_CSPlayer* player) {
	auto model = player->GetModel();
	if (!model)
		return;

	// heard only: the bones are still where we last saw them, not where the sound came from
	if (player->IsDormant() || IExtendedEsp::Get()->Heard(player->EntIndex()))
		return;

	auto* hdr = Interfaces::m_pModelInfo->GetStudiomodel(model);
	if (!hdr)
		return;

	// render skeleton
	Vector2D bone1, bone2;
	const int cachedBones = player->m_CachedBoneData().Count(); // a model change can be drawn before the cache resizes
	for (size_t n{ }; n < hdr->numbones; ++n) {
		auto* bone = hdr->pBone(n);
		if (!bone || !(bone->flags & 256) || bone->parent == -1 || int(n) >= cachedBones || bone->parent >= cachedBones) {
			continue;
		}

		auto BonePos = [&](int n) -> Vector {
			return Vector(
				player->m_CachedBoneData().m_Memory.m_pMemory[n][0][3],
				player->m_CachedBoneData().m_Memory.m_pMemory[n][1][3],
				player->m_CachedBoneData().m_Memory.m_pMemory[n][2][3]
			);
		};

		if (!WorldToScreen(BonePos(n), bone1) || !WorldToScreen(BonePos(bone->parent), bone2)) {
			continue;
		}

		auto color = g_Vars.esp.skeleton_color.ToRegularColor().OverrideAlpha(180, true);
		color.RGBA[3] *= m_flAlpha[player->EntIndex()];

		Render::Engine::Line(bone1, bone2, color);
	}
}

void CEsp::DrawHitSkeleton() {
	auto pLocal = C_CSPlayer::GetLocalPlayer();

	if (!g_Vars.globals.HackIsReady || !Interfaces::m_pEngine->IsConnected() || !Interfaces::m_pEngine->IsInGame() || !pLocal) {
		m_Hitmatrix.clear();
		return;
	}

	if (m_Hitmatrix.empty())
		return;

	// faded entries go: the list used to grow by one 6 KB entry per hit until disconnect
	const float now = Interfaces::m_pGlobalVars->realtime;
	m_Hitmatrix.erase(std::remove_if(m_Hitmatrix.begin(), m_Hitmatrix.end(),
		[now](const auto& hit) { return now >= hit.m_flTime + 1.0f; }), m_Hitmatrix.end());

	Vector2D bone1, bone2;
	for (size_t i{ }; i < m_Hitmatrix.size(); ++i) {
		// from the time, not stepped per frame: the fade lasted 0.12 s at 144 fps
		const float alpha = std::clamp(1.0f - (now - m_Hitmatrix[i].m_flTime), 0.0f, 1.0f);

		auto* model = Interfaces::m_pModelInfo->GetStudiomodel(m_Hitmatrix[i].m_pModel);
		if (!model) {
			continue;
		}

		// render hurt skeleton
		for (size_t n{ }; n < model->numbones; ++n) {
			auto* bone = model->pBone(n);
			if (!bone || !(bone->flags & 256) || bone->parent == -1) {
				continue;
			}

			auto BonePos = [&](int n) -> Vector {
				return Vector(
					m_Hitmatrix[i].pBoneToWorld[n][0][3],
					m_Hitmatrix[i].pBoneToWorld[n][1][3],
					m_Hitmatrix[i].pBoneToWorld[n][2][3]
				);
			};

			if (!WorldToScreen(BonePos(n), bone1) || !WorldToScreen(BonePos(bone->parent), bone2)) {
				continue;
			}

			Render::Engine::Line(bone1, bone2, g_Vars.esp.hitskeleton_color.ToRegularColor().OverrideAlpha(220 * alpha, true));
		}
	}
}

void CEsp::Offscreen() {
	C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

	// dead: the arrows were aimed from our body, not from the view we spectate
	if (!LocalPlayer || LocalPlayer->IsDead())
		return;

	QAngle viewangles;
	int width = Render::GetScreenSize().x, height = Render::GetScreenSize().y;

	Interfaces::m_pEngine.Xor()->GetViewAngles(viewangles);

	auto rotate_arrow = [](std::array< Vector2D, 3 >& points, float rotation) {
		const auto points_center = (points.at(0) + points.at(1) + points.at(2)) / 3;
		for (auto& point : points) {
			point -= points_center;

			const auto temp_x = point.x;
			const auto temp_y = point.y;

			const auto theta = DEG2RAD(rotation);
			const auto c = cos(theta);
			const auto s = sin(theta);

			point.x = temp_x * c - temp_y * s;
			point.y = temp_x * s + temp_y * c;

			point += points_center;
		}
	};

	auto m_width = Render::GetScreenSize().x, m_height = Render::GetScreenSize().y;
	for (auto i = 1; i <= Interfaces::m_pGlobalVars->maxClients; i++) {
		auto entity = C_CSPlayer::GetPlayerByIndex(i);
		if (!entity || !entity->IsPlayer() || entity == LocalPlayer || entity->IsDead()
			|| (g_Vars.esp.team_check && entity->m_iTeamNum() == LocalPlayer->m_iTeamNum()))
			continue;
		// dormant enemies keep their arrow while their ESP is still held (GetAlpha fades with it), grey and pulsing:
		// it points at where they were last seen or heard, not at where they are
		const bool dormant = entity->IsDormant() || IExtendedEsp::Get()->Heard(i);
		if (dormant && GetAlpha(i) <= 0.f)
			continue;

		// get the player's center screen position.
		auto target_pos = entity->GetAbsOrigin();
		Vector2D screen_pos;
		auto is_on_screen = WorldToScreen(target_pos, screen_pos);

		// give some extra room for screen position to be off screen.
		auto leeway_x = m_width / 18.f;
		auto leeway_y = m_height / 18.f;

		if (!is_on_screen
			|| screen_pos.x < -leeway_x
			|| screen_pos.x >(m_width + leeway_x)
			|| screen_pos.y < -leeway_y
			|| screen_pos.y >(m_height + leeway_y)) {

			const auto screen_center = Vector2D(width * .5f, height * .5f);
			const auto angle_yaw_rad = DEG2RAD(viewangles.y - Math::CalcAngle(LocalPlayer->GetEyePosition(), entity->GetAbsOrigin(), true).y - 90);

			float radius = std::max(10.f, g_Vars.esp.offscren_distance);
			float size = std::max(5.f, g_Vars.esp.offscren_size);

			const auto new_point_x = screen_center.x + ((((width - (size * 3)) * .5f) * (radius / 100.0f)) * cos(angle_yaw_rad)) + (int)(6.0f * (((float)size - 4.f) / 16.0f));
			const auto new_point_y = screen_center.y + ((((height - (size * 3)) * .5f) * (radius / 100.0f)) * sin(angle_yaw_rad));

			std::array< Vector2D, 3 >points{ Vector2D(new_point_x - size, new_point_y - size),
				Vector2D(new_point_x + size, new_point_y),
				Vector2D(new_point_x - size, new_point_y + size) };

			rotate_arrow(points, viewangles.y - Math::CalcAngle(LocalPlayer->GetEyePosition(), entity->GetAbsOrigin(), true).y - 90);

			std::array< Vertex_t, 3 >vertices{ Vertex_t(points.at(0)), Vertex_t(points.at(1)), Vertex_t(points.at(2)) };
			static int texture_id = Interfaces::m_pSurface.Xor()->CreateNewTextureID(true);
			static unsigned char buf[4] = { 255, 255, 255, 255 };

			Color clr = g_Vars.esp.offscreen_color.ToRegularColor();
			float fade = GetAlpha(i);
			if (dormant) {
				// these draw straight to the surface, past the renderer's greyscale switch
				clr = Color(170, 170, 170, clr.a());
				fade *= 0.6f + 0.4f * std::sin(Interfaces::m_pGlobalVars->realtime * 5.f); // 0.2 to 1, about 0.8 times a second
			}

			// fill
			Interfaces::m_pSurface.Xor()->DrawSetColor(clr.r(), clr.g(), clr.b(), (clr.a() * 0.4f) * fade);
			Interfaces::m_pSurface.Xor()->DrawSetTexture(texture_id);
			Interfaces::m_pSurface.Xor()->DrawTexturedPolygon(3, vertices.data());

			// outline
			Interfaces::m_pSurface.Xor()->DrawSetColor(clr.r(), clr.g(), clr.b(), (clr.a()) * fade);
			Interfaces::m_pSurface.Xor()->DrawSetTexture(texture_id);
			Interfaces::m_pSurface.Xor()->DrawTexturedPolyLine(vertices.data(), 3);
		}
	}
}

void CEsp::OverlayInfo() {
	auto local = C_CSPlayer::GetLocalPlayer();
	if (!local)
		return;

	// the arrows don't need a weapon, so they stay while dead or spectating
	if (g_Vars.esp.offscren_enabled)
		Offscreen();

	C_WeaponCSBaseGun* weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
	if (!weapon)
		return;

	PenetrateCrosshair(Render::GetScreenSize() / 2);
}

bool CEsp::GetBBox(C_BaseEntity* entity, Vector2D screen_points[], BBox_t& outRect) {
	BBox_t rect{ };
	auto collideable = entity->GetCollideable();

	if (!collideable)
		return false;

	if (entity->IsPlayer()) {

		// fitted to the hitboxes themselves: each one's centre, with its radius above and below, plus the feet,
		// projected. The corners of their 3D bounds put the box's depth into its width (far too wide from most
		// angles); a fixed width = height / 2 on the origin slid off a leaning or running model
		auto player = (C_CSPlayer*)entity;
		const model_t* model = player->GetModel();
		studiohdr_t* hdr = model ? Interfaces::m_pModelInfo->GetStudiomodel(model) : nullptr;
		mstudiohitboxset_t* set = hdr ? hdr->pHitboxSet(player->m_nHitboxSet()) : nullptr;
		matrix3x4_t* bones = player->m_CachedBoneData().Base();
		const Vector2D screenSize = Render::GetScreenSize();
		// dormant: the bones stay where we last saw them, while the origin follows what we hear. A box from the
		// bones sat at the old spot for the whole hold, so a dormant player's box stands on the origin instead
		if (player->IsDormant() || IExtendedEsp::Get()->Heard(player->EntIndex())) {
			const Vector feet = player->m_vecOrigin();
			const float tall = (player->m_fFlags() & FL_DUCKING) ? 54.f : 72.f;
			Vector2D bottom, top;
			if (!WorldToScreen(feet, bottom) || !WorldToScreen(feet + Vector(0.f, 0.f, tall), top))
				return false;
			const float h = bottom.y - top.y;
			const float w = h * 0.45f; // a standing model is about 32 wide and 72 tall
			if (h < 1.f || top.y > screenSize.y || bottom.y < 0.f || top.x + w * 0.5f < 0.f || top.x - w * 0.5f > screenSize.x)
				return false;
			outRect.x = std::floor((top.x + bottom.x) * 0.5f - w * 0.5f);
			outRect.y = std::floor(top.y);
			outRect.w = std::ceil(w);
			outRect.h = std::ceil(h);
			return true;
		}
		if (!set || !bones || player->m_CachedBoneData().Count() <= 0)
			return false;

		float left = FLT_MAX, right = -FLT_MAX, top_ = FLT_MAX, bottom_ = -FLT_MAX;
		// up close part of the body sits beside or behind the camera, and those points project far off the screen
		// (the box shot across it): they are skipped, the rest still fit the box, and it stays on screen
		const auto add = [&](const Vector& point) {
			Vector2D screen;
			if (!WorldToScreen(point, screen) || screen.x < -screenSize.x || screen.x > screenSize.x * 2.f
				|| screen.y < -screenSize.y || screen.y > screenSize.y * 2.f)
				return true;
			left = std::min(left, screen.x);
			right = std::max(right, screen.x);
			top_ = std::min(top_, screen.y);
			bottom_ = std::max(bottom_, screen.y);
			return true;
		};
		// the box comes from the bones alone: they are what the model is drawn with. The origin can sit elsewhere
		// (lag compensation moves it), and mixing the two stretched the box from the model to it
		for (int i = 0; i < set->numhitboxes; ++i) {
			const mstudiobbox_t* hitbox = set->pHitbox(i);
			if (!hitbox || hitbox->bone < 0 || hitbox->bone >= player->m_CachedBoneData().Count())
				continue;
			const Vector centre = ((hitbox->bbmin + hitbox->bbmax) * 0.5f).Transform(bones[hitbox->bone]);
			const float radius = std::max(hitbox->m_flRadius, 0.f) + (i == HITBOX_HEAD ? 2.f : 0.f);
			add(centre + Vector(0.f, 0.f, radius));
			add(centre - Vector(0.f, 0.f, radius + (i == HITBOX_LEFT_FOOT || i == HITBOX_RIGHT_FOOT ? 3.f : 0.f)));
		}

		if (left > right || top_ > bottom_)
			return false;

		// the limbs' centres sit inside the silhouette: a little room either side
		const float pad = (bottom_ - top_) * 0.06f;
		left = std::clamp(left - pad, 0.f, screenSize.x);
		right = std::clamp(right + pad, 0.f, screenSize.x);
		top_ = std::clamp(top_, 0.f, screenSize.y);
		bottom_ = std::clamp(bottom_, 0.f, screenSize.y);
		outRect.x = std::floor(left);
		outRect.y = std::floor(top_);
		outRect.w = std::ceil(right - left);
		outRect.h = std::ceil(bottom_ - top_);
		return outRect.w > 0.f && outRect.h > 0.f;
	}
	else {
		auto min = collideable->OBBMins();
		auto max = collideable->OBBMaxs();

		const matrix3x4_t& trans = entity->m_rgflCoordinateFrame();

		Vector points[] =
		{
			Vector(min.x, min.y, min.z),
			Vector(min.x, max.y, min.z),
			Vector(max.x, max.y, min.z),
			Vector(max.x, min.y, min.z),
			Vector(max.x, max.y, max.z),
			Vector(min.x, max.y, max.z),
			Vector(min.x, min.y, max.z),
			Vector(max.x, min.y, max.z)
		};

		for (int i = 0; i < 8; i++) {
			points[i] = points[i].Transform(trans);
		}

		for (int i = 0; i < 8; i++)
			if (!WorldToScreen(points[i], screen_points[i]))
				return false;

		auto left = screen_points[0].x;
		auto top = screen_points[0].y;
		auto right = screen_points[0].x;
		auto bottom = screen_points[0].y;

		for (int i = 1; i < 8; i++) {
			if (left > screen_points[i].x)
				left = screen_points[i].x;
			if (top < screen_points[i].y)
				top = screen_points[i].y;
			if (right < screen_points[i].x)
				right = screen_points[i].x;
			if (bottom > screen_points[i].y)
				bottom = screen_points[i].y;
		}

		left = std::ceilf(left);
		top = std::ceilf(top);
		right = std::floorf(right);
		bottom = std::floorf(bottom);

		// state the box bounds.
		outRect.x = left;
		outRect.y = top;
		outRect.w = right - left;
		outRect.h = (bottom - top);
		return true;
	}

	return false;
}

Encrypted_t<IEsp> IEsp::Get() {
	static CEsp instance;
	return &instance;
}