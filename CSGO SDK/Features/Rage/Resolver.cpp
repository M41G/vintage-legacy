#include "Resolver.hpp"
#include "ResolverMath.hpp"
#include "PlayerList.hpp"
#include "../../SDK/CVariables.hpp"
#include "../Visuals/CChams.hpp"
#include "../Rage/AntiAim.hpp"
#include "../Rage/Ragebot.hpp"
#include "../Rage/Autowall.h"
#include "../Visuals/EventLogger.hpp"
#include "../../Utils/LogSystem.hpp"
#include "../../SDK/RayTracer.h"

namespace Engine {
	CResolver g_Resolver;
	CResolverData g_ResolverData[65];

	// resolver ported from Supremacy.

	void CResolver::ResolveAngles(C_CSPlayer* player, C_AnimationRecord* record)
	{
		bool fake = record->m_iChokeTicks > 1;

		// standing or fake walking on an LBY that came too early to be a flick: it's their real (LbyTimer)
		if (fake && g_ResolverData[player->EntIndex()].m_LbyTimer.real
			&& (record->m_iResolverMode == EResolverModes::RESOLVE_STAND || record->m_iResolverMode == EResolverModes::RESOLVE_FAKEWALK)) {
			record->m_iResolverMode = EResolverModes::RESOLVE_LAST_LBY;
			record->m_bEarlyLby = true;
			record->m_resolver_mode = XorStr("early lby");
			record->m_resolver_mode2 = XorStr("EARLY LBY");
			record->m_angEyeAngles.y = record->m_flLowerBodyYawTarget;
		}

		else if (record->m_iResolverMode == EResolverModes::RESOLVE_WALK && fake)
			ResolveWalk(player, record);

		else if (record->m_iResolverMode == EResolverModes::RESOLVE_STAND && fake)
			ResolveStand(player, record);

		else if (record->m_iResolverMode == EResolverModes::RESOLVE_AIR && fake)
			ResolveAir(player, record);

		else if (record->m_iResolverMode == EResolverModes::RESOLVE_FAKEWALK && fake)
			ResolveFakewalk(player, record);

		else if (!fake) // no fake yaw detected.
		{
			// the sent yaw is the real one, but a run still has to be remembered: ResolveWalk stores the last-move
			// LBY and clears the stand data, and used to run only for chokers
			if (record->m_iResolverMode == EResolverModes::RESOLVE_WALK) {
				const float sentYaw = record->m_angEyeAngles.y;
				ResolveWalk(player, record);
				record->m_angEyeAngles.y = player->m_angEyeAngles().y = sentYaw;
			}
			record->m_iResolverMode = EResolverModes::RESOLVE_NONE;
			record->m_resolver_mode = XorStr("no");
			record->m_resolver_mode2 = XorStr("");
		}
	}

	// how they stand, and the yaws their anti-aim can be built around: what a pattern is learned and matched by
	void CResolver::NoteStance(C_CSPlayer* player, C_AnimationRecord* record) {
		const bool moving = record->m_vecAnimationVelocity.Length2D() > 0.1f && !record->m_bFakeFlicking && !record->m_bInPlace;
		// a landing's first records count as the air: their LBY is the takeoff's, so it says nothing about how they run
		const bool inAir = !(record->m_fFlags & FL_ONGROUND) || g_ResolverData[player->EntIndex()].m_bLanding;
		record->m_Stance = record->m_bFakeWalking ? players::Stance::FakeWalking
			: inAir ? players::Stance::InAir
			: moving ? players::Stance::Moving // crouch-walking too: the walk resolver's, where the LBY is the real
			: record->m_flDuckAmount > 0.5f ? players::Stance::Crouching : players::Stance::Standing;

		auto& from = record->m_References;
		from = {};
		const auto note = [&](players::Reference reference, float yaw) {
			from.yaw[int(reference)] = Math::AngleNormalize(yaw);
			from.known[int(reference)] = true;
		};
		// in the air only when it is a yaw they had there: the ground's says nothing about their head
		if (!inAir || g_ResolverData[player->EntIndex()].m_AirLby.frozen)
			note(players::Reference::Lby, record->m_flLowerBodyYawTarget);
		note(players::Reference::SentYaw, record->m_flNetworkedEyeYaw);
		if (auto local = C_CSPlayer::GetLocalPlayer()) {
			Vector away;
			Math::VectorAngles(record->m_vecOrigin - local->m_vecOrigin(), away);
			note(players::Reference::AwayFromUs, away.y);
		}
		// under this the direction is the last real move's, or noise
		constexpr float DIRECTION_SPEED = 5.f;
		if (record->m_bFakeWalking || (moving && record->m_vecAnimationVelocity.Length2D() > DIRECTION_SPEED))
			note(players::Reference::Movement, record->m_flMoveYaw);
	}

	// a yaw we guessed, not one we saw: what a proven pattern may replace
	bool CResolver::IsGuess(int mode) {
		switch (mode) {
		case EResolverModes::RESOLVE_WALK:
		case EResolverModes::RESOLVE_STAND:
		case EResolverModes::RESOLVE_FREESTAND:
		case EResolverModes::RESOLVE_LAST_LBY:
		case EResolverModes::RESOLVE_BRUTEFORCE:
		case EResolverModes::RESOLVE_AIR:
		case EResolverModes::RESOLVE_FAKEWALK:
			return true;
		default:
			return false;
		}
	}

	void CResolver::ResolveYaw(C_CSPlayer* player, C_AnimationRecord* record)
	{
		record->m_flNetworkedEyeYaw = record->m_angEyeAngles.y;
		record->m_iResolverStep = -1; // set by the rotating modes below
		NoteStance(player, record);

		// they fired on their packet's first command: the server poses the whole packet from it, with no anti-aim on it, and
		// sends that shot's angles, so the networked yaw is the real one. On a later command the hitboxes carry the first
		// one's anti-aim yaw
		if (ShotPosedYaw(record->m_iAfterShot, record->m_iChokeTicks)) {
			record->m_iResolverMode = EResolverModes::RESOLVE_SHOT;
			record->m_resolver_mode = XorStr("shot");
			record->m_resolver_mode2 = XorStr("SHOT");
			player->m_angEyeAngles().y = Math::AngleNormalize(record->m_angEyeAngles.y);
			return;
		}

		float speed = record->m_vecAnimationVelocity.Length();

		if (g_ResolverData[player->EntIndex()].m_bLanding) {
			record->m_iResolverMode = EResolverModes::RESOLVE_AIR; // not the walk: their LBY isn't their real yet
			StoreMove(player, record); // but they ran here: stopping next, they get the last-move guess
		}
		else if ((record->m_fFlags & FL_ONGROUND) && speed > 0.1f && !record->m_bFakeWalking && !record->m_bFakeFlicking && !record->m_bInPlace)
			record->m_iResolverMode = EResolverModes::RESOLVE_WALK;
		else if ((record->m_fFlags & FL_ONGROUND) && record->m_bFakeWalking)
			record->m_iResolverMode = EResolverModes::RESOLVE_FAKEWALK;
		else if ((record->m_fFlags & FL_ONGROUND) && (speed <= 0.1f || record->m_bFakeWalking || record->m_bFakeFlicking || record->m_bInPlace))
			record->m_iResolverMode = EResolverModes::RESOLVE_STAND;
		else
			record->m_iResolverMode = EResolverModes::RESOLVE_AIR;

		// attempt to resolve the player.
		ResolveAngles(player, record);

		// Match pattern: the angle that has hit this player's head in this stance, instead of the guess above. An LBY
		// update found after this still wins, and the override key leaves the normal guess to work from
		float patternYaw;
		if (IsGuess(record->m_iResolverMode) && !g_Vars.rage.override_reoslver.enabled
			&& players::PatternYaw(player->EntIndex(), record->m_Stance, record->m_References, patternYaw)) {
			const int mode = record->m_iResolverMode;
			// the guess is that angle already: its mode and step stay, so a mover's head is still a safe point and a miss
			// moves that rotation on. Not for the modes the ragebot calls unsure (standing, fake walking): there the
			// pattern mode says the head is proven, and its misses rule yaws out of their rotation
			const bool keepsMode = mode == EResolverModes::RESOLVE_WALK || mode == EResolverModes::RESOLVE_AIR
				|| mode == EResolverModes::RESOLVE_LAST_LBY;
			const bool guessAgrees = keepsMode && players::SameAngle(patternYaw, record->m_angEyeAngles.y);
			if (!guessAgrees && mode == EResolverModes::RESOLVE_WALK && players::SameAngle(patternYaw, record->m_flLowerBodyYawTarget)) {
				// a mover's LBY after one miss there: the walk rotation has moved on but the pattern still holds. The walk
				// resolver's own first guess, not a pattern shot, or Force safe point would never fire at it again
				record->m_angEyeAngles.y = record->m_flLowerBodyYawTarget;
				record->m_iResolverStep = 0;
			}
			else if (!guessAgrees) {
				record->m_angEyeAngles.y = patternYaw;
				record->m_iResolverMode = EResolverModes::RESOLVE_PATTERN;
				record->m_iResolverStep = -1; // no guess of the rotation: a hit here must not teach it one
				record->m_resolver_mode = XorStr("pattern");
				record->m_resolver_mode2 = XorStr("PATTERN");
			}
		}

		// write potentially resolved angles.
		player->m_angEyeAngles().y = Math::AngleNormalize(record->m_angEyeAngles.y);
	}

	bool CResolver::ShouldUseFreestand(C_CSPlayer* player, C_AnimationRecord* record) // allows freestanding if not in open
	{
		auto pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal)
			return false;

		if (!player || player->IsDead())
			return false;

		if (player->IsDormant())
			return false;

		// don't resolve if no fake
		bool fake = record->m_iChokeTicks > 1;
		if (!fake)
			return false;

		// externs
		Vector src3D, dst3D, forward, right, up, src, dst;
		float back_two, right_two, left_two;
		CGameTrace tr;
		CTraceFilterSimple filter;

		// get predicted away angle for the player.
		Vector angAway;
		auto m_vecOrigin = player->m_vecOrigin();
		Math::VectorAngles(pLocal->m_vecOrigin() - m_vecOrigin, angAway);

		// angle vectors
		Math::AngleVectors(QAngle(0, angAway.y, 0), forward, right, up);

		// filtering
		filter.SetPassEntity(player);
		src3D = player->GetEyePosition();
		dst3D = src3D + (forward * 100);

		// back engine tracers
		Interfaces::m_pEngineTrace->TraceRay(Ray_t(src3D, dst3D), MASK_SHOT_BRUSHONLY | MASK_OPAQUE_AND_NPCS, &filter, &tr);
		back_two = (tr.endpos - tr.startpos).Length();

		// right engine tracers
		Interfaces::m_pEngineTrace->TraceRay(Ray_t(src3D + right * 35, dst3D + right * 35), MASK_SHOT_BRUSHONLY | MASK_OPAQUE_AND_NPCS, &filter, &tr);
		right_two = (tr.endpos - tr.startpos).Length();

		// left engine tracers
		Interfaces::m_pEngineTrace->TraceRay(Ray_t(src3D - right * 35, dst3D - right * 35), MASK_SHOT_BRUSHONLY | MASK_OPAQUE_AND_NPCS, &filter, &tr);
		left_two = (tr.endpos - tr.startpos).Length();

		// pick side
		if (left_two > right_two) {
			bFacingleft = true;
			bFacingright = false;
			return true;
		}
		else if (right_two > left_two) {
			bFacingright = true;
			bFacingleft = false;
			return true;
		}
		else
			return false;
	}

	// the yaw with the most cover between us and their head (supremacy-style trace); false when nothing blocks
	bool CResolver::CoverYaw(C_CSPlayer* player, float& yaw)
	{
		auto pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal)
			return false;

		constexpr float STEP{ 4.f };
		constexpr float RANGE{ 32.f };

		// best target.
		Vector enemypos = player->GetEyePosition();
		// get best origin based on target.
		auto m_vecOrigin = player->m_vecOrigin();

		// get predicted away angle for the player.
		Vector angAway;
		Math::VectorAngles(pLocal->m_vecOrigin() - m_vecOrigin, angAway);

		// construct vector of angles to test.
		std::vector< AdaptiveAngle > angles{ };
		angles.emplace_back(angAway.y + 180.f);
		angles.emplace_back(angAway.y + 90.f);
		angles.emplace_back(angAway.y - 90.f);

		// start the trace at the your shoot pos.
		Vector start = g_Vars.globals.m_vecFixedEyePosition;

		// see if we got any valid result.
		// if this is false the path was not obstructed with anything.
		bool valid{ false };
		// iterate vector of angles.

		for (auto it = angles.begin(); it != angles.end(); ++it) {
			// compute the 'rough' estimation of where our head will be.
			Vector end{ enemypos.x + std::cos(DEG2RAD(it->m_yaw)) * RANGE,
				enemypos.y + std::sin(DEG2RAD(it->m_yaw)) * RANGE,
				enemypos.z };

			// draw a line for debugging purposes.
			//g_csgo.m_debug_overlay->AddLineOverlay( start, end, 255, 0, 0, true, 0.1f );

			// compute the direction.
			Vector dir = end - start;
			float len = dir.Normalize();

			// should never happen.

			if (len <= 0.f)
				continue;

			// step thru the total distance, 4 units per step.
			for (float i{ 0.f }; i < len; i += STEP) {
				// get the current step position.
				Vector point = start + (dir * i);

				// get the contents at this point.
				int contents = Interfaces::m_pEngineTrace->GetPointContents(point, MASK_SHOT_HULL);

				// contains nothing that can stop a bullet.
				if (!(contents & MASK_SHOT_HULL))
					continue;

				float mult = 1.f;

				// over 65% of the total length.
				if (i > (len * 0.65f))

					mult = 1.25f;

				// over 75% of the total length.
				if (i > (len * 0.75f))

					mult = 1.5f;

				// over 90% of the total length.
				if (i > (len * 0.9f))
					mult = 2.f;

				// append 'penetrated distance'.
				it->m_dist += (STEP * mult);

				// mark that we found anything.
				valid = true;

			}
		}

		// nothing blocks any side: no cover to read, so let the bruteforce rotation guess (it used to pin
		// away +190 here with no mode, so misses were never counted and the same yaw was shot forever)
		if (!valid)
			return false;

		// put the most distance at the front of the container.

		std::sort(angles.begin(), angles.end(),

			[](const AdaptiveAngle& a, const AdaptiveAngle& b) {

				return a.m_dist > b.m_dist;

			});

		yaw = angles.front().m_yaw;
		return true;
	}

	bool CResolver::Freestand(C_CSPlayer* player, C_AnimationRecord* record)
	{
		auto pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal)
			return false;

		// don't resolve if no fake
		bool fake = record->m_iChokeTicks > 1;
		if (!fake)
			return false;

		auto lag_data = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
		if (!lag_data.IsValid())
			return false;

		// three freestand misses: hand over to bruteforce, which skips ruled-out yaws and learns
		if (lag_data->m_iMissedShotsFreestand >= 3)
			return false;

		float bestYaw;
		if (!CoverYaw(player, bestYaw))
			return false;


		// set mode.
		record->m_iResolverMode = EResolverModes::RESOLVE_FREESTAND;
		record->m_resolver_mode = XorStr("freestand");
		record->m_resolver_mode2 = XorStr("FREESTAND");

		// set angles: the covered side first; after a miss the open side, as a player peeking with the real out keeps it
		// there (they told us: "my whole real is peeking" while we shot the covered side), then the sides between
		record->m_iGuessMisses = lag_data->m_iMissedShotsFreestand;
		if (lag_data->m_iMissedShotsFreestand < 1)
			record->m_angEyeAngles.y = bestYaw;
		else if (lag_data->m_iMissedShotsFreestand == 1)
			record->m_angEyeAngles.y = bestYaw + 180.f;
		else if (bFacingright)
			record->m_angEyeAngles.y = bestYaw + 90.f;
		else if (bFacingleft)
			record->m_angEyeAngles.y = bestYaw - 90.f;
		else
			record->m_angEyeAngles.y = bestYaw + 90.f;
		return true;
	}

	void CResolver::ResolveStand(C_CSPlayer* player, C_AnimationRecord* record)
	{
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		// get resolver data.
		auto& lasttick = g_ResolverData[player->EntIndex() - 1];
		auto& data = g_ResolverData[player->EntIndex()];
		float speed = record->m_vecAnimationVelocity.Length();
		int act = record->m_serverAnimOverlays[3].m_nSequence;

		// get records.
		auto anim_data = AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
		
		// get last move time.
		float delta = player->m_flAnimationTime() - g_ResolverData[player->EntIndex()].m_sMoveData.m_flAnimTime;

		// get predicted away angle for the player.
		Vector angAway;
		Math::VectorAngles(local->m_vecOrigin() - player->m_vecOrigin(), angAway);

		// get lag data.
		Encrypted_t<Engine::C_EntityLagData> pLagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		if (!pLagData.IsValid()) {
			return;
		}

		// last-move LBY only counts while it is from this life and close to where they stand now
		data.m_bCollectedValidMoveData = data.m_sMoveData.m_flSimulationTime > 0.f
			&& (data.m_sMoveData.m_vecOrigin - record->m_vecOrigin).Length() <= 128.f
			&& !record->m_bFakeFlicking && !record->m_bFakeWalking;

		// the LBY they stopped with, unless the server updated it since (0.22 s after the stop, or a 1.1 s update) and they
		// aren't a breaker: then that newer LBY is their real, and the run's one stale
		const bool lbyUpdatedSinceStop = data.m_flLbyChangeTime > data.m_sMoveData.m_flSimulationTime;
		float lastMoveYaw;
		const bool hasLastMoveYaw = data.m_LbyTimer.LastMoveYaw(data.m_sMoveData.m_flLowerBodyYawTarget, record->m_flLowerBodyYawTarget,
			lbyUpdatedSinceStop, lastMoveYaw);
		if (data.m_bCollectedValidMoveData && hasLastMoveYaw && !data.m_bBreaksLby && pLagData->m_iMissedShotsLastmove < 1 && delta < 1.1f) // expire last move after 1.1 secs.
		{
			record->m_iResolverMode = EResolverModes::RESOLVE_LAST_LBY;
			record->m_resolver_mode = XorStr("last move 1");
			record->m_resolver_mode2 = XorStr("LAST MOVE 1");
			record->m_angEyeAngles.y = lastMoveYaw;
		}
		else if (data.m_bCollectedValidMoveData && hasLastMoveYaw && !data.m_bBreaksLby && pLagData->m_iMissedShotsLastmove < 1 && delta > 1.1f && !ShouldUseFreestand(player, record)) // if in open.
		{
			record->m_iResolverMode = EResolverModes::RESOLVE_LAST_LBY;
			record->m_resolver_mode = XorStr("last move 2");
			record->m_resolver_mode2 = XorStr("LAST MOVE 2");
			record->m_angEyeAngles.y = lastMoveYaw;
		}
		else
		{
			if (ShouldUseFreestand(player, record) && Freestand(player, record)) // freestand when cover tells us something
				return;

			{
				// one rotation for every standing case: backwards from us, current LBY, the common
				// LBY-breaker deltas, last-move LBY +-35 when known, then facing us (ResolverMath.hpp)
				record->m_iResolverMode = EResolverModes::RESOLVE_BRUTEFORCE;
				record->m_resolver_mode = XorStr("bruteforce");
				record->m_resolver_mode2 = XorStr("BRUTE");
				// the learned guess is a slot id (ResolverMath PickYaw): the rotation starts at it, misses move on from there
				const int step = record->m_iGuessMisses = pLagData->m_iMissedShotsBrute;
				float coverYaw;
				// the cover trace is ~2000 point checks: only where freestand would read cover anyway
				const bool hasCover = ShouldUseFreestand(player, record) && CoverYaw(player, coverYaw);
				record->m_angEyeAngles.y = StandBruteYaw(step, angAway.y, record->m_flLowerBodyYawTarget,
					data.m_bCollectedValidMoveData, data.m_sMoveData.m_flLowerBodyYawTarget, data.m_bBreaksLby, data.m_bFakeOnLby, data.m_bLbyHeld,
					&pLagData->m_RuledOut[RESOLVE_BRUTEFORCE], &record->m_iResolverStep, hasCover, coverYaw, data.m_iMoveStartSide,
					pLagData->m_iLearnedStep[RESOLVE_BRUTEFORCE]);
			}
		}
	}

	// ACT_CSGO_IDLE_TURN_BALANCEADJUST, verified in the 1.36.2.9 client.dll activity registration
	constexpr int ACT_BALANCE_ADJUST = 979;

	// The game's start cycle for a direction tag (1-8, N to NW) of a movement sequence: CBaseAnimating's
	// GetFirstSequenceAnimTag at 0x101a1c20 in the 1.36.2.9 client.dll (thiscall on the player: sequence, tag, a third
	// argument it ignores; ret 0xc). Found through its call in the anim state, which stores the result as the feet
	// cycle (+0x98). It returns in xmm0, not st0, so it is called from inline asm. -1 when the call wasn't found
	static float StartCycle(C_CSPlayer* player, int sequence, int tag) {
		static const uintptr_t function = [] {
			const auto call = Memory::Scan(XorStr("client.dll"), XorStr("E8 ? ? ? ? F3 0F 11 86 98 00 00 00 0F 57 DB"));
			return call ? uintptr_t(call + 5 + *reinterpret_cast<const int32_t*>(call + 1)) : uintptr_t(0);
		}();
		if (!function || !player)
			return -1.f;
		uintptr_t target = function;
		float result;
		__asm {
			push 0
			push tag
			push sequence
			mov ecx, player
			call target
			movss result, xmm0
		}
		return result;
	}

	// When a standing player starts moving, read which side of their standing LBY their feet were on
	// (ResolverMath.hpp MoveStartSide): the stand rotation tries the breaker delta on that side first next time
	void CResolver::LearnMoveStart(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev) {
		if (!prev || !(record->m_fFlags & FL_ONGROUND))
			return;
		const auto& movement = record->m_serverAnimOverlays[6];
		const auto& before = prev->m_serverAnimOverlays[6];
		if (before.m_flWeight > 0.f || before.m_flPlaybackRate > 0.f || movement.m_flPlaybackRate <= 0.f)
			return; // not this update's start: they were already moving, or still aren't
		// a direction from a crawl's velocity is noise (FamilyHook: a 1 u/s nudge must not turn it 10 degrees)
		const Vector& velocity = record->m_vecVelocity;
		if (velocity.Length2D() < 6.f)
			return;
		float cycles[8];
		for (int direction = 0; direction < 8; ++direction)
			if ((cycles[direction] = StartCycle(player, int(movement.m_nSequence), direction + 1)) < 0.f)
				return;
		const int side = MoveStartSide(cycles, movement.m_flCycle - movement.m_flPlaybackRate,
			RAD2DEG(std::atan2(velocity.y, velocity.x)), prev->m_flLowerBodyYawTarget);
		// only a breaker's feet say which side their real stands on; for anyone else it would put LBY +-120 first
		g_ResolverData[player->EntIndex()].m_iMoveStartSide = g_ResolverData[player->EntIndex()].m_bBreaksLby ? side : 0;
		if (!side || !g_ResolverData[player->EntIndex()].m_bBreaksLby)
			return;
		if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_resolver) {
			player_info_t info{};
			Interfaces::m_pEngine->GetPlayerInfo(player->EntIndex(), &info);
			char line[160];
			snprintf(line, sizeof(line), "[resolver] %s started moving: feet stood %s of their LBY (%.0f), stand guesses start there",
				info.szName, side > 0 ? "left" : "right", prev->m_flLowerBodyYawTarget);
			PrintDebugLine(line, Color(160, 200, 255));
			ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
		}
	}

	// moving as the server animates it: every packet writes their LBY
	static bool IsMoving(const C_AnimationRecord* record) {
		return record->m_vecAnimationVelocity.Length() > 0.1f && !record->m_bFakeWalking && !record->m_bFakeFlicking && !record->m_bInPlace;
	}

	void CResolver::DetectLbyBreaker(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev)
	{
		LearnMoveStart(player, record, prev);

		auto& data = g_ResolverData[player->EntIndex()];

		// moving refreshes LBY every tick, so whatever we learned while they stood no longer holds
		const bool moving = IsMoving(record), onGround = record->m_fFlags & FL_ONGROUND;
		// before ResolveYaw: it reads whether the LBY is their real
		const bool seen = prev && !MissedPackets(record->m_flSimulationTime - prev->m_flSimulationTime, Interfaces::m_pGlobalVars->interval_per_tick);
		const bool changed = prev && record->m_flLowerBodyYawTarget != prev->m_flLowerBodyYawTarget;
		const bool airLby = data.m_AirLby.frozen;
		data.m_AirLby.Update(seen, onGround, changed,
			record->m_vecAnimationVelocity.Length2D(), prev ? prev->m_vecAnimationVelocity.Length2D() : 0.f);
		data.m_LbyWrite.Update(seen, onGround, record->m_iChokeTicks, changed);
		data.m_bLanding = onGround && moving && !data.m_LbyWrite.written;
		if (data.m_bLanding)
			data.m_AirLby.frozen = airLby; // still the yaw they had in the air: one of the air guesses
		record->m_LbyTiming = data.m_LbyTimer.Update(player->m_flAnimationTime(), onGround, moving, record->m_flLowerBodyYawTarget, seen,
			// (the first record after dormancy has no velocity: a runner looks still there)
			prev && !prev->m_bIsInvalid && (prev->m_fFlags & FL_ONGROUND) && !IsMoving(prev), prev ? prev->m_flLowerBodyYawTarget : 0.f);
		// the last slowing packets of a stop, and nudges: in place or fake flicking to us, but the server still plays their
		// movement layer, so it moved them. (Not on landing: that packet's first command was in the air, with no LBY write)
		if (onGround && !moving && prev && (prev->m_fFlags & FL_ONGROUND) && record->m_serverAnimOverlays[6].m_flPlaybackRate != 0.f)
			data.m_LbyTimer.Moved(player->m_flAnimationTime());

		if (!onGround || moving) {
			data.m_bBreaksLby = false;
			data.m_iBalanceAdjusts = 0;
			data.m_bFakeOnLby = false;
			data.m_iFakeOnLbyRecords = 0;
			data.m_iStillAdjusts = 0;
			data.m_flAdjustYaw = data.NO_ADJUST_YAW;
			data.m_bLbyHeld = false;
			data.m_flLbyChangeTime = record->m_flSimulationTime;
			return;
		}

		// the server updates a standing LBY within 1.1 s once the body turns > 35 from it, so none for
		// well past that means they hold it there (FamilyHook maintain / lock / lby twist)
		constexpr float LBY_HELD_AFTER = 1.5f;
		// no record before this one (back from dormancy): the time kept is from before we lost them, so it restarts
		const bool lbyChanged = prev && record->m_flLowerBodyYawTarget != prev->m_flLowerBodyYawTarget;
		if (data.m_flLbyChangeTime <= 0.f || !prev || lbyChanged)
			data.m_flLbyChangeTime = record->m_flSimulationTime;
		data.m_bLbyHeld = record->m_flSimulationTime - data.m_flLbyChangeTime > LBY_HELD_AFTER;
		// a new LBY while standing is a new stance (a side switch): the yaws ruled out for the old one no longer
		// say anything, and kept, they excluded the angle that had just become the right one. A breaker's flicks land a
		// degree or two apart: the same stance, and clearing on those lost the list every 1.1 s
		if (lbyChanged && std::abs(Math::AngleNormalize(record->m_flLowerBodyYawTarget - prev->m_flLowerBodyYawTarget)) > 35.f) {
			Encrypted_t<Engine::C_EntityLagData> stanceData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
			if (stanceData.IsValid())
				stanceData->m_RuledOut[RESOLVE_BRUTEFORCE].Clear();
		}

		// runs before ResolveYaw, so the eye yaw is still the one they sent
		constexpr float FAKE_ON_LBY_TOLERANCE = 20.f;
		// a player with no fake sends their LBY too: only once their body has flicked with the sent yaw held still
		const bool fakeOnLby = record->m_iChokeTicks > 1 && !record->m_bFakeWalking && data.m_iStillAdjusts > 0
			&& std::abs(Math::AngleNormalize(record->m_angEyeAngles.y - record->m_flLowerBodyYawTarget)) < FAKE_ON_LBY_TOLERANCE;
		data.m_iFakeOnLbyRecords = fakeOnLby ? data.m_iFakeOnLbyRecords + 1 : 0;
		// several in a row: a jitter or random fake lands within 20 of the LBY about one packet in nine (audit)
		data.m_bFakeOnLby = data.m_bFakeOnLby || data.m_iFakeOnLbyRecords >= 3;
		if (data.m_bFakeOnLby)
			data.m_bBreaksLby = true;

		if (!prev)
			return;

		// the server plays balance adjust whenever the body turns more than ~35 degrees from LBY.
		// A breaker does that on every LBY update; an ordinary player only when they swing their view
		const auto& adjust = record->m_serverAnimOverlays[3];
		const auto& before = prev->m_serverAnimOverlays[3];
		const bool adjusting = adjust.m_flWeight > 0.f && player->GetSequenceActivity(adjust.m_nSequence) == ACT_BALANCE_ADJUST;
		const bool started = adjusting && (before.m_flWeight <= 0.f || adjust.m_nSequence != before.m_nSequence || adjust.m_flCycle < before.m_flCycle);
		if (started) {
			data.m_iStillAdjusts = SentYawHeld(data.m_flAdjustYaw, record->m_angEyeAngles.y) ? data.m_iStillAdjusts + 1 : 0;
			data.m_flAdjustYaw = record->m_angEyeAngles.y;
			// toward "breaker" only when the LBY lands 35+ off the yaw they sent: a player with no fake turning twice
			// played two genuine updates and was marked a breaker, losing their plain LBY guess
			if (std::abs(Math::AngleNormalize(record->m_flLowerBodyYawTarget - record->m_angEyeAngles.y)) > 35.f)
				++data.m_iBalanceAdjusts;
			else
				data.m_iBalanceAdjusts = 0;
			// a balance adjust starting is an LBY update, even one to the same value: a breaker re-flicking to the
			// same LBY was read as holding it after 1.5 s
			data.m_flLbyChangeTime = record->m_flSimulationTime;
			data.m_bLbyHeld = false;
		}

		// Jan 2018 idea: an LBY far from where they faced when they stopped is a flicked one
		const bool farFromLastMove = data.m_bCollectedValidMoveData
			&& std::abs(Math::AngleNormalize(record->m_flLowerBodyYawTarget - data.m_sMoveData.m_flLowerBodyYawTarget)) > 100.f;

		if (adjusting && (farFromLastMove || data.m_iBalanceAdjusts >= 2))
			data.m_bBreaksLby = true;
	}

	void CResolver::PredictBodyUpdates(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev) 
	{
		// the ESP bar counts down to a standing faker's next update; a run or a jump has none to wait for
		g_ResolverData[player->EntIndex()].m_bPredictingUpdates = (record->m_fFlags & FL_ONGROUND) && !IsMoving(record)
			&& record->m_iResolverMode != EResolverModes::RESOLVE_NONE;

		const bool takeoffLby = prev && TakeoffLby(
			!MissedPackets(record->m_flSimulationTime - prev->m_flSimulationTime, Interfaces::m_pGlobalVars->interval_per_tick),
			record->m_fFlags & FL_ONGROUND, record->m_iChokeTicks, record->m_flLowerBodyYawTarget, prev->m_flLowerBodyYawTarget,
			g_ResolverData[player->EntIndex()].m_LbyWrite.written && IsMoving(prev) && IsMoving(record));
		if (record->m_LbyTiming == LbyTiming::NoChange && !takeoffLby)
			return;

		if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_resolver) {
			player_info_t info{};
			Interfaces::m_pEngine->GetPlayerInfo(player->EntIndex(), &info);
			char line[256];
			snprintf(line, sizeof(line), "[resolver] %s: LBY %.0f to %.0f, %s, %s", info.szName, prev->m_flLowerBodyYawTarget,
				record->m_flLowerBodyYawTarget, takeoffLby ? "in the air" : LbyTimingName(record->m_LbyTiming), players::StanceName(record->m_Stance));
			PrintDebugLine(line, Color(160, 200, 255));
			ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
		}

		// a shot record already has the real angle; so does a player with no fake, whose sent yaw is real
		if (record->m_iResolverMode == EResolverModes::RESOLVE_SHOT || record->m_iResolverMode == EResolverModes::RESOLVE_NONE)
			return;

		// The server writes LBY = eye yaw while animating a packet's first command, and lag compensation keeps that one
		// pose for the whole packet. So on the record where the LBY changed their head is AT the LBY, a breaker's too: the
		// flick itself is the pose we hit. Only on the records after it does a breaker's LBY point away from the head
		record->m_iResolverMode = EResolverModes::RESOLVE_LBY_UPDATE;
		record->m_iResolverStep = -1; // seen, no guess of a rotation
		record->m_resolver_mode = XorStr("flick");
		record->m_resolver_mode2 = XorStr("FLICK");
		record->m_angEyeAngles.y = player->m_angEyeAngles().y = record->m_flLowerBodyYawTarget;
	}

	void CResolver::ResolveWalk(C_CSPlayer* player, C_AnimationRecord* record)
	{
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		// apply lby to eyeangles.
		record->m_iResolverMode = EResolverModes::RESOLVE_WALK;
		record->m_resolver_mode = XorStr("moving");
		record->m_resolver_mode2 = XorStr("MOVING");

		// The server animates a moving player on the first command of each packet and sets their LBY to that
		// command's yaw, the same pose lag compensation rewinds to: LBY is the real. Only fakers reach here (no fake
		// is RESOLVE_NONE), so the sent yaw, the old second guess, was always their fake. After a miss the second guess
		// is the LBY of their previous moving update when it differs by 35+ (a real that jitters between packets)
		Encrypted_t<Engine::C_EntityLagData> walkData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		const int walkStep = walkData.IsValid() ? walkData->m_iLearnedStep[RESOLVE_WALK] + walkData->m_iMissedShotsWalk : 0;
		const auto& moveData = g_ResolverData[player->EntIndex()];
		const float previousLby = moveData.m_sMoveData.m_flLowerBodyYawTarget;
		const bool jitters = moveData.m_bCollectedValidMoveData
			&& std::fabs(Math::AngleNormalize(previousLby - record->m_flLowerBodyYawTarget)) > 35.f;
		// after a miss (only real resolver misses count now: lag, prediction and our eye are left out) the LBY wasn't
		// their head, so the rotation moves on instead of repeating it: their previous LBY when it jittered, facing away
		// from us, then either side of the LBY (logs: a mover whose LBY sat at -72 for every update, missed twice on it,
		// hit at LBY -75)
		Vector towardUs;
		Math::VectorAngles(local->m_vecOrigin() - record->m_vecOrigin, towardUs);
		const float lby = record->m_flLowerBodyYawTarget;
		// fixed slots, the slot learned: a deduped list (PickYaw) drops the previous LBY when it doesn't jitter and
		// whichever guesses happen to sit within 35 of each other, so a learned position named a different guess on the
		// next record (audit). A slot that repeats an earlier one passes to the next
		const float slots[5] = { lby, jitters ? previousLby : lby, towardUs.y + 180.f, lby + 90.f, lby - 90.f };
		int slot = 0;
		for (int k = 0; k < 5; ++k) {
			const int candidate = (std::max(walkStep, 0) + k) % 5;
			bool repeat = false;
			for (int earlier = 0; earlier < candidate; ++earlier)
				repeat |= std::abs(std::remainder(slots[candidate] - slots[earlier], 360.f)) < 35.f;
			if (!repeat) {
				slot = candidate;
				break;
			}
		}
		record->m_angEyeAngles.y = std::remainder(slots[slot], 360.f);
		record->m_iResolverStep = slot;
		StoreMove(player, record);
	}

	// they ran on this record: what the standing guesses before it said is over, and the next ones start from here
	void CResolver::StoreMove(C_CSPlayer* player, C_AnimationRecord* record)
	{
		// get lag data.
		Encrypted_t<Engine::C_EntityLagData> pLagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		if (pLagData.IsValid()) {
			pLagData->m_iMissedShotsLBY = 0;
			pLagData->m_iMissedShotsLastmove = 0;
			pLagData->m_iMissedShotsFreestand = 0;
			pLagData->m_iMissedShotsBrute = 0;
			pLagData->m_iMissedShotsDistort = 0;
			pLagData->m_iMissedShots = 0;
			// really moving: where they stood or crept no longer says anything about the head
			pLagData->m_RuledOut[RESOLVE_BRUTEFORCE].Clear();
			pLagData->m_RuledOut[RESOLVE_FAKEWALK].Clear();
		}

		// store the data about the moving player, we need to because it contains crucial info
		// that we will have to later on use in our resolver.
		g_ResolverData[player->EntIndex()].m_sMoveData.m_flAnimTime = player->m_flAnimationTime();
		g_ResolverData[player->EntIndex()].m_sMoveData.m_vecOrigin = record->m_vecOrigin;
		g_ResolverData[player->EntIndex()].m_sMoveData.m_flLowerBodyYawTarget = record->m_flLowerBodyYawTarget;
		g_ResolverData[player->EntIndex()].m_sMoveData.m_flSimulationTime = record->m_flSimulationTime;
		g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData = true;
	}

	void CResolver::ResolveFakewalk(C_CSPlayer* player, C_AnimationRecord* record)
	{
		// a fake-walker creeps while choking, so the server never animates them as moving and their LBY
		// acts like a standing player's. Their real yaw follows the way they walk (ResolverMath.hpp).
		// Logs: 3 fake-walkers missed via stand / flick.
		record->m_iResolverMode = EResolverModes::RESOLVE_FAKEWALK;
		record->m_resolver_mode = XorStr("fakewalk");
		record->m_resolver_mode2 = XorStr("FAKEWALK");

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;
		Vector towardUs;
		Math::VectorAngles(local->m_vecOrigin() - record->m_vecOrigin, towardUs);

		Encrypted_t<Engine::C_EntityLagData> lagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		const int step = record->m_iGuessMisses = lagData.IsValid() ? lagData->m_iMissedShotsFakewalk : 0;
		record->m_angEyeAngles.y = FakewalkYaw(step, record->m_flMoveYaw, record->m_flNetworkedEyeYaw, towardUs.y,
			lagData.IsValid() ? &lagData->m_RuledOut[RESOLVE_FAKEWALK] : nullptr, &record->m_iResolverStep,
			lagData.IsValid() ? lagData->m_iLearnedStep[RESOLVE_FAKEWALK] : -1);
	}

	void CResolver::ResolveAir(C_CSPlayer* player, C_AnimationRecord* record)
	{
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		record->m_iResolverMode = RESOLVE_AIR;
		record->m_resolver_mode = XorStr("air");
		record->m_resolver_mode2 = XorStr("AIR");

		// guesses from their movement and from us (ResolverMath.hpp: NextAirYaw)
		Encrypted_t<Engine::C_EntityLagData> lagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		const int missed = lagData.IsValid() && lagData->m_iMissedShotsAir > 0 ? lagData->m_iMissedAirGuess : -1;
		// under this the direction is a strafe turning round or a jump on the spot, not where they are going. (Such a
		// jumper went to the stand resolver, which starts on their LBY: nothing updates that in the air)
		constexpr float DIRECTION_SPEED = 45.f;
		const bool hasMove = record->m_vecAnimationVelocity.Length2D() >= DIRECTION_SPEED;
		const float moveYaw = RAD2DEG(std::atan2(record->m_vecAnimationVelocity.y, record->m_vecAnimationVelocity.x));
		Vector towardUs;
		Math::VectorAngles(local->m_vecOrigin() - record->m_vecOrigin, towardUs);
		record->m_angEyeAngles.y = NextAirYaw(missed, lagData.IsValid() ? lagData->m_iLearnedStep[RESOLVE_AIR] : -1, towardUs.y,
			hasMove, moveYaw, g_ResolverData[player->EntIndex()].m_AirLby.frozen, record->m_flLowerBodyYawTarget, &record->m_iResolverStep);
	}

	void CResolver::ResolveManual(C_CSPlayer* player, C_AnimationRecord* record, bool bDisallow)
	{
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		// per player: a held side must not leak from one target to the next
		static bool bHasTarget[65] = { };
		static float m_flLastDelta[65] = { };
		static float m_flLastAngle[65] = { };
		const int index = player->EntIndex();

		if (!g_Vars.rage.override_reoslver.enabled) {
			bHasTarget[index] = false;
			return;
		}

		// already resolved (LBY flick, moving): the override must not overwrite it
		if (bDisallow)
			return;

		static std::vector<C_CSPlayer*> pTargets;
		static auto bLastChecked = 0.f;

		// check if we have a player?
		if (bLastChecked != Interfaces::m_pGlobalVars->curtime) {
			// update this.
			bLastChecked = Interfaces::m_pGlobalVars->curtime;
			pTargets.clear();

			// get viewangles.
			QAngle m_vecLocalViewAngles;
			Interfaces::m_pEngine->GetViewAngles(m_vecLocalViewAngles);

			// loop through all entitys.
			const auto m_flNeededFOV = 20.f;
			for (int i{ 1 }; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
				auto entity = reinterpret_cast<C_CSPlayer*>(Interfaces::m_pEntList->GetClientEntity(i));
				if (!entity || entity->IsDead() || entity->IsTeammate(local))
					continue;

				auto AngleDistance = [&](QAngle& angles, const Vector& start, const Vector& end) -> float {
					auto direction = end - start;
					auto aimAngles = direction.ToEulerAngles();
					auto delta = aimAngles - angles;
					delta.Normalize();

					return sqrtf(delta.x * delta.x + delta.y * delta.y);
				};
				// get distance based FOV.
				float m_flBaseFOV = AngleDistance(m_vecLocalViewAngles, local->GetEyePosition(), entity->GetEyePosition());

				// we have a valid target in our FOV.
				if (m_flBaseFOV < m_flNeededFOV) {
					// push back our target.
					pTargets.push_back(entity);
				}
			}
		}

		// we dont have any targets.
		if (pTargets.empty()) {
			bHasTarget[index] = false;
			return;
		}

		auto bFoundPlayer = false;
		// iterate through our targets.
		for (auto& t : pTargets) {
			if (player == t) {
				bFoundPlayer = true;
				break;
			}
		}

		// we dont have one lets exit.
		if (!bFoundPlayer)
			return;

		// get lag data.
		Encrypted_t<Engine::C_EntityLagData> pLagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		if (!pLagData.IsValid()) {
			return;
		}

		// get current viewangles.
		QAngle m_vecViewAngles;
		Interfaces::m_pEngine->GetViewAngles(m_vecViewAngles);

		const auto angAway = Math::CalcAngle(local->GetEyePosition(), player->GetEyePosition()).y;
		auto m_flDelta = Math::AngleNormalize(m_vecViewAngles.y - angAway);

		if (bHasTarget[index] && fabsf(m_vecViewAngles.y - m_flLastAngle[index]) < 0.1f) {
			m_vecViewAngles.y = m_flLastAngle[index];
			m_flDelta = m_flLastDelta[index];
		}

		bHasTarget[index] = true;

		if (g_Vars.rage.override_reoslver.enabled) {
			if (m_flDelta > 1.2f)
				record->m_angEyeAngles.y = angAway + 90.f;
			else if (m_flDelta < -1.2f)
				record->m_angEyeAngles.y = angAway - 90.f;
			else
				record->m_angEyeAngles.y = angAway;
			record->m_bEarlyLby = false; // our user's angle now: a miss there says nothing about that LBY
			// the animation update right after this reads the player's angles, not the record's
			player->m_angEyeAngles().y = record->m_angEyeAngles.y;
		}

		m_flLastAngle[index] = m_vecViewAngles.y;
		m_flLastDelta[index] = m_flDelta;
	}
}
