#include "Resolver.hpp"
#include "ResolverMath.hpp"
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

	// resolver ported from supremacy autismware (p100).

	void CResolver::ResolveAngles(C_CSPlayer* player, C_AnimationRecord* record)
	{
		bool fake = record->m_iChokeTicks > 1;

		if (record->m_iResolverMode == EResolverModes::RESOLVE_WALK && fake)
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

	void CResolver::ResolveYaw(C_CSPlayer* player, C_AnimationRecord* record)
	{
		record->m_flNetworkedEyeYaw = record->m_angEyeAngles.y;
		record->m_iResolverStep = -1; // set by the rotating modes below

		// they fired on the newest command they sent: the angles we got are the shot's aim, with no anti-aim
		// on that tick, so the networked yaw is the real one. A shot on an earlier, choked command doesn't
		// count: the angles we receive then belong to the anti-aim tick after it
		// And only unchoked: the server animates a packet on its first command, so on a choked packet the hitboxes carry
		// that command's anti-aim yaw even when the last one was the shot
		if (record->m_bIsShoting && record->m_iChokeTicks <= 1 && TIME_TO_TICKS(record->m_flShotTime) == TIME_TO_TICKS(record->m_flSimulationTime)) {
			record->m_iResolverMode = EResolverModes::RESOLVE_SHOT;
			record->m_resolver_mode = XorStr("shot");
			record->m_resolver_mode2 = XorStr("SHOT");
			player->m_angEyeAngles().y = Math::AngleNormalize(record->m_angEyeAngles.y);
			return;
		}

		float speed = record->m_vecAnimationVelocity.Length();

		if ((record->m_fFlags & FL_ONGROUND) && speed > 0.1f && !record->m_bFakeWalking && !record->m_bFakeFlicking && !record->m_bInPlace)
			record->m_iResolverMode = EResolverModes::RESOLVE_WALK;
		else if ((record->m_fFlags & FL_ONGROUND) && record->m_bFakeWalking)
			record->m_iResolverMode = EResolverModes::RESOLVE_FAKEWALK;
		else if ((record->m_fFlags & FL_ONGROUND) && (speed <= 0.1f || record->m_bFakeWalking || record->m_bFakeFlicking || record->m_bInPlace))
			record->m_iResolverMode = EResolverModes::RESOLVE_STAND;
		else
			record->m_iResolverMode = EResolverModes::RESOLVE_AIR;

		// attempt to resolve the player.
		ResolveAngles(player, record);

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
		const float lastMoveYaw = lbyUpdatedSinceStop ? record->m_flLowerBodyYawTarget : data.m_sMoveData.m_flLowerBodyYawTarget;
		if (data.m_bCollectedValidMoveData && !data.m_bBreaksLby && pLagData->m_iMissedShotsLastmove < 1 && delta < 1.1f) // expire last move after 1.1 secs.
		{
			record->m_iResolverMode = EResolverModes::RESOLVE_LAST_LBY;
			record->m_resolver_mode = XorStr("last move 1");
			record->m_resolver_mode2 = XorStr("LAST MOVE 1");
			record->m_angEyeAngles.y = lastMoveYaw;
		}
		else if (data.m_bCollectedValidMoveData && !data.m_bBreaksLby && pLagData->m_iMissedShotsLastmove < 1 && delta > 1.1f && !ShouldUseFreestand(player, record)) // if in open.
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
				const int step = pLagData->m_iMissedShotsBrute;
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

	// the server restarts layer 3 on balance adjust at weight 0 and cycle 0 on the tick it updates a
	// standing LBY; any other layer-3 cycle reset (or a repeat of the same restart) is not an update
	static bool FreshBalanceAdjust(C_CSPlayer* player, const C_AnimationRecord* record, const C_AnimationRecord* prev) {
		const auto& layer = record->m_serverAnimOverlays[3];
		const auto& before = prev->m_serverAnimOverlays[3];
		if (player->GetSequenceActivity(layer.m_nSequence) != ACT_BALANCE_ADJUST || layer.m_flWeight != 0.f || layer.m_flCycle != 0.f)
			return false;
		return before.m_nSequence != layer.m_nSequence || before.m_flWeight != layer.m_flWeight || before.m_flCycle != layer.m_flCycle;
	}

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

	void CResolver::DetectLbyBreaker(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev)
	{
		LearnMoveStart(player, record, prev);

		auto& data = g_ResolverData[player->EntIndex()];

		// moving refreshes LBY every tick, so whatever we learned while they stood no longer holds
		const bool moving = record->m_vecAnimationVelocity.Length() > 0.1f && !record->m_bFakeWalking && !record->m_bFakeFlicking && !record->m_bInPlace;
		if (!(record->m_fFlags & FL_ONGROUND) || moving) {
			data.m_bBreaksLby = false;
			data.m_iBalanceAdjusts = 0;
			data.m_bFakeOnLby = false;
			data.m_iFakeOnLbyRecords = 0;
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
		// say anything, and kept, they excluded the angle that had just become the right one
		if (lbyChanged) {
			Encrypted_t<Engine::C_EntityLagData> stanceData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
			if (stanceData.IsValid())
				stanceData->m_RuledOut[RESOLVE_BRUTEFORCE].Clear();
		}

		// runs before ResolveYaw, so the eye yaw is still the one they sent
		constexpr float FAKE_ON_LBY_TOLERANCE = 20.f;
		const bool fakeOnLby = record->m_iChokeTicks > 1 && !record->m_bFakeWalking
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
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		// LBY only updates while the target is on the ground
		if (!(player->m_fFlags() & FL_ONGROUND))
			return;

		// we have no reliable move data, we can't predict
		if (!Engine::g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// a shot record already has the real angle; so does a player with no fake, whose sent yaw is real: a predicted
		// flick would swap it for an LBY up to 35 degrees stale
		if (record->m_iResolverMode == EResolverModes::RESOLVE_SHOT)
			return;
		if (record->m_iResolverMode == EResolverModes::RESOLVE_NONE) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// fake-walkers have their own resolver; their flicks aren't reliable
		if (record->m_bFakeWalking) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// lol
		if (record->m_bFakeFlicking) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			Engine::g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData = false;
			return;
		}

		// get lag data about this player
		Encrypted_t<Engine::C_EntityLagData> pLagData = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
		if (!pLagData.IsValid()) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// an LBY breaker turns the head away on the flick tick, so its LBY is never the real head;
		// after two flick misses stop trusting flicks until they move again (the walk resolver resets this)
		// a held LBY never updates, so a predicted flick would shoot an update that never comes
		if (pLagData->m_iMissedShotsLBY >= 2 || Engine::g_ResolverData[player->EntIndex()].m_bBreaksLby
			|| Engine::g_ResolverData[player->EntIndex()].m_bLbyHeld) {
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// get records.
		auto anim_data = AnimationSystem::Get()->GetAnimationData(player->m_entIndex);

		// inform esp that we're about to be the prediction process
		Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = true;

		// check if the player is walking
		if (record->m_vecVelocity.Length() > 0.1f && !record->m_bFakeWalking) {
			// predict the first flick they have to do after they stop moving
			Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate = player->m_flAnimationTime() + 0.22f;
			Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
			return;
		}

		// anim layer lby break detect thx nugsy.
		if (anim_data->m_AnimationRecord.size() >= 2)
		{
			if (record->m_flLowerBodyYawTarget != prev->m_flLowerBodyYawTarget && player->m_flAnimationTime() < Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate)
			{
				record->m_iResolverMode = EResolverModes::RESOLVE_LBY_UPDATE;
				record->m_resolver_mode = XorStr("distortion");
				record->m_resolver_mode2 = XorStr("DISTORT");
				record->m_angEyeAngles.y = record->m_angLastFlick.y = player->m_angEyeAngles().y = record->m_flLowerBodyYawTarget;
				return;
			}
			
			if (FreshBalanceAdjust(player, record, prev))
			{
				record->m_iResolverMode = EResolverModes::RESOLVE_LBY_UPDATE;
				record->m_resolver_mode = XorStr("flick");
				record->m_resolver_mode2 = XorStr("FLICK");
				// flick just happened, server realigns LBY again 1.1s later
				Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate = player->m_flAnimationTime() + 1.1f;
				record->m_angEyeAngles.y = record->m_angLastFlick.y = player->m_angEyeAngles().y = record->m_flLowerBodyYawTarget;
			}
			else if (player->m_flAnimationTime() >= Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate)
			{
				record->m_iResolverMode = EResolverModes::RESOLVE_LBY_UPDATE;
				record->m_bFlickGuessed = true;
				record->m_resolver_mode = XorStr("flick");
				record->m_resolver_mode2 = XorStr("FLICK");
				Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate = player->m_flAnimationTime() + 1.1f;
				record->m_angEyeAngles.y = record->m_angLastFlick.y = player->m_angEyeAngles().y = record->m_flLowerBodyYawTarget;
			}
		}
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
		Engine::g_ResolverData[player->EntIndex()].m_bPredictingUpdates = false;
		Engine::g_ResolverData[player->EntIndex()].m_flNextBodyUpdate = player->m_flAnimationTime() + 0.22f;

		// get lag data.
		Encrypted_t<Engine::C_EntityLagData> pLagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		if (pLagData.IsValid()) {
			// predict the next time if they stop moving.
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
		const int step = lagData.IsValid() ? lagData->m_iMissedShotsFakewalk : 0;
		record->m_angEyeAngles.y = FakewalkYaw(step, record->m_flMoveYaw, record->m_flNetworkedEyeYaw, towardUs.y,
			lagData.IsValid() ? &lagData->m_RuledOut[RESOLVE_FAKEWALK] : nullptr, &record->m_iResolverStep,
			lagData.IsValid() ? lagData->m_iLearnedStep[RESOLVE_FAKEWALK] : -1);
	}

	void CResolver::ResolveAir(C_CSPlayer* player, C_AnimationRecord* record)
	{
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		// they have barely any speed. 
		if (record->m_vecAnimationVelocity.Length2D() < 45.f)
		{
			record->m_iResolverMode = EResolverModes::RESOLVE_STAND;

			// invoke our stand resolver.
			ResolveStand(player, record);
			return;
		}
		
		record->m_iResolverMode = RESOLVE_AIR;
		record->m_resolver_mode = XorStr("air");
		record->m_resolver_mode2 = XorStr("AIR");

		// guesses from their movement and from us (ResolverMath.hpp: AirYaw)
		Encrypted_t<Engine::C_EntityLagData> lagData = Engine::LagCompensation::Get()->GetLagData(player->EntIndex());
		const int step = lagData.IsValid() ? lagData->m_iMissedShotsAir : 0;
		const float moveYaw = RAD2DEG(std::atan2(record->m_vecAnimationVelocity.y, record->m_vecAnimationVelocity.x));
		Vector towardUs;
		Math::VectorAngles(local->m_vecOrigin() - record->m_vecOrigin, towardUs);
		record->m_angEyeAngles.y = AirYaw(step, moveYaw, towardUs.y, record->m_flLowerBodyYawTarget, &record->m_iResolverStep,
			lagData.IsValid() ? lagData->m_iLearnedStep[RESOLVE_AIR] : -1);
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
			// the animation update right after this reads the player's angles, not the record's
			player->m_angEyeAngles().y = record->m_angEyeAngles.y;
		}

		m_flLastAngle[index] = m_vecViewAngles.y;
		m_flLastDelta[index] = m_flDelta;
	}
}
