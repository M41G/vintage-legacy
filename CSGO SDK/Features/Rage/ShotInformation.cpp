#include "ShotInformation.hpp"
#include <algorithm>
#include "../Visuals/EventLogger.hpp"
#include <sstream>
#include "Autowall.h"
#include "Resolver.hpp"
#include "PlayerList.hpp"
#include "LagCompMath.hpp"
#include "MissMath.hpp"
#include <optional>
#include "TickbaseShift.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Utils/LogSystem.hpp"
#include "../Game/SetupBones.hpp"

namespace Engine
{
	struct C_TraceData {
		bool is_resolver_issue;
		bool is_correct;
	};

	const char* ResolverModeName(int mode) {
		static const char* const NAMES[] = { "none", "walk", "stand", "freestand", "last move", "bruteforce", "air", "lby update", "fakewalk", "shot", "pattern" };
		return mode >= 0 && mode < int(std::size(NAMES)) ? NAMES[mode] : "?";
	}

	// what the yaw we shot at rested on, for the shot log
	const char* ShotRule(const ShotSnapshot& shot) {
		if (shot.ResolverType == EResolverModes::RESOLVE_LBY_UPDATE)
			return (shot.resolve_record.m_iFlags & FL_ONGROUND) ? "seen flick" : "seen takeoff LBY";
		if (shot.ResolverType == EResolverModes::RESOLVE_AIR && shot.resolve_record.m_iResolverStep == AIR_LBY_GUESS)
			return "guess, LBY frozen in the air";
		if (shot.ResolverType == EResolverModes::RESOLVE_AIR && shot.resolve_record.m_iResolverStep < 0)
			return "guess, takeoff LBY for their next packet";
		if (shot.resolve_record.m_bEarlyLby && shot.ResolverType == EResolverModes::RESOLVE_LAST_LBY)
			return "early";
		return shot.ResolverType == EResolverModes::RESOLVE_PATTERN || CResolver::IsGuess(shot.ResolverType) ? "guess" : "sent angles";
	}

	// whom a shot was at, for the log; they may have left since
	std::string ShotName(const ShotSnapshot& shot) {
		player_info_t info{ };
		return Interfaces::m_pEngine->GetPlayerInfo(shot.playerIdx, &info) ? LogName(info.szName) : "a player who left";
	}

	void SayMiss(const ShotSnapshot& shot, const std::string& reason) {
		if (g_Vars.esp.event_resolver)
			ILoggerEvent::Get()->PushEvent(LOG_BAD "Missed " LOG_NAME + ShotName(shot) + LOG_TEXT " due to " LOG_WARN + reason);
	}

	// a shot nobody can judge gets its line too: it used to vanish without a word
	void SayNoResult(const ShotSnapshot& shot, const char* why) {
		if (g_Vars.esp.event_resolver)
			ILoggerEvent::Get()->PushEvent(LOG_TEXT "No result for the shot at " LOG_NAME + ShotName(shot) + LOG_TEXT ": " LOG_WARN + why);
		if (!g_Vars.misc.resolver_debug || !g_Vars.misc.debug_shots)
			return;
		const std::string line = "[shot] " + ShotName(shot) + ": NO RESULT, " + why;
		PrintDebugLine(line.c_str(), Color(160, 200, 255));
		ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line.c_str());
	}

	// the packet that carried a shot (the first sent at or after its command), and the first one the server acknowledged
	// from it on: a snapshot can be lost, or cover two packets
	struct ShotPackets {
		const SentPacket* carrier = nullptr;
		const SentPacket* answer = nullptr;
	};
	ShotPackets FindPackets(const ShotSnapshot& shot) {
		ShotPackets found;
		for (const SentPacket& packet : g_sentPackets)
			if (shot.command && packet.command >= shot.command && (!found.carrier || packet.command < found.carrier->command))
				found.carrier = &packet;
		for (const SentPacket& packet : g_sentPackets)
			if (found.carrier && packet.answered && packet.command >= found.carrier->command && packet.command - found.carrier->command <= 3 * 16
				&& (!found.answer || packet.command < found.answer->command))
				found.answer = &packet;
		return found;
	}

	// how high the server fired from: the bullet's own line, followed back to where we stood. Two impacts far enough apart
	// give that line exactly, spread and all; with one it isn't known
	std::optional<float> ServerEyeZ(const ShotSnapshot& shot, const std::vector<Vector>& impacts) {
		if (shot.pellets || impacts.size() < 2)
			return { };
		const Vector& first = impacts.front();
		const Vector span = impacts.back() - first;
		if (span.Length2D() <= 64.f)
			return { };
		const float along = ((shot.eye_pos.x - first.x) * span.x + (shot.eye_pos.y - first.y) * span.y) / (span.Length2D() * span.Length2D());
		return first.z + span.z * along;
	}

	// how far the bullet passed the aim point, as seen along the aim, units
	struct BulletMiss { float right, up; };
	BulletMiss MissAtTarget(const ShotSnapshot& shot, const Vector& impact) {
		const Vector toAim = shot.AimPoint - shot.eye_pos;
		const Vector aim = toAim.Normalized();
		const Vector landed = (impact - shot.eye_pos).Normalized() * toAim.Length();
		const FlatSplit flat = SplitFlat(landed.x, landed.y, aim.x, aim.y);
		return { flat.right, landed.z * aim.Length2D() - flat.along * aim.z };
	}

	// what our side did wrong, for the screen and for the shot log
	struct FaultText { std::string screen, log; };
	FaultText DescribeFault(OurFault fault, const ShotFacts& facts, float unitsOff) {
		const bool moved = MovedFrom(facts);
		const std::string away = std::to_string(int(std::hypot(facts.movedFlat, facts.movedUp) + 0.5f)) + " units";
		const bool eyeMeasured = fault == OurFault::EyeHeight && facts.eyeOff != 0.f; // else how far the bullet passed the aim
		const std::string off = std::to_string(int((eyeMeasured ? std::fabs(facts.eyeOff) : unitsOff) + 0.5f)) + " units";
		constexpr const char* KEPT = " (resolver guess kept, not counted)";
		switch (fault) {
		case OurFault::HitFirst:
			return { std::string("being hit first " LOG_MUTED) + (moved ? "(it pushed us " + away + ")" : "(it threw off the aim)"),
				"MISS, hit first: a hit on us ran on the server before the shot, " + (moved ? "the server had us " + away + " away" : "the bullet went " + off + " off the aim") + KEPT };
		case OurFault::Position:
			return { "our position " LOG_MUTED "(the server had us " + away + " away)", "MISS, our position: the server had us " + away + " away" + KEPT };
		case OurFault::EyeHeight:
			return { "our eye height " LOG_MUTED "(landing or ducking, " + off + " off)", "MISS, eye height: landing or ducking, " + off + " off" + KEPT };
		default:
			return { "our aim " LOG_MUTED "(" + off + " off)", "MISS, outside the spread cone: the bullet went " + off + " off the aim" + KEPT };
		}
	}

	bool CanHitPlayer(C_LagRecord* pRecord, int iSide, const Vector& vecEyePos, const Vector& vecEnd, int iHitboxIndex) {
		auto hdr = *(studiohdr_t**)pRecord->player->m_pStudioHdr();
		if (!hdr)
			return false;

		auto pHitboxSet = hdr->pHitboxSet(pRecord->player->m_nHitboxSet());

		if (!pHitboxSet)
			return false;

		auto pHitbox = pHitboxSet->pHitbox(iHitboxIndex);

		if (!pHitbox)
			return false;

		bool bIsCapsule = pHitbox->m_flRadius != -1.0f;
		bool bHitIntersection = false;

		CGameTrace tr;

		//Interfaces::m_pDebugOverlay->AddLineOverlay( eyePos, end, 255, 0, 0, false, 5.f );

		matrix3x4_t* pBone = pRecord->GetBoneMatrix();

		Vector vecMin = pHitbox->bbmin.Transform(pBone[pHitbox->bone]);
		Vector vecMax = pHitbox->bbmax.Transform(pBone[pHitbox->bone]);

		bHitIntersection = bIsCapsule ?
			Math::IntersectSegmentToSegment(vecEyePos, vecEnd, vecMin, vecMax, pHitbox->m_flRadius) : Math::IntersectionBoundingBox(vecEyePos, vecEnd, vecMin, vecMax);//( tr.hit_entity == pRecord->player && ( tr.hitgroup >= Hitgroup_Head && tr.hitgroup <= Hitgroup_RightLeg ) || tr.hitgroup == Hitgroup_Gear );

		return bHitIntersection;
	};

	// which ruled-out list a mode's misses feed: every standing mode guesses into the bruteforce rotation
	// (a pattern shot stood in for whichever of them their stance would have used)
	RuledOutYaws* RuledOutFor(C_EntityLagData* lagData, int mode, players::Stance stance) {
		if (mode == EResolverModes::RESOLVE_PATTERN)
			mode = stance == players::Stance::FakeWalking ? EResolverModes::RESOLVE_FAKEWALK
				: stance == players::Stance::Standing || stance == players::Stance::Crouching ? EResolverModes::RESOLVE_BRUTEFORCE
				: EResolverModes::RESOLVE_NONE;
		// not an LBY update: a flick's head sits on the LBY for that record only, so its misses rule out nothing for others
		switch (mode) {
		case EResolverModes::RESOLVE_LAST_LBY: // a fake walker's too, after an early LBY change
			return &lagData->m_RuledOut[stance == players::Stance::FakeWalking ? EResolverModes::RESOLVE_FAKEWALK : EResolverModes::RESOLVE_BRUTEFORCE];
		case EResolverModes::RESOLVE_STAND:
		case EResolverModes::RESOLVE_FREESTAND:
		case EResolverModes::RESOLVE_BRUTEFORCE:
			return &lagData->m_RuledOut[EResolverModes::RESOLVE_BRUTEFORCE];
		case EResolverModes::RESOLVE_FAKEWALK:
			return &lagData->m_RuledOut[EResolverModes::RESOLVE_FAKEWALK];
		default:
			return nullptr;
		}
	}

	// a judged shot for the player list's pattern: a hit on `hitgroup`, or a resolver miss (-1). Only a yaw we
	// guessed, shot at the head, says something about their anti-aim: a body shot crosses most yaws, and an LBY flick, a
	// player with no fake or one who was shooting showed us the yaw. Those count in the table only
	// `provenYaw`: the one yaw the hit point left (null: none, or not clear), better than the guess and good for any part
	void LearnPattern(int playerIndex, const C_LagRecord& record, int hitgroup, int aimedHitbox, bool sameRecord = true, const float* provenYaw = nullptr) {
		const bool guessed = record.m_iResolverMode == EResolverModes::RESOLVE_PATTERN || CResolver::IsGuess(record.m_iResolverMode);
		const bool atHead = aimedHitbox == HITBOX_HEAD && (hitgroup < 0 || hitgroup == Hitgroup_Head);
		players::Learn(playerIndex, record.m_Stance, { provenYaw ? *provenYaw : record.m_flEyeYaw, record.m_References }, hitgroup,
			guessed && sameRecord && (atHead || provenYaw));
	}

	// the target as it stands now, its hitboxes once per body twist: a dead one can't be posed any more when the hit comes in
	TwistPoses PoseTwists(C_CSPlayer* player) {
		constexpr int BODY_YAW = 11;           // pose parameter
		constexpr float BODY_YAW_RANGE = 60.f; // it runs from -60 to 60
		TwistPoses poses;
		auto* const header = player->m_pStudioHdr() ? *(studiohdr_t**)player->m_pStudioHdr() : nullptr;
		auto* const boxes = header ? header->pHitboxSet(player->m_nHitboxSet()) : nullptr;
		if (!boxes)
			return poses;

		const Vector origin = player->m_vecOrigin();
		const float feet = DEG2RAD(player->GetAbsAngles().yaw), c = std::cos(feet), s = std::sin(feet);
		const auto turned = [&](const Vector& v) { return Point3{ v.x * c + v.y * s, v.y * c - v.x * s, v.z }; };

		// only looking: what the drawn model's bones go by is put back after
		float& bodyYaw = player->m_flPoseParameter()[BODY_YAW];
		const float bodyYawBefore = bodyYaw, setupTime = player->m_flLastBoneSetupTime();
		const auto counter = player->m_iMostRecentModelBoneCounter();
		const auto previousMask = player->m_iPrevBoneMask(), mask = player->m_iAccumulatedBoneMask();
		for (int i = 0; i < TWIST_POSES; ++i) {
			alignas(16) static matrix3x4_t bones[128];
			bodyYaw = (PoseTwist(i) + BODY_YAW_RANGE) / (2.f * BODY_YAW_RANGE);
			if (!g_BoneSetup.SetupBonesRebuild(player, bones, 128, BONE_USED_BY_ANYTHING & ~BONE_USED_BY_BONE_MERGE, player->m_flSimulationTime(), BoneSetupFlags::UseCustomOutput))
				break;
			for (int k = 0; k < boxes->numhitboxes; ++k) {
				mstudiobbox_t* const box = boxes->pHitbox(k);
				const matrix3x4_t& bone = bones[box->bone];
				HitShape& shape = poses.pose[i].emplace_back();
				shape.group = box->group;
				shape.radius = box->m_flRadius;
				if (box->m_flRadius > 0.f) {
					shape.a = turned(box->bbmin.Transform(bone) - origin);
					shape.b = turned(box->bbmax.Transform(bone) - origin);
					continue;
				}
				shape.radius = -1.f;
				shape.a = { box->bbmin.x, box->bbmin.y, box->bbmin.z };
				shape.b = { box->bbmax.x, box->bbmax.y, box->bbmax.z };
				matrix3x4_t own;
				own.AngleMatrix(box->m_angAngles, Vector(0.f, 0.f, 0.f));
				const Vector at = Vector(0.f, 0.f, 0.f).Transform(bone);
				const Vector units[3] = { Vector(1.f, 0.f, 0.f), Vector(0.f, 1.f, 0.f), Vector(0.f, 0.f, 1.f) };
				for (int axis = 0; axis < 3; ++axis)
					shape.axis[axis] = turned(units[axis].Transform(own).Transform(bone) - at);
				shape.at = turned(at - origin);
			}
		}
		bodyYaw = bodyYawBefore;
		player->m_flLastBoneSetupTime() = setupTime;
		player->m_iMostRecentModelBoneCounter() = counter;
		player->m_iPrevBoneMask() = previousMask;
		player->m_iAccumulatedBoneMask() = mask;
		return poses;
	}

	// whether the server held their feet toward the record's LBY: standing it turns them there at 100 degrees a second, up to 58
	// away, so not yet right after an LBY change (a flick's own packet has them on the old one), and not once that LBY is overdue
	bool FeetAtLby(int playerIndex, const C_LagRecord& record) {
		constexpr float SETTLED = 0.6f, OVERDUE = 1.5f;
		if (!CResolver::IsGuess(record.m_iResolverMode) && record.m_iResolverMode != EResolverModes::RESOLVE_PATTERN)
			return false; // bots and players with no fake: their LBY isn't timed
		if (record.m_Stance != players::Stance::Standing && record.m_Stance != players::Stance::Crouching)
			return false;
		const float age = record.m_flSimulationTime - g_ResolverData[playerIndex].m_flLbyChangeTime;
		return age >= SETTLED && age <= OVERDUE;
	}

	// the yaws a hit leaves, from the point where the bullet went into them. Nothing: a shotgun, no pose, no impact on them, or
	// they weren't where our record had them
	HitYaw YawFromHit(const ShotSnapshot& shot, const std::vector<Vector>& impacts, int hitgroup) {
		constexpr float ON_THEM = 40.f; // flat, from their origin: an outstretched arm
		constexpr float MOVED = 1.f;
		const auto& record = shot.resolve_record;
		const bool moved = shot.serverSim >= 0.f ? (record.m_bTeleportDistance || record.m_bExtrapolated) && (shot.serverOrigin - record.m_vecOrigin).Length() > MOVED
			: record.m_iPredictedTicks > 0 || record.m_bExtrapolated;
		if (shot.pellets || moved || hitgroup < Hitgroup_Head || hitgroup > Hitgroup_RightLeg)
			return {};
		const float* const lby = shot.feetAtLby ? &record.m_flLowerBodyYaw : nullptr;
		const Vector eye = shot.eye_pos - record.m_vecOrigin;
		for (const Vector& impact : impacts) { // walls on the way have impacts of their own
			const Vector at = impact - record.m_vecOrigin;
			if (at.Length2D() > ON_THEM)
				continue;
			if (const HitYaw hit = SolveHitYaw(shot.poses, { eye.x, eye.y, eye.z }, { at.x, at.y, at.z }, hitgroup, lby); hit.fits)
				return hit;
		}
		return {};
	}

	// ... and for their best backtrack. Not where the yaw was seen (running, an LBY flick, their own shot): the ragebot keeps
	// that record whatever this says. Nor at a predicted position, which is no backtrack, nor aimed at the legs: they barely
	// move with the yaw, so those misses aren't the resolver's and the hits alone would only push a range up
	void LearnBacktrack(const ShotSnapshot& shot, bool hit) {
		const auto& record = shot.resolve_record;
		const bool guessed = record.m_iResolverMode == EResolverModes::RESOLVE_PATTERN || CResolver::IsGuess(record.m_iResolverMode);
		const bool legShot = shot.Hitbox >= HITBOX_RIGHT_THIGH && shot.Hitbox <= HITBOX_LEFT_FOOT;
		if (guessed && !record.m_bResolved && !record.m_bExtrapolated && !legShot)
			players::LearnBacktrack(shot.playerIdx, shot.backtrackTicks, hit);
	}

	// the resolver log's line for a shot at a matched pattern, before that shot itself is learned
	void LogPatternShot(const ShotSnapshot& shot) {
		if (shot.ResolverType != EResolverModes::RESOLVE_PATTERN || !g_Vars.misc.resolver_debug || !g_Vars.misc.debug_resolver)
			return;
		const auto& record = shot.resolve_record;
		const players::Match match = players::PatternMatch(shot.playerIdx, record.m_Stance);
		if (!match.found)
			return; // cleared or switched off since the shot
		static const char* const REFERENCE_NAMES[players::REFERENCE_COUNT] = { "LBY", "away from us", "sent yaw", "movement" };
		player_info_t info{ };
		Interfaces::m_pEngine->GetPlayerInfo(shot.playerIdx, &info);
		char line[256];
		snprintf(line, sizeof(line), "[resolver] %s: pattern used, %s, %s %+.0f (%d proofs of %d agree, %d misses against)",
			info.szName, players::StanceName(record.m_Stance), REFERENCE_NAMES[int(match.reference)], match.offset,
			match.agree, match.proofs, match.against);
		PrintDebugLine(line, Color(160, 200, 255));
		ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
	}

	// bullet-line elimination: turn the aimed hitbox about their origin through every yaw; wherever this
	// bullet would have gone through it, that yaw is wrong. Returns how many yaws it newly ruled out
	int RuleOutCrossedYaws(C_LagRecord* pRecord, const Vector& vecEyePos, const Vector& vecEnd, int hitboxIndex, RuledOutYaws& ruled) {
		constexpr int YAW_STEP = 15;
		auto hdr = *(studiohdr_t**)pRecord->player->m_pStudioHdr();
		if (!hdr)
			return 0;
		auto pHitboxSet = hdr->pHitboxSet(pRecord->player->m_nHitboxSet());
		auto pHitbox = pHitboxSet ? pHitboxSet->pHitbox(hitboxIndex) : nullptr;
		if (!pHitbox || pHitbox->m_flRadius <= 0.0f)
			return 0;

		matrix3x4_t* pBone = pRecord->GetBoneMatrix();
		const Vector origin = pRecord->m_vecOrigin;
		const Vector boxMin = pHitbox->bbmin.Transform(pBone[pHitbox->bone]) - origin;
		const Vector boxMax = pHitbox->bbmax.Transform(pBone[pHitbox->bone]) - origin;
		auto rotate = [&](const Vector& v, float radians) {
			const float c = std::cos(radians), s = std::sin(radians);
			return origin + Vector(v.x * c - v.y * s, v.x * s + v.y * c, v.z);
		};

		float crossed[360 / YAW_STEP];
		int crossedCount = 0;
		for (int yaw = -180; yaw < 180; yaw += YAW_STEP) {
			const float turn = DEG2RAD(Math::AngleNormalize(float(yaw) - pRecord->m_flEyeYaw));
			if (Math::IntersectSegmentToSegment(vecEyePos, vecEnd, rotate(boxMin, turn), rotate(boxMax, turn), pHitbox->m_flRadius))
				crossed[crossedCount++] = float(yaw);
		}
		// crossed at most yaws (a box near their origin: chest, stomach, pelvis): the miss says little about yaw,
		// and adding 18-23 of 24 filled the shared list and hid the real yaw until they moved
		if (crossedCount > (360 / YAW_STEP) / 2)
			return 0;

		const int before = ruled.count;
		for (int i = 0; i < crossedCount; ++i)
			ruled.Add(crossed[i]);
		return ruled.count - before;
	}

	void TraceMatrix(const Vector& vecStart, const Vector& vecEnd, C_LagRecord* pRecord, C_CSPlayer* Player,
		std::vector<C_TraceData>& TracesData, int iSide, bool bDidHit, int iHitboxIndex) {
		auto& TraceData = TracesData.emplace_back();

		pRecord->Apply(Player);

		TraceData.is_resolver_issue = CanHitPlayer(pRecord, iSide, vecStart, vecEnd, iHitboxIndex);
		TraceData.is_correct = TraceData.is_resolver_issue == bDidHit;
	}

	Encrypted_t<C_ShotInformation> C_ShotInformation::Get() {
		static C_ShotInformation instance;
		return &instance;
	}

	void C_ShotInformation::Start() {
		auto netchannel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		if (!netchannel.IsValid()) {
			return;
		}

		// the first snapshot after the server ran a shot shows the target where it was checked. Before the events: they can
		// come with this very snapshot
		for (ShotSnapshot& shot : m_Shapshots) {
			if (shot.ranThere || !shot.command || Interfaces::m_pClientState->m_nCommandAck() < shot.command)
				continue;
			shot.ranThere = true;
			C_CSPlayer* const target = C_CSPlayer::GetPlayerByIndex(shot.playerIdx);
			if (target && target == shot.player && !target->IsDormant()) {
				shot.serverSim = target->m_flSimulationTime();
				shot.serverTime = Interfaces::m_pEngine->GetLastTimeStamp();
				shot.serverOrigin = target->m_vecOrigin();
			}
		}

		ProcessEvents();

		auto latency = netchannel->GetAvgLatency(FLOW_OUTGOING) * 1000.f;

		ExpireSnapshots();
	}

	// shots the server never answered, cleared after a round trip and a packet: from every frame (Start), not only when
	// a game event came in. With the only target dead nothing came until it respawned, and the stale shot meanwhile
	// caught the next real shot's weapon_fire, which then showed as "never fired" (user: it showed on the respawn)
	void C_ShotInformation::ExpireSnapshots() {
		// A shot the server ran answers with weapon_fire about a round trip later (plus what was choked). One that
		// hasn't by then never fired; left in the queue for the full 2.5 s it also kept the list long
		auto shotChannel = Interfaces::m_pEngine->GetNetChannelInfo();
		// a choked shot waits in the packet before it even leaves: up to 15 ticks while fake ducking (logs: "never fired",
		// then the hit 420 ms after the shot)
		const float unfiredLimit = std::min(2.5f, (shotChannel ? shotChannel->GetLatency(FLOW_OUTGOING) + shotChannel->GetLatency(FLOW_INCOMING) : 0.f)
			+ 0.35f + TICKS_TO_TIME(16));
		auto it = this->m_Shapshots.begin();
		while (it != this->m_Shapshots.end()) {
			// unhandled snapshots
			if (std::fabsf(it->time - Interfaces::m_pGlobalVars->realtime) >= (it->fired ? 2.5f : unfiredLimit)) {
				// logged as fired, but the server never sent weapon_fire: it didn't run the attack (its tickbase or
				// gun timing disagreed with our prediction, or it dropped the command)
				// (a death later than the answer was due, a round trip and 16 choked ticks, isn't why)
				if (!it->fired && this->m_diedAt >= it->time && this->m_diedAt - it->time < unfiredLimit - 0.35f)
					SayNoResult(*it, "you died first");
				else if (!it->fired) {
					player_info_t info;
					const bool known = Interfaces::m_pEngine->GetPlayerInfo(it->playerIdx, &info);
					// the packet that carried it and how many commands that was: a server drops the commands past its limit
					int carrier = INT_MAX, before = INT_MIN;
					for (const SentPacket& packet : g_sentPackets) {
						if (packet.command >= it->command && packet.command < carrier)
							carrier = packet.command;
					}
					for (const SentPacket& packet : g_sentPackets)
						if (packet.command != 0 && packet.command < carrier && packet.command > before) // (0: a slot never written)
							before = packet.command;
					char packetNote[96] = "its packet not found";
					if (it->command && carrier != INT_MAX && before != INT_MIN)
						snprintf(packetNote, sizeof(packetNote), "its packet carried %d commands (server limit %d), the shot %d from its end",
							carrier - before, Engine::g_serverCommandLimit, carrier - it->command);
					char line[384];
					snprintf(line, sizeof(line), LOG_WARN "Shot at " LOG_NAME "%s" LOG_WARN " never fired on the server\n" LOG_MUTED "our tickbase %d (%.3f s), gun ready at %.3f s, choked %d, double tap charge %d, %s",
						known ? LogName(info.szName).c_str() : "?", it->tickbase, TICKS_TO_TIME(it->tickbase), it->nextAttack, it->chokedAtShot, it->dtCharged, packetNote);
					ILoggerEvent::Get()->PushEvent(line);
					if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_shots)
						ILogSystem::Get()->Log(XorStr(".resolver"), "[shot] %s: NO RESULT, never fired on the server: our tickbase %d (%.3f s), gun ready at %.3f s, choked %d, double tap charge %d, %s",
							ShotName(*it).c_str(), it->tickbase, TICKS_TO_TIME(it->tickbase), it->nextAttack, it->chokedAtShot, it->dtCharged, packetNote);
				}
				it = this->m_Shapshots.erase(it);
			}
			else {
				it++;
			}
		}
	}

	void C_ShotInformation::ProcessEvents() {
		auto TranslateHitbox = [](int hitbox) -> std::string {
			std::string result = { };
			switch (hitbox) {
			case HITBOX_HEAD:
				result = XorStr("head"); break;
			case HITBOX_NECK:
			case HITBOX_LOWER_NECK:
				result = XorStr("neck"); break;
			case HITBOX_CHEST:
			case HITBOX_LOWER_CHEST:
			case HITBOX_UPPER_CHEST:
				result = XorStr("chest"); break;
			case HITBOX_RIGHT_FOOT:
			case HITBOX_RIGHT_CALF:
			case HITBOX_RIGHT_THIGH:
			case HITBOX_LEFT_FOOT:
			case HITBOX_LEFT_CALF:
			case HITBOX_LEFT_THIGH:
				result = XorStr("leg"); break;
			case HITBOX_LEFT_FOREARM:
			case HITBOX_LEFT_HAND:
			case HITBOX_LEFT_UPPER_ARM:
			case HITBOX_RIGHT_FOREARM:
			case HITBOX_RIGHT_HAND:
			case HITBOX_RIGHT_UPPER_ARM:
				result = XorStr("arm"); break;
			case HITBOX_STOMACH:
			case HITBOX_PELVIS:
				result = XorStr("stomach"); break;
			default:
				result = XorStr("-");
			}

			return result;
		};

		auto FixedStrLength = [](std::string str) -> std::string {
			if ((int)str[0] > 255)
				return XorStr("");

			if (str.size() < 15)
				return str;

			std::string result;
			for (size_t i = 0; i < 15u; i++)
				result.push_back(str.at(i));
			return result;
		};

		if (!this->m_GetEvents) {
			return;
		}

		this->m_GetEvents = false;

		if (this->m_Shapshots.empty()) {
			this->m_Weaponfire.clear();
			return;
		}

		if (this->m_Weaponfire.empty()) {
			return;
		}

		try {
			auto it = this->m_Weaponfire.begin();
			while (it != this->m_Weaponfire.end()) {
				if (this->m_Shapshots.empty() || this->m_Weaponfire.empty()) {
					this->m_Weaponfire.clear();
					break;
				}

				// snapshots get erased (expired, death, weapon switch) and deque erases invalidate iterators,
				// so a stored iterator can point at freed memory; find the snapshot by id instead
				const int wantedId = it->snapshotId;
				auto snapshot = std::find_if(this->m_Shapshots.begin(), this->m_Shapshots.end(),
					[wantedId](const ShotSnapshot& shot) { return shot.id == wantedId; });
				if (snapshot == this->m_Shapshots.end()) {
					it = this->m_Weaponfire.erase(it);
					continue;
				}
				it->snapshot = snapshot;

				// it can't be judged: say why and forget it (one that hurt someone has its "Hit" line already)
				auto Drop = [&](const char* why) {
					if (it->damage.empty())
						SayNoResult(*snapshot, why);
					this->m_Shapshots.erase(snapshot);
					it = this->m_Weaponfire.erase(it);
				};

				auto player = snapshot->player;
				if (!player || player != C_CSPlayer::GetPlayerByIndex(snapshot->playerIdx)) {
					Drop("they left the server");
					continue;
				}

				auto anim_data = AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
				auto& lag_data = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
				if (!anim_data || !lag_data.IsValid()) { // cleared on a new map, or a player lag compensation never tracked
					Drop("they weren't being tracked");
					continue;
				}

				// the impacts can come in the next update, after the weapon_fire
				if (it->impacts.empty()) {
					if (Interfaces::m_pGlobalVars->realtime - snapshot->firedTime < 0.25f) {
						this->m_GetEvents = true;
						++it;
					}
					else
						Drop("it hit nothing within its range"); // the server sends no impact then
					continue;
				}

				// only damage to this shot's target counts: a wallbang that hurts someone else is still a miss on it
				it->damage.erase(std::remove_if(it->damage.begin(), it->damage.end(),
					[&](const auto& hurt) { return hurt.playerIdx != player->m_entIndex; }), it->damage.end());
				auto did_hit = it->damage.size() > 0;

				// A dead target with no damage from this shot can't be judged (someone else killed them). A dead target
				// we did hurt is our kill, and still a hit: it used to be dropped here with the rest, so kills never
				// reached the shot log, the session totals or the hit learning
				const bool targetDead = player->IsDead();
				if (targetDead && !did_hit) {
					Drop("they died before it could be judged");
					continue;
				}

				// last reseived impact
				auto last_impact = it->impacts.back();

				// the trace only feeds the miss branch, and posing a dead player's entity is not worth the risk
				std::vector<C_TraceData> trace_data;
				// the record the server rewound to (ServerRecordIndex), when it isn't the one we aimed at: lag or our
				// timing put the server on another moment, and only a miss on THAT record says the yaw guess was wrong
				// (FamilyHook's miss check: an aimed-record miss alone was blamed on the resolver and ruled out yaws)
				std::optional<C_LagRecord> serverRecord;
				bool serverRecordGone = false; // the server had one we no longer keep
				if (it->snapshot->serverEvalTime >= 0.f && !lag_data->m_History.empty()) {
					constexpr int MAX_HISTORY = 64;
					float simTimes[MAX_HISTORY];
					bool brokeFromOlder[MAX_HISTORY];
					const int count = std::min<int>(int(lag_data->m_History.size()), MAX_HISTORY);
					for (int i = 0; i < count; ++i) {
						simTimes[i] = lag_data->m_History[i].m_flSimulationTime;
						brokeFromOlder[i] = lag_data->m_History[i].m_bTeleportDistance;
					}
					const int after = it->snapshot->serverSim < 0.f ? 0
						: RecordsAfterShot(simTimes, count, it->snapshot->serverSim, Interfaces::m_pGlobalVars->interval_per_tick);
					// (all of them newer: a lag breaker in the air, whose older records are dropped. Then its origin decides, below)
					const int index = after == count ? 0 : after + ServerRecordIndex(simTimes + after, brokeFromOlder + after, count - after, it->snapshot->serverEvalTime);
					serverRecordGone = after == count;
					const auto& picked = lag_data->m_History[index];
					if (after < count && std::fabs(picked.m_flSimulationTime - it->snapshot->resolve_record.m_flSimulationTime) > Interfaces::m_pGlobalVars->interval_per_tick * 0.5f)
						serverRecord = picked;
				}
				if (!targetDead) {
					C_BaseLagRecord backup;
					backup.Setup(player);
					TraceMatrix(it->snapshot->eye_pos, last_impact, &it->snapshot->resolve_record, player, trace_data, 0, did_hit, it->snapshot->Hitbox);
					if (serverRecord)
						TraceMatrix(it->snapshot->eye_pos, last_impact, &*serverRecord, player, trace_data, 0, did_hit, it->snapshot->Hitbox);
					backup.Apply(player);
				}

				g_Vars.globals.m_iFiredShots++;
				LogPatternShot(*it->snapshot);
				const auto [carrier, answer] = FindPackets(*it->snapshot);

				// one line per shot for tuning the resolver: console + log.resolver in the game folder
				auto LogShotDebug = [&](const std::string& outcome) {
					if (!g_Vars.misc.resolver_debug || !g_Vars.misc.debug_shots)
						return;

					const auto& shot = *it->snapshot;
					const auto& record = shot.resolve_record;
					player_info_t info{ };
					const bool known = Interfaces::m_pEngine->GetPlayerInfo(shot.playerIdx, &info);

					// where the bullet went against where we aimed: the angle, and the gap at the target.
					// Inside the cone is real spread; outside it something moved the bullet (eye position, angles)
					const Vector toAim = shot.AimPoint - shot.eye_pos;
					const Vector aimDir = toAim.Normalized();
					const Vector hitDir = (last_impact - shot.eye_pos).Normalized();
					const float offDeg = RAD2DEG(acosf(std::clamp(aimDir.Dot(hitDir), -1.f, 1.f)));
					const float offUnits = hitDir.Cross(toAim).Length();
					const float coneDeg = RAD2DEG(atanf(shot.cone));
					// an impact well short of the target (a wall near us) turns tiny start-point differences
					// into big angles, so the cone test only means something when the bullet got near the target
					const bool impactNearTarget = (last_impact - shot.eye_pos).Length() >= toAim.Length() * 0.5f;
					const char* verdict = !impactNearTarget ? "n/a (bullet stopped well short of the target)"
						: offDeg <= coneDeg * 1.1f ? "inside cone (real spread)"
						: offUnits <= 2.5f ? "outside cone, but within 2.5 units at the target (close range)" : "OUTSIDE cone (aim or eye position off)";

					const float speed = record.m_vecVelocity.Length2D();

					// running per-mode tally for this session; spread and wall misses aren't the resolver's fault
					static int modeHits[EResolverModes::RESOLVE_PATTERN + 1] = { }, modeMisses[std::size(modeHits)] = { };
					const size_t mode = std::min<size_t>(shot.ResolverType, std::size(modeHits) - 1);
					if (outcome.rfind("HIT", 0) == 0)
						++modeHits[mode];
					else if (outcome.rfind("MISS, resolver", 0) == 0)
						++modeMisses[mode];
					std::string session;
					for (size_t m = 0; m < std::size(modeHits); ++m) {
						if (!modeHits[m] && !modeMisses[m])
							continue;
						session += std::string(session.empty() ? "" : ", ") + ResolverModeName(m)
							+ " " + std::to_string(modeHits[m]) + "/" + std::to_string(modeHits[m] + modeMisses[m]);
					}

					char backtrackNote[192];
					// a lag breaker: where we aimed them against where the server had them as it ran the shot. Off by much is a
					// miss of its own, apart from the resolver
					C_CSPlayer* const target = C_CSPlayer::GetPlayerByIndex(shot.playerIdx);
					const float predictionOff = shot.serverSim >= 0.f ? (shot.serverOrigin - record.m_vecOrigin).Length()
						: target && !target->IsDormant() ? (target->m_vecOrigin() - record.m_vecOrigin).Length() : -1.f;
					if (record.m_iPredictedTicks > 0)
						snprintf(backtrackNote, sizeof(backtrackNote), "lag breaker: aimed %d ticks ahead, where their next packet puts them; "
							"the server had them %.0f units from there", record.m_iPredictedTicks, predictionOff);
					else if (record.m_bTeleportDistance)
						snprintf(backtrackNote, sizeof(backtrackNote), "lag breaker: aimed at their newest packet; the server had them %.0f units "
							"from there", predictionOff);
					else if (record.m_bExtrapolated)
						snprintf(backtrackNote, sizeof(backtrackNote), "past the server's limit, aimed %.0f ms ahead along their movement", -shot.lagCompMargin * 1000.f);
					else
						snprintf(backtrackNote, sizeof(backtrackNote), "%.0f ms inside the server's limits", shot.lagCompMargin * 1000.f);

					// the entity's own LBY field beside the record's: the same value, unless they updated it since the record
					C_CSPlayer* const logged = C_CSPlayer::GetPlayerByIndex(shot.playerIdx);
					const float entityLby = logged ? logged->m_flLowerBodyYawTarget() : 0.f;

					// splits "server answered" into our side (choked), the trip, and the wait for the events: those are reliable
					// data, and the next part of them only comes once we acknowledge the last, which our choking delays
					char sentNote[96] = "packet not found";
					if (carrier && answer)
						snprintf(sentNote, sizeof(sentNote), "packet left %.0f ms after the shot, acknowledged %.0f ms after it",
							(carrier->time - shot.time) * 1000.f, (answer->answeredAt - shot.time) * 1000.f);
					else if (carrier)
						snprintf(sentNote, sizeof(sentNote), "packet left %.0f ms after the shot", (carrier->time - shot.time) * 1000.f);

					char theirShot[64] = "";
					if (record.m_iAfterShot >= 0)
						snprintf(theirShot, sizeof(theirShot), ", they shot %d commands before its end", record.m_iAfterShot);

					char line[1600];
					snprintf(line, sizeof(line),
						"[shot] %s%s: %s (aimed %s, expected %d, %d hp)\n"
						"   you: speed %.0f of %.0f accurate, %s, eye height %.1f (unpulled %.1f, choked %d, landing flag %d, anim duck %.3f), on ground %d ticks, gun mode %d, penalty %.4f, hit chance %.0f%%, cone %.2f deg, bullet %.2f deg / %.1f units off aim, stopped at %.0f of %.0f units: %s\n"
						"   target: resolver %s (%s), choke %d%s, backtrack %d ticks, %s, %s, duck %.2f | pitch %.1f, sent yaw %.1f, our guess %.1f, lby %.1f (entity field %.1f), body %.1f, last update moved %.0f units, LBY breaker %s (%d balance adjusts%s) | misses lby %d last-move %d freestand %d brute %d air %d walk %d fakewalk %d | double tap %s\n"
						"   backtrack: %s, latency %.0f ms, lerp %.0f ms | session hits per resolver: %s\n"
						"   timing: hitscan %.2f ms on the shot tick (%d points, %d targets) | shootable %d ticks (%.0f ms) before firing: %d gun not ready, %d slowing down, %d hit chance, %d eye height, %d for the body | %s, server answered %.0f ms after the shot",
						known ? info.szName : "?", known && info.fakeplayer ? " (bot)" : "", outcome.c_str(),
						TranslateHitbox(shot.Hitbox).c_str(), shot.m_nSelectedDamage, shot.health,
						shot.speed, shot.accurateSpeed, shot.scoped ? "scoped" : "unscoped", shot.eyeHeight, shot.viewHeight, shot.chokedAtShot, int(shot.landFlag), shot.animDuck, shot.groundTicks, shot.weaponMode, shot.penalty,
						shot.hitchance, coneDeg, offDeg, offUnits, (last_impact - shot.eye_pos).Length(), toAim.Length(), verdict,
						ResolverModeName(shot.ResolverType), ShotRule(shot), record.m_iChokeTicks, theirShot, shot.backtrackTicks,
						speed < 1.f ? "standing" : speed < 100.f ? "walking" : "running",
						(record.m_iFlags & FL_ONGROUND) ? "on ground" : "in air", record.m_flDuckAmount,
						record.m_flEyePitch, record.m_flNetworkedEyeYaw, record.m_flEyeYaw, record.m_flLowerBodyYaw,
						entityLby, record.m_flAbsRotation, shot.updateMove,
						Engine::g_ResolverData[shot.playerIdx].m_bBreaksLby ? "yes" : "no", Engine::g_ResolverData[shot.playerIdx].m_iBalanceAdjusts,
						Engine::g_ResolverData[shot.playerIdx].m_bFakeOnLby ? ", fake on LBY"
							: Engine::g_ResolverData[shot.playerIdx].m_bLbyHeld ? ", LBY held" : "",
						lag_data->m_iMissedShotsLBY, lag_data->m_iMissedShotsLastmove, lag_data->m_iMissedShotsFreestand,
						lag_data->m_iMissedShotsBrute, lag_data->m_iMissedShotsAir, lag_data->m_iMissedShotsWalk, lag_data->m_iMissedShotsFakewalk,
						shot.doubleTap ? "yes" : "no",
						backtrackNote, shot.latency * 1000.f, g_Vars.globals.m_lerp * 1000.f,
						session.empty() ? "none yet" : session.c_str(),
						shot.scanMs, shot.scanPoints, shot.scanTargets,
						shot.waitTicks, shot.waitTicks * Interfaces::m_pGlobalVars->interval_per_tick * 1000.f,
						shot.waitGun, shot.waitSpeed, shot.waitHitchance, shot.waitEye, shot.waitBody, sentNote,
						(Interfaces::m_pGlobalVars->realtime - shot.time) * 1000.f);

					PrintDebugLine(line, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);

					char aimPoint[64] = "   aim point: centre";
					if (shot.pointScale >= 0.f)
						snprintf(aimPoint, sizeof(aimPoint), "   aim point: edge, scale %.0f%%", shot.pointScale * 100.f);
					PrintDebugLine(aimPoint, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", aimPoint);

					char extra[680];
					snprintf(extra, sizeof(extra), "   autostop: %s\n   walls: %s\n   peek: %s", shot.stopNote, shot.wallNote, shot.peekNote);
					PrintDebugLine(extra, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", extra);

					// a lag breaker's timing: the server time from their packet to our shot, as counted and as it was (up to the
					// snapshot that acknowledged it), what their own clock would have said, and how our prediction does on them
					if (record.m_bTeleportDistance) {
						const float tick = Interfaces::m_pGlobalVars->interval_per_tick;
						const float ran = RanOnServer(record.m_flSimulationTime, record.m_flRealTime);
						char was[128] = "not known", replay[96] = "not tested";
						if (shot.serverSim >= 0.f) {
							const Vector error = shot.serverOrigin - record.m_vecOrigin;
							const FlatSplit off = SplitFlat(error.x, error.y, record.m_vecVelocity.x, record.m_vecVelocity.y);
							snprintf(was, sizeof(was), "%.1f, their packet there %d ticks newer, along %+.0f right %+.0f up %+.0f",
								(shot.serverTime - ran) / tick, int(std::lround((shot.serverSim - record.m_flSimulationTime) / tick)) - record.m_iPredictedTicks,
								off.along, off.right, error.z);
						}
						if (record.m_bReplayed) {
							const Vector& error = record.m_vecReplayOff;
							const FlatSplit off = SplitFlat(error.x, error.y, record.m_vecVelocity.x, record.m_vecVelocity.y);
							snprintf(replay, sizeof(replay), "along %+.0f right %+.0f up %+.0f", off.along, off.right, error.z);
						}
						char breaker[420];
						snprintf(breaker, sizeof(breaker), "   breaker: packets of %d ticks (before: %d), their clock %+.1f ticks from the snapshot | ticks from "
							"their packet to our shot: counted %.1f, by their clock %.1f, was %s | their last packet predicted: %s",
							record.m_iLaggedTicks, record.m_iPrevTicks, (record.m_flSimulationTime - record.m_flRealTime) / tick, record.m_flShotElapsed / tick,
							(record.m_flShotElapsed + ran - record.m_flSimulationTime) / tick, was, replay);
						PrintDebugLine(breaker, Color(160, 200, 255));
						ILogSystem::Get()->Log(XorStr(".resolver"), "%s", breaker);
					}

					// every impact the server sent for this shot, in order: distance from our eye and degrees off the aim
					// line. The verdict uses only the last; a bullet far off the aim at short range (logs: 21.9 deg, 51
					// units) can't tell a teammate in the way from another bullet's impact or a different shot angle
					char impactsLine[480];
					int used = snprintf(impactsLine, sizeof(impactsLine), "   impacts:");
					const Vector aimLine = (shot.AimPoint - shot.eye_pos).Normalized();
					for (const Vector& impact : it->impacts) {
						if (used >= int(sizeof(impactsLine)) - 24)
							break;
						const Vector toImpact = impact - shot.eye_pos;
						const float off = RAD2DEG(acosf(std::clamp(aimLine.Dot(toImpact.Normalized()), -1.f, 1.f)));
						used += snprintf(impactsLine + used, sizeof(impactsLine) - used, " %.0fu/%.1fdeg", toImpact.Length(), off);
					}
					PrintDebugLine(impactsLine, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", impactsLine);

					// did the server have us where we aimed from: its origin against our prediction on the packet that carried
					// the shot. Behind our movement with a modifier under 1 and a hit before the answer: slowed by that hit while
					// the shot was in flight. Growing with repeats: the server ran our last command again (CommandCredit).
					// Neither: commands lost, likelier with incoming loss (the client can't measure its own). About 0 with the bullet sideways: the angle, not the position
					// (none of these count against the resolver: a bullet outside the cone never does, below)
					{
						char position[224] = "not measured (no snapshot answered its packet)";
						if (answer) {
							const FlatSplit off = SplitFlat(answer->error.x, answer->error.y, answer->velocity.x, answer->velocity.y);
							snprintf(position, sizeof(position), "server minus predicted at cmd %d (shot %d): along %+.1f right %+.1f up %+.1f | velocity %.0f | modifier %.2f",
								answer->command, shot.command, off.along, off.right, answer->error.z, answer->velocity.Length2D(), answer->modifier);
						}
						char packetNote[192] = "packet not found";
						if (carrier)
							snprintf(packetNote, sizeof(packetNote), "packet %d cmds, %.0f ms since the last send, credit %d left, repeats %d of move %.0f/%.0f",
								carrier->commands, carrier->sinceLast * 1000.f, carrier->server.credit, carrier->server.repeats,
								carrier->server.forward, carrier->server.side);
						char hits[128] = " none";
						int written = 0;
						for (const HitOnUs& hit : g_hitsOnUs)
							if (hit.time > shot.time - 1.f && hit.time <= Interfaces::m_pGlobalVars->realtime)
								written += snprintf(hits + written, sizeof(hits) - written, " %+.0f ms (%d dmg)", (hit.time - shot.time) * 1000.f, hit.damage);
						const BulletMiss miss = MissAtTarget(shot, last_impact);
						const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
						char originLine[768];
						snprintf(originLine, sizeof(originLine), "   origin: %s | %s | incoming loss %.0f%% | hits on us:%s | bullet %+.1f right %+.1f up of the aim",
							position, packetNote, channel ? channel->GetAvgLoss(FLOW_INCOMING) * 100.f : 0.f, hits, miss.right, miss.up);
						PrintDebugLine(originLine, Color(160, 200, 255));
						ILogSystem::Get()->Log(XorStr(".resolver"), "%s", originLine);
					}

					// Where the server really fired from: the bullet's own line, followed back to where we stood. Two impacts
					// far enough apart give that line exactly (spread and all); one impact is followed back along the angle
					// we sent, so spread adds up to the +- shown. Beside it, what each model predicted: the eye we aimed from
					// (pulled toward this tick's head) and the packet-pose model (Movement.cpp). The data to pick a formula by
					if (!it->impacts.empty()) {
						const Vector& first = it->impacts.front();
						const Vector& last = it->impacts.back();
						const Vector span = last - first;
						float measuredZ = 0.f, uncertainty = 0.f;
						const char* method = "";
						if (const auto exact = ServerEyeZ(shot, it->impacts)) {
							measuredZ = *exact;
							uncertainty = 0.5f;
							method = "two impacts";
						}
						else if (aimLine.Length2D() > 0.05f) {
							const float flat = Vector(last.x - shot.eye_pos.x, last.y - shot.eye_pos.y, 0.f).Length();
							measuredZ = last.z - aimLine.z / aimLine.Length2D() * flat;
							uncertainty = flat * shot.cone;
							method = "one impact and the sent angle";
						}
						if (method[0]) {
							const float originZ = shot.eye_pos.z - shot.eyeHeight;
							char eyeLine[768]; // the line runs to ~590 characters
							snprintf(eyeLine, sizeof(eyeLine),
								"   eye: server fired from %.1f +-%.1f (%s) | aimed from %.1f (off by %+.1f) | packet-pose model %.1f (off by %+.1f) | unpulled %.1f"
								" | our legs %.1f (off by %+.1f), %s after %d matches: land cycle %.2f weight %.2f, run %.2f, strafe %.2f"
								" | on ground %d ticks, choked %d, landing flag %d, land layer cycle %.2f weight %.2f, head now %.1f, head at packet start %.1f"
								" | last jump %d ticks in the air, landed at %.0f u/s",
								measuredZ - originZ, uncertainty, method, shot.eyeHeight, shot.eyeHeight - (measuredZ - originZ),
								shot.packetPoseEyeHeight, shot.packetPoseEyeHeight - (measuredZ - originZ), shot.viewHeight,
								shot.legsEyeHeight, shot.legsEyeHeight - (measuredZ - originZ), shot.legsTrusted ? "used" : "not used", shot.legsAgreed,
								shot.legs.landCycle, shot.legs.landWeight, shot.legs.runWeight, shot.legs.strafeWeight,
								shot.groundTicks, shot.chokedAtShot, int(shot.landFlag), shot.landCycle, shot.landWeight, shot.headNow, shot.headPacket,
								shot.landAirTicks, shot.landFallSpeed);
							PrintDebugLine(eyeLine, Color(160, 200, 255));
							ILogSystem::Get()->Log(XorStr(".resolver"), "%s", eyeLine);
						}

						// Does the server roll spread from our command's seed? server.dll does only with sv_usercmd_custom_random_seed 0;
						// at its default 1 it hashes its own clock and RNG per command. Two impacts give the bullet's true line, the
						// sent angle is the aim line: their gap against the roll our seed predicts settles it on this server
						// (shot.seed is -1 for guns and settings the check can't judge: Ragebot, where the snapshot is filled)
						const Vector bulletLine = span.Normalized();
						if (it->impacts.size() >= 2 && span.Length() > 64.f && shot.seed >= 0 && !shot.retroMoved
							&& std::fabs(bulletLine.Dot(aimLine)) > 0.9f) { // impacts not on our bullet's line (another bullet's): skip
							// per server: they can differ in sv_usercmd_custom_random_seed
							static int seedChecked = 0, seedMatched = 0;
							static std::string seedServer;
							const auto* channel = Interfaces::m_pEngine->GetNetChannelInfo();
							const std::string server = channel ? channel->GetAddress() : "";
							if (server != seedServer)
								seedServer = server, seedChecked = seedMatched = 0;
							Vector aimCopy = aimLine;
							QAngle aimAngles = aimCopy.ToEulerAngles();
							Vector right, up;
							const Vector forward = aimAngles.ToVectors(&right, &up);
							const Vector& bullet = bulletLine;
							const float mx = bullet.Dot(right) / bullet.Dot(forward), my = bullet.Dot(up) / bullet.Dot(forward);
							const auto& roll = g_Vars.globals.SpreadRandom[shot.seed];
							const float px = std::cos(roll.flRandPi1) * roll.flRand1 * shot.inaccuracy + std::cos(roll.flRandPi2) * roll.flRand2 * shot.spread;
							const float py = std::sin(roll.flRandPi1) * roll.flRand1 * shot.inaccuracy + std::sin(roll.flRandPi2) * roll.flRand2 * shot.spread;
							const float gapDeg = RAD2DEG(std::hypot(mx - px, my - py));
							const float mirrorDeg = RAD2DEG(std::min({ std::hypot(mx + px, my - py), std::hypot(mx - px, my + py), std::hypot(mx + px, my + py) }));
							const float tolerance = std::max(0.01f, RAD2DEG(shot.cone) * 0.15f);
							const bool matched = gapDeg <= tolerance;
							seedChecked++;
							seedMatched += matched;
							char seedLine[320];
							snprintf(seedLine, sizeof(seedLine),
								"   seed: our seed %d predicted %.3f deg, the bullet went %.3f deg, %.3f apart (mirrored %.3f) of a %.2f deg cone: %s | %d of %d matched on this server",
								shot.seed, RAD2DEG(std::hypot(px, py)), RAD2DEG(std::hypot(mx, my)), gapDeg, mirrorDeg, RAD2DEG(shot.cone),
								matched ? "MATCH (this server rolls from our seed)" : mirrorDeg <= tolerance ? "match only mirrored (sign mix-up on our side)"
								: "no match (the server's own seed)", seedMatched, seedChecked);
							PrintDebugLine(seedLine, Color(160, 200, 255));
							ILogSystem::Get()->Log(XorStr(".resolver"), "%s", seedLine);
						}
					}
				};

				if (!did_hit) {
					auto aimpoint_distance = it->snapshot->eye_pos.Distance(it->snapshot->AimPoint) - 32.f;
					auto impact_distance = it->snapshot->eye_pos.Distance(last_impact);
					float aimpoint_lenght = it->snapshot->AimPoint.Length();
					float impact_lenght = last_impact.Length();

					auto td = &trace_data[0];
					// with the server on another record, its trace decides: crossing that record's hitbox and still missing
					// is the resolver's; crossing only ours means the server shot a moment we didn't aim at
					const bool otherRecord = trace_data.size() > 1;
					const bool resolverIssue = otherRecord ? trace_data[1].is_resolver_issue : td->is_resolver_issue;
					const bool lagMiss = otherRecord && td->is_resolver_issue && !trace_data[1].is_resolver_issue;
					C_LagRecord* judgedRecord = otherRecord ? &*serverRecord : &it->snapshot->resolve_record;

					// legs barely move when the body turns, so a leg-aimed miss says little about the yaw guess
					const bool legShot = it->snapshot->Hitbox >= HITBOX_RIGHT_THIGH && it->snapshot->Hitbox <= HITBOX_LEFT_FOOT;

					// a bullet that reached the target outside the spread cone left from somewhere other than where we
					// aimed from (our eye: fake duck, landing): not the resolver's guess. Counted against it, it moved the
					// next shot onto a worse guess (logs: fake duck shot "OUTSIDE cone" turned walk 0/7)
					const Vector toAimMiss = it->snapshot->AimPoint - it->snapshot->eye_pos;
					const bool reachedTarget = (last_impact - it->snapshot->eye_pos).Length() >= toAimMiss.Length() * 0.5f;
					const float offMiss = RAD2DEG(acosf(std::clamp(toAimMiss.Normalized().Dot((last_impact - it->snapshot->eye_pos).Normalized()), -1.f, 1.f)));
					// and far off at the target, not only in angle: point blank a 2-unit miss is 3 degrees, far outside a
					// 0.2-degree cone, though an eye that close to right changes nothing (logs: 38 units, 2 units off)
					const float offMissUnits = (last_impact - it->snapshot->eye_pos).Normalized().Cross(toAimMiss).Length();
					const bool offAim = reachedTarget && offMiss > RAD2DEG(atanf(it->snapshot->cone)) * 1.1f && offMissUnits > MISS_UNITS;

					// our side first: with us, our eye or our aim off, the bullet's line says nothing about their yaw
					ShotFacts facts;
					facts.offAim = offAim;
					const BulletMiss bulletMiss = MissAtTarget(*it->snapshot, last_impact);
					facts.offRight = bulletMiss.right;
					facts.offUp = bulletMiss.up;
					const Vector bullet = last_impact - it->snapshot->eye_pos;
					// (nor on a double tap: its extra commands ran after the shot and carried us on)
					if (answer && !it->snapshot->dtCharged && LeftAimLine(toAimMiss.Normalized().Cross(bullet).Length(), it->snapshot->cone, bullet.Length())) {
						facts.movedFlat = answer->error.Length2D();
						facts.movedUp = answer->error.z;
					}
					facts.hitFirst = it->snapshot->hitFirst;
					facts.eyeMoving = it->snapshot->landFlag || it->snapshot->animDuck > 0.f || it->snapshot->groundTicks == 0;
					if (const auto serverEye = ServerEyeZ(*it->snapshot, it->impacts))
						facts.eyeOff = it->snapshot->eye_pos.z - *serverEye;
					const OurFault fault = JudgeOurSide(facts);

					// we shot a guessed position (a lag breaker's next packet, or extrapolated past the limit) and the server
					// had them well away from it: the guess was the position's, not the yaw's
					const auto& aimedRecord = it->snapshot->resolve_record;
					C_CSPlayer* const liveTarget = C_CSPlayer::GetPlayerByIndex(it->snapshot->playerIdx);
					// (a lag breaker aimed at where it stood counts too: another packet of theirs got there before our shot)
					const bool positionGuess = aimedRecord.m_iPredictedTicks > 0 || aimedRecord.m_bExtrapolated
						|| (aimedRecord.m_bTeleportDistance && it->snapshot->serverSim >= 0.f);
					const float positionOff = it->snapshot->serverSim >= 0.f ? (it->snapshot->serverOrigin - aimedRecord.m_vecOrigin).Length()
						: liveTarget && !liveTarget->IsDormant() ? (liveTarget->m_vecOrigin() - aimedRecord.m_vecOrigin).Length() : 0.f;
					// (64: past that the server doesn't rewind them, so it checked the shot there. Less can be an ordinary backtrack
					// whose records a later break dropped)
					const bool predictionMiss = positionOff > (positionGuess ? 8.f : 64.f) && (positionGuess || serverRecordGone);

					if (fault != OurFault::None) {
						const FaultText text = DescribeFault(fault, facts, offMissUnits);
						SayMiss(*it->snapshot, text.screen);
						LogShotDebug(text.log);
					}
					else if (predictionMiss && (resolverIssue || lagMiss)) {
						SayMiss(*it->snapshot, "prediction " LOG_MUTED "(they weren't where we predicted)");
						LogShotDebug(XorStr("MISS, prediction: we aimed where we predicted them and the server had them elsewhere (resolver guess kept, not counted)"));
					}
					else if (lagMiss) {
						SayMiss(*it->snapshot, "lag " LOG_MUTED "(the server used another record)");
						LearnBacktrack(*it->snapshot, false);
						LogShotDebug(XorStr("MISS, lag: the bullet crossed the record we aimed at, not the one the server rewound to (resolver guess kept, not counted)"));
					}
					else if (resolverIssue && legShot) {
						SayMiss(*it->snapshot, "resolver " LOG_MUTED "(leg shot, guess kept)");
						LogShotDebug(XorStr("MISS on a leg shot (resolver guess kept, not counted)"));
					}
					else if (resolverIssue) {

						// a missed takeoff LBY is the air's LBY guess too: unnoted, their next record in the air got it again
						const bool takeoffLby = it->snapshot->ResolverType == EResolverModes::RESOLVE_LBY_UPDATE
							&& it->snapshot->resolve_record.m_Stance == players::Stance::InAir;
						if (takeoffLby) {
							if (lag_data->m_iMissedShotsAir == 0)
								lag_data->m_iMissedAirGuess = AIR_LBY_GUESS;
							++lag_data->m_iMissedShotsAir;
						}
						if (it->snapshot->ResolverType == EResolverModes::RESOLVE_LBY_UPDATE)
							++lag_data->m_iMissedShotsLBY;
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_LAST_LBY && it->snapshot->resolve_record.m_bEarlyLby) {
							// the early LBY wasn't their real after all: back to the ordinary guesses. Not counted as a
							// last-move miss: that guess goes on to the LBY of their run, which was never shot (LastMoveYaw)
							Engine::g_ResolverData[it->snapshot->playerIdx].m_LbyTimer.MissedEarly(it->snapshot->resolve_record.m_flLowerBodyYaw);
							++lag_data->m_iMissedShots;
						}
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_LAST_LBY)
							++lag_data->m_iMissedShotsLastmove;
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_FREESTAND)
							CountGuessMiss(lag_data->m_iMissedShotsFreestand, it->snapshot->resolve_record.m_iGuessMisses);
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_BRUTEFORCE)
							CountGuessMiss(lag_data->m_iMissedShotsBrute, it->snapshot->resolve_record.m_iGuessMisses);
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_AIR) {
							// step -1: a takeoff's LBY aimed at their next packet. It stands for the LBY guess only when that was the one
							// due; else the rotation stays where it is (at -1 the learned guess is still next)
							const int step = it->snapshot->resolve_record.m_iResolverStep;
							if (step >= 0)
								lag_data->m_iMissedAirGuess = step;
							else if (lag_data->m_iMissedShotsAir == 0)
								lag_data->m_iMissedAirGuess = lag_data->m_iLearnedStep[RESOLVE_AIR] == AIR_LBY_GUESS ? AIR_LBY_GUESS : -1;
							++lag_data->m_iMissedShotsAir;
						}
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_WALK) {
							// the walk resolver skips slots that repeat an earlier one: count on from the slot actually shot,
							// or a skip followed by a miss landed on the same guess again (audit)
							const int shot = it->snapshot->resolve_record.m_iResolverStep;
							if (shot >= 0)
								// (1..5, never 0: a miss count of 0 reads as no misses, and "body aim after a miss" switched off)
								lag_data->m_iMissedShotsWalk = 1 + ((shot - lag_data->m_iLearnedStep[RESOLVE_WALK]) % 5 + 5) % 5;
							else
								++lag_data->m_iMissedShotsWalk;
						}
						else if (it->snapshot->ResolverType == EResolverModes::RESOLVE_FAKEWALK)
							CountGuessMiss(lag_data->m_iMissedShotsFakewalk, it->snapshot->resolve_record.m_iGuessMisses);
						else
							++lag_data->m_iMissedShots;

						SayMiss(*it->snapshot, std::string("resolver " LOG_MUTED "(") + ResolverModeName(it->snapshot->ResolverType) + ")");
						LogShotDebug(XorStr("MISS, resolver"));
						LearnPattern(it->snapshot->playerIdx, *judgedRecord, -1, it->snapshot->Hitbox);
						LearnBacktrack(*it->snapshot, false);

						// the bullet line proves every yaw that would have put the aimed hitbox on it wrong
						RuledOutYaws* ruled = RuledOutFor(lag_data.Xor(), it->snapshot->ResolverType, it->snapshot->resolve_record.m_Stance);
						if (ruled) {
							const int added = RuleOutCrossedYaws(judgedRecord, it->snapshot->eye_pos, last_impact, it->snapshot->Hitbox, *ruled);
							if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_shots) {
								char line[160];
								snprintf(line, sizeof(line), "   ruled out: %d yaw(s) this bullet crossed, %d in total for this player", added, ruled->count);
								PrintDebugLine(line, Color(255, 200, 120));
								ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
							}
						}
					}
					else if (aimpoint_distance > impact_distance) { // occulusion issue
						SayMiss(*it->snapshot, "occlusion " LOG_MUTED "(a wall stopped it)");
						LogShotDebug(XorStr("MISS, blocked by a wall"));
					}
					else { // spread issue
						SayMiss(*it->snapshot, "spread");
						LogShotDebug(XorStr("MISS, spread"));
					}
				}
				else {

					//	ILoggerEvent::Get()->PushEvent("i cry", FloatColor(255, 128, 128), true);

					bool shoud_break = false;
					auto best_damage = it->damage.end();
					auto dmg = it->damage.begin();
					while (dmg != it->damage.end()) {
						shoud_break = true;
						if (best_damage == it->damage.end()
							|| dmg->damage > best_damage->damage) {
							best_damage = dmg;
						}

						dmg++;
					}


					static const char* const HITGROUP_NAMES[] = { "generic", "head", "chest", "stomach", "left arm", "right arm", "left leg", "right leg" };
					const int group = best_damage->hitgroup;
					// the game's hit-group multipliers: a hit on another group should land near this
					auto groupScale = [](int g) { return g == 1 ? 4.f : g == 3 ? 1.25f : (g == 6 || g == 7) ? 0.75f : 1.f; };
					const int expectedHere = int(it->snapshot->m_nSelectedDamage / groupScale(it->snapshot->Hitgroup) * groupScale(group));
					LogShotDebug(std::string(XorStr("HIT ")) + (group >= 0 && group < 8 ? HITGROUP_NAMES[group] : "gear")
						+ " for " + std::to_string(best_damage->damage)
						+ (it->snapshot->Hitgroup != group
							? std::string(XorStr(", wrong group; damage math says ~")) + std::to_string(expectedHere) + XorStr(" there")
							: ""));

					// learn: a head hit, or a hit on the group we aimed at, says this guess matches where their body
					// really is. That mode's rotation starts on this guess for this player from now on
					const auto& shot = *it->snapshot;
					const auto& rec = shot.resolve_record;
					const int mode = shot.ResolverType;
					int* misses = mode == EResolverModes::RESOLVE_BRUTEFORCE ? &lag_data->m_iMissedShotsBrute
						: mode == EResolverModes::RESOLVE_AIR ? &lag_data->m_iMissedShotsAir
						: mode == EResolverModes::RESOLVE_WALK ? &lag_data->m_iMissedShotsWalk
						: mode == EResolverModes::RESOLVE_FAKEWALK ? &lag_data->m_iMissedShotsFakewalk : nullptr;
					// only a head hit proves the yaw: a body box sits near their origin and crosses most yaws, so a body hit
					// overwrote the learned guess and cleared the ruled-out yaws on evidence of nothing
					const bool confirms = group == 1;
					// the server on another moment with another pose: the hit says nothing about the yaw we aimed at
					const bool sameRecord = !serverRecord || (serverRecord->m_Stance == rec.m_Stance
						&& std::fabs(Math::AngleNormalize(serverRecord->m_flEyeYaw - rec.m_flEyeYaw)) < players::MATCH_RANGE * 0.5f);
					// what the point it went in at says, once that has proved right on players whose yaw we could see
					static HitYawChecks hitYawChecks;
					const HitYaw hitYaw = !serverRecord && !serverRecordGone ? YawFromHit(shot, it->impacts, group) : HitYaw{};
					const bool guessedYaw = mode == EResolverModes::RESOLVE_PATTERN || CResolver::IsGuess(mode);
					if (hitYaw.found && !guessedYaw)
						hitYawChecks.Add(hitYaw.yaw, rec.m_flEyeYaw);
					const bool provenYaw = hitYaw.found && guessedYaw && hitYawChecks.Trusted();
					LearnPattern(shot.playerIdx, rec, std::max(group, 0), shot.Hitbox, sameRecord, provenYaw ? &hitYaw.yaw : nullptr);
					if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_shots) {
						char answer[96] = "no clear answer";
						if (hitYaw.found)
							snprintf(answer, sizeof(answer), "their yaw was %.0f, %.0f from the one we shot at", hitYaw.yaw,
								std::fabs(Math::AngleNormalize(hitYaw.yaw - rec.m_flEyeYaw)));
						char line[256];
						snprintf(line, sizeof(line), "   hit point: %d of %d yaws fit, %s | on yaws we could see: %d of %d right%s",
							hitYaw.fits, HIT_YAWS, answer, hitYawChecks.right, hitYawChecks.checked,
							provenYaw ? " | learned" : hitYawChecks.Trusted() ? "" : " (not used before 6)");
						PrintDebugLine(line, Color(140, 230, 140));
						ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
					}
					LearnBacktrack(shot, true);
					if (confirms && mode == EResolverModes::RESOLVE_PATTERN) {
						lag_data->m_iMissedShots = 0; // where a pattern's misses count
						// and the mode that shot this same angle before it became the pattern's (ResolveYaw keepsMode): its miss
						// kept "body aim after a miss" on for good
						if (rec.m_Stance == players::Stance::InAir)
							lag_data->m_iMissedShotsAir = 0;
						else if (rec.m_Stance == players::Stance::Standing || rec.m_Stance == players::Stance::Crouching)
							lag_data->m_iMissedShotsLastmove = 0;
					}
					// a takeoff LBY that missed counted as the air's LBY guess: one that hits takes that back
					if (confirms && mode == EResolverModes::RESOLVE_LBY_UPDATE && rec.m_Stance == players::Stance::InAir
						&& lag_data->m_iMissedAirGuess == AIR_LBY_GUESS)
						lag_data->m_iMissedShotsAir = 0;
					const int missesBefore = misses ? *misses : 0;
					const bool learned = confirms && misses && rec.m_iResolverStep >= 0;
					if (learned) {
						lag_data->m_iLearnedStep[mode] = rec.m_iResolverStep;
						*misses = 0;
						lag_data->m_iMissedShots = 0; // an early LBY's or a pattern's: it kept "body aim after a miss" on for good
						if (RuledOutYaws* ruled = RuledOutFor(lag_data.Xor(), int(mode), rec.m_Stance))
							ruled->Clear(); // found them: start fresh from the guess that hit
					}

					// what the hit tells us: where the winning guess sat relative to the angles we can see
					if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_shots) {
						auto rel = [](float a, float b) { return Math::AngleNormalize(a - b); };
						char line[512];
						snprintf(line, sizeof(line),
							"   hit: %s step %d after %d miss(es) | guess = LBY %+.0f, sent yaw %+.0f, movement %+.0f | dealt %d of %d predicted (%s)%s",
							ResolverModeName(mode), rec.m_iResolverStep, missesBefore,
							rel(rec.m_flEyeYaw, rec.m_flLowerBodyYaw), rel(rec.m_flEyeYaw, rec.m_flNetworkedEyeYaw), rel(rec.m_flEyeYaw, rec.m_flMoveYaw),
							best_damage->damage, expectedHere, group >= 0 && group < 8 ? HITGROUP_NAMES[group] : "gear",
							learned ? " | remembered: this player starts on this guess" : (confirms ? "" : " | not learned (wrong group)"));
						PrintDebugLine(line, Color(140, 230, 140));
						ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
					}
				}

				this->m_Shapshots.erase(it->snapshot);
				it = this->m_Weaponfire.erase(it);
			}
		}
		catch (const std::exception&) {
			return;
		}
	}

	void C_ShotInformation::EventCallback(IGameEvent* gameEvent, uint32_t hash) {
		// before the early returns below: at round start we usually hold no snapshots or are dead, which
		// used to skip this, so miss counters and ruled-out yaws carried into the next round
		if (hash == hash_32_fnv1a_const("round_start")) {
			for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
				auto lagData = Engine::LagCompensation::Get()->GetLagData(i);
				if (lagData.IsValid())
					lagData->ResetMisses();
				Engine::g_ResolverData[i].m_sMoveData.m_flSimulationTime = 0.f;
				Engine::g_ResolverData[i].m_bCollectedValidMoveData = false;
				Engine::g_ResolverData[i].m_iMoveStartSide = 0;
				Engine::g_ResolverData[i].m_LbyTimer = {};
			}
			g_Vars.globals.m_iFiredShots = 0;
			for (const ShotSnapshot& shot : this->m_Shapshots)
				SayNoResult(shot, "the round restarted");
			this->m_Shapshots.clear();
			return;
		}

		if (this->m_Shapshots.empty()) {
			return;
		}
		auto net_channel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		if (!net_channel.IsValid()) {
			this->m_Shapshots.clear();
			return;
		}

		// dead or between weapons too: a shot the server ran before that still gets its answer. Any event in there used to
		// wipe every shot under way, and those misses never showed a reason
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		ExpireSnapshots();

		auto snapshot = this->m_Shapshots.end();

		switch (hash) {
		case hash_32_fnv1a_const("player_hurt"):
		{
			if (this->m_Weaponfire.empty() || Interfaces::m_pEngine->GetPlayerForUserID(gameEvent->GetInt(XorStr("attacker"))) != local->EntIndex())
				return;

			// TODO: check if need backtrack
			auto target = C_CSPlayer::GetPlayerByIndex(Interfaces::m_pEngine->GetPlayerForUserID(gameEvent->GetInt(XorStr("userid"))));
			if (!target || target == local || local->IsTeammate(target))
				return; // dormant counts: they can step out of sight while the shot is under way

			// our grenade, fire or knife landing in the same update isn't this bullet: it turned misses into hits
			const char* weaponName = gameEvent->GetString(XorStr("weapon"));
			if (weaponName && (strstr(weaponName, "grenade") || strstr(weaponName, "inferno") || strstr(weaponName, "molotov")
				|| strstr(weaponName, "knife") || strstr(weaponName, "decoy")))
				return;

			auto& player_damage = this->m_Weaponfire.back().damage.emplace_back();
			player_damage.playerIdx = target->m_entIndex;
			player_damage.player = target;
			player_damage.damage = gameEvent->GetInt(XorStr("dmg_health"));
			player_damage.hitgroup = gameEvent->GetInt(XorStr("hitgroup"));
			break;
		}
		case hash_32_fnv1a_const("bullet_impact"):
		{
			if (this->m_Weaponfire.empty() || Interfaces::m_pEngine->GetPlayerForUserID(gameEvent->GetInt(XorStr("userid"))) != local->EntIndex())
				return;

			this->m_Weaponfire.back().impacts.emplace_back(gameEvent->GetFloat(XorStr("x")), gameEvent->GetFloat(XorStr("y")), gameEvent->GetFloat(XorStr("z")));
			break;
		}
		case hash_32_fnv1a_const("weapon_fire"):
		{
			if (Interfaces::m_pEngine->GetPlayerForUserID(gameEvent->GetInt(XorStr("userid"))) != local->EntIndex())
				return;

			// the oldest shot not yet fired that the server can still be answering. Matching by queue position let one
			// shot that never fired shift every later match by one, onto the wrong target and record. A shot the server
			// ran more than 16 commands ago without firing is skipped: its answer would have come (the timeout clears it)
			// shortcut: one event per shot; a shotgun sending one per pellet would claim later shots, check if shotguns mis-log
			const int acked = Interfaces::m_pClientState->m_nLastCommandAck();
			bool matched = false;
			for (auto candidate = this->m_Shapshots.begin(); candidate != this->m_Shapshots.end(); ++candidate) {
				// up to three packets' worth past it: the shot can sit 15 commands from the end of a choked packet, and the
				// server's answer can ack the packet after that too. 16 rejected heavily choked shots that did fire, so their
				// hits logged and then "never fired" (logs: "carried 15 commands, the shot 13 from its end")
				// one the server hasn't got to yet isn't it either: that is a manual shot's answer
				if (candidate->fired || candidate->command > Interfaces::m_pClientState->m_nCommandAck() || acked - candidate->outSequence > 3 * 16)
					continue;
				snapshot = candidate;
				snapshot->fired = true;
				snapshot->firedTime = Interfaces::m_pGlobalVars->realtime;
				// events come in the order the server ran them: a hit known by now went before this shot, one that comes after
				// it can't have moved it. One read before the shot's frame was already in its prediction
				for (const HitOnUs& hit : g_hitsOnUs)
					snapshot->hitFirst |= hit.time >= snapshot->time;
				auto& fire = this->m_Weaponfire.emplace_back();
				fire.snapshotId = snapshot->id;
				matched = true;
				break;
			}
			// a shot with no snapshot (a burst's extra bullets, a manual shot): still an entry, id 0 (no snapshot has it),
			// so its impacts and damage land here and are dropped, not credited to the previous shot
			if (!matched && !this->m_Weaponfire.empty())
				this->m_Weaponfire.emplace_back().snapshotId = 0;
			break;
		}
		case hash_32_fnv1a_const("player_death"):
		{
			if (Interfaces::m_pEngine->GetPlayerForUserID(gameEvent->GetInt(XorStr("userid"))) == local->EntIndex())
				this->m_diedAt = Interfaces::m_pGlobalVars->realtime;
			break;
		}
		}

		this->m_GetEvents = true;
	}

	void C_ShotInformation::CreateSnapshot(C_CSPlayer* player, const Vector& shootPosition, const Vector& aimPoint, Engine::C_LagRecord* record, int resolverSide, int hitgroup, int hitbox, int nDamage, bool doubleTap) {
		auto& snapshot = this->m_Shapshots.emplace_back();
		static int nextSnapshotId = 0;
		snapshot.id = ++nextSnapshotId;

		snapshot.playerIdx = player->m_entIndex;
		snapshot.player = player;
		snapshot.resolve_record = *record;
		snapshot.eye_pos = shootPosition;
		snapshot.time = Interfaces::m_pGlobalVars->realtime;
		snapshot.health = player->m_iHealth();
		snapshot.correctSequence = false;
		snapshot.correctEyePos = false;
		snapshot.Hitbox = hitbox;
		snapshot.doubleTap = doubleTap;
		snapshot.ResolverType = resolverSide;

		snapshot.AimPoint = aimPoint;
		snapshot.Hitgroup = hitgroup;
		snapshot.m_nSelectedDamage = nDamage;
		// against the newest record, not the player: the Zeus bot has already applied the shot record to them, so it read 0
		auto history = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
		const float newest = history.IsValid() && !history->m_History.empty() ? history->m_History.front().m_flSimulationTime
			: player->m_flSimulationTime();
		snapshot.backtrackTicks = TIME_TO_TICKS(newest - record->m_flSimulationTime);
		if (snapshot.backtrackTicks <= 0) // the entity only has the layers and poses of its newest record
			snapshot.poses = PoseTwists(player);
		snapshot.feetAtLby = FeetAtLby(player->m_entIndex, *record);
		// the moment the server will rewind them to, worked out as IsRecordInBounds does: at a miss we find which record
		// that is and trace it too, so a miss on a record the server didn't use isn't blamed on the yaw guess
		if (auto* channel = Interfaces::m_pEngine->GetNetChannelInfo(); channel && C_CSPlayer::GetLocalPlayer()) {
			const float arrival = TICKS_TO_TIME(C_CSPlayer::GetLocalPlayer()->m_nTickBase() - g_DoubleTap.charged);
			snapshot.serverEvalTime = ServerEvalTime(arrival, channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING),
				g_Vars.globals.m_lerp, record->m_flSimulationTime, g_Vars.sv_maxunlag->GetFloat());
		}

		// for the "never fired" line and the miss reasons; the ragebot overwrites these with its own, the Zeus bot left them 0
		if (auto* local = C_CSPlayer::GetLocalPlayer()) {
			snapshot.tickbase = local->m_nTickBase();
			if (auto* gun = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get()) {
				snapshot.nextAttack = gun->m_flNextPrimaryAttack();
				snapshot.cone = gun->GetInaccuracy() + gun->GetSpread();
			}
			snapshot.dtCharged = g_DoubleTap.charged;
			snapshot.groundTicks = g_Vars.globals.m_iGroundTicks;
		}

		auto data = AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
		if (data) {
			data->m_flLastScannedYaw = record->m_flEyeYaw;
		}
	}

	void C_ShotInformation::CorrectSnapshots(bool is_sending_packet) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return;

		auto netchannel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		if (!netchannel.IsValid())
			return;

		for (auto& snapshot : this->m_Shapshots) {
			if (is_sending_packet && !snapshot.correctSequence) {
				snapshot.outSequence = Interfaces::m_pClientState->m_nLastOutgoingCommand() + Interfaces::m_pClientState->m_nChokedCommands() + 1;
				snapshot.correctSequence = true;
			}
		}
	}
}

