#include "AntiAimMath.hpp"
#include "../Visuals/EventLogger.hpp"
#include "AntiAim.hpp"
#include "../../SDK/CVariables.hpp"
#include "../Miscellaneous/Movement.hpp"
#include "../../source.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "LagCompensation.hpp"
#include "TickbaseShift.hpp"
#include "FakeLag.hpp"
#include <algorithm>
#include <cstring>
#include "Autowall.h"
#include "../Game/SimulationContext.hpp"
#include "../../SDK/displacement.hpp"
#include "../../Renderer/Render.hpp"
#include "../Visuals/ESP.hpp"
#include <random>
#include <cstdarg>
#include "../Visuals/NadeHelper.hpp"
#include "../../Utils/LogSystem.hpp"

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


		// scores head positions around us against every enemy and stores the picks; false when
		// there is no threat to hide from
		bool UpdateFreestand(C_CSPlayer* local, float viewYaw);

		virtual bool IsEnabled(Encrypted_t<CUserCmd> cmd, Encrypted_t<CVariables::ANTIAIM_STATE> settings);

		// the settings for what we're doing now; a condition without its own settings uses Global's (the standing set)
		CVariables::ANTIAIM_STATE* ConditionSettings(C_CSPlayer* local);
		void SyncLbyTimer(int command);
		void TakeSnapshot(C_CSPlayer* local, Encrypted_t<CUserCmd> cmd, bool sent);
		bool SnapshotForShot(C_CSPlayer* shooter, float heardAt, AntiAimSnapshot& out) override;
		void Record(C_CSPlayer* local, Encrypted_t<CUserCmd> cmd, bool sent, bool realOnEveryTick);

		void OnEnemyBullet(C_CSPlayer* shooter, const Vector& impact) override;
		void OnHitTaken(int attacker, bool head) override;
		void OnRoundStart() override;
		void OnNewMap() override { std::fill(std::begin(m_pitch), std::end(m_pitch), PitchMemory{}); }
		float TargetYaw(C_CSPlayer* local, float fallback);

		// hide in last miss, per enemy: an impact near our head waits as pending until no damage from them follows
		enum { MISS_ELSEWHERE, MISS_REAL, MISS_FAKE, MISS_LBY };
		struct PendingMiss { bool active = false; float time = 0.f; float passedBy = FLT_MAX; Vector from{}, impact{}; };
		// anti-brute, per enemy: the sides (HeadSide) they shot at lately, misses and hits alike, and the side our head
		// takes against them (PickHeadSide), until `until`
		struct MissMemory {
			float until = 0.f; int kind = MISS_ELSEWHERE; int count = 0;
			static constexpr int SIDES = 6;
			float sides[SIDES] = {}; int sideCount = 0, sideNext = 0;
			float pickedSide = 0.f;
			void Add(float side) {
				sides[sideNext] = std::clamp(side, -12.f, 12.f);
				sideNext = (sideNext + 1) % SIDES;
				sideCount = (std::min)(sideCount + 1, SIDES);
			}
		};
		void ConfirmMisses(C_CSPlayer* local);
		void ConfirmMiss(C_CSPlayer* local, int index);
		const MissMemory* ActiveMiss(C_CSPlayer* local, int* index) const;
		void PickAgainst(MissMemory& memory, float now);
		PendingMiss m_pending[65];
		MissMemory  m_miss[65];
		int   m_lastMiss = 0;
		PitchMemory m_pitch[65]; // Auto pitch, kept over rounds until someone else takes the slot or the map changes
		int   m_target = 0;      // the enemy TargetYaw last turned us against (0: none)
		void  LearnPitch(int index, const AntiAimSnapshot& snap, bool hit);
		float m_hurtAt[65] = {};   // when each enemy last hit us (realtime, like every time the miss tracking keeps)
		int   m_flickSide = 1;                                       // which side the next LBY flick goes
		float m_flickDelta = 60.f;                                   // the next flick's delta when it is random
		int   m_airSide = 1;                                         // which side of straight back the air real sits 
		bool  m_wasOnGround = true;

		static constexpr int SNAPSHOTS = 128;
		AntiAimSnapshot m_snapshots[SNAPSHOTS];
		float m_lastReal = 0.f, m_lastFake = 0.f, m_lastFlick = -1.f, m_stillSince = -1.f;
		float m_nextLbyUpdate = 0.f; // our copy of the server's LBY update timer
		float m_feetYaw = 0.f, m_feetTime = 0.f; // our copy of the server's standing feet, and when it last updated them
		float m_serverLbySeen = 0.f, m_serverLbyChangedAt = -1.f, m_bodyChangedAt = -1.f; // for the re-sync from the server's LBY
		bool  m_flickPending = false; float m_flickOffset = 0.f, m_flickStart = -1.f; // a flick sent, not yet shown by the server
		int   m_flickPackets = 0; // packets that started with it (the flick and its one repeat)
		int   m_flickCommand = 0; // its command, to find when the packet carrying it left (g_sentPackets)
		struct FirstCommand { int command = 0; float time = 0.f; bool moving = false, lastPoseOnGround = false; };
		FirstCommand m_firstCommands[64]; int m_firstCommandNext = 0; // each packet's first command, its tickbase time, and whether the server moves the LBY with it (LbyFollowsEyes)
		int m_ackBefore = 0; // the last command the server had run, as of the snapshot before this one
		float m_packetReal = FLT_MAX; // the real on this packet's first command (after distortion), for the fake's line check
		SpotDraw m_spot = { FLT_MAX, SPOT_NONE }; // misdirection's draw for this packet (FLT_MAX: none)
		float m_takeoffYaw = FLT_MAX; // the takeoff yaw this packet started with, kept for its choked commands (FLT_MAX: none)
		const char* m_liveSpot = "none"; // where the server has the head this packet, for the logs
		bool  m_preFlicked = false; // the last packet was a pre-flick
		float m_roundTripAverage = 0.f; bool m_pingSpike = false; // the ping guard on the flick
		bool  m_antiBrute = false; float m_antiBruteShooterYaw = 0.f, m_antiBruteSide = 0.f; // this tick's pick, for the fake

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
		float  m_freestandYaws[12] = {}; // every yaw freestanding scored, and whether it counts as safe
		bool   m_freestandSafe[12] = {};
		int    m_freestandTick = 0;       // tickcount of that scoring: older than a few scans means not current
		float  m_lastSeen[65] = {};       // when each enemy was last not dormant, for dormant threats
		bool   FreestandFresh() const;
		bool   SafeYaw(float yaw) const;
		float  LbyGuard(float yaw, float breakDelta) const;
		bool   m_freestandValid = false;
		int    m_freestandPrevious = -1;
		int    m_freestandNextTick = 0;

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
		constexpr float FREESTAND_TIE = 10.f;           // damage within which two yaws count as equally safe

		float AngleDistance(float a, float b) {
			return std::fabs(std::remainder(a - b, 360.f));
		}
	}

	bool C_AntiAimbot::UpdateFreestand(C_CSPlayer* local, float viewYaw) {
		if (Interfaces::m_pGlobalVars->tickcount < m_freestandNextTick)
			return m_freestandValid;
		m_freestandNextTick = Interfaces::m_pGlobalVars->tickcount + FREESTAND_INTERVAL_TICKS;

		struct Threat { C_CSPlayer* player; C_WeaponCSBaseGun* weapon; Vector eyes[2]; int eyeCount; };
		std::vector<Threat> threats;
		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player->IsDead() || player->IsTeammate(local))
				continue;

			// dormant ones count too, from where we last knew them: they still know where we are. Their weapon may
			// not be networked while dormant, so ours stands in for its damage and penetration
			const bool dormant = player->IsDormant();
			const float now = Interfaces::m_pGlobalVars->curtime;
			if (!dormant)
				m_lastSeen[i] = now;
			// dormant: only ones seen in the last 10 s (one that died out of view keeps reading alive, and last
			// round's positions are never zero), and only with a gun of ours to stand in for theirs
			else if (m_lastSeen[i] <= 0.f || now - m_lastSeen[i] > 10.f || now < m_lastSeen[i])
				continue;
			auto weapon = (C_WeaponCSBaseGun*)player->m_hActiveWeapon().Get();
			if (!weapon || !weapon->GetCSWeaponData().IsValid())
				weapon = dormant ? (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get() : nullptr;
			if (!weapon || !weapon->GetCSWeaponData().IsValid())
				continue;
			if (dormant && (weapon->GetCSWeaponData()->m_iWeaponType == WEAPONTYPE_KNIFE
				|| weapon->GetCSWeaponData()->m_iWeaponType == WEAPONTYPE_GRENADE || weapon->GetCSWeaponData()->m_iWeaponType == WEAPONTYPE_C4))
				continue;

			const Vector eye = dormant ? player->m_vecOrigin() + player->m_vecViewOffset() : player->GetEyePosition();
			const Vector peek = dormant ? eye : eye + player->m_vecVelocity() * FREESTAND_PEEK_TIME;
			threats.push_back({ player, weapon, { eye, peek }, dormant ? 1 : 2 });
		}

		m_freestandValid = !threats.empty();
		if (!m_freestandValid) {
			m_freestandPrevious = -1;
			return false;
		}

		// scored from where we will be halfway to the next scan: running at 250 u/s we cover 16 units between
		// scans, and a head scored from the scan-time spot stood out past the cover's edge for the ticks after it
		Vector eye = local->GetEyePosition();
		{
			Vector step = local->m_vecVelocity() * (Interfaces::m_pGlobalVars->interval_per_tick * FREESTAND_INTERVAL_TICKS * 0.5f);
			step.z = 0.f;
			CTraceFilterWorldAndPropsOnly filter;
			CGameTrace walk;
			Autowall::TraceLine(eye, eye + step, MASK_SHOT_HULL, &filter, &walk);
			if (walk.fraction >= 1.f) // into a wall: stay with where we are
				eye += step;
		}
		float yaws[FREESTAND_YAWS], exposure[FREESTAND_YAWS];
		Vector directions[FREESTAND_YAWS];
		bool covered = true;
		for (int i = 0; i < FREESTAND_YAWS; ++i) {
			yaws[i] = Math::AngleNormalize(viewYaw + 180.f + i * (360.f / FREESTAND_YAWS));

			const float radians = DEG2RAD(yaws[i]);
			directions[i] = Vector(std::cos(radians), std::sin(radians), 0.f);

			exposure[i] = 0.f;
			for (const float offset : FREESTAND_HEAD_OFFSETS)
				for (const Threat& threat : threats)
					for (int e = 0; e < threat.eyeCount; ++e)
						exposure[i] = std::max(exposure[i], Autowall::DamageToPoint(threat.player, threat.weapon, threat.eyes[e], eye + directions[i] * offset));
			covered = covered && exposure[i] <= 0.f;
		}

		// Nobody can hit any head position from where they stand, or from where their speed puts them in 0.2 s:
		// against a still enemy behind a wall every yaw scored 0 and the head went to the nearest wall, whichever
		// side they would come out. So the nearest enemies are stepped sideways, as far as they can walk, until
		// some head position opens, and the yaws are scored from there: the head hides from the first peek.
		// (idea: Fatality 2018's freestanding, philip015)
		if (covered) {
			constexpr float PEEK_STEPS[] = { 48.f, 112.f, 176.f }; // nearest first: the first that opens is the peek that comes first
			constexpr size_t PEEKERS = 2;                          // each step costs 24 damage traces per enemy
			std::sort(threats.begin(), threats.end(), [&](const Threat& a, const Threat& b) {
				return (a.eyes[0] - eye).LengthSquared() < (b.eyes[0] - eye).LengthSquared();
			});
			const float outer = FREESTAND_HEAD_OFFSETS[std::size(FREESTAND_HEAD_OFFSETS) - 1];
			bool opened = false;
			for (const float step : PEEK_STEPS) {
				for (size_t t = 0; t < std::min(PEEKERS, threats.size()); ++t) {
					const Threat& threat = threats[t];
					Vector toUs = eye - threat.eyes[0];
					toUs.z = 0.f;
					const float distance = toUs.Length();
					if (distance < 1.f)
						continue;
					const Vector side(-toUs.y / distance, toUs.x / distance, 0.f);
					for (const float sign : { 1.f, -1.f }) {
						CTraceFilterWorldAndPropsOnly filter;
						CGameTrace walk;
						Autowall::TraceLine(threat.eyes[0], threat.eyes[0] + side * (sign * step), MASK_SHOT_HULL, &filter, &walk);
						if (walk.fraction * step < 24.f)
							continue; // a wall right beside them: no stepping out that way
						const Vector peek = threat.eyes[0] + side * (sign * (walk.fraction * step - 8.f)); // eye a little off the wall
						for (int i = 0; i < FREESTAND_YAWS; ++i) {
							const float damage = Autowall::DamageToPoint(threat.player, threat.weapon, peek, eye + directions[i] * outer);
							exposure[i] = std::max(exposure[i], damage);
							opened = opened || damage > 0.f;
						}
					}
				}
				if (opened)
					break;
			}
		}

		// what distortion, jitter and the LBY guard may use: covered from enemies, wall or no wall beside it
		static_assert(FREESTAND_YAWS == 12, "m_freestandYaws and m_freestandSafe hold 12");
		FreestandSafeYaws(exposure, FREESTAND_YAWS, FREESTAND_TIE, m_freestandSafe);

		float preference[FREESTAND_YAWS];
		for (int i = 0; i < FREESTAND_YAWS; ++i) {
			const Vector& direction = directions[i];
			preference[i] = exposure[i];
			// a wall right beside the head is cover too, but only where no enemy reaches the head anyway: with
			// nobody able to hit any yaw, the head goes into the wall. With enemies in the open seeing every yaw,
			// the wall must not pull the head sideways (logs: sideways head, all enemies visible)
			if (exposure[i] <= 0.f) {
				CTraceFilterWorldAndPropsOnly filter;
				CGameTrace trace;
				Autowall::TraceLine(eye, eye + direction * 48.f, MASK_SHOT_HULL, &filter, &trace);
				preference[i] -= (1.f - trace.fraction) * (FREESTAND_TIE + 3.f);
			}
		}

		const FreestandPick pick = PickFreestandYaws(exposure, preference, yaws, FREESTAND_YAWS, Math::AngleNormalize(viewYaw + 180.f), m_freestandPrevious, FREESTAND_TIE);
		m_freestandPrevious = pick.real;
		m_freestandReal = yaws[pick.real];
		m_freestandTick = Interfaces::m_pGlobalVars->tickcount;
		std::copy(yaws, yaws + FREESTAND_YAWS, m_freestandYaws);
		m_freestandFake = yaws[pick.fake];
		return true;
	}

	// the freestand scoring is from the last couple of scans (in air or after a respawn it isn't run)
	bool C_AntiAimbot::FreestandFresh() const {
		const int age = Interfaces::m_pGlobalVars->tickcount - m_freestandTick;
		return age >= 0 && age <= FREESTAND_INTERVAL_TICKS * 2;
	}

	// whether a head at `yaw` is covered by the last scoring (true when there is no current scoring)
	bool C_AntiAimbot::SafeYaw(float yaw) const {
		if (!g_Vars.antiaim.freestand || !m_freestandValid || !FreestandFresh())
			return true;
		return FreestandYawSafe(m_freestandYaws, m_freestandSafe, FREESTAND_YAWS, yaw);
	}

	// standing, the real stays at least 35 from the LBY the server last sent: freestand switching sides, jitter or
	// hide-in-miss can carry it back onto the LBY between flicks, and an enemy resolving our LBY then has our head.
	// Pushed just past 35 on its own side, or the other if that one is out of cover; left alone when both are, and
	// when the body yaw delta is itself under 35 (pushing then drifts the real at every flick)
	float C_AntiAimbot::LbyGuard(float yaw, float breakDelta) const {
		if (std::fabs(breakDelta) < 35.f)
			return yaw;
		const float lby = g_Vars.globals.m_flServerLby;
		const float gap = Math::AngleNormalize(yaw - lby);
		if (std::fabs(gap) >= 35.f)
			return yaw;
		const float sameSide = Math::AngleNormalize(lby + (gap >= 0.f ? 35.f : -35.f));
		const float otherSide = Math::AngleNormalize(lby + (gap >= 0.f ? -35.f : 35.f));
		return SafeYaw(sameSide) ? sameSide : SafeYaw(otherSide) ? otherSide : yaw;
	}

	bool C_AntiAimbot::IsEnabled(Encrypted_t<CUserCmd> cmd, Encrypted_t<CVariables::ANTIAIM_STATE> settings) {
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();
		if (!LocalPlayer || LocalPlayer->IsDead())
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
		if (g_GameRules && Engine::GameRulesBool(0x20) || (LocalPlayer->m_fFlags() & (1 << 6)))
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
				// after a tick shift shot the server's gun can be ready before ours says so (its clock jumped by the
				// shift; logs: 16 ticks off what we pinned): with attack held, that second bullet went out along the
				// anti-aim, pitch down into the ground under us. Held attack in that window keeps the view's angles
				// (only a gun that can fire again inside the shift: a scout or AWP held after its teleport stays anti-aimed)
				if (cmd->command_number > g_DoubleTap.traceShotCommand && cmd->command_number <= g_DoubleTap.traceUntilCommand
					&& Weapon->m_flNextPrimaryAttack() <= TICKS_TO_TIME(LocalPlayer->m_nTickBase() + DoubleTap_t::ChargeLimit()))
					return false;
			}
		}

		// off on ladders again: its ladder branch mirrors A/D on ladders facing -y and takes look-to-climb away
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


	// whose settings and base angles: a takeoff's first pose still counts as ground (it can write the LBY, so it needs the ground
	// card's breaker), but a landing is ground at once: the last pose alone kept the air card for the whole first packet down
	static bool InAir(C_CSPlayer* local) {
		return !g_Vars.globals.m_bGround && !(local->m_fFlags() & FL_ONGROUND);
	}

	static constexpr float AIR_REAL_OFFSET = 45.f;        // real off straight back, toward one side, in the air
	// one [lby] debug line, angles already relative to the real
	static void LogLby(const char* format, ...) {
		if (!g_Vars.misc.resolver_debug || !g_Vars.misc.debug_antiaim)
			return;
		char line[256];
		va_list args;
		va_start(args, format);
		const int written = vsnprintf(line, sizeof(line), format, args);
		va_end(args);
		// the round trip right now: the flick's timing depends on it
		const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
		if (channel && written > 0 && written < static_cast<int>(sizeof(line)))
			snprintf(line + written, sizeof(line) - written, " | ping %.0f ms",
				(channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING)) * 1000.f);
		PrintDebugLine(line, Color(150, 200, 255));
		ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
	}

	static constexpr float PREFLICK_PAST = 170.f;         // pre-flick: the tick before turns this far past the flick

	// Times the LBY changes the server shows. Runs on every command, before Main's early returns: a change that showed
	// while we moved, were in the air or held E was thrown away or timed on release, and the 1.1 s timer went wrong
	void C_AntiAimbot::SyncLbyTimer(int command) {
		const float serverLby = g_Vars.globals.m_flServerLby;
		if (YawDistance(serverLby, m_serverLbySeen) <= 0.5f)
			return;
		const float now = Interfaces::m_pGlobalVars->curtime;
		const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
		const float roundTrip = channel ? channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING) : 0.f;
		const float settle = roundTrip + 4.f * Interfaces::m_pGlobalVars->interval_per_tick;
		const int ack = Interfaces::m_pClientState->m_nLastCommandAck();
		m_serverLbySeen = serverLby;
		m_serverLbyChangedAt = now;
		// the first packet it ran since; with more than one in the window (snapshots bunched, packets lost) the
		// earliest one at or after the time it was due, which our timer is within a tick or two of
		int earliest = INT_MAX, earliestDue = INT_MAX, lastMoving = INT_MIN;
		float updateTime = -1.f, dueTime = -1.f;
		bool updateMoving = false, dueMoving = false;
		const float dueFrom = m_nextLbyUpdate - 2.f * Interfaces::m_pGlobalVars->interval_per_tick;
		for (const FirstCommand& first : m_firstCommands) {
			if (first.moving && first.command <= command) // (not one from before a reconnect)
				lastMoving = (std::max)(lastMoving, first.command);
			if (first.command <= m_ackBefore || first.command > ack)
				continue;
			if (first.command < earliest)
				earliest = first.command, updateTime = first.time, updateMoving = first.moving;
			// (not one after a pose in the air, where the server can't write the LBY: it hid the takeoff that did)
			if (first.lastPoseOnGround && first.time >= dueFrom && first.command < earliestDue)
				earliestDue = first.command, dueTime = first.time, dueMoving = first.moving;
		}
		if (dueTime >= 0.f)
			updateTime = dueTime, updateMoving = dueMoving, earliest = earliestDue;
		// a window wider than a round trip and a packet (anti-aim was off: freeze time, holding E) holds stale
		// records: the time is guessed, not the oldest first command in the ring (audit)
		if (ack - m_ackBefore > static_cast<int>(settle / Interfaces::m_pGlobalVars->interval_per_tick) + 16)
			updateTime = -1.f, updateMoving = false, earliest = ack;
		// our last moving packet, often shown only once we stopped: the server re-arms 0.22 s on those, not 1.1, and our
		// timer did so when we sent it. Re-armed 1.1 s here, the server came due first and set the LBY onto the real.
		// The same for a flick shown after we already sent a newer moving packet: that one's 0.22 s counts
		if (!updateMoving && lastMoving <= earliest) {
			// ours if it's where we flicked, also when fake walk's moving ticks stopped the wait for it (logs: "server set
			// -161, not our flick (ours -161)")
			const bool ours = YawDistance(serverLby, g_Vars.globals.m_flBody) < 25.f && (m_flickPending || now - m_flickStart < settle + 0.5f);
			const float serverRel = std::remainder(serverLby - m_lastReal, 360.f);
			if (ours)
				LogLby("[lby] flick landed at %+.0f from the real%s", serverRel, updateTime >= 0.f ? "" : " (time guessed)");
			else
				LogLby("[lby] server set the LBY to %+.0f from the real, not our flick (ours %+.0f)%s", serverRel,
					std::remainder(g_Vars.globals.m_flBody - m_lastReal, 360.f), updateTime >= 0.f ? "" : " (time guessed)");
			m_nextLbyUpdate = updateTime >= 0.f ? updateTime + 1.1f : now - roundTrip + 1.1f - 2.f * Interfaces::m_pGlobalVars->interval_per_tick;
			g_Vars.globals.m_flBody = serverLby;
			m_bodyChangedAt = now;
			m_flickPending = false;
		}
		// the next window starts here: frozen while the LBY changed in every snapshot (running, nothing choked), it grew
		// too wide and the last moving packet's change was taken for a standing one
		m_ackBefore = ack;
	}

	void C_AntiAimbot::Main(bool* bSendPacket, bool* bFinalPacket, Encrypted_t<CUserCmd> cmd, bool ragebot) {
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

		if (!LocalPlayer || LocalPlayer->IsDead())
			return;

		// the LBY re-sync's records, kept on every command before the returns below (a shot's command, a ladder): a
		// shot that started a packet the server updated the LBY on was missing, and its timer came out a packet late.
		// The ack moves on only while the LBY is unchanged, so the window it opens holds the packet that changed it
		if (Interfaces::m_pClientState->m_nChokedCommands() == 0) {
			const float commandTime = Interfaces::m_pGlobalVars->curtime;
			const bool moving = LbyFollowsEyes(g_Vars.globals.m_bGround, LocalPlayer->m_vecVelocity().Length2D());
			m_firstCommands[m_firstCommandNext++ % 64] = { cmd->command_number, commandTime, moving, g_Vars.globals.m_bGround != 0.f };
			// moving (a jump's first pose too, a landing's not), the server puts the LBY and feet on this command's yaw and
			// re-arms 0.22 s, also when the anti-aim stands aside below (E held, a shot). Where it does run, it overwrites the yaw
			if (moving) {
				m_nextLbyUpdate = commandTime + 0.22f;
				g_Vars.globals.m_flBody = m_feetYaw = Math::AngleNormalize(cmd->viewangles.y);
				m_feetTime = m_bodyChangedAt = commandTime;
				m_flickPending = false; // this packet's 0.22 s counts, not the flick's 1.1
			}
			// the packet's real as it stands, for the fake checks on its sent command; overwritten below once the anti-aim
			// sets it. A packet the anti-aim stands aside for (shooting, E, a ladder) left the last packet's here (audit)
			m_packetReal = Math::AngleNormalize(cmd->viewangles.y);
			m_liveSpot = "none";
			m_takeoffYaw = FLT_MAX;
		}
		if (YawDistance(g_Vars.globals.m_flServerLby, m_serverLbySeen) <= 0.5f)
			m_ackBefore = Interfaces::m_pClientState->m_nLastCommandAck();
		SyncLbyTimer(cmd->command_number);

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

		if (!IsEnabled(cmd, settings)) {
			// the server's feet go on without us (moving ones were set above): left behind, the first flick after E or
			// freeze time was measured from the wrong feet and could land on the real
			const bool ground = g_Vars.globals.m_bGround; // the last pose's, as the server tests it
			if (Interfaces::m_pClientState->m_nChokedCommands() == 0 && !LbyFollowsEyes(ground, LocalPlayer->m_vecVelocity().Length2D())) {
				const float time = Interfaces::m_pGlobalVars->curtime;
				m_feetYaw = StandingFeet(m_feetYaw, Math::AngleNormalize(cmd->viewangles.y), g_Vars.globals.m_flBody,
					ground ? std::clamp(time - m_feetTime, 0.f, 0.25f) : 0.f);
				m_feetTime = time;
			}
			TakeSnapshot(LocalPlayer, cmd, *bSendPacket && *bFinalPacket);
			return;
		}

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
		// every resolver guess is measured from the shooter, so measure ours from them too
		if (g_Vars.antiaim.at_targets)
			m_view = TargetYaw(LocalPlayer, m_view);
		else if (settings->pitch == 5)
			TargetYaw(LocalPlayer, m_view); // for m_target

		UpdateJitter();
		cmd->viewangles.x = GetAntiAimX(settings, cmd->viewangles.x);
		float flYaw = GetAntiAimY(settings, cmd);

		// the flick the LBY guard keeps the real clear of: break logic's 40 doesn't come from the Delta slider, which
		// defaults to 0 and switched the guard off (logs: headshot with LBY 1 from the real)
		// no breaker (LBY breaker 0): no guard either. Random breaker delta used to switch it on anyway, and a real kept 35
		// from the LBY while standing still made the server set the LBY onto it every 1.1 s (audit)
		const float guardDelta = settings->yaw == 0 ? 0.f : g_Vars.antiaim.random_break_delta ? m_flickDelta : static_cast<float>(settings->break_delta);
		// the LBY is only kept clear of the real while a breaker moves it: otherwise clearing it is what moves it onto the real
		const bool keepLbyClear = std::fabs(guardDelta) >= 35.f;

		// the last pose's ground flag, the one the server tests on the next first command (LbyFollowsEyes), not this command's
		const bool onGround = g_Vars.globals.m_bGround;
		const bool fakeWalking = g_Vars.globals.Fakewalking; // the bind's or Fake-walk when seen
		const float now = Interfaces::m_pGlobalVars->curtime;

		// last-move decoy: LBY follows our yaw on every moving tick, so the yaw we stop with is the "last move"
		// resolvers shoot first. Coasting to a stop with no keys held, the real turns 90 away (Haskihook FakeMove)
		// With freestanding hiding the head the turn only goes to a covered side, or not at all: every gap between
		// key presses is a few such ticks, and the blind +90 swung the head out of cover on each of them
		if (g_Vars.antiaim.last_move_decoy && onGround && move && !fakeWalking
			// the keys, not the moves: Fast stop's braking writes those. (Auto peek walks back with no key held.) Not on a
			// jump's own command: the 90 stayed in the LBY for the whole jump
			&& g_Vars.globals.manual_aa == -1 && !g_Vars.globals.WasShootingInPeek
			&& (LocalPlayer->m_fFlags() & FL_ONGROUND)
			&& !(cmd->buttons & (IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT))) {
			if (SafeYaw(flYaw + 90.f))
				flYaw += 90.f;
			else if (SafeYaw(flYaw - 90.f))
				flYaw -= 90.f;
		}

		// hide in last miss: after an enemy misses, the real takes the reaction to how they missed (ConfirmMisses).
		// On the ground at any speed; standing, never within 35 of our LBY, or the head would hide exactly where the
		// LBY points (logs: real -1 from LBY, headshot)
		ConfirmMisses(LocalPlayer);
		m_antiBrute = false;
		if (onGround && g_Vars.globals.manual_aa == -1) {
			// anti-brute: against the enemy who shot at us, the head goes to the side furthest from where their shots
			// went (PickHeadSide). Not out of freestanding's cover: a head behind a wall is safer still
			int shooterIndex = 0;
			const MissMemory* memory = ActiveMiss(LocalPlayer, &shooterIndex);
			C_CSPlayer* shooter = memory ? C_CSPlayer::GetPlayerByIndex(shooterIndex) : nullptr;
			if (shooter) {
				const Vector to = shooter->m_vecOrigin() - LocalPlayer->m_vecOrigin();
				const float shooterYaw = RAD2DEG(std::atan2(to.y, to.x));
				// a small sway standing, so the head never sits on one exact yaw
				const float sway = move ? 0.f : std::sin(now * DirectX::XM_2PI / 0.8f) * 0.4f;
				float toward, away;
				YawsForSide(memory->pickedSide + sway, shooterYaw, toward, away);
				// whichever has freestanding's cover and, standing, sits 35+ from our LBY; the nearer to now first
				const auto usable = [&](float yaw) {
					// (35 from the LBY only while a breaker moves it: without one, keeping clear is what puts it on the real)
					return SafeYaw(yaw) && (move || !keepLbyClear || AngleDistance(yaw, g_Vars.globals.m_flServerLby) >= 35.f);
				};
				const bool towardFirst = AngleDistance(toward, flYaw) <= AngleDistance(away, flYaw);
				const float first = towardFirst ? toward : away, second = towardFirst ? away : toward;
				if (usable(first) || usable(second)) {
					flYaw = usable(first) ? first : second;
					m_antiBrute = true;
					m_antiBruteShooterYaw = shooterYaw;
					m_antiBruteSide = memory->pickedSide;
				}
			}
		}

		// never sideways to the nearest enemy, whatever chose the yaw (freestanding, the decoy, anti-brute); a manual
		// direction is the player's own choice and stays
		const float enemyYaw = TargetYaw(LocalPlayer, FLT_MAX);
		const bool haveEnemy = g_Vars.antiaim.never_sideways && enemyYaw != FLT_MAX && g_Vars.globals.manual_aa == -1;
		if (haveEnemy)
			flYaw = NotSideways(flYaw, enemyYaw);
		// the LBY guard after it can push the real back sideways (45 from them, LBY at 40: out to 75). Then the nearest
		// edge of facing them or away that is still 35+ from the LBY
		const auto guard = [&](float yaw) {
			const float guarded = LbyGuard(yaw, guardDelta);
			if (!haveEnemy || NotSideways(guarded, enemyYaw) == guarded)
				return guarded;
			float best = guarded, nearest = FLT_MAX;
			for (const float edge : { SIDEWAYS_FROM, -SIDEWAYS_FROM, SIDEWAYS_TO, -SIDEWAYS_TO }) {
				const float candidate = Math::AngleNormalize(enemyYaw + edge);
				if (AngleDistance(candidate, g_Vars.globals.m_flServerLby) >= 35.f && AngleDistance(candidate, guarded) < nearest)
					best = candidate, nearest = AngleDistance(candidate, guarded);
			}
			return best;
		};

		// standing, the real never sits within 35 of our LBY: freestand switching sides, jitter or hide-in-miss can
		// carry it back onto the flicked LBY between flicks (logs: LBY 3 from the real 0.14 s after a flick), and
		// an enemy resolving our LBY then has our head. Pushed just past 35, on the side it was already on
		if (onGround && !move && g_Vars.globals.manual_aa == -1)
			flYaw = guard(flYaw);

		// misdirection (AntiAimMath.hpp, DrawHeadSpot): standing and in the air the real is drawn anew on each packet's first
		// command, the one the server poses us from, and kept for the packet. A running jump's first pose gets no spot but the
		// takeoff yaw below: the LBY freezes on it for the whole jump, and an air real drawn there gave our head away. It replaces
		// whatever the steps above chose, the 35 from the LBY included: between updates the server doesn't look, and the
		// flick handles a due one. Kept too from a pre-flick to its flick and until the server shows the flick (both are
		// measured from it), unless it lost its cover
		const bool firstCommand = Interfaces::m_pClientState->m_nChokedCommands() == 0;
		const bool misdirect = g_Vars.antiaim.misdirection && enemyYaw != FLT_MAX && g_Vars.globals.manual_aa == -1;
		if (firstCommand) {
			if (!misdirect || (onGround && move))
				m_spot = { FLT_MAX, SPOT_NONE };
			else if (m_spot.yaw == FLT_MAX || !(m_flickPending || m_preFlicked) || !SafeYaw(m_spot.yaw)) {
				const auto draw = [&] {
					return DrawHeadSpot(enemyYaw, m_freestandReal, std::uniform_real_distribution<float>(0.f, 1.f)(generator),
						std::uniform_real_distribution<float>(-SPOT_JITTER, SPOT_JITTER)(generator), [&](float yaw) { return SafeYaw(yaw); });
				};
				const Vector velocity = LocalPlayer->m_vecVelocity();
				const bool inAir = !onGround || !(LocalPlayer->m_fFlags() & FL_ONGROUND);
				m_spot = inAir ? DrawAirSpot(g_Vars.globals.m_flBody, RAD2DEG(std::atan2(velocity.y, velocity.x)), velocity.Length2D(), draw) : draw();
			}
		}
		if (misdirect && m_spot.yaw != FLT_MAX)
			flYaw = m_spot.yaw;
		// takeoff (AntiAimMath.hpp, TakeoffYaw): the first packet whose first command ends in the air after a pose on the
		// ground, moving; flYaw is still the running yaw here. m_fFlags is this command's own, predicted before the anti-aim
		// runs (CreateMove: Prediction::Begin, then Movement::InPrediction), and onGround the last pose's: a jump pressed on
		// a choked command takes off on the next packet's first command, which is where the server writes the LBY
		const bool takeoff = firstCommand && misdirect && onGround && move && !(LocalPlayer->m_fFlags() & FL_ONGROUND);
		const float runYaw = flYaw;
		if (takeoff) {
			const Vector velocity = LocalPlayer->m_vecVelocity();
			flYaw = TakeoffYaw(enemyYaw, flYaw, RAD2DEG(std::atan2(velocity.y, velocity.x)),
				std::uniform_real_distribution<float>(0.f, 1.f)(generator), [&](float yaw) { return SafeYaw(yaw); });
		}
		if (takeoff)
			m_takeoffYaw = flYaw;
		else if (misdirect && m_takeoffYaw != FLT_MAX)
			flYaw = m_takeoffYaw; // the server poses the whole packet from it: the arrow and the LBY indicator showed an air yaw
		const bool takeoffTurned = takeoff && YawDistance(flYaw, runYaw) > 0.01f; // no yaw fitted: the running yaw stays, and the logs say so

		// https://github.com/VSES/SourceEngine2007/blob/master/se2007/engine/cl_main.cpp#L1877-L1881
		// the fake rides sent ticks and the real choked ones; when fake lag chokes nothing (off, or on but its
		// conditions say no: "in air" off while hopping) every tick is sent, so the fake was all the server ever saw:
		// then the real goes out. Keyed on fake lag's decision for the cycle, not on this tick's choke, so the packet
		// after a double tap shot still carries the fake while fake lag is choking
		// ... and only with nothing choked right now: a trigger flushing a cycle mid-way, or fake-walk choking on its
		// own with fake lag off, clears the decision while the packet going out still ends a run of choked reals
		// packet alignment (FamilyHook 0x100621ce): the server reads only a packet's first command, so the command before
		// a due flick (and, with Pre-flick, before the pre-flick) is sent and the next one starts a packet. With fake lag
		// choking across the update the pre-flick fell on choked commands the server never animated, and the flick waited
		// for the cycle to end. Overdue: every command is sent until a first command flicks
		{
			const int toDue = static_cast<int>(std::ceil((m_nextLbyUpdate - now) / Interfaces::m_pGlobalVars->interval_per_tick - 0.001f));
			const bool repeatDue = m_flickPending && m_flickPackets < 2;
			if (onGround && !move && settings->yaw != 0 && (!m_flickPending || repeatDue) && g_DoubleTap.shiftAmount == 0
				&& Interfaces::m_pClientState->m_nChokedCommands() >= 1 && (repeatDue || toDue <= 1 || (settings->yaw == 4 && toDue == 3))) {
				*bSendPacket = true;
				Interfaces::FakeLag::Get()->EndCycle();
			}
		}

		// misdirection: every one-command packet carries the real; the server would pose us from a fake sent alone
		const bool fakeLagOff = firstCommand && (!g_Vars.globals.m_bFakeLagChoking || (misdirect && *bSendPacket && *bFinalPacket));
		if (!*bSendPacket || !*bFinalPacket || fakeLagOff) {
			cmd->viewangles.y = flYaw;
		}
		else {
			bool bSwitch = false;
			// make our fake 180 degrees away from our real, and let's add a jitter 
			// ranging from -90 to 90 to make shit even fuckier 
			std::uniform_int_distribution random(-90, 90);

			switch (settings->fake_yaw) {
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
			const float packetReal = m_packetReal != FLT_MAX ? m_packetReal : flYaw;
			// misdirection: a random fake, off the enemy's line to the real head and nothing more (AntiAimMath.hpp)
			if (settings->fake_yaw != 0 && misdirect)
				cmd->viewangles.y = RandomFake(packetReal, enemyYaw, [&] { return std::uniform_real_distribution<float>(-180.f, 180.f)(generator); });
			// the freestand fake is picked against freestand's real; hide-in-miss or jitter can move the real onto it
			// (logs: fake 6 from the real, headshot). A fake inside 90 of the real fakes nothing: put it opposite
			// (against the packet's real, the same one the line check below uses)
			if (settings->fake_yaw != 0 && !misdirect && AngleDistance(cmd->viewangles.y, packetReal) < 90.f)
				cmd->viewangles.y = Math::AngleNormalize(packetReal + 180.f);
			// against an enemy who has shot at us the fake puts the head on the other side: a 180 fake of a real facing
			// them or away puts the head in the same middle spot, so a shot at the fake hit the real (logs: 2 units apart)
			// Fully out on that side (10 units): mirrored at the same distance it was real+180, and with the real near
			// the middle the two heads sat 2 units apart
			if (settings->fake_yaw != 0 && !misdirect && m_antiBrute) {
				float toward, away;
				YawsForSide(m_antiBruteSide >= 0.f ? -HEAD_OUT : HEAD_OUT, m_antiBruteShooterYaw, toward, away);
				cmd->viewangles.y = toward;
			}
			// and never on the enemy's line to the real head: with the real facing away, a fake 180 from it faced them, both
			// heads sat on one line from their eye, and a shot at the fake went on into the real (AntiAimMath.hpp)
			// a manual direction too: it picks the real, and manual back put the opposite fake right in front of it
			if (settings->fake_yaw != 0 && !misdirect && enemyYaw != FLT_MAX)
				cmd->viewangles.y = FakeOffLine(cmd->viewangles.y, packetReal, enemyYaw);
		}

		// pre-flick: the server only moves a standing LBY when our yaw is 35+ from the feet. Turning past the flick
		// on the ticks before it drags the feet away, so the flick lands at any delta and keeps updating every 1.1 s
		const bool preFlickMode = settings->yaw == 4;
		// Random breaker delta: a new one each flick, clear of the usual deltas resolvers brute-force (RandomBreakDelta)
		const bool randomDelta = g_Vars.antiaim.random_break_delta;
		const float flickDelta = randomDelta ? m_flickDelta : std::fabs(static_cast<float>(settings->break_delta));
		// our copy of the server's LBY timer. The server updates our anim state ONCE per packet, on its first command
		// (verified in the 1.36.2.9 server.dll: CCSGOPlayerAnimState::Update 0x104330C0 skips the rest of a frame's
		// commands by framecount; SetupVelocity 0x104377D0 writes the LBY). So only a packet's first command can move
		// the LBY: moving, it re-arms 0.22 s there; standing and due, the LBY becomes that command's yaw if it is 35+
		// from the feet (which sit on the last LBY), and re-arms 1.1 s. A flick on a choked command did nothing, our
		// timer re-armed anyway, and the next packet's first command, carrying the real, set the LBY onto the real
		// (logs: "LBY +175 from real (server's -36)"). While the server's timer is due every first command flicks
		const float feetDt = std::clamp(now - m_feetTime, 0.f, 0.25f); // the gap this packet's update will step the feet by
		bool flickTick = false;
		bool bodyOffDue = false; // Body yaw Off and due: the real itself may land on the LBY (judged on the final yaw below)
		// a timer far in the future means server time restarted (map change, reconnect): start over
		if (m_nextLbyUpdate - now > 1.5f)
			m_nextLbyUpdate = now;
		if (m_flickStart > now || m_bodyChangedAt > now || m_feetTime > now) { // the rest too, or the re-sync waits for them
			m_flickStart = m_bodyChangedAt = m_feetTime = -1.f;
			m_flickPending = false;
		}

		// re-sync from the LBY the server sent (FamilyHook's "lby reset"), timed exactly: the server's LBY changes on the
		// first command of a packet it ran, and our commands carry the tickbase time it ran them at. When a change shows,
		// the packet is the first one it ran since the last snapshot without it (between the two acknowledged commands),
		// so the 1.1 s timer restarts from its own clock. Guessed from a round trip it ran early or late by a few ticks:
		// a flick a tick early did nothing, and the next packet's first command, carrying the real, set the LBY onto it
		// (logs: "server moved it to -35 from the real", the real then guarded 35 off it)
		{
			const float serverLby = g_Vars.globals.m_flServerLby;
			const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
			const float roundTrip = channel ? channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING) : 0.f;
			const float settle = roundTrip + 4.f * Interfaces::m_pGlobalVars->interval_per_tick;
			const int ack = Interfaces::m_pClientState->m_nLastCommandAck();

			// ping guard: in a lag spike packets come late or not at all, the server can come due while the late ones carry
			// the real, and we only hear a round trip later (logs: 461 then 664 ms, "server set -35, not our flick", a
			// headshot). While the ping is half again its usual (and 50 ms over), a flick is repeated on every packet's
			// first command until the server shows it: the head sits at the flick for those packets, the LBY stays off
			// the real. The usual ping is a slow average (~1.5 s) the spikes are kept out of
			if (m_roundTripAverage <= 0.f || m_roundTripAverage - roundTrip > 1.f)
				m_roundTripAverage = roundTrip;
			const bool spike = roundTrip > m_roundTripAverage * 1.5f && roundTrip - m_roundTripAverage > 0.05f;
			if (spike != m_pingSpike) {
				m_pingSpike = spike;
				if (spike)
					LogLby("[lby] ping spike (usually %.0f ms): repeating each flick until the server shows it", m_roundTripAverage * 1000.f);
				else
					LogLby("[lby] ping back to normal, one flick each update again");
			}
			// in a spike too, five times slower: kept out, a first reading far under the server's usual ping (just
			// connected) left the guard on for the whole session (audit)
			m_roundTripAverage += (roundTrip - m_roundTripAverage) * (spike ? 0.002f : 0.01f);
			if (m_flickPending && (move || !onGround))
				m_flickPending = false;
			// a flick the server never showed: it wasn't due yet, or the flick fell short of its feet. Its timer may be due
			// now, so the next first command flicks again. Counted from when its packet left, not from the flick: fake lag
			// held that packet up to 14 ticks, and a flick given up on before then landed after all while we had already
			// flicked the other way (logs: "+51 never showed after 188 ms", then "server set +51, not our flick")
			else if (m_flickPending && [&] {
				if (now - m_flickStart > 1.5f) // its packet never recorded (a reconnect restarted the commands)
					return true;
				for (const SentPacket& packet : g_sentPackets)
					// (and not one from before a reconnect, numbered far ahead of today's commands)
					if (packet.command >= m_flickCommand && packet.command - m_flickCommand < 64
						&& Interfaces::m_pGlobalVars->realtime - packet.time > settle)
						return true;
				return false;
			}()) {
				LogLby("[lby] flick to %+.0f from the real never showed after %.0f ms, flicking again", m_flickOffset, (now - m_flickStart) * 1000.f);
				m_flickPending = false;
				g_Vars.globals.m_flBody = serverLby;
				m_feetYaw = serverLby;
				m_nextLbyUpdate = (std::min)(m_nextLbyUpdate, now);
				m_bodyChangedAt = now;
			}
			// out of step with no flick of ours in flight (a map change, Body yaw Off's guess): take the server's. A flick that
			// stopped waiting because we moved (fake walk flips it every few ticks) is still on its way: given a fake lag
			// cycle to show first, or this copied the old LBY back over it (logs: "re-sync: ours was -72, the server's +81",
			// then "server set -72, not our flick")
			else if (!m_flickPending && onGround && !move && now - m_bodyChangedAt > settle + 0.25f && now - m_flickStart > settle + 0.25f
				&& YawDistance(serverLby, g_Vars.globals.m_flBody) > 5.f) {
				LogLby("[lby] re-sync: ours was %+.0f from the real, the server's %+.0f", std::remainder(g_Vars.globals.m_flBody - flYaw, 360.f),
					std::remainder(serverLby - flYaw, 360.f));
				g_Vars.globals.m_flBody = serverLby;
				m_feetYaw = serverLby;
				m_nextLbyUpdate = (std::min)(m_nextLbyUpdate, now);
				m_bodyChangedAt = now;
			}
		}
		// the same for every other absolute time we keep, or they stall the feature until time catches up
		if (m_freestandNextTick - Interfaces::m_pGlobalVars->tickcount > 64)
			m_freestandNextTick = 0;
		if (onGround && firstCommand) {
			if (move)
				m_nextLbyUpdate = now + 0.22f;
			// once, not on every packet until the server shows it: the server builds our hitboxes from each packet's first
			// command, so each repeat put the head at the flick for a whole packet. The exact timer makes one enough
			// once, plus one repeat on the very next packet (the forced send above starts it a command later): our timer
			// can be a tick early, and with fake lag the next first command came up to 14 ticks later carrying the real
			// while the server was still due (audit). In a ping spike, on every packet until the server shows it
			else if (now >= m_nextLbyUpdate && (!m_flickPending || m_pingSpike || m_flickPackets < 2)) {
				if (settings->yaw != 0)
					flickTick = true; // the timer re-arms when the server shows it (re-sync above)
				else // Body yaw Off: the real itself lands on the LBY, the yaw it ends with (distortion moves it after this)
					bodyOffDue = true;
			}
		}
		g_Vars.globals.m_flNextLbyUpdate = m_nextLbyUpdate;
		// on a first command only: the forced send above makes one, and on any other the server never sees it
		// not while a flick waits for the server: its timer stays due until then, and each packet sent the pre-flick (audit)
		const bool preFlickTick = preFlickMode && onGround && !move && !flickTick && firstCommand && !m_flickPending
			&& now >= m_nextLbyUpdate - Interfaces::m_pGlobalVars->interval_per_tick * 2.f;
		// the flick goes to the side where a head at the LBY would be in the open: a resolver trusting the LBY shoots a
		// head that isn't there. Freestand scores it already (its fake, the most exposed yaw); without it, alternating
		const float exposedSide = g_Vars.antiaim.freestand && m_freestandValid
			? (std::remainder(m_freestandFake - flYaw, 360.f) >= 0.f ? 1.f : -1.f) : 0.f;
		// no exposed side to go by: a minus LBY breaker keeps every flick on that side, a plus one alternates (the sign was
		// ignored, and the menu's "minus flicks to the other side" wasn't true: audit)
		const float flickSide = exposedSide != 0.f ? exposedSide : settings->break_delta < 0 ? -1.f : static_cast<float>(m_flickSide);
		if (firstCommand)
			m_preFlicked = preFlickTick;
		if (preFlickTick)
			cmd->viewangles.y = Math::AngleNormalize(flYaw + flickSide * (flickDelta + PREFLICK_PAST));

		static bool bNegative = false;
		static int negative = false;
		auto bSwap = std::fabs(Interfaces::m_pGlobalVars->curtime - g_Vars.globals.m_flBodyPred) > 1.1 - (Interfaces::m_pGlobalVars->interval_per_tick * 5);
		// Body yaw Off has no flick: leave that tick alone (it carried the real out on sent ticks)
		if (flickTick && settings->yaw != 0) {
			// lby. Every mode measures its flick from the real: the flick tick can be sent (carrying the fake) or
			// choked (carrying the real), and adding to whichever it held put the flick 20 from the real at times
			// a flick not yet shown by the server is repeated as it was: a new delta or side each packet would hand the
			// server whichever one it happened to be due on
			const bool repeatFlick = m_flickPending;
			if (repeatFlick) // (the real may have moved since: the flick's own yaw, which our LBY copy holds)
				cmd->viewangles.y = g_Vars.globals.m_flBody;
			else {
				m_lastFlick = Interfaces::m_pGlobalVars->curtime;
				cmd->viewangles.y = flYaw;
				const float signedDelta = randomDelta ? (settings->break_delta < 0 ? -flickDelta : flickDelta) : static_cast<float>(settings->break_delta);
				if (randomDelta) // the next flick's, ready for its pre-flick ticks
					m_flickDelta = RandomBreakDelta(std::uniform_real_distribution<float>(0.f, 1.f)(generator));
				switch (settings->yaw) {
				case 4:  // pre-flick: real +-delta, alternating
					cmd->viewangles.y = Math::AngleNormalize(flYaw + flickSide * flickDelta);
					m_flickSide = -m_flickSide;
					break;

				case 1: // twist
					cmd->viewangles.y += exposedSide != 0.f ? exposedSide * std::fabs(signedDelta) : negative ? signedDelta : -signedDelta;
					negative = !negative;
					break;

				case 2: // static		
					cmd->viewangles.y += signedDelta;
					break;

				case 3: // break logic: real +160 and +40, alternating (what it did when the fake sat opposite the real)
					cmd->viewangles.y += negative ? 40.f : 160.f;
					negative = !negative;
					break;

				default:
					break;
				}
			}
			// moved, if it must, to the nearest yaw that clears the feet: a flick 35+ from the last LBY could land inside
			// 35 of feet that hadn't caught up with it, and the server moved nothing (FamilyHook 0x1006163c)
			cmd->viewangles.y = ClearFlick(cmd->viewangles.y, m_feetYaw, g_Vars.globals.m_flBody, feetDt);
			if (!repeatFlick) {
				m_flickPending = true;
				m_flickStart = now;
				m_flickCommand = cmd->command_number;
				m_flickPackets = 0;
			}
			++m_flickPackets;
			m_flickOffset = std::remainder(cmd->viewangles.y - flYaw, 360.f);
		}
		// distortion (AntiAimMath.hpp, DistortYaw): standing, on a packet's first command only, the one the server builds
		// our hitbox from (it swayed every command, and nearly all of it was never seen). Every angle it moves to keeps
		// the head in cover, not sideways to an enemy and 35+ from the LBY the server sent; never on flick or pre-flick
		// ticks, which carry the LBY, not the head
		if (!flickTick && !preFlickTick && (!*bSendPacket || !*bFinalPacket || fakeLagOff)) {
			const int distortMode = settings->distort_mode;
			if (distortMode != DISTORT_OFF && !misdirect && firstCommand && onGround && !move && g_Vars.globals.manual_aa == -1) {
				const float phase = distortMode == DISTORT_SWAY
					? std::fmod(Interfaces::m_pGlobalVars->realtime * settings->distort_speed * 0.5f, 1.f)
					: std::uniform_real_distribution<float>(0.f, 1.f)(generator);
				const auto allowed = [&](float yaw) {
					if (!SafeYaw(yaw))
						return false;
					if (keepLbyClear && (AngleDistance(yaw, g_Vars.globals.m_flServerLby) < 35.f || AngleDistance(yaw, g_Vars.globals.m_flBody) < 35.f))
						return false;
					if (haveEnemy && NotSideways(yaw, enemyYaw) != yaw)
						return false;
					// the head stays on the side the anti-brute picked against whoever shot last, in every mode (Sway and
					// Hop used to carry it back to where they aimed); Dodge only adds hopping when nobody has shot yet
					return !m_antiBrute || HeadSide(yaw, m_antiBruteShooterYaw) * m_antiBruteSide >= 0.f;
				};
				cmd->viewangles.y = DistortYaw(distortMode == DISTORT_DODGE ? DISTORT_HOP : distortMode, cmd->viewangles.y,
					settings->distort_range, phase, allowed);
			}
		}

		// what ideal tick's teleport extras carry: RegularAngles holds the shot command's aim angles by then
		// (not a flick or pre-flick tick: those carry the flick, not the head, and the LBY indicator read them as the real)
		if ((!*bSendPacket || !*bFinalPacket || fakeLagOff) && !flickTick && !preFlickTick)
			g_Vars.globals.m_angLastReal = cmd->viewangles;

		// the sent tick carries the fake: what enemies see, drawn by the ghost chams
		if (*bSendPacket && *bFinalPacket)
			g_Vars.globals.m_FakeAngles = cmd->viewangles;

		// our predicted LBY, written only where the server writes it: a packet's first command (moving: its yaw; a
		// flick 35+ from the feet, on the last LBY: the flick, and the timer re-arms 1.1 s; a flick nearer than that
		// changes nothing and the timer stays due, so the next packet's first command flicks again)
		// and the server's feet with it: moving they follow the eyes; standing they are pulled within 58 of this command's
		// yaw, then turn toward the LBY at 100 deg/s, and the 35 is measured from there (AntiAimMath.hpp, StandingFeet)
		// the server's head this packet, for the fake's checks on the packet's sent command (flick packets too, and
		// whatever distortion did)
		if (firstCommand) {
			m_packetReal = Math::AngleNormalize(cmd->viewangles.y);
			static const char* const SPOT_NAMES[] = { "none", "left", "middle", "right", "cover" };
			m_liveSpot = flickTick || preFlickTick ? "none (LBY flick)" : takeoffTurned ? "takeoff" : SPOT_NAMES[m_spot.spot];
		}
		// in the air the server still pulls the feet within 58 of the eyes (server.dll 0x10437E8D, before its ground test);
		// it only doesn't turn them
		if (!onGround && firstCommand) {
			m_feetYaw = StandingFeet(m_feetYaw, Math::AngleNormalize(cmd->viewangles.y), g_Vars.globals.m_flBody, 0.f);
			m_feetTime = now;
		}
		if (onGround && firstCommand) {
			const float yaw = Math::AngleNormalize(cmd->viewangles.y);
			if (move) {
				g_Vars.globals.m_flBody = yaw;
				m_feetYaw = yaw;
				m_bodyChangedAt = now;
			}
			else {
				const float feetAfter = StandingFeet(m_feetYaw, yaw, g_Vars.globals.m_flBody, feetDt);
				const bool clears = YawDistance(yaw, feetAfter) > LBY_UPDATE_DELTA;
				if (flickTick && now == m_flickStart)
					LogLby("[lby] flick to %+.0f from the real, feet %+.0f, %s, LBY was %+.0f", std::remainder(yaw - flYaw, 360.f),
						std::remainder(feetAfter - flYaw, 360.f), clears ? "clears 35" : "SHORT of 35", std::remainder(g_Vars.globals.m_flBody - flYaw, 360.f));
				if (flickTick && !clears)
					m_flickPending = false; // nothing to wait for: the next first command flicks again (audit)
				if (bodyOffDue && clears) {
					g_Vars.globals.m_flBody = yaw;
					m_nextLbyUpdate = now + 1.1f;
					m_bodyChangedAt = now;
				}
				if (flickTick && clears) {
					g_Vars.globals.m_flBody = yaw; // the timer re-arms when the server shows it (re-sync above)
					if (now == m_flickStart) // a repeat doesn't restart the round trip the re-sync waits for
						m_bodyChangedAt = now;
				}
				m_feetYaw = feetAfter;
			}
			m_feetTime = now;
			g_Vars.globals.m_flBodyPred = m_nextLbyUpdate;
			g_Vars.globals.m_flNextLbyUpdate = m_nextLbyUpdate;
		}

		Record(LocalPlayer, cmd, *bSendPacket && *bFinalPacket && !fakeLagOff, fakeLagOff);
		TakeSnapshot(LocalPlayer, cmd, *bSendPacket && *bFinalPacket);
	}

	void C_AntiAimbot::Record(C_CSPlayer* local, Encrypted_t<CUserCmd> cmd, bool sent, bool realOnEveryTick) {
		(sent ? m_lastFake : m_lastReal) = cmd->viewangles.y;
		if (realOnEveryTick) // nothing choked: every packet carries the real, so there is no separate fake
			m_lastFake = m_lastReal = cmd->viewangles.y;
	}

	// what this command showed the server, for the hit and miss reports; also for commands the anti-aim stands aside for
	void C_AntiAimbot::TakeSnapshot(C_CSPlayer* local, Encrypted_t<CUserCmd> cmd, bool sent) {
		const bool air = !(local->m_fFlags() & FL_ONGROUND);
		const bool crouched = local->m_flDuckAmount() > 0.5f;
		const bool fakeWalking = g_Vars.globals.Fakewalking; // the bind's or Fake-walk when seen
		const bool moving = local->m_vecVelocity().Length2D() > 0.1f;
		const char* condition = InAir(local) ? (crouched ? "air crouch" : "in air") : fakeWalking ? "fake-walking"
			: crouched ? "crouching" : moving ? "moving" : "standing";

		AntiAimSnapshot& snap = m_snapshots[cmd->command_number % SNAPSHOTS];
		snap.command = cmd->command_number;
		snap.time = Interfaces::m_pGlobalVars->realtime;
		snap.condition = condition;
		snap.ownSettings = ConditionSettings(local) != &g_Vars.antiaim_stand || !std::strcmp(condition, "standing");
		snap.view = m_view;
		snap.real = m_packetReal; // the packet's first command: the one the server poses us from
		snap.fake = sent ? cmd->viewangles.y : m_lastFake;
		snap.lby = local->m_flLowerBodyYawTarget();
		snap.serverLby = g_Vars.globals.m_flServerLby;
		snap.origin = local->m_vecOrigin();
		snap.eye = local->GetEyePosition();
		const float now = Interfaces::m_pGlobalVars->curtime;
		snap.sinceFlick = m_lastFlick < 0.f ? -1.f : now - m_lastFlick;
		if (air || moving)
			m_stillSince = -1.f;
		else if (m_stillSince < 0.f)
			m_stillSince = now;
		snap.stillFor = m_stillSince < 0.f ? 0.f : now - m_stillSince;
		snap.untilUpdate = m_nextLbyUpdate - now;
		snap.freestand = g_Vars.antiaim.freestand && m_freestandValid;
		snap.onGround = !air;
		snap.choked = Interfaces::m_pClientState->m_nChokedCommands();
		snap.speed = local->m_vecVelocity().Length2D();
		snap.duck = local->m_flDuckAmount();
		snap.pitch = cmd->viewangles.x;
		snap.realShown = m_firstCommands[(m_firstCommandNext + 63) % 64].moving || snap.choked == 0;
		snap.spot = m_liveSpot;
	}

	// The enemy to turn against: the nearest one with a clear line from their eye to our head, else the nearest. Nearest
	// alone turned us square to someone behind a wall and sideways to the one who could see us (logs: headshot from
	// 107 off our real while running)
	float C_AntiAimbot::TargetYaw(C_CSPlayer* local, float fallback) {
		float best = FLT_MAX, bestSeen = FLT_MAX;
		float yaw = fallback, seenYaw = fallback;
		int nearest = 0, nearestSeen = 0;
		const Vector ourEye = local->GetEyePosition();
		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player->IsDead() || player->IsDormant() || player->IsTeammate(local))
				continue;
			const Vector delta = player->m_vecOrigin() - local->m_vecOrigin();
			const float distance = delta.Length();
			const float toThem = RAD2DEG(std::atan2(delta.y, delta.x));
			if (distance < best)
				best = distance, yaw = toThem, nearest = i;
			if (distance < bestSeen) {
				CTraceFilterWorldOnly filter;
				CGameTrace trace;
				Ray_t ray;
				ray.Init(player->GetEyePosition(), ourEye);
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SHOT_HULL, &filter, &trace);
				if (trace.fraction > 0.97f)
					bestSeen = distance, seenYaw = toThem, nearestSeen = i;
			}
		}
		m_target = nearestSeen ? nearestSeen : nearest;
		return bestSeen < FLT_MAX ? seenYaw : yaw;
	}

	void C_AntiAimbot::OnEnemyBullet(C_CSPlayer* shooter, const Vector& impact) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		// realtime throughout the miss tracking: events arrive on the frame clock, and curtime here and in Main
		// (the predicted tickbase) are different clocks that drift apart with ping and a held tick shift charge
		const float now = Interfaces::m_pGlobalVars->realtime;
		if (!local || local->IsDead() || !shooter || shooter->IsTeammate(local))
			return;
		const int index = shooter->EntIndex();
		if (index <= 0 || index >= 65)
			return;
		// the bullet that just hit us carries on into the wall behind: those impacts aren't a miss
		if (m_hurtAt[index] >= 0.f && now - m_hurtAt[index] < 0.25f)
			return;

		// a loose first test against where we are now (we may have moved since they fired); the real one is made
		// against where the server had us, when the miss is confirmed
		const Vector from = shooter->GetEyePosition(), eye = local->GetEyePosition();
		const Vector path = impact - from;
		const float length = path.Length();
		if (length < 1.f)
			return;
		const float along = std::clamp((eye - from).Dot(path) / (length * length), 0.f, 1.f);
		const float passedNow = (from + path * along - eye).Length();
		if (passedNow > 96.f)
			return;

		// a shot makes an impact per wall it goes through: one pending miss per shot, the impact nearest our head.
		// It is only a miss once no damage from them follows (player_hurt can arrive after the impacts)
		PendingMiss& pending = m_pending[index];
		if (!pending.active || now - pending.time > 0.1f) {
			// their next shot already: the one before went 0.1 s without hurting us, so it was a miss. Waiting the
			// full 0.3 s lost every miss of a player firing faster than that
			if (pending.active)
				ConfirmMiss(local, index);
			pending = PendingMiss{};
			pending.active = true;
			pending.time = now;
		}
		if (passedNow < pending.passedBy) {
			pending.passedBy = passedNow;
			pending.from = from;
			pending.impact = impact;
		}
	}

	void C_AntiAimbot::LearnPitch(int index, const AntiAimSnapshot& snap, bool hit) {
		player_info_t info;
		// running or in the air says nothing about how they resolve a hidden real
		if (snap.realShown || !snap.onGround || !Interfaces::m_pEngine->GetPlayerInfo(index, &info))
			return;
		if (m_pitch[index].userId != info.userId)
			m_pitch[index] = PitchMemory{ info.userId };
		m_pitch[index].Add(snap.pitch, hit);
	}

	void C_AntiAimbot::OnHitTaken(int attacker, bool head) {
		if (attacker > 0 && attacker < 65) {
			m_hurtAt[attacker] = Interfaces::m_pGlobalVars->realtime;
			m_pending[attacker].active = false; // that bullet hit: not a miss
			// where our head was, across their view, is a side they found: move off it
			C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
			C_CSPlayer* shooter = C_CSPlayer::GetPlayerByIndex(attacker);
			if (local && shooter && !shooter->IsTeammate(local)) { // friendly fire teaches nothing about enemies
				const Vector to = shooter->m_vecOrigin() - local->m_vecOrigin();
				if (AntiAimSnapshot snap; SnapshotForShot(shooter, Interfaces::m_pGlobalVars->realtime, snap)) {
					m_miss[attacker].Add(HeadSide(snap.real, RAD2DEG(std::atan2(to.y, to.x))));
					PickAgainst(m_miss[attacker], Interfaces::m_pGlobalVars->realtime);
					m_lastMiss = attacker;
					if (head)
						LearnPitch(attacker, snap, true);
				}
			}
		}
	}

	void C_AntiAimbot::OnRoundStart() {
		for (int index = 0; index < 65; ++index) {
			m_pending[index] = PendingMiss{};
			m_miss[index] = MissMemory{};
			m_hurtAt[index] = -1.f;
		}
		m_lastMiss = 0;
		g_Vars.globals.m_angLastReal = QAngle(0.f, 0.f, 0.f); // (not `= {}`: that picks operator=(const float*) with null) ideal tick falls back to the view angles until the anti-aim runs again
	}

	// misses that waited 0.3 s without damage from that shooter become misses
	void C_AntiAimbot::ConfirmMisses(C_CSPlayer* local) {
		const float now = Interfaces::m_pGlobalVars->realtime;
		for (int index = 1; index < 65; ++index) {
			PendingMiss& pending = m_pending[index];
			if (pending.active && now - pending.time > 5.f)
				pending.active = false; // left over from a pause or a map change
			if (pending.active && now - pending.time >= 0.3f)
				ConfirmMiss(local, index);
		}
	}

	// one confirmed miss: measured against where the server had us and what our anti-aim showed it then, sorted by
	// what they aimed at, logged, and remembered for that enemy with the reaction to it
	void C_AntiAimbot::ConfirmMiss(C_CSPlayer* local, int index) {
		PendingMiss& pending = m_pending[index];
		pending.active = false;
		const float now = Interfaces::m_pGlobalVars->realtime;
		AntiAimSnapshot shot;
		const AntiAimSnapshot* snap = SnapshotForShot(C_CSPlayer::GetPlayerByIndex(index), pending.time, shot) ? &shot : nullptr;
		const Vector eye = snap ? snap->eye : local->GetEyePosition();
		const Vector origin = snap ? snap->origin : local->m_vecOrigin();
		const Vector path = pending.impact - pending.from;
		const float length = path.Length();
		if (length < 1.f)
			return;
		const float along = std::clamp((eye - pending.from).Dot(path) / (length * length), 0.f, 1.f);
		const Vector closest = pending.from + path * along;
		const float passedBy = (closest - eye).Length();
		if (passedBy > 32.f) // not aimed at our head
			return;

		// Which side of us the bullet passed (positive: the shooter's right, looking at us). The nearest point of a bullet's path always lies
		// square to the shooter's line, so its yaw from us says nothing; what tells the angles apart is how far to the
		// side each would have put our head. shortcut: the head taken as HEAD_OUT units out from the origin along
		// the yaw, an estimate for a pitched-down model; measure the head bone if the sorting proves off in logs
		constexpr float HEAD_OUT = 10.f, MATCH = 6.f;
		const float shooterYaw = RAD2DEG(std::atan2(pending.from.y - eye.y, pending.from.x - eye.x));
		const float shooterRad = DEG2RAD(shooterYaw);
		const float side = (closest.x - origin.x) * -std::sin(shooterRad) + (closest.y - origin.y) * std::cos(shooterRad);
		const auto headSide = [&](float yaw) { return HEAD_OUT * std::sin(DEG2RAD(yaw - shooterYaw)); };

		MissMemory& memory = m_miss[index];
		++memory.count;
		static const char* const AIMED[] = { "none of your angles", "your real", "your fake", "your LBY" };
		int kind = MISS_ELSEWHERE;
		float realSide = 0.f, fakeSide = 0.f, lbySide = 0.f;
		if (snap) {
			realSide = headSide(snap->real);
			fakeSide = headSide(snap->fake);
			lbySide = headSide(snap->lby);
			// nearest within MATCH units; on a tie the real first (the dangerous one), then the LBY, then the fake
			float best = MATCH;
			const auto consider = [&](float at, int as) {
				if (std::fabs(side - at) < best) {
					best = std::fabs(side - at);
					kind = as;
				}
			};
			consider(realSide, MISS_REAL);
			consider(lbySide, MISS_LBY);
			consider(fakeSide, MISS_FAKE);
		}
		memory.kind = kind;
		// a shot beside where our head can be (body aim, a stale spot) says nothing about our head: not counted
		const bool counted = std::fabs(side) <= HEAD_OUT * 1.5f;
		if (counted) {
			if (snap)
				LearnPitch(index, *snap, false);
			memory.Add(side);
			PickAgainst(memory, now);
		}
		char reaction[96];
		if (counted)
			snprintf(reaction, sizeof(reaction), "head goes to %+.0f, furthest from the %d side%s they shot at", memory.pickedSide,
				memory.sideCount, memory.sideCount == 1 ? "" : "s");
		else
			snprintf(reaction, sizeof(reaction), "not counted (it passed beyond where your head can be)");
		if (memory.until > now)
			m_lastMiss = index;

		if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_antiaim) {
			player_info_t info;
			const char* name = Interfaces::m_pEngine->GetPlayerInfo(index, &info) ? info.szName : "?";
			char line[512];
			if (snap)
				snprintf(line, sizeof(line), "[aa] missed by %s (%d%s miss by them) | passed %.0f units from your head, %.0f to their %s of you | aimed at %s (your head would sit %+.0f to the side on your real, %+.0f on your fake, %+.0f on your LBY; + is their right) | head spot: %s | %s",
					name, memory.count, memory.count == 1 ? "st" : memory.count == 2 ? "nd" : memory.count == 3 ? "rd" : "th", passedBy,
					std::fabs(side), side >= 0.f ? "right" : "left", AIMED[kind], realSide, fakeSide, lbySide, snap->spot, reaction);
			else
				snprintf(line, sizeof(line), "[aa] missed by %s | passed %.0f units from your head | anti-aim was not running then", name, passedBy);
			PrintDebugLine(line, Color(150, 200, 255));
			ILogSystem::Get()->Log(XorStr(".antiaim"), "%s", line);
		}
	}

	// the reaction that applies now: the nearest enemy's own, else the newest one still running
	// a new side against this enemy, for a while (anti-brute)
	void C_AntiAimbot::PickAgainst(MissMemory& memory, float now) {
		memory.pickedSide = PickHeadSide(memory.sides, memory.sideCount, std::uniform_real_distribution<float>(0.f, 1.f)(generator));
		memory.until = now + 8.f;
	}

	const C_AntiAimbot::MissMemory* C_AntiAimbot::ActiveMiss(C_CSPlayer* local, int* index) const {
		const float now = Interfaces::m_pGlobalVars->realtime;
		float best = FLT_MAX;
		int nearest = 0;
		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients && i < 65; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player->IsDead() || player->IsDormant() || player->IsTeammate(local))
				continue;
			const float distance = (player->m_vecOrigin() - local->m_vecOrigin()).Length();
			if (distance < best) {
				best = distance;
				nearest = i;
			}
		}
		if (nearest && m_miss[nearest].until > now) {
			*index = nearest;
			return &m_miss[nearest];
		}
		// (alive, in view and an enemy: once we killed them their corpse steered our head for the rest of the 8 s)
		C_CSPlayer* last = m_lastMiss > 0 && m_lastMiss < 65 ? C_CSPlayer::GetPlayerByIndex(m_lastMiss) : nullptr;
		if (last && !last->IsDead() && !last->IsDormant() && !last->IsTeammate(local) && m_miss[m_lastMiss].until > now) {
			*index = m_lastMiss;
			return &m_miss[m_lastMiss];
		}
		return nullptr;
	}

	bool C_AntiAimbot::SnapshotForShot(C_CSPlayer* shooter, float heardAt, AntiAimSnapshot& out) {
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return false;
		const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
		const float ranAt = heardAt - (channel ? channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING) : 0.f);
		// a bot has no ping and sees us as we are
		CSPlayerResource* resource = Interfaces::m_pPlayerResource.Xor() ? *Interfaces::m_pPlayerResource.Xor() : nullptr;
		const int ping = shooter && resource ? resource->GetPlayerPing(shooter->EntIndex()) : 0;
		const float aimedAt = ping > 0 ? ranAt - ping * 0.001f - 2.f * Interfaces::m_pGlobalVars->interval_per_tick : ranAt;

		// only sent commands: the server records us once per packet, on its last one. From the packets that really left:
		// CreateMove can still choke a send after the anti-aim ran (retrack peek)
		const auto newestSent = [&](float latest, int beforeCommand) {
			const AntiAimSnapshot* best = nullptr;
			for (const AntiAimSnapshot& snap : m_snapshots)
				if (snap.time <= latest && snap.time > latest - 0.5f && snap.command < beforeCommand && (!best || snap.command > best->command)
					&& std::any_of(std::begin(g_sentPackets), std::end(g_sentPackets), [&](const SentPacket& packet) { return packet.command == snap.command; }))
					best = &snap;
			return best;
		};
		const AntiAimSnapshot* const newest = newestSent(ranAt, INT_MAX);
		if (!newest)
			return false; // nothing sent for half a second: the anti-aim wasn't running
		const AntiAimSnapshot* snap = newest;
		while (snap->time > aimedAt) {
			const AntiAimSnapshot* older = newestSent(snap->time, snap->command);
			if (!older)
				break;
			// moved over 64 units between two packets: lag compensation is broken, the server shoots at the newest
			if ((older->origin - snap->origin).LengthSquared() > 64.f * 64.f) {
				snap = newest;
				break;
			}
			snap = older;
		}
		out = *snap;
		// a drawn spot, named by where it sat for this shooter: the draw is made for the nearest enemy
		if (shooter && (!strcmp(out.spot, "left") || !strcmp(out.spot, "middle") || !strcmp(out.spot, "right"))) {
			const Vector to = shooter->m_vecOrigin() - local->m_vecOrigin();
			const float side = HeadSide(out.real, RAD2DEG(std::atan2(to.y, to.x))); // + their right, our left
			out.spot = std::fabs(side) < HEAD_OUT * 0.5f ? "middle" : side > 0.f ? "left" : "right";
		}
		return true;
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
		const bool air = InAir(local);
		const bool crouched = local->m_flDuckAmount() > 0.5f;
		const bool fakeWalking = g_Vars.globals.Fakewalking; // the bind's or Fake-walk when seen
		const bool moving = local->m_vecVelocity().Length2D() > 0.1f;

		CVariables::ANTIAIM_STATE* state = air ? (crouched ? &g_Vars.antiaim_air_crouch : &g_Vars.antiaim_air)
			: fakeWalking ? &g_Vars.antiaim_fakewalk
			: crouched ? &g_Vars.antiaim_crouch
			: moving ? &g_Vars.antiaim_move
			: &g_Vars.antiaim_stand;
		// its own settings when its Own settings toggle is on, else Global's (the modes below are always set now, so
		// "anything set" no longer says anything)
		CVariables::ANTIAIM_STATE* chosen = state->override_stand ? state : &g_Vars.antiaim_stand;
		// the menu's card is sliders: they fill in the modes the rest of the anti-aim reads. Jitter above 0: the jitter
		// yaw (random); LBY breaker above 0: pre-flick, the server-timed breaker
		// (held to the card's ranges first: old configs saved jitter up to 360, which swung the real anywhere)
		chosen->jitter_amount = std::clamp(std::abs(chosen->jitter_amount), 0, 180);
		chosen->break_delta = std::clamp(chosen->break_delta, -170, 170);
		chosen->base_yaw = chosen->jitter_amount != 0 ? 3 : 1;
		chosen->jitter_mode = 0;
		chosen->yaw = chosen->break_delta != 0 ? 4 : 0;
		return chosen;
	}

	float C_AntiAimbot::GetAntiAimX(Encrypted_t<CVariables::ANTIAIM_STATE> settings, float viewPitch) {
		switch (settings->pitch) {
		case 1: // down
			return DOWN_PITCH;
		case 2: // up 
			return -89.f;
		case 3: // zero
			return 0.f;
		case 4: // half down
			return HALF_DOWN_PITCH;
		case 5: { // auto
			// running, the server shows our real whatever the pitch, and half down only holds the head up higher
			const auto local = C_CSPlayer::GetLocalPlayer();
			if (!InAir(local) && !g_Vars.globals.Fakewalking && local->m_vecVelocity().Length2D() > 0.1f)
				return DOWN_PITCH;
			player_info_t info;
			const PitchMemory& memory = m_pitch[m_target];
			return m_target && Interfaces::m_pEngine->GetPlayerInfo(m_target, &info) && memory.userId == info.userId && memory.PrefersDown()
				? DOWN_PITCH : HALF_DOWN_PITCH;
		}
		default: // off: where we actually look
			return viewPitch;
		}
	}

	float C_AntiAimbot::GetAntiAimY(Encrypted_t<CVariables::ANTIAIM_STATE> settings, Encrypted_t<CUserCmd> cmd) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return FLT_MAX;

		float flViewAnlge = g_Vars.antiaim.at_targets ? m_view : cmd->viewangles.y;
		float flRetValue = flViewAnlge + 180.f;
		bool bUsingManualAA = g_Vars.globals.manual_aa != -1;

		if (InAir(local)) {
			// Back to the enemy, 45 to one side: the head stays on the far side of the body whichever way we
			// strafe. It was movement +-135, which the WASD strafer turned with us: strafing sideways put the head
			// sideways to the enemy, moving away from them put it toward them. 45 keeps it off "straight away from
			// me", the usual first air guess; the side flips each jump
			if (m_wasOnGround)
				m_airSide = -m_airSide;
			m_wasOnGround = false;
			// a manual direction holds in the air too: this returned before the manual switch below, so a held left or
			// right turned back to the air yaw on every jump
			if (bUsingManualAA)
				return flViewAnlge + (g_Vars.globals.manual_aa == 0 ? 90.f : g_Vars.globals.manual_aa == 2 ? -90.f : 180.f);
			// misdirection draws its spots behind cover in the air too, so the cover has to be current
			if (g_Vars.antiaim.misdirection && g_Vars.antiaim.freestand)
				UpdateFreestand(local, flViewAnlge);
			return flRetValue + m_airSide * AIR_REAL_OFFSET + settings->yaw_addition
				+ RandomFloat(-settings->jitter_amount / 2, settings->jitter_amount / 2);
		}
		m_wasOnGround = true;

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
				// on the edge of the cover a jitter step leaves it: none that way
				if (!SafeYaw(flRetValue))
					flRetValue = m_freestandReal;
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

}