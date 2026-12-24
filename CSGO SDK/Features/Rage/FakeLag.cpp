#include "FakeLag.hpp"
#include "CommandLimit.hpp"
#include "LagCompMath.hpp"
#include "PeekMath.hpp"
#include "../../SDK/CVariables.hpp"

#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/Weapon.hpp"
#include "Autowall.h"

#include "../../Utils/InputSys.hpp"
#include "LagCompensation.hpp"
#include "../Game/Prediction.hpp"

#include "../../source.hpp"

#include "../../SDK/Displacement.hpp"
#include "../Miscellaneous/Movement.hpp"

#include "../Game/SetupBones.hpp"
#include "../Game/SimulationContext.hpp"

#include "AnimationSystem.hpp"
#include "TickbaseShift.hpp"

extern int OutgoingTickcount;

namespace Interfaces
{
	struct FakelagData {
		int m_iChoke, m_iMaxChoke;
		int m_iWillChoke = 0;
		int m_iLatency = 0;

		bool m_bAlternative = false;
		bool m_bLanding = false;
		bool m_bBreaking = false;  // this cycle breaks lag compensation (Break LC)
		int  m_iBreakChoke = -1;   // its choke, picked at the cycle's start (-1: not yet)
		int  m_iRolledChoke = -1;  // this cycle's choke after variance and choke type, rolled once (-1: not yet)
	};

	static FakelagData _fakelag_data;

	class C_FakeLag : public FakeLag {
	public:
		C_FakeLag() : fakelagData(&_fakelag_data) {

		}

		virtual void Main(bool* bSendPacket, Encrypted_t<CUserCmd> cmd);
		virtual int GetFakelagChoke() const {
			return fakelagData.Xor()->m_iWillChoke;
		}

		virtual int GetMaxFakelagChoke() const {
			return fakelagData.Xor()->m_iMaxChoke;
		}

		virtual bool IsPeeking(Encrypted_t<CUserCmd> cmd);
		virtual bool Exposed();
		virtual void EndCycle();

	private:
		__forceinline bool AlternativeChoke(bool* bSendPacket);
		bool VelocityChange(Encrypted_t<CUserCmd> cmd);
		bool AlternativeCondition(Encrypted_t<CUserCmd> cmd, bool* bSendPacket);
		bool MainCondition(Encrypted_t<CUserCmd> cmd, bool* bSendPacket);

		Encrypted_t<FakelagData> fakelagData;
	};

	Encrypted_t<FakeLag> FakeLag::Get() {
		static C_FakeLag instance;
		return &instance;
	}

	void C_FakeLag::Main(bool* bSendPacket, Encrypted_t<CUserCmd> cmd) {
		fakelagData->m_iWillChoke = 0;
		fakelagData->m_iMaxChoke = 0;

		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();
		// dead or frozen: the cycle state goes too, or the next round opened with a stale peek choke
		const auto resetCycle = [&]() {
			EndCycle();
			fakelagData->m_iRolledChoke = -1;
		};
		if (!LocalPlayer || LocalPlayer->IsDead()) {
			g_Vars.globals.m_bFakeLagChoking = false;
			resetCycle();
			return;
		}

		if (!(*bSendPacket)) {
			return;
		}

		// the cycle's first tick: until a choke is decided below, nothing is choked, except while fake-walking,
		// which chokes on its own (the early returns below kept the previous cycle's answer)
		g_Vars.globals.m_bFakeLagChoking = g_Vars.globals.Fakewalking;

		if (!g_Vars.fakelag.enabled)
			return;

		auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
		if (Engine::GameRulesBool(0x20)) {
			resetCycle();
			return;
		}

		if (g_Vars.globals.Fakewalking)
			return;

		if (LocalPlayer->m_fFlags() & 0x40)
			return;

		auto weapon = reinterpret_cast<C_WeaponCSBaseGun*>(LocalPlayer->m_hActiveWeapon().Get());
		if (!weapon)
			return;

		auto pWeaponData = weapon->GetCSWeaponData();
		if (!pWeaponData.Xor() || !pWeaponData.IsValid())
			return;

		if (pWeaponData->m_iWeaponType == WEAPONTYPE_GRENADE) {
			if (!weapon->m_bPinPulled() || (cmd->buttons & (IN_ATTACK | IN_ATTACK2))) {
				float throwTime = weapon->m_fThrowTime();
				if (throwTime > 0.f) {
					*bSendPacket = true;
					return;
				}
			}
		}
		else {
			if (cmd->buttons & IN_ATTACK)
			{
				//if( !g_TickbaseController.bInRapidFire ) {
				// not past the limit: a shot choked at 14 made a 17-command packet on a spray
				if (LocalPlayer->CanShoot() && Interfaces::m_pClientState->m_nChokedCommands() < Engine::MaxChoke()) {
					if (!g_Vars.globals.Fakewalking) {
						*bSendPacket = false;
						return;
					}
				}
				//}
			}
		}

		if (g_Vars.fakelag.iLagLimit <= 0)
			return;

		// latched from the landing tick until the landing choke sends: worked out fresh each tick it lasted one tick,
		// and normal choking took over before the alternative choke applied
		// (not during an on-peek choke: it runs to the most the server allows, the landing one only to the Alternate limit)
		if (!g_Vars.fakelag.trigger_land || g_Vars.globals.PeekChoking)
			fakelagData->m_bLanding = false;
		else if (!(Engine::Prediction::Instance().GetFlags() & FL_ONGROUND) && LocalPlayer->m_fFlags() & FL_ONGROUND)
			fakelagData->m_bLanding = true;

		if (fakelagData->m_bLanding) {
			if (AlternativeChoke(bSendPacket))
				fakelagData->m_bLanding = false;
			return;
		}

		auto net_channel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		if (!net_channel.IsValid())
			return;

		fakelagData->m_iMaxChoke = 0;
		// decided on the cycle's first (sendable) tick; the choked ticks after it return above and keep it
		g_Vars.globals.m_bFakeLagChoking = false;
		if (!AlternativeCondition(cmd, bSendPacket) && !MainCondition(cmd, bSendPacket)) {
			return;
		}

		if (fakelagData->m_iMaxChoke < 1)
			return;
		g_Vars.globals.m_bFakeLagChoking = true;

		RandomSeed(cmd->command_number);

		// skeet.cc
		int variance = 0;
		if (g_Vars.fakelag.variance > 0.f && !g_Vars.globals.Fakewalking) {
			variance = int(float(g_Vars.fakelag.variance * 0.01f) * float(fakelagData->m_iMaxChoke));
		}

		auto apply_variance = [this](int variance, int fakelag_amount) {
			if (variance > 0 && fakelag_amount > 0) {
				auto max = Math::Clamp(variance, 0, (fakelagData->m_iMaxChoke) - fakelag_amount);
				auto min = Math::Clamp(-variance, -fakelag_amount, 0);
				fakelag_amount += RandomInt(min, max);
				if (fakelag_amount == g_Vars.globals.LastChokedCommands) {
					if (fakelag_amount >= (fakelagData->m_iMaxChoke) || fakelag_amount > 2 && !RandomInt(0, 1)) {
						--fakelag_amount;
					}
					else {
						++fakelag_amount;
					}
				}
			}

			return fakelag_amount;
		};

		auto apply_choketype = [&](int fakelag_amount) {

			float extrapolated_speed = LocalPlayer->m_vecVelocity().Length() * Interfaces::m_pGlobalVars->interval_per_tick;
			switch (g_Vars.fakelag.choke_type) {
			case 0: // max
				break;
			case 1: // dyn
				// ticks to cover 64 units (break LC); standing still that's never, so keep the planned amount
				// (64 / 0 was cast to an int, and clamp(x, 2, 1) when standing chokes at most 1)
				if (extrapolated_speed > 0.f)
					fakelag_amount = std::min< int >(static_cast<int>(std::ceilf(64.f / extrapolated_speed)), fakelag_amount);
				fakelag_amount = std::clamp(fakelag_amount, std::min(2, fakelagData->m_iMaxChoke), fakelagData->m_iMaxChoke);
				break;
			case 2: // fluc
				if (cmd->tick_count % 40 < 20) {
					fakelag_amount = fakelag_amount;
				}
				else {
					fakelag_amount = 2;
				}
				break;
			}

			return fakelag_amount;
		};

		if (**(int**)Engine::Displacement.Data.m_uHostFrameTicks > 1)
			fakelagData->m_iMaxChoke += **(int**)Engine::Displacement.Data.m_uHostFrameTicks - 1;

		// 14 choked + the sent one stays inside the server's 16-command budget (frame ticks used to push it to 17+);
		// a server with a lower limit (measured, CommandLimit.hpp) gets less
		fakelagData->m_iMaxChoke = Math::Clamp(fakelagData->m_iMaxChoke, 0, std::min<int>(g_Vars.fakelag.iLagLimit, Engine::MaxChoke()));

		auto fakelag_amount = fakelagData->m_iMaxChoke;
		// not on a peek: cut short, it shows us before our shot. Nor on a break-lag-comp cycle: its length is already random, and
		// variance or the choke type could cut it below the commands it needs to break. Rolled once a cycle: this runs every
		// command, and a fresh roll each tick sent the packet on the first low one (chokes bunched at 7-9 of 14 with 50% variance)
		if (!fakelagData->m_bBreaking && !g_Vars.globals.PeekChoking) {
			if (fakelagData->m_iRolledChoke < 0 || Interfaces::m_pClientState->m_nChokedCommands() == 0) {
				fakelag_amount = apply_variance(variance, fakelag_amount);
				fakelag_amount = apply_choketype(fakelag_amount);
				fakelagData->m_iRolledChoke = fakelag_amount;
			}
			fakelag_amount = std::min(fakelagData->m_iRolledChoke, fakelagData->m_iMaxChoke);
		}
		*bSendPacket = Interfaces::m_pClientState->m_nChokedCommands() >= fakelag_amount; // > choked one extra

		if (Interfaces::m_pClientState->m_nChokedCommands() >= 14)
			*bSendPacket = true;

		// a trigger's alternate amount lasts one choke cycle; it used to stick until a timing guard cleared it
		if (*bSendPacket) {
			fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = false;
			fakelagData->m_bBreaking = false;
			fakelagData->m_iRolledChoke = -1;
		}

		fakelagData->m_iWillChoke = fakelag_amount - Interfaces::m_pClientState->m_nChokedCommands();

		auto diff_too_large = abs(Interfaces::m_pGlobalVars->tickcount - OutgoingTickcount) > fakelagData->m_iMaxChoke;
		if (Interfaces::m_pClientState->m_nChokedCommands() > 0 && diff_too_large) {
			*bSendPacket = true;
			fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = false;
			fakelagData->m_bBreaking = false;
			fakelagData->m_iWillChoke = 0;
			return;
		}
	}

	int FindPeekTarget(bool dormant_peek) {
		static auto LastPeekTime = 0;
		static auto LastPeekTarget = 0;
		static auto InPeek = false;

		if (LastPeekTime == Interfaces::m_pGlobalVars->tickcount) {
			if (dormant_peek || InPeek)
				return LastPeekTarget;
			return 0;
		}

		InPeek = false;

		auto local = C_CSPlayer::GetLocalPlayer();

		if (!local || local->IsDead())
			return 0;

		bool any_alive_players = false;
		Engine::C_AnimationData* players[64];
		int player_count = 0;
		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			if (i > 63)
				break;

			auto target = Engine::AnimationSystem::Get()->GetAnimationData(i);
			if (!target)
				continue;

			// todo: check for round count
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player->IsTeammate(local))
				continue;

			if (target->m_bIsAlive)
				any_alive_players = true;

			if (!player->IsDormant())
				InPeek = true;

			players[player_count] = target;
			player_count++;
		}

		if (!player_count) {
			LastPeekTime = Interfaces::m_pGlobalVars->tickcount;
			LastPeekTarget = 0;
			return 0;
		}

		auto eye_pos = local->m_vecOrigin() + Vector(0.0f, 0.0f, 64.0f);

		auto best_target = 0;
		auto best_fov = 9999.0f;
		for (int i = 0; i < player_count; ++i) {
			auto animation = players[i];
			auto player = C_CSPlayer::GetPlayerByIndex(animation->ent_index);
			if (!player)
				continue;

			if (InPeek && player->IsDormant() || any_alive_players && !animation->m_bIsAlive)
				continue;

			auto origin = player->m_vecOrigin();
			if (player->IsDormant()) {
				origin = animation->m_vecOrigin;
			}

			origin.z += 64.0f;

			Ray_t ray;
			ray.Init(eye_pos, origin);

			CTraceFilter filter;
			filter.pSkip = local;

			CGameTrace tr;
			Interfaces::m_pEngineTrace->TraceRay(ray, 0x4600400B, &filter, &tr);
			if (tr.fraction >= 0.99f || tr.hit_entity == player) {
				LastPeekTime = Interfaces::m_pGlobalVars->tickcount;
				LastPeekTarget = player->m_entIndex;
				return player->m_entIndex;
			}

			QAngle viewangles;
			Interfaces::m_pEngine->GetViewAngles(viewangles);

			auto delta = origin - eye_pos;
			auto angles = delta.ToEulerAngles();
			auto view_delta = angles - viewangles;
			view_delta.Normalize();

			auto fov = std::sqrtf(view_delta.x * view_delta.x + view_delta.y * view_delta.y);

			if (fov >= best_fov)
				continue;

			best_fov = fov;
			best_target = player->m_entIndex;
		}

		LastPeekTime = Interfaces::m_pGlobalVars->tickcount;
		LastPeekTarget = best_target;
		if (dormant_peek || InPeek)
			return best_target;

		return 0;
	}

	void C_FakeLag::EndCycle() {
		fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = false;
		fakelagData->m_bBreaking = false;
		// the landing choke too: its latch outlived a send from outside (the ragebot's landing hold) and ran the
		// landing choke a half second late, with the other triggers skipped until then
		fakelagData->m_bLanding = false;
	}

	bool C_FakeLag::IsPeeking(Encrypted_t<CUserCmd> cmd) {
		// hidden now and within an enemy's reach 2 commands from now, by the side of us that comes out first. It tested our
		// middle, with FireBullets, which only counts a bullet that hits our body where it is now: it fired with a shoulder and
		// a leg already out, or not at all, so the last spot they had of us was one they could hit (logs: a median 9 units
		// before our own first shot)
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		const Vector velocity = local->m_vecVelocity();
		const float speed = velocity.Length();
		if (speed < 1.f)
			return false;
		const Vector step = velocity * (std::max(30.f, speed) / speed * Interfaces::m_pGlobalVars->interval_per_tick * 2.f);
		const Vector eye = local->GetEyePosition();
		const Vector chest = local->m_vecOrigin() + Vector(0.f, 0.f, (eye.z - local->m_vecOrigin().z) * 0.75f);
		CTraceFilterSkipEnemies cover(local); // doors and other entities stop their bullet too, not only the map

		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			// not a dormant one: from a spot it may have left, it would spend the choke before the real peek
			if (!player || player->IsDead() || player->IsDormant() || player->IsTeammate(local))
				continue;
			auto weapon = reinterpret_cast<C_WeaponCSBaseGun*>(player->m_hActiveWeapon().Get());
			const Vector from = player->GetEyePosition();
			const Engine::FlatOffset side = Engine::LeadingSide(eye.x - from.x, eye.y - from.y, velocity.x, velocity.y);
			const auto reached = [&](const Vector& offset) {
				return Autowall::DamageToPoint(player, weapon, from, eye + offset, &cover) > 0.f
					|| Autowall::DamageToPoint(player, weapon, from, chest + offset, &cover) > 0.f;
			};
			const Vector now(side.x, side.y, 0.f);
			if (reached(now + step) && !reached(now))
				return true;
		}
		return false;
	}

	void DescribePeek(C_CSPlayer* target, int command, char* note, size_t size) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		const SentPacket& last = g_sentPackets[(g_sentPacketNext + 63) % 64];
		if (!local || !target || !last.command)
			return;
		auto weapon = reinterpret_cast<C_WeaponCSBaseGun*>(target->m_hActiveWeapon().Get());
		const Vector from = target->GetEyePosition();
		const Vector back = last.origin - local->m_vecOrigin();
		const Vector eye = local->GetEyePosition() + back;
		const Vector chest = last.origin + Vector(0.f, 0.f, (eye.z - last.origin.z) * 0.75f);
		const Engine::FlatOffset side = Engine::LeadingSide(eye.x - from.x, eye.y - from.y, 0.f, 0.f);
		CTraceFilterSkipEnemies cover(local);
		float damage = 0.f;
		for (const float way : { 1.f, -1.f }) // either side of us may be the one that is out
			for (const Vector& at : { eye, chest })
				damage = std::max(damage, Autowall::DamageToPoint(target, weapon, from, at + Vector(side.x * way, side.y * way, 0.f), &cover));

		char reach[48] = "hidden from them";
		if (damage > 0.f)
			snprintf(reach, sizeof(reach), "in their reach (%.0f damage gets there)", damage);
		char start[64] = "no on-peek choke before it";
		if (const int ago = command - g_peekStartCommand; ago >= 0 && ago <= 64)
			snprintf(start, sizeof(start), "on-peek choke began %d commands before it%s", ago, last.command <= g_peekStartCommand ? "" : ", over by then");
		snprintf(note, size, "our last sent spot was %s, %d commands and %.0f units before the shot | %s",
			reach, command - last.command, back.Length(), start);
	}

	bool C_FakeLag::Exposed() {
		// not by a dormant player: the threat picker falls back to one at its last known spot, and fake-walk when seen slowed
		// us for an enemy we can't see from where it may no longer be
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return false;
		const int threat = FindPeekTarget(true);
		auto* player = threat ? C_CSPlayer::GetPlayerByIndex(threat) : nullptr;
		if (!player || player->IsDormant())
			return false;
		auto enemy_weapon = reinterpret_cast<C_WeaponCSBaseGun*>(player->m_hActiveWeapon().Get());
		if (!enemy_weapon)
			return false;

		// FamilyHook's check: from the enemy's eye to our head and chest, where we stand now and where we'll be 2 ticks
		// ahead (at least 30 u/s)
		auto weapon_data = enemy_weapon->GetCSWeaponData();
		if (!weapon_data.IsValid())
			return false;
		const Vector enemy_eye_pos = player->GetEyePosition();
		const float need = float(std::min(local->m_iHealth(), 5));
		const auto hits = [&](const Vector& at) {
			Autowall::C_FireBulletData data;
			data.m_bPenetration = true;
			data.m_vecStart = enemy_eye_pos;
			data.m_Player = player;
			data.m_TargetPlayer = local;
			data.m_WeaponData = weapon_data.Xor();
			data.m_Weapon = enemy_weapon;
			data.m_vecDirection = at - enemy_eye_pos;
			data.m_flPenetrationDistance = data.m_vecDirection.Normalize();
			return Autowall::FireBullets(&data) >= need;
		};
		const Vector eye = local->GetEyePosition();
		const Vector chest = local->m_vecOrigin() + Vector(0.f, 0.f, (eye.z - local->m_vecOrigin().z) * 0.75f);
		if (hits(eye) || hits(chest))
			return true;

		const Vector velocity = local->m_vecVelocity();
		const float speed = velocity.Length2D();
		if (speed < 1.f)
			return false;
		const Vector step = Vector(velocity.x / speed, velocity.y / speed, 0.f) * (std::max(30.f, speed) * Interfaces::m_pGlobalVars->interval_per_tick * 2.f);
		return hits(eye + step) || hits(chest + step);
	}

	bool C_FakeLag::AlternativeChoke(bool* bSendPacket) {
		fakelagData->m_iMaxChoke = (int)g_Vars.fakelag.alternative_choke;

		if (**(int**)Engine::Displacement.Data.m_uHostFrameTicks > 1)
			fakelagData->m_iMaxChoke += **(int**)Engine::Displacement.Data.m_uHostFrameTicks - 1;

		// 14 choked + the sent one stays inside the server's 16-command budget (frame ticks used to push it to 17+);
		// a server with a lower limit (measured, CommandLimit.hpp) gets less
		fakelagData->m_iMaxChoke = Math::Clamp(fakelagData->m_iMaxChoke, 0, std::min<int>(g_Vars.fakelag.iLagLimit, Engine::MaxChoke()));

		*bSendPacket = Interfaces::m_pClientState->m_nChokedCommands() >= fakelagData->m_iMaxChoke;
		fakelagData->m_iWillChoke = fakelagData->m_iMaxChoke - Interfaces::m_pClientState->m_nChokedCommands();

		if (*bSendPacket) {
			fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = false;
			fakelagData->m_bBreaking = false;
			return true;
		}

		return false;
	}

	bool C_FakeLag::VelocityChange(Encrypted_t<CUserCmd> cmd) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return false;

		static auto init_velocity = false;
		static auto previous_velocity = Vector{ };
		if (local->m_vecVelocity().Length() < 5.0f) {
			init_velocity = false;
			return false;
		}

		if (!init_velocity) {
			init_velocity = true;
		}

		auto move_dir = RAD2DEG(std::atan2f(previous_velocity.y, previous_velocity.x));
		auto current_move_dir = RAD2DEG(std::atan2f(local->m_vecVelocity().y, local->m_vecVelocity().x));
		auto delta = std::remainderf(current_move_dir - move_dir, 360.0f);
		if (std::fabsf(delta) >= 30.0f) {
			previous_velocity = local->m_vecVelocity();
			return true;
		}

		return false;
	}

	bool C_FakeLag::AlternativeCondition(Encrypted_t<CUserCmd> cmd, bool* bSendPacket) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead() || (int)g_Vars.fakelag.alternative_choke <= 0) {
			fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = false;
			fakelagData->m_bBreaking = false;
			return false;
		}

		fakelagData->m_iMaxChoke = 0;

		//if( g_Vars.fakelag.break_lag_compensation && BreakLagComp((int)g_Vars.fakelag.choke)) {
		//	auto distance = local->m_vecOrigin( ).DistanceSquared( g_Vars.globals.m_vecNetworkedOrigin );
		//	if( distance > 4096.0f )
		//		return true;
		//}

		const float flUntilBodyUpdate = g_Vars.globals.m_flNextLbyUpdate - Interfaces::m_pGlobalVars->curtime;
		bool LbyUpdate = flUntilBodyUpdate > 0.f && flUntilBodyUpdate <= 0.3f; // within 0.3s of the predicted LBY update
		bool move = local->m_vecVelocity().Length2D() > 0.1f;
		bool air = !(local->m_fFlags() & FL_ONGROUND);

		// a peek overrides whatever other trigger's cycle is running (FamilyHook): send now, then the whole choke
		// hides the peek, starting fresh instead of from the middle of another cycle
		if (g_Vars.fakelag.trigger_on_peek && !g_Vars.globals.PeekChoking && IsPeeking(cmd)) {
			fakelagData->m_bAlternative = g_Vars.globals.PeekChoking = true;
			g_peekStartCommand = cmd->command_number;
			fakelagData->m_bBreaking = false; // a peek over a Break LC cycle kept the break's random length
			fakelagData->m_iBreakChoke = -1;
			if (Interfaces::m_pClientState->m_nChokedCommands() > 0) {
				*bSendPacket = true;
				return true;
			}
		}

		if (!fakelagData->m_bAlternative) {
			bool landing = false;
			if (g_Vars.fakelag.trigger_duck && local->m_flDuckAmount() > 0.0f && g_Vars.globals.m_flPreviousDuckAmount > local->m_flDuckAmount()) {
				fakelagData->m_bAlternative = true;
			}
			else if (g_Vars.fakelag.trigger_weapon_activity && (local->m_flNextAttack() > Interfaces::m_pGlobalVars->curtime)) { // busy: deploying or reloading
				fakelagData->m_bAlternative = true;
			}
			else if (g_Vars.fakelag.trigger_reloading && local->IsReloading()) {
				fakelagData->m_bAlternative = true;
			}
			else if (g_Vars.fakelag.lby_update && !move && !air && LbyUpdate) {
				fakelagData->m_bAlternative = true;
			}
			// Break LC: fast enough that a packet can get 64 units out (in the air, or bhopping on the ground). Used to ask
			// only "within 14 ticks, in a straight line", ignoring gravity, and when not, fell back to the varied main choke,
			// whose short packets left backtrackable records in the middle of a jump
			else if (g_Vars.fakelag.break_lag_compensation && local->m_vecVelocity().Length2D() > (air ? 100.f : 260.f)) {
				fakelagData->m_bAlternative = true;
				fakelagData->m_bBreaking = true;
				fakelagData->m_iBreakChoke = -1;
			}

			else if (g_Vars.fakelag.trigger_shooting && cmd->buttons & IN_ATTACK) {
				fakelagData->m_bAlternative = true;
			}

			if (fakelagData->m_bAlternative && Interfaces::m_pClientState->m_nChokedCommands() > 0) {
				*bSendPacket = true;
				return true;
			}
		}

		if (fakelagData->m_bAlternative) {
			// a peek takes all the server allows: from a run, the shot needs 9 to 14 of them
			fakelagData->m_iMaxChoke = g_Vars.globals.PeekChoking ? Engine::MaxChoke() : (int)g_Vars.fakelag.alternative_choke;
			// a breaking cycle: at least the commands that get 64 units out (gravity counted in a jump), then a random length up
			// to the most, so every packet breaks but its length can't be read off the last one (a lag-breaker shot times
			// our packets from the previous cycle). Out of reach: the most there is
			if (fakelagData->m_bBreaking) {
				const int most = (std::min)((int)g_Vars.fakelag.alternative_choke, Engine::MaxChoke());
				if (fakelagData->m_iBreakChoke < 0 && Interfaces::m_pClientState->m_nChokedCommands() == 0) {
					static ConVar* gravityVar = Interfaces::m_pCvar->FindVar(XorStr("sv_gravity"));
					const Vector& origin = local->m_vecOrigin();
					const Vector& velocity = local->m_vecVelocity();
					const Vector& sent = g_Vars.globals.m_vecNetworkedOrigin;
					const int commands = Engine::BreakLagCompCommands(origin.x, origin.y, origin.z, velocity.x, velocity.y, velocity.z,
						sent.x, sent.y, sent.z, air, gravityVar ? gravityVar->GetFloat() : 800.f, Interfaces::m_pGlobalVars->interval_per_tick, most + 1);
					fakelagData->m_iBreakChoke = commands > 0 ? RandomInt((std::max)(commands - 1, 1), most) : most;
				}
				if (fakelagData->m_iBreakChoke >= 0)
					fakelagData->m_iMaxChoke = fakelagData->m_iBreakChoke;
			}
		}

		return fakelagData->m_bAlternative;
	}

	bool C_FakeLag::MainCondition(Encrypted_t<CUserCmd> cmd, bool* bSendPacket) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead() || (int)g_Vars.fakelag.choke < 1)
			return false;

		auto animState = local->m_PlayerAnimState();
		auto velocity = Math::GetSmoothedVelocity(Interfaces::m_pGlobalVars->interval_per_tick * 2000.0f, local->m_vecVelocity(), animState->m_vecVelocity);

		const float flUntilBodyUpdate = g_Vars.globals.m_flNextLbyUpdate - Interfaces::m_pGlobalVars->curtime;
		bool LbyUpdate = flUntilBodyUpdate > 0.f && flUntilBodyUpdate <= 0.3f; // within 0.3s of the predicted LBY update
		bool moving = velocity.Length() >= 1.2f;
		bool air = !(local->m_fFlags() & FL_ONGROUND);

		// off
		if (!moving && false)
			return false;
		// in air
		else if (air && !g_Vars.fakelag.when_air)
			return false;
		// moving
		else if (!air && moving && !g_Vars.fakelag.when_moving)
			return false;

		fakelagData->m_iMaxChoke = !moving ? 1 : (int)g_Vars.fakelag.choke;
		return true;
	}
}
