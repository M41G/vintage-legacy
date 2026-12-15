#include "AntiAimMath.hpp"
#include "AntiAim.hpp"
#include "../../SDK/CVariables.hpp"
#include "../Miscellaneous/Movement.hpp"
#include "../../source.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "LagCompensation.hpp"
#include "Autowall.h"
#include "../Game/SimulationContext.hpp"
#include "../../SDK/displacement.hpp"
#include "../../Renderer/Render.hpp"
#include "../Visuals/ESP.hpp"
#include <random>
#include "../Visuals/NadeHelper.hpp"

namespace Interfaces
{
	class C_AntiAimbot : public AntiAimbot {
	public:
		void UpdateJitter();
		void Main(bool* bSendPacket, bool* bFinalPacket, Encrypted_t<CUserCmd> cmd, bool ragebot) override;
		void PrePrediction(bool* bSendPacket, Encrypted_t<CUserCmd> cmd) override;
	private:
		virtual float GetAntiAimX(Encrypted_t<CVariables::ANTIAIM_STATE> settings, float viewPitch);
		virtual float GetAntiAimY(Encrypted_t<CVariables::ANTIAIM_STATE> settings, Encrypted_t<CUserCmd> cmd);

		virtual void Distort(Encrypted_t<CUserCmd> cmd);

		// scores head positions around us against every enemy and stores the picks; false when
		// there is no threat to hide from
		bool UpdateFreestand(C_CSPlayer* local, float viewYaw);

		virtual bool IsEnabled(Encrypted_t<CUserCmd> cmd, Encrypted_t<CVariables::ANTIAIM_STATE> settings);

		// the settings for what we're doing now; a condition without its own settings uses standing's
		CVariables::ANTIAIM_STATE* ConditionSettings(C_CSPlayer* local);

		bool m_bNegate = false;
		float m_flLowerBodyUpdateTime = 0.f;

		bool   m_jitter_update = false;
		float  m_auto;
		float  m_auto_dist;
		float  m_auto_last;
		float  m_view;
		float  m_auto_time;

		float  m_freestandReal = 0.f;  // least exposed head yaw, the real
		float  m_freestandFake = 0.f;  // most exposed yaw away from the real, the fake
		bool   m_freestandValid = false;
		int    m_freestandPrevious = -1;
		int    m_freestandNextTick = 0;

		// Deatomizer: real and LBY placed in the gaps between our own resolver's guesses
		int    m_deatomizerSide = 1;
		float  m_deatomizerNextFlip = 0.f;
		int    m_deatomizerHealth = 0;
		float  m_deatomizerLby = 0.f; // where the LBY flick goes, set by DeatomizerYaw
		float  DeatomizerYaw(C_CSPlayer* local, float view);
	};

	namespace
	{
		constexpr int   FREESTAND_YAWS = 12;            // one head position every 30 degrees
		// where the head can be: about 12 units off the eye axis, and further out when the body leans. Both must
		// be hidden, or a far point behind the cover edge passes while the real head still peeks past it
		constexpr float FREESTAND_HEAD_OFFSETS[] = { 12.f, 25.f };
		constexpr float FREESTAND_JITTER_LIMIT = 15.f;  // jitter around a hidden yaw stays within this, or it swings out
		constexpr float FREESTAND_PEEK_TIME = 0.2f;     // enemies are also checked where they will be
		constexpr int   FREESTAND_INTERVAL_TICKS = 4;   // rescan rate; autowall is not free
		constexpr float FREESTAND_KEEP_MARGIN = 5.f;    // damage a new yaw must save to replace the old

		float AngleDistance(float a, float b) {
			return std::fabs(std::remainder(a - b, 360.f));
		}
	}

	// Real: the least exposed yaw (ties go to the one nearest `preferredYaw`), kept as `previousReal`
	// unless another saves more than FREESTAND_KEEP_MARGIN damage. Fake: the most exposed yaw at
	// least 90 degrees from the real (ties go to the one furthest from it), so the head enemies
	// see sits out in the open while the real one hides.
	struct FreestandPick { int real; int fake; };

	FreestandPick PickFreestandYaws(const float* exposure, const float* yaws, int count, float preferredYaw, int previousReal) {
		int real = 0;
		for (int i = 1; i < count; ++i) {
			const bool lessExposed = exposure[i] < exposure[real];
			const bool tieButCloser = exposure[i] == exposure[real] &&
				AngleDistance(yaws[i], preferredYaw) < AngleDistance(yaws[real], preferredYaw);
			if (lessExposed || tieButCloser)
				real = i;
		}

		if (previousReal >= 0 && previousReal < count && exposure[previousReal] <= exposure[real] + FREESTAND_KEEP_MARGIN)
			real = previousReal;

		int fake = -1;
		for (int i = 0; i < count; ++i) {
			const float away = AngleDistance(yaws[i], yaws[real]);
			if (away < 90.f)
				continue;

			const bool moreExposed = fake < 0 || exposure[i] > exposure[fake];
			const bool tieButFurther = fake >= 0 && exposure[i] == exposure[fake] && away > AngleDistance(yaws[fake], yaws[real]);
			if (moreExposed || tieButFurther)
				fake = i;
		}

		return { real, fake < 0 ? real : fake };
	}

	bool C_AntiAimbot::UpdateFreestand(C_CSPlayer* local, float viewYaw) {
		if (Interfaces::m_pGlobalVars->tickcount < m_freestandNextTick)
			return m_freestandValid;
		m_freestandNextTick = Interfaces::m_pGlobalVars->tickcount + FREESTAND_INTERVAL_TICKS;

		struct Threat { C_CSPlayer* player; C_WeaponCSBaseGun* weapon; Vector eyes[2]; };
		std::vector<Threat> threats;
		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player->IsDead() || player->IsDormant() || player->IsTeammate(local))
				continue;

			auto weapon = (C_WeaponCSBaseGun*)player->m_hActiveWeapon().Get();
			if (!weapon || !weapon->GetCSWeaponData().IsValid())
				continue;

			const Vector eye = player->GetEyePosition();
			threats.push_back({ player, weapon, { eye, eye + player->m_vecVelocity() * FREESTAND_PEEK_TIME } });
		}

		m_freestandValid = !threats.empty();
		if (!m_freestandValid) {
			m_freestandPrevious = -1;
			return false;
		}

		const Vector eye = local->GetEyePosition();
		float yaws[FREESTAND_YAWS], exposure[FREESTAND_YAWS];
		for (int i = 0; i < FREESTAND_YAWS; ++i) {
			yaws[i] = Math::AngleNormalize(viewYaw + 180.f + i * (360.f / FREESTAND_YAWS));

			const float radians = DEG2RAD(yaws[i]);
			const Vector direction(std::cos(radians), std::sin(radians), 0.f);

			exposure[i] = 0.f;
			for (const float offset : FREESTAND_HEAD_OFFSETS)
				for (const Threat& threat : threats)
					for (const Vector& from : threat.eyes)
						exposure[i] = std::max(exposure[i], Autowall::DamageToPoint(threat.player, threat.weapon, from, eye + direction * offset));
		}

		const FreestandPick pick = PickFreestandYaws(exposure, yaws, FREESTAND_YAWS, Math::AngleNormalize(viewYaw + 180.f), m_freestandPrevious);
		m_freestandPrevious = pick.real;
		m_freestandReal = yaws[pick.real];
		m_freestandFake = yaws[pick.fake];
		return true;
	}

	bool C_AntiAimbot::IsEnabled(Encrypted_t<CUserCmd> cmd, Encrypted_t<CVariables::ANTIAIM_STATE> settings) {
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();
		if (!LocalPlayer || LocalPlayer->IsDead())
			return false;
		
		if (g_Vars.globals.IsRoundFreeze)
			return false;

		if (!(g_Vars.antiaim.bomb_activity && g_Vars.globals.BobmActivityIndex == LocalPlayer->EntIndex()) || !g_Vars.antiaim.bomb_activity)
			if ((cmd->buttons & IN_USE) && (LocalPlayer->m_bIsDefusing()))
				return false;

		if (LocalPlayer->m_MoveType() == MOVETYPE_NOCLIP)
			return false;

		// the nade helper aims and throws: the server must get its angles
		if (nade::Busy())
			return false;

		static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
		if (g_GameRules && *(bool*)(*(uintptr_t*)g_GameRules + 0x20) || (LocalPlayer->m_fFlags() & (1 << 6)))
			return false;

		C_WeaponCSBaseGun* Weapon = (C_WeaponCSBaseGun*)LocalPlayer->m_hActiveWeapon().Get();


		if (cmd->buttons & IN_USE)
			return false;

		if (!Weapon)
			return false;

		auto WeaponInfo = Weapon->GetCSWeaponData();
		if (!WeaponInfo.IsValid())
			return false;

		if (WeaponInfo->m_iWeaponType == WEAPONTYPE_GRENADE) {
			if (!Weapon->m_bPinPulled() || (cmd->buttons & (IN_ATTACK | IN_ATTACK2))) {
				float throwTime = Weapon->m_fThrowTime();
				if (throwTime > 0.f)
					return false;
			}
		}
		else {
			if ((WeaponInfo->m_iWeaponType == WEAPONTYPE_KNIFE && cmd->buttons & (IN_ATTACK | IN_ATTACK2)) || cmd->buttons & IN_ATTACK) {
				if (LocalPlayer->CanShoot())
					return false;
			}
		}

		if (LocalPlayer->m_MoveType() == MOVETYPE_LADDER)
			return false;

		return true;
	}

	Encrypted_t<AntiAimbot> AntiAimbot::Get() {
		static C_AntiAimbot instance;
		return &instance;
	}


	std::random_device random;
	std::mt19937 generator(random());

	void C_AntiAimbot::UpdateJitter() {

		const auto jitterSpeed = 1 + Interfaces::m_pClientState->m_nChokedCommands();
		static int lastTick = 0;
		static auto returnValue = 0.f;
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

		if (lastTick + jitterSpeed < LocalPlayer->m_nTickBase() || lastTick > LocalPlayer->m_nTickBase()) {
			lastTick = LocalPlayer->m_nTickBase();
			m_jitter_update = !m_jitter_update;
		}
	}


	// Deatomizer geometry, explained at DeatomizerYaw
	static constexpr float DEATOMIZER_REAL_OFFSET = 50.f; // real off straight back, toward one side
	static constexpr float DEATOMIZER_TWIST = 15.f;       // the real sways this far around it, staying behind us
	static constexpr float DEATOMIZER_TWIST_TIME = 0.7f;  // seconds per sway
	static constexpr float DEATOMIZER_LBY_OFFSET = 60.f;  // LBY off straight back on the other side: 95-125 from the real
	static constexpr float DEATOMIZER_GAP = 40.f;         // the fake never sits within this of the real or the LBY
	static constexpr float DEATOMIZER_SPIN = 45.f;        // the fake sweeps +- this ...
	static constexpr float DEATOMIZER_SPIN_TIME = 0.5f;   // ... once per this many seconds
	static constexpr float DEATOMIZER_JITTER = 35.f;      // plus a random kick of up to this

	void C_AntiAimbot::Main(bool* bSendPacket, bool* bFinalPacket, Encrypted_t<CUserCmd> cmd, bool ragebot) {
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

		if (!LocalPlayer || LocalPlayer->IsDead())
			return;

		auto animState = LocalPlayer->m_PlayerAnimState();
		if (!animState)
			return;

		if (!g_Vars.antiaim.enabled)
			return;

		Encrypted_t<CVariables::ANTIAIM_STATE> settings(ConditionSettings(LocalPlayer));

		C_WeaponCSBaseGun* Weapon = (C_WeaponCSBaseGun*)LocalPlayer->m_hActiveWeapon().Get();

		if (!Weapon)
			return;

		auto WeaponInfo = Weapon->GetCSWeaponData();
		if (!WeaponInfo.IsValid())
			return;

		if (!IsEnabled(cmd, settings))
			return;

		if (LocalPlayer->m_MoveType() == MOVETYPE_LADDER) {
			auto eye_pos = LocalPlayer->GetEyePosition();

			CTraceFilterWorldAndPropsOnly filter;
			CGameTrace tr;
			Ray_t ray;
			float angle = 0.0f;
			while (true) {
				float cosa, sina;
				DirectX::XMScalarSinCos(&cosa, &sina, angle);

				Vector pos;
				pos.x = (cosa * 32.0f) + eye_pos.x;
				pos.y = (sina * 32.0f) + eye_pos.y;
				pos.z = eye_pos.z;

				ray.Init(eye_pos, pos,
					Vector(-1.0f, -1.0f, -4.0f),
					Vector(1.0f, 1.0f, 4.0f));
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &tr);
				if (tr.fraction < 1.0f)
					break;

				angle += DirectX::XM_PIDIV2;
				if (angle >= DirectX::XM_2PI) {
					return;
				}
			}

			float v23 = atan2(tr.plane.normal.x, std::fabsf(tr.plane.normal.y));
			float v24 = RAD2DEG(v23) + 90.0f;
			cmd->viewangles.pitch = 89.0f;
			if (v24 <= 180.0f) {
				if (v24 < -180.0f) {
					v24 = v24 + 360.0f;
				}
				cmd->viewangles.yaw = v24;
			}
			else {
				cmd->viewangles.yaw = v24 - 360.0f;
			}

			if (cmd->buttons & IN_BACK) {
				cmd->buttons |= IN_FORWARD;
				cmd->buttons &= ~IN_BACK;
			}
			else  if (cmd->buttons & IN_FORWARD) {
				cmd->buttons |= IN_BACK;
				cmd->buttons &= ~IN_FORWARD;
			}

			return;
		}

		bool move = LocalPlayer->m_vecVelocity().Length2D() > 0.1f; //&& !g_Vars.globals.Fakewalking;

		// save view, depending if locked or not.
		if ((g_Vars.antiaim.freestand_lock && move) || !g_Vars.antiaim.freestand_lock)
			m_view = cmd->viewangles.y;

		UpdateJitter();
		cmd->viewangles.x = GetAntiAimX(settings, cmd->viewangles.x);
		float flYaw = GetAntiAimY(settings, cmd);

		// on its key only (held by default); manual anti-aim keys still win over it
		const bool deatomize = g_Vars.antiaim.annihilator && g_Vars.antiaim.annihilator_bind.enabled && g_Vars.globals.manual_aa == -1;
		if (deatomize)
			flYaw = DeatomizerYaw(LocalPlayer, m_view);

		// https://github.com/VSES/SourceEngine2007/blob/master/se2007/engine/cl_main.cpp#L1877-L1881
		if (!*bSendPacket || !*bFinalPacket) {
			cmd->viewangles.y = flYaw;
		}
		else {
			bool bSwitch = false;
			// make our fake 180 degrees away from our real, and let's add a jitter 
			// ranging from -90 to 90 to make shit even fuckier 
			std::uniform_int_distribution random(-90, 90);

			// Deatomizer's fake: facing the enemy, sweeping and kicked at random, never near the real or the LBY
			switch (deatomize ? -1 : settings->fake_yaw) {
			case -1: {
				const float now = Interfaces::m_pGlobalVars->curtime;
				const float spin = std::fmod(now, DEATOMIZER_SPIN_TIME) / DEATOMIZER_SPIN_TIME * 2.f * DEATOMIZER_SPIN - DEATOMIZER_SPIN;
				std::uniform_real_distribution<float> kick(-DEATOMIZER_JITTER, DEATOMIZER_JITTER);
				cmd->viewangles.y = SeparateYaw(m_view + spin + kick(generator), flYaw, m_deatomizerLby, DEATOMIZER_GAP);
				break;
			}

			case 1: // 180
				cmd->viewangles.y = Math::AngleNormalize(flYaw + 180);
				break;

			case 2:
				cmd->viewangles.y = Math::AngleNormalize(flYaw + 180 + random(generator));
				break;

			case 3: // freestand: the most exposed head yaw, away from the hidden real
				cmd->viewangles.y = g_Vars.antiaim.freestand && m_freestandValid ? m_freestandFake : Math::AngleNormalize(flYaw + 180);
				break;

			default:
				break;
			}
		}

		static bool bNegative = false;
		static int negative = false;
		auto bSwap = std::fabs(Interfaces::m_pGlobalVars->curtime - g_Vars.globals.m_flBodyPred) > 1.1 - (Interfaces::m_pGlobalVars->interval_per_tick * 5);
		if (!Interfaces::m_pClientState->m_nChokedCommands()
			&& Interfaces::m_pGlobalVars->curtime >= g_Vars.globals.m_flBodyPred
			&& (LocalPlayer->m_fFlags() & FL_ONGROUND) && !move) {
			// lby.
			switch (deatomize ? -1 : settings->yaw) {
			case -1: // deatomizer: the flick stays behind us, on the side away from the real
				cmd->viewangles.y = m_deatomizerLby;
				break;

			case 1: // twist
				cmd->viewangles.y += negative ? settings->break_delta : -settings->break_delta;
				negative = !negative;
				break;

			case 2: // static		
				cmd->viewangles.y += settings->break_delta;
				break;

			case 3: // break logic
				cmd->viewangles.y += 110.f;
				negative ? cmd->viewangles.y += 110.f : cmd->viewangles.y -= 130.f;
				negative = !negative;
				break;

			default:
				break;
			}
		}
		// distortion sways the real; the sent tick carries the fake untouched
		if (!deatomize && (!*bSendPacket || !*bFinalPacket))
			Distort(cmd);

		// the sent tick carries the fake: what enemies see, drawn by the ghost chams
		if (*bSendPacket && *bFinalPacket)
			g_Vars.globals.m_FakeAngles = cmd->viewangles;
	}

	void C_AntiAimbot::PrePrediction(bool* bSendPacket, Encrypted_t<CUserCmd> cmd) {
		if (!g_Vars.antiaim.enabled)
			return;

		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return;

		Encrypted_t<CVariables::ANTIAIM_STATE> settings(ConditionSettings(local));

		//g_Vars.globals.m_bInverted = g_Vars.antiaim.desync_flip_bind.enabled;

		if (!IsEnabled(cmd, settings)) {
			g_Vars.globals.RegularAngles = cmd->viewangles;
			return;
		}
	}

	CVariables::ANTIAIM_STATE* C_AntiAimbot::ConditionSettings(C_CSPlayer* local) {
		const bool air = !(local->m_fFlags() & FL_ONGROUND);
		const bool crouched = local->m_flDuckAmount() > 0.5f;
		const bool fakeWalking = g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled;
		const bool moving = local->m_vecVelocity().Length2D() > 0.1f;

		CVariables::ANTIAIM_STATE* state = air ? (crouched ? &g_Vars.antiaim_air_crouch : &g_Vars.antiaim_air)
			: fakeWalking ? &g_Vars.antiaim_fakewalk
			: crouched ? &g_Vars.antiaim_crouch
			: moving ? &g_Vars.antiaim_move
			: &g_Vars.antiaim_stand;
		// a condition with anything set (pitch, yaw, fake or body yaw) uses it; one left all Off falls back to
		// standing's unless its toggle asks for exactly that
		const bool configured = state->pitch != 0 || state->base_yaw != 0 || state->fake_yaw != 0 || state->yaw != 0;
		return state->override_stand || configured ? state : &g_Vars.antiaim_stand;
	}

	float C_AntiAimbot::GetAntiAimX(Encrypted_t<CVariables::ANTIAIM_STATE> settings, float viewPitch) {
		switch (settings->pitch) {
		case 1: // down
			return 89.f;
		case 2: // up 
			return -89.f;
		case 3: // zero
			return 0.f;
		default: // off: where we actually look
			return viewPitch;
		}
	}

	// Deatomizer keeps the real head hidden and never swings it toward the enemy. The real sits behind us:
	// freestanding's least exposed yaw when there is cover, else 50 off straight back, and sways +-15 so no
	// fixed offset from anything a resolver reads holds. The LBY flick goes 60 off straight back on the other
	// side, so even the flick tick keeps the head behind us, 95-125 from the real. The fake faces the enemy,
	// spins +-45 and jitters +-35, but is pushed 40 clear of both the real and the LBY. Fake-walking and in the
	// air the real goes to movement +-135. Without cover, damage, respawn and a 2.5-5 s timer flip the side.

	float C_AntiAimbot::DeatomizerYaw(C_CSPlayer* local, float view) {
		const float now = Interfaces::m_pGlobalVars->curtime;
		const int health = local->m_iHealth();
		if (health < m_deatomizerHealth || health > m_deatomizerHealth + 50 || now >= m_deatomizerNextFlip) {
			m_deatomizerSide = -m_deatomizerSide;
			m_deatomizerNextFlip = now + RandomFloat(2.5f, 5.f);
		}
		m_deatomizerHealth = health;

		const Vector velocity = local->m_vecVelocity();
		const bool fakeWalking = g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled;
		if ((fakeWalking || !(local->m_fFlags() & FL_ONGROUND)) && velocity.Length2D() > 5.f)
			return RAD2DEG(std::atan2(velocity.y, velocity.x)) + m_deatomizerSide * 135.f;

		const float back = view + 180.f;
		float yaw = back + m_deatomizerSide * DEATOMIZER_REAL_OFFSET;
		if (UpdateFreestand(local, view)) {
			yaw = m_freestandReal;
			m_deatomizerSide = Math::AngleNormalize(yaw - back) >= 0.f ? 1 : -1;
		}
		m_deatomizerLby = Math::AngleNormalize(back - m_deatomizerSide * DEATOMIZER_LBY_OFFSET);

		const float twist = std::sin(now * DirectX::XM_2PI / DEATOMIZER_TWIST_TIME) * DEATOMIZER_TWIST;
		return Math::AngleNormalize(yaw + twist);
	}

	float C_AntiAimbot::GetAntiAimY(Encrypted_t<CVariables::ANTIAIM_STATE> settings, Encrypted_t<CUserCmd> cmd) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return FLT_MAX;

		float flViewAnlge = cmd->viewangles.y;
		float flRetValue = flViewAnlge + 180.f;
		bool bUsingManualAA = g_Vars.globals.manual_aa != -1;

		if (!g_Vars.globals.m_bGround) { // 180z
			//	flRetValue = (flViewAnlge - 180.f / 2.f);
			flRetValue -= 90;
			flRetValue += std::fmod(Interfaces::m_pGlobalVars->curtime * (6.f * 20.f), 180.f);
			return flRetValue;
		}

		// lets do our real yaw.'
		switch (settings->base_yaw) {
		case 1: // backwards.
			flRetValue = flViewAnlge + 180.f;
			break;
		case 2: // 180z
			flRetValue = (flViewAnlge - 180.f / 2.f);
			flRetValue += std::fmod(Interfaces::m_pGlobalVars->curtime * (3.5 * 20.f), 180.f);
			break;
		case 3:
			flRetValue = flViewAnlge + 180.f;
			if (settings->jitter_mode == 0)
				flRetValue += RandomFloat(-settings->jitter_amount / 2, settings->jitter_amount / 2);
			else
				flRetValue += m_jitter_update ? -settings->jitter_amount / 2 : settings->jitter_amount / 2;
			break;
		default:
			break;
		}

		// freestanding hides the head behind cover, so the yaw addition must not move it back out
		if (g_Vars.antiaim.freestand && UpdateFreestand(local, flViewAnlge)) {
			flRetValue = m_freestandReal;
			if (settings->base_yaw == 3) {
				const float half = std::min(std::fabs(settings->jitter_amount / 2.f), FREESTAND_JITTER_LIMIT);
				if (settings->jitter_mode == 0)
					flRetValue += RandomFloat(-half, half);
				else
					flRetValue += m_jitter_update ? -half : half;
			}
		}
		else if (settings->base_yaw > 0)
			flRetValue += settings->yaw_addition;

		if (bUsingManualAA) {
			switch (g_Vars.globals.manual_aa) {
			case 0:
				flRetValue = flViewAnlge + 90.f;
				break;
			case 1:
				flRetValue = flViewAnlge + 180.f;
				break;
			case 2:
				flRetValue = flViewAnlge - 90.f;
				break;
			}
		}


		return flRetValue;
	}

	void C_AntiAimbot::Distort(Encrypted_t<CUserCmd> cmd) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return;

		if (!g_Vars.antiaim.distort)
			return;

		bool bDoDistort = true;

		if (g_Vars.antiaim.distort_disable_fakewalk && g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled)
			bDoDistort = false;

		if (g_Vars.antiaim.distort_disable_air && !(local->m_fFlags() & FL_ONGROUND))
			bDoDistort = false;

		static float flLastMoveTime = FLT_MAX;
		static float flLastMoveYaw = FLT_MAX;
		static bool bGenerate = true;
		static float flGenerated = 0.f;

		if (local->m_vecVelocity().Length() > 0.1f && g_Vars.globals.m_bGround) {
			flLastMoveTime = Interfaces::m_pGlobalVars->realtime;
			flLastMoveYaw = local->m_flLowerBodyYawTarget();

			if (g_Vars.antiaim.distort_disable_run)
				bDoDistort = false;
		}

		if (g_Vars.globals.manual_aa != -1 && !g_Vars.antiaim.distort_manual_aa)
			bDoDistort = false;

		if (flLastMoveTime == FLT_MAX)
			return;

		if (flLastMoveYaw == FLT_MAX)
			return;

		if (!bDoDistort) {
			bGenerate = true;
		}

		if (!g_Vars.antiaim.distort_spin) {
			if (bDoDistort) {

				if (true) {
					// speed 1 sways once every 2 s, 10 five times a second
					float flDistortion = std::sin(Interfaces::m_pGlobalVars->realtime * g_Vars.antiaim.distort_speed * DirectX::XM_PI);

					cmd->viewangles.y += g_Vars.antiaim.distort_range * flDistortion;
					return;
				}

				if (bGenerate) {
					float flNormalised = std::remainderf(g_Vars.antiaim.distort_range, 180.f);

					flGenerated = RandomFloat(-flNormalised, flNormalised);
					bGenerate = false;
				}

				float flDelta = fabs(flLastMoveYaw - local->m_flLowerBodyYawTarget());
				cmd->viewangles.y += flDelta + flGenerated;
			}
		}
		else {
			bool bUsingManualAA = g_Vars.globals.manual_aa != -1;
			if (bUsingManualAA && g_Vars.antiaim.distort_manual_aa)
				return;

			if (bDoDistort) {
				if (true)
					cmd->viewangles.y += std::fmod(Interfaces::m_pGlobalVars->realtime * (g_Vars.antiaim.distort_speed * 2) * 100, 360.f);
			}
		}
	}

}