#include "GameEvent.hpp"
#include "../Visuals/EventLogger.hpp"
#include "../../source.hpp"
#include "../../Utils/FnvHash.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../Rage/LagCompensation.hpp"
#include <sstream>
#include "BulletBeamTracer.hpp"
#include "../Visuals/Hitmarker.hpp"
#include "AutoBuy.hpp"
#include "SkinChanger.hpp"
#include "../../SDK/core.hpp"
#include "../Visuals/ESP.hpp"
#include "../Visuals/CChams.hpp"
#include "../Rage/ShotInformation.hpp"
#pragma comment(lib,"Winmm.lib")
#include "../Rage/TickbaseShift.hpp"

#include <fstream>
#include "../Rage/AntiAim.hpp"
#include "../../Utils/LogSystem.hpp"

namespace
{
	// "hit taken" log: what our anti-aim showed the server around the hit, so we can see which condition
	// and which setup gets resolved. They aimed at us as
	// they saw us then, a round trip of theirs before the server ran it: SnapshotForShot's estimate.
	void LogHitTaken(C_CSPlayer* local, C_CSPlayer* attacker, const char* attackerName, int damage, const char* hitgroup)
	{
		Interfaces::AntiAimSnapshot shot;
		const Interfaces::AntiAimSnapshot* snap = Interfaces::AntiAimbot::Get()->SnapshotForShot(attacker, Interfaces::m_pGlobalVars->realtime, shot) ? &shot : nullptr;

		char line[768];
		if (!snap) {
			snprintf(line, sizeof(line), "[aa] hit by %s in %s for %d | anti-aim was not running then", attackerName, hitgroup, damage);
		}
		else {
			Vector toShooter;
			Math::VectorAngles(attacker->m_vecOrigin() - local->m_vecOrigin(), toShooter);
			const auto rel = [](float a, float b) { return Math::AngleNormalize(a - b); };
			char flick[32] = "none yet";
			if (snap->sinceFlick >= 0.f)
				snprintf(flick, sizeof(flick), "%.2f s ago", snap->sinceFlick);
			snprintf(line, sizeof(line),
				"[aa] hit by %s in %s for %d | about %.0f ms earlier you were %s (%s), speed %.0f, %s, duck %.2f, pitch %.0f, choked %d\n"
				"   real %+.0f from view, fake %+.0f from real, LBY %+.0f from real (server's %+.0f), last flick %s, still for %.2f s, next LBY update in %.2f s | freestand cover %s | head spot: %s\n"
				"   shooter %+.0f from your real (0 = your face toward them, 180 = your back), %+.0f from your fake, %+.0f from your LBY",
				attackerName, hitgroup, damage, (Interfaces::m_pGlobalVars->realtime - snap->time) * 1000.f, snap->condition, snap->ownSettings ? "its own settings" : "the Global settings",
				snap->speed, snap->onGround ? "on ground" : "in air", snap->duck, snap->pitch, snap->choked,
				rel(snap->real, snap->view), rel(snap->fake, snap->real), rel(snap->lby, snap->real), rel(snap->serverLby, snap->real), flick, snap->stillFor, snap->untilUpdate,
				snap->freestand ? "yes" : "no", snap->spot,
				rel(toShooter.y, snap->real), rel(toShooter.y, snap->fake), rel(toShooter.y, snap->lby));
		}
		PrintDebugLine(line, Color(255, 170, 120));
		ILogSystem::Get()->Log(XorStr(".antiaim"), "%s", line);
	}
}


#define ADD_GAMEEVENT(n)  Interfaces::m_pGameEvent->AddListener(this, XorStr(#n), false)

class C_GameEvent : public GameEvent {
public: // GameEvent interface
	virtual void Register();
	virtual void Shutdown();

	C_GameEvent() { };
	virtual ~C_GameEvent() { };
public: // IGameEventListener
	virtual void FireGameEvent(IGameEvent* event);
	virtual int  GetEventDebugID(void);
};

Encrypted_t<GameEvent> GameEvent::Get() {
	static C_GameEvent instance;
	return &instance;
}

void C_GameEvent::Register() {
	ADD_GAMEEVENT(player_hurt);
	ADD_GAMEEVENT(bullet_impact);
	ADD_GAMEEVENT(weapon_fire);
	ADD_GAMEEVENT(bomb_planted);
	ADD_GAMEEVENT(player_death);
	ADD_GAMEEVENT(round_start);
	ADD_GAMEEVENT(item_purchase);
	ADD_GAMEEVENT(bomb_begindefuse);
	ADD_GAMEEVENT(bomb_abortdefuse);
	ADD_GAMEEVENT(bomb_pickup);
	ADD_GAMEEVENT(bomb_beginplant);
	ADD_GAMEEVENT(bomb_abortplant);
	ADD_GAMEEVENT(item_pickup);
	ADD_GAMEEVENT(round_mvp);
	ADD_GAMEEVENT(grenade_thrown);
	ADD_GAMEEVENT(buytime_ended);
	ADD_GAMEEVENT(round_end);
	ADD_GAMEEVENT(round_freeze_end);
	ADD_GAMEEVENT(round_prestart);
	ADD_GAMEEVENT(game_newmap);
	ADD_GAMEEVENT(bomb_beep);
	ADD_GAMEEVENT(bomb_defused);
	ADD_GAMEEVENT(bomb_exploded);
}

void C_GameEvent::Shutdown() {
	Interfaces::m_pGameEvent->RemoveListener(this);
}

void C_GameEvent::FireGameEvent(IGameEvent* pEvent) {
	if (!pEvent)
		return;

	C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();
	if (!LocalPlayer || !Interfaces::m_pEngine->IsInGame())
		return;

	auto event_hash = hash_32_fnv1a_const(pEvent->GetName());
	auto event_string = std::string(pEvent->GetName());

	Engine::C_ShotInformation::Get()->EventCallback(pEvent, event_hash);
	g_Vars.globals.m_bLocalPlayerHarmedThisTick = false;

	auto HitgroupToString = [](int hitgroup) -> std::string {
		switch (hitgroup) {
		case Hitgroup_Generic:
			return XorStr("generic");
		case Hitgroup_Head:
			return XorStr("head");
		case Hitgroup_Chest:
			return XorStr("chest");
		case Hitgroup_Stomach:
			return XorStr("stomach");
		case Hitgroup_LeftArm:
			return XorStr("left arm");
		case Hitgroup_RightArm:
			return XorStr("right arm");
		case Hitgroup_LeftLeg:
			return XorStr("left leg");
		case Hitgroup_RightLeg:
			return XorStr("right leg");
		case Hitgroup_Neck:
			return XorStr("neck");
		}
		return XorStr("generic");
	};

	static auto sv_showimpacts_time = Interfaces::m_pCvar->FindVar(XorStr("sv_showimpacts_time"));

	// Force constexpr hash computing 
	switch (event_hash) {
	case hash_32_fnv1a_const("game_newmap"):
	{
		Engine::LagCompensation::Get()->ClearLagData();
		Interfaces::AntiAimbot::Get()->OnNewMap();
		g_Vars.globals.m_bNewMap = true;
		g_Vars.globals.BobmActivityIndex = -1;
		break; // fell through into bullet_impact with entity 0 (the world) as the shooter
	}
	case hash_32_fnv1a_const("weapon_fire"):
	{
		// each of our bullets: its impacts follow, and the beam keeps the last of them
		if (LocalPlayer && Interfaces::m_pEngine->GetPlayerForUserID(pEvent->GetInt(XorStr("userid"))) == LocalPlayer->EntIndex())
			IBulletBeamTracer::Get()->NoteLocalShot();
		break;
	}
	case hash_32_fnv1a_const("bullet_impact"):
	{
		auto ent = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(Interfaces::m_pEngine->GetPlayerForUserID(pEvent->GetInt(XorStr("userid"))));

		bool bCameFromLocal = LocalPlayer && ent && LocalPlayer == ent;
		bool bCameFromEnemy = LocalPlayer && ent && ent->m_iTeamNum() != LocalPlayer->m_iTeamNum();
		if (LocalPlayer && !LocalPlayer->IsDead()) {

			float x = pEvent->GetFloat(XorStr("x")), y = pEvent->GetFloat(XorStr("y")), z = pEvent->GetFloat(XorStr("z"));
			if (g_Vars.esp.beam_enabled) {
				if (bCameFromLocal) {
					IBulletBeamTracer::Get()->PushLocalImpact(Vector(x, y, z));
				}
				else if (bCameFromEnemy) {
					if (!ent->IsDormant())
						IBulletBeamTracer::Get()->PushBeamInfo({ Interfaces::m_pGlobalVars->curtime, ent->GetEyePosition(), Vector(x, y, z), Color(), ent->EntIndex(), -1 });
				}
			}

			if (bCameFromEnemy && !ent->IsDormant())
				Interfaces::AntiAimbot::Get()->OnEnemyBullet(ent, Vector(x, y, z));

			if (bCameFromLocal) {
				int color[4] = { g_Vars.esp.server_impacts.r * 255, g_Vars.esp.server_impacts.g * 255, g_Vars.esp.server_impacts.b * 255, g_Vars.esp.server_impacts.a * 255 };

				if (g_Vars.misc.server_impacts_spoof) // draw server impact
					Interfaces::m_pDebugOverlay->AddBoxOverlay(Vector(x, y, z), Vector(-2, -2, -2), Vector(2, 2, 2), QAngle(0, 0, 0), color[0], color[1], color[2], color[3],
						sv_showimpacts_time->GetFloat());
			}
		}

		break;
	}
	case hash_32_fnv1a_const("round_end"):
	{
		g_Vars.globals.BobmActivityIndex = -1;
		//IRoundFireBulletsStore::Get( )->EventCallBack( pEvent, 1, nullptr );
		break;
	}
	case hash_32_fnv1a_const("round_freeze_end"):
	{
		g_Vars.globals.BobmActivityIndex = -1;
		break;
	}
	case hash_32_fnv1a_const("round_prestart"):
	{
		g_Vars.globals.BobmActivityIndex = -1;
		break;
	}
	case hash_32_fnv1a_const("bomb_beep"):
	{
		break;
	}
	case hash_32_fnv1a_const("bomb_defused"):
	{
		g_Vars.globals.BobmActivityIndex = -1;
		g_Vars.globals.bBombActive = false;
		break;
	}
	case hash_32_fnv1a_const("bomb_exploded"):
	{
		g_Vars.globals.BobmActivityIndex = -1;
		g_Vars.globals.bBombActive = false;
		break;
	}
	case hash_32_fnv1a_const("player_hurt"):
	{
		auto enemy = pEvent->GetInt(XorStr("userid"));
		auto attacker = pEvent->GetInt(XorStr("attacker"));
		auto remaining_health = pEvent->GetString(XorStr("health"));
		auto dmg_to_health = pEvent->GetInt(XorStr("dmg_health"));
		auto hitgroup = pEvent->GetInt(XorStr("hitgroup"));

		auto enemy_index = Interfaces::m_pEngine->GetPlayerForUserID(enemy);
		auto attacker_index = Interfaces::m_pEngine->GetPlayerForUserID(attacker);
		auto pEnemy = C_CSPlayer::GetPlayerByIndex(enemy_index);
		auto pAttacker = C_CSPlayer::GetPlayerByIndex(attacker_index);

		player_info_t attacker_info;
		player_info_t enemy_info;

		if (pEnemy && pAttacker && Interfaces::m_pEngine->GetPlayerInfo(attacker_index, &attacker_info) && Interfaces::m_pEngine->GetPlayerInfo(enemy_index, &enemy_info)) {
			auto local = reinterpret_cast<C_CSPlayer*>(Interfaces::m_pEntList->GetClientEntity(Interfaces::m_pEngine->GetLocalPlayer()));
			auto entity = reinterpret_cast<C_CSPlayer*>(Interfaces::m_pEntList->GetClientEntity(Interfaces::m_pEngine->GetPlayerForUserID(pEvent->GetInt(XorStr("userid")))));

			if (!entity || !local)
				return;

			if (attacker_index != Interfaces::m_pEngine->GetLocalPlayer()) {
				if (enemy_index == local->EntIndex()) {
					if (g_Vars.esp.event_harm) {
						std::stringstream msg;

						msg << XorStr(LOG_BAD "Harmed" LOG_TEXT " by ") << XorStr(LOG_NAME) << LogName(attacker_info.szName) << XorStr(LOG_TEXT " for " LOG_VALUE) << dmg_to_health
							<< XorStr(LOG_TEXT " in the " LOG_BAD) << HitgroupToString(hitgroup).data();

						ILoggerEvent::Get()->PushEvent(msg.str());
					}

					g_Vars.globals.m_bLocalPlayerHarmedThisTick = true;
					g_hitsOnUs[g_hitsOnUsNext++ % 4] = { Interfaces::m_pGlobalVars->realtime, dmg_to_health };
					// a grenade or its fire says nothing about where they think our head is, and burns land several times a second
					const char* weaponName = pEvent->GetString(XorStr("weapon"));
					if (!strstr(weaponName, "grenade") && !strstr(weaponName, "inferno") && !strstr(weaponName, "molotov")
						&& !strstr(weaponName, "flashbang") && !strstr(weaponName, "decoy"))
						Interfaces::AntiAimbot::Get()->OnHitTaken(pAttacker ? pAttacker->EntIndex() : 0, hitgroup == Hitgroup_Head);

					if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_antiaim)
						LogHitTaken(local, pAttacker, attacker_info.szName, dmg_to_health, HitgroupToString(hitgroup).data());
				}
			}
			else {
				if (g_Vars.esp.event_dmg) {
					std::stringstream msg;

					msg << XorStr(LOG_TEXT "Hit " LOG_NAME) << LogName(enemy_info.szName) << XorStr(LOG_TEXT " in the " LOG_BAD) << HitgroupToString(hitgroup).data()
						<< XorStr(LOG_TEXT " for " LOG_VALUE) << dmg_to_health << XorStr(LOG_TEXT " damage " LOG_MUTED "(" LOG_VALUE) << remaining_health
						<< XorStr(LOG_MUTED " health left)");

					// how long the server took to confirm our last ragebot shot at them
					const float sinceShot = Interfaces::m_pGlobalVars->realtime - g_Vars.globals.m_flRageShotTime[enemy_index];
					if (enemy_index > 0 && enemy_index <= 64 && g_Vars.globals.m_flRageShotTime[enemy_index] > 0.f && sinceShot < 2.f)
						msg << XorStr(LOG_MUTED " | confirmed ") << int(sinceShot * 1000.f) << XorStr(" ms after the shot");

					ILoggerEvent::Get()->PushEvent(msg.str());
				}

				if (g_Vars.misc.hitsound) {
					std::string curfile;
					{
						std::lock_guard<std::mutex> lock(HitsoundsLock());
						const auto& sounds = g_Vars.globals.m_hitsounds;
						if (!sounds.empty()) {
							int idx = std::clamp(g_Vars.misc.hitsound_custom, 0, int(sounds.size()) - 1);
							curfile = sounds[idx];
						}
					}
					if (g_Vars.misc.hitsound_type && !curfile.empty()) {
						if (!curfile.empty()) {
							std::string dir = GetDocumentsDirectory().append(XorStr("\\ams\\")).append(curfile);

							// one buffer, reused: PlaySound plays from it asynchronously, so stop the last sound before
							// refilling it. It used to leak a whole wav per hit, and new BYTE[-1] crashed when the
							// file had gone missing
							static std::vector<BYTE> wavBytes;
							PlaySoundA(nullptr, nullptr, 0);
							wavBytes.clear();
							{
								std::ifstream f(dir, std::ios::binary | std::ios::ate);
								const std::streamoff size = f ? static_cast<std::streamoff>(f.tellg()) : -1;
								if (size > 8) {
									wavBytes.resize(static_cast<size_t>(size));
									f.seekg(0, std::ios::beg);
									if (!f.read(reinterpret_cast<char*>(wavBytes.data()), size))
										wavBytes.clear();
								}
							}

							DWORD dwFileSize = static_cast<DWORD>(wavBytes.size());
							BYTE* pFileBytes = wavBytes.empty() ? nullptr : wavBytes.data();

							// danke anarh1st47, ich liebe dich
							// dieses code snippet hat mir so sehr geholfen https://i.imgur.com/ybWTY2o.png
							// thanks anarh1st47, you are the greatest
							// loveeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee
							// kochamy anarh1st47
							auto modify_volume = [&](BYTE* bytes) {
								int offset = 0;
								for (int i = 0; i < dwFileSize / 2; i++) {
									if (bytes[i] == 'd' && bytes[i + 1] == 'a'
										&& bytes[i + 2] == 't' && bytes[i + 3] == 'a')
									{
										offset = i;
										break;
									}
								}

								if (!offset)
									return;

								BYTE* pDataOffset = (bytes + offset);
								DWORD dwNumSampleBytes = *(DWORD*)(pDataOffset + 4);
								DWORD dwNumSamples = dwNumSampleBytes / 2;

								SHORT* pSample = (SHORT*)(pDataOffset + 8);
								for (DWORD dwIndex = 0; dwIndex < dwNumSamples; dwIndex++)
								{
									SHORT shSample = *pSample;
									shSample = (SHORT)(shSample * (g_Vars.misc.hitsound_volume / 100.f));
									*pSample = shSample;
									pSample++;
									if (((BYTE*)pSample) >= (bytes + dwFileSize - 1))
										break;
								}
							};

							if (pFileBytes) {
								modify_volume(pFileBytes);
								PlaySoundA((LPCSTR)pFileBytes, NULL, SND_MEMORY | SND_ASYNC);
							}
						}
					}
					else {
						Interfaces::m_pSurface->PlaySound_(XorStr("buttons\\arena_switch_press_02.wav"));
					}
				}

				Hitmarkers::AddDamage(dmg_to_health, hitgroup == Hitgroup_Head ? Color(255, 0, 00) : Color(255, 255, 255));
				Hitmarkers::AddScreenHitmarker(hitgroup == Hitgroup_Head ? Color(0, 150, 255) : Color(255, 255, 255));
			}
		}
		break;
	}
	case hash_32_fnv1a_const("item_purchase"):
	{
		if (!g_Vars.esp.event_buy)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		player_info_t info;

		auto player = C_CSPlayer::GetPlayerByIndex(index);
		auto local = C_CSPlayer::GetLocalPlayer();

		if (!player || !local || player->IsTeammate(local))
			return;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;


		if (pEvent->GetString(XorStr("weapon")) == "weapon_unknown")
			return;

		std::stringstream msg;
		msg << XorStr(LOG_NAME) << LogName(info.szName);
		std::string weapon = pEvent->GetString(XorStr("weapon"));
		if (weapon.rfind(XorStr("weapon_"), 0) == 0)
			weapon.erase(0, 7);
		msg << XorStr(LOG_TEXT " bought " LOG_VALUE) << weapon << XorStr(LOG_MUTED " (");
		msg << std::string(XorStr("$")).append(std::to_string(player->m_iAccount())).data() << XorStr(" remaining)");


		ILoggerEvent::Get()->PushEvent(msg.str());

		break;
	}
	case hash_32_fnv1a_const("bomb_begindefuse"):
	{
		if (!g_Vars.esp.event_bomb)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		if (index == Interfaces::m_pEngine->GetLocalPlayer())
			return;

		player_info_t info;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;

		bool has_defuse = pEvent->GetBool(XorStr("haskit"));

		std::stringstream msg;
		msg << XorStr(LOG_NAME) << LogName(info.szName) << XorStr(LOG_TEXT);

		if (has_defuse)
			msg << XorStr(" has started defusing the bomb with a kit");
		else
			msg << XorStr(" has started defusing the bomb without a kit");



		ILoggerEvent::Get()->PushEvent(msg.str());

		g_Vars.globals.BobmActivityIndex = index;
		break;
	}
	case hash_32_fnv1a_const("bomb_abortdefuse"):
	{
		if (!g_Vars.esp.event_bomb)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		if (index == Interfaces::m_pEngine->GetLocalPlayer())
			return;

		player_info_t info;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;

		std::stringstream msg;
		msg << XorStr(LOG_NAME) << LogName(info.szName) << XorStr(LOG_TEXT);
		msg << " has stopped defusing the bomb";


		ILoggerEvent::Get()->PushEvent(msg.str());

		g_Vars.globals.BobmActivityIndex = -1;
		break;
	}
	case hash_32_fnv1a_const("bomb_pickup"):
	{
		if (!g_Vars.esp.event_bomb)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		if (index == Interfaces::m_pEngine->GetLocalPlayer())
			return;

		player_info_t info;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;

		std::stringstream msg;
		msg << XorStr(LOG_NAME) << LogName(info.szName) << XorStr(LOG_TEXT);
		msg << " has picked the bomb";


		ILoggerEvent::Get()->PushEvent(msg.str());

		break;
	}
	case hash_32_fnv1a_const("bomb_beginplant"):
	{
		if (!g_Vars.esp.event_bomb)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		if (index == Interfaces::m_pEngine->GetLocalPlayer())
			return;

		player_info_t info;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;

		std::stringstream msg;

		msg << XorStr(LOG_NAME) << LogName(info.szName) << XorStr(LOG_TEXT);
		msg << " has started planting the bomb";

		ILoggerEvent::Get()->PushEvent(msg.str());

		g_Vars.globals.BobmActivityIndex = index;
		break;
	}
	case hash_32_fnv1a_const("bomb_abortplant"):
	{
		if (!g_Vars.esp.event_bomb)
			return;

		auto userid = pEvent->GetInt(XorStr("userid"));

		if (!userid)
			return;

		int index = Interfaces::m_pEngine->GetPlayerForUserID(userid);

		if (index == Interfaces::m_pEngine->GetLocalPlayer())
			return;

		player_info_t info;

		if (!Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;

		std::stringstream msg;
		msg << XorStr(LOG_NAME) << LogName(info.szName) << XorStr(LOG_TEXT);
		msg << " has stopped planting the bomb";

		ILoggerEvent::Get()->PushEvent(msg.str());

		g_Vars.globals.BobmActivityIndex = -1;
		break;
	}
	case hash_32_fnv1a_const("bomb_planted"):
	{
		g_Vars.globals.bBombActive = true;
		break;
	}
	case hash_32_fnv1a_const("round_start"):
	{
		g_Vars.globals.Fakewalking = false;
		Interfaces::AntiAimbot::Get()->OnRoundStart();

		for (int i = 0; i < Interfaces::g_pDeathNotices->m_vecDeathNotices.Count(); i++) {
			auto cur = &Interfaces::g_pDeathNotices->m_vecDeathNotices[i];
			if (!cur) {
				continue;
			}

			cur->m_flStartTime = 0.f;
		}

		IAutoBuy::Get()->Main();

		for (size_t i = 1; i <= 64; i++) {
			IEsp::Get()->SetAlpha(i);

			auto player = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(i);
			if (!player || player == C_CSPlayer::GetLocalPlayer() || player->IsTeammate(C_CSPlayer::GetLocalPlayer()))
				continue;



			// hacky fix for dormant esp at start of round, i guess.
			// haven't tested this.
			player->m_iHealth() = 100;
		}

		g_Vars.globals.bBombActive = false;
		g_Vars.globals.BobmActivityIndex = -1;
		break;
	}
	case hash_32_fnv1a_const("player_death"):
	{
		int iUserID = Interfaces::m_pEngine->GetPlayerForUserID(pEvent->GetInt(XorStr("userid")));
		int iAttacker = Interfaces::m_pEngine->GetPlayerForUserID(pEvent->GetInt(XorStr("attacker")));
		auto iEnemyIndex = iUserID; // already an entity index; looking it up as a userid again found the wrong player

		C_CSPlayer* pAttacker = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(iAttacker);
		if (pAttacker) {
			if (iAttacker == Interfaces::m_pEngine->GetLocalPlayer() && iUserID != Interfaces::m_pEngine->GetLocalPlayer()) {
				Hitmarkers::AddScreenHitmarker(Color(255, 0, 0));
				ISkinChanger::Get()->OnKill(pEvent->GetString(XorStr("weapon")), iUserID);
			}
		}

		IEsp::Get()->SetAlpha(iEnemyIndex);
		break;
	}
	}
}

int C_GameEvent::GetEventDebugID(void) {
	return 42;
}
