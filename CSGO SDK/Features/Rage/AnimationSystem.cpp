#include "AnimationSystem.hpp"
#include "ChokeMath.hpp"
#include "../../SDK/displacement.hpp"
#include "../../Utils/Math.h"
#include "../Game/SetupBones.hpp"
#include "../../Utils/Threading/threading.h"
#include "LagCompensation.hpp"
#include "Resolver.hpp"
#include "ResolverMath.hpp"

#define MT_SETUP_BONES

namespace Engine
{
	struct SimulationRestore {
		int m_fFlags;
		float m_flDuckAmount;
		float m_flFeetCycle;
		float m_flFeetYawRate;
		QAngle m_angEyeAngles;
		Vector m_vecOrigin;

		void Setup(C_CSPlayer* player) {
			m_fFlags = player->m_fFlags();
			m_flDuckAmount = player->m_flDuckAmount();
			m_vecOrigin = player->m_vecOrigin();
			m_angEyeAngles = player->m_angEyeAngles();

			auto animState = player->m_PlayerAnimState();
			m_flFeetCycle = animState->m_flFeetCycle;
			m_flFeetYawRate = animState->m_flFeetYawRate;
		}

		void Apply(C_CSPlayer* player) const {
			player->m_fFlags() = m_fFlags;
			player->m_flDuckAmount() = m_flDuckAmount;
			player->m_vecOrigin() = m_vecOrigin;
			player->m_angEyeAngles() = m_angEyeAngles;

			auto animState = player->m_PlayerAnimState();
			animState->m_flFeetCycle = m_flFeetCycle;
			animState->m_flFeetYawRate = m_flFeetYawRate;
		}
	};

	struct AnimationBackup {

		CCSGOPlayerAnimState anim_state;
		C_AnimationLayer layers[13];
		float pose_params[19];

		AnimationBackup() {

		}

		void Apply(C_CSPlayer* player) const;
		void Setup(C_CSPlayer* player);
	};

	void AnimationBackup::Apply(C_CSPlayer* player) const {
		*player->m_PlayerAnimState() = this->anim_state;
		std::memcpy(player->m_AnimOverlay().m_Memory.m_pMemory, layers, sizeof(layers));
		std::memcpy(player->m_flPoseParameter(), pose_params, sizeof(pose_params));
	}

	void AnimationBackup::Setup(C_CSPlayer* player) {
		this->anim_state = *player->m_PlayerAnimState();
		std::memcpy(layers, player->m_AnimOverlay().m_Memory.m_pMemory, sizeof(layers));
		std::memcpy(pose_params, player->m_flPoseParameter(), sizeof(pose_params));
	}

	inline void FixBonesRotations(C_CSPlayer* player, matrix3x4_t* bones) {
		// copypasted from supremacy/fatality, no difference imo
		// also seen that in aimware multipoints, but was lazy to paste, kek
		auto studio_hdr = player->m_pStudioHdr();
		if (studio_hdr) {
			auto hdr = *(studiohdr_t**)studio_hdr;
			if (hdr) {
				auto hitboxSet = hdr->pHitboxSet(player->m_nHitboxSet());
				for (int i = 0; i < hitboxSet->numhitboxes; i++) {
					auto hitbox = hitboxSet->pHitbox(i);
					if (hitbox->m_angAngles.IsZero())
						continue;

					matrix3x4_t hitboxTransform;
					hitboxTransform.AngleMatrix(hitbox->m_angAngles);
					bones[hitbox->bone] = bones[hitbox->bone].ConcatTransforms(hitboxTransform);
				}
			}
		}
	}

	// Commands the server ran since the last update, from how far the alive-loop layer (11) advanced.
	// Falls back to the simulation time delta when the layer can't tell (stopped, or sequence changed).
	int CountChokedTicks(const C_AnimationLayer& prev, const C_AnimationLayer& cur, int nSimulationTicks, float flInterval) {
		constexpr int MAX_CHOKED_TICKS = 64;

		// the simulation time is exact: it moves by this packet's commands. The layer only moves when the server
		// animates, once per packet on its first command, so its advance measures the PREVIOUS packet: against fake
		// lag alternating 14 and 1 it counted a 14-tick packet as 1, the player looked fakeless and we shot the fake.
		// The layer is only the fallback for a simulation time that didn't move forward (tickbase shift, resend)
		if (nSimulationTicks >= 1)
			return std::min(nSimulationTicks, MAX_CHOKED_TICKS);

		if (prev.m_flPlaybackRate <= 0.0f || cur.m_flPlaybackRate <= 0.0f || prev.m_nSequence != cur.m_nSequence)
			return std::clamp(nSimulationTicks, 1, MAX_CHOKED_TICKS);

		float flCycle = prev.m_flCycle;
		float flTargetCycle = cur.m_flCycle;
		float flStep = prev.m_flPlaybackRate * flInterval;

		// the cycle wrapped past 1.0
		if (flCycle > flTargetCycle)
			flTargetCycle += 1.0f;

		int nTicks = 0;
		while (flCycle < flTargetCycle && nTicks < MAX_CHOKED_TICKS) {
			++nTicks;

			// the server switches to the new playback rate once the sequence completes
			if (flCycle + flStep >= 1.0f)
				flStep = cur.m_flPlaybackRate * flInterval;

			flCycle += flStep;
		}

		// overshot the target by more than half a step: the last tick didn't happen
		if (flCycle - flTargetCycle > flStep * 0.5f)
			--nTicks;


		return std::clamp(nTicks, 1, MAX_CHOKED_TICKS);
	}

	// Refines an origin-delta velocity with what the server's own anim layers say.
	// May raise nChokeTicks when the player covered more ground than the counted ticks allow.
	// Returns true when the result is exact (taken from the layers), false when it is still an estimate.
	bool RefineVelocity(Vector& vecVelocity, int& nChokeTicks, const Vector& vecOriginDelta,
		const C_AnimationLayer* curLayers, const C_AnimationLayer* prevLayers,
		bool bOnGround, bool bWasOnGround, bool bCanUseAliveLoop, float flDuckAmount, float flMaxSpeed, float flInterval) {
		constexpr int MAX_CHOKED_TICKS = 64;

		// nobody runs faster than max speed on the ground: more ticks passed than we counted
		if (bOnGround && bWasOnGround && flMaxSpeed > 0.0f) {
			while (vecVelocity.Length2D() > flMaxSpeed && nChokeTicks < MAX_CHOKED_TICKS) {
				++nChokeTicks;
				vecVelocity = vecOriginDelta * (1.0f / (nChokeTicks * flInterval));
			}
		}

		// drop rounding noise so idle animations don't shuffle
		for (float* flAxis : { &vecVelocity.x, &vecVelocity.y, &vecVelocity.z }) {
			if (std::abs(*flAxis) < 0.001f)
				*flAxis = 0.0f;
		}

		// movement layer (6) not playing: the server has them standing still
		if (curLayers[6].m_flPlaybackRate == 0.0f) {
			vecVelocity = { 0.0f, 0.0f, 0.0f };
			return true;
		}

		if (!bOnGround)
			return false;

		vecVelocity.z = 0.0f;
		const float flSpeed = vecVelocity.Length();
		if (flSpeed <= 0.0f || flMaxSpeed <= 0.0f)
			return false;

		// alive-loop weight (layer 11) = remap(speed / max speed, 0.55..0.9 -> 1..0), so invert it for the exact speed
		const auto& curAliveLoop = curLayers[11];
		const auto& prevAliveLoop = prevLayers[11];
		const bool bSteadyAliveLoop = curAliveLoop.m_nSequence == prevAliveLoop.m_nSequence
			&& curAliveLoop.m_flPlaybackRate == prevAliveLoop.m_flPlaybackRate;
		if (bCanUseAliveLoop && bSteadyAliveLoop && curAliveLoop.m_flWeight > 0.0f && curAliveLoop.m_flWeight < 1.0f) {
			const float flSpeedAsPortionOfTopSpeed = 0.55f + (1.0f - curAliveLoop.m_flWeight) * 0.35f;
			const float flScale = flSpeedAsPortionOfTopSpeed * flMaxSpeed / flSpeed;
			vecVelocity.x *= flScale;
			vecVelocity.y *= flScale;
			return true;
		}

		// slower (slow walk, crouch walk): move-layer (6) weight = speed / Lerp(duck, 52%, 34% of max speed),
		// damped by the land layer (5) (solace). It eases down when slowing, so only a steady weight is exact
		const float flMoveLayerWeight = curLayers[6].m_flWeight;
		if (flMoveLayerWeight != prevLayers[6].m_flWeight || flMoveLayerWeight <= 0.0f)
			return false;

		const float flMoveWeight = flMoveLayerWeight / std::max(1.0f - curLayers[5].m_flWeight, 0.55f);
		if (flMoveWeight >= 1.0f)
			return false;

		const float flWalkTop = flMaxSpeed * 0.52f, flCrouchTop = flMaxSpeed * 0.34f;
		const float flWeightPerUnit = 1.0f / flWalkTop + (1.0f / flCrouchTop - 1.0f / flWalkTop) * flDuckAmount;
		const float flLayerSpeed = flMoveWeight / flWeightPerUnit;

		// shortcut: formula not checked in the 1.36.2.9 server.dll, so a reading 50% off the origin delta is distrusted; drop once verified
		if (std::abs(flLayerSpeed - flSpeed) > flSpeed * 0.5f)
			return false;

		const float flScale = flLayerSpeed / flSpeed;
		vecVelocity.x *= flScale;
		vecVelocity.y *= flScale;
		return true;
	}

	class C_AnimationSystem : public AnimationSystem {
	public:
		virtual void CollectData();
		virtual void Update();

		virtual C_AnimationData* GetAnimationData(int index) {
			if (m_AnimatedEntities.count(index) < 1)
				return nullptr;

			return &m_AnimatedEntities[index];
		}

		std::map<int, C_AnimationData> m_AnimatedEntities = { };

		C_AnimationSystem() { };
		virtual ~C_AnimationSystem() { };
	};

	Encrypted_t<AnimationSystem> AnimationSystem::Get() {
		static C_AnimationSystem instance;
		return &instance;
	}

	void C_AnimationSystem::CollectData() {
		if (!Interfaces::m_pEngine->IsInGame() || !Interfaces::m_pEngine->GetNetChannelInfo()) {
			this->m_AnimatedEntities.clear();
			return;
		}

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || !g_Vars.globals.HackIsReady)
			return;

		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player == local)
				continue;

			player_info_t player_info;
			if (!Interfaces::m_pEngine->GetPlayerInfo(player->m_entIndex, &player_info)) {
				continue;
			}

			this->m_AnimatedEntities[i].Collect(player);
		}
	}

	void C_AnimationSystem::Update() {
		if (!Interfaces::m_pEngine->IsInGame() || !Interfaces::m_pEngine->GetNetChannelInfo()) {
			this->m_AnimatedEntities.clear();
			return;
		}

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || !g_Vars.globals.HackIsReady)
			return;

		for (auto& [key, value] : this->m_AnimatedEntities) {
			auto entity = C_CSPlayer::GetPlayerByIndex(key);
			if (!entity)
				continue;

			auto curtime = Interfaces::m_pGlobalVars->curtime;
			auto frametime = Interfaces::m_pGlobalVars->frametime;

			// our own old simtime: the engine's can be a wire-0 split value (sim time encoded as 0 when the
			// network base moved mid-choke), which never matches a real server update
			Interfaces::m_pGlobalVars->curtime = value.m_flOldSimulationTime + Interfaces::m_pGlobalVars->interval_per_tick;
			Interfaces::m_pGlobalVars->frametime = Interfaces::m_pGlobalVars->interval_per_tick;

			if (value.m_bUpdated)
				value.Update();

			Interfaces::m_pGlobalVars->curtime = curtime;
			Interfaces::m_pGlobalVars->frametime = frametime;

			value.m_bUpdated = false;
		}

	}

	void C_AnimationData::Update() {
		// every layer copy below moves 13: a player whose overlays aren't allocated yet would be written past
		if (!this->player || this->m_AnimationRecord.size() < 1 || this->player->m_AnimOverlay().Count() < 13)
			return;

		C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal)
			return;

		auto pAnimationRecord = Encrypted_t<Engine::C_AnimationRecord>(&this->m_AnimationRecord.front());
		Encrypted_t<Engine::C_AnimationRecord> pPreviousAnimationRecord(nullptr);
		if (this->m_AnimationRecord.size() > 1) {
			pPreviousAnimationRecord = &this->m_AnimationRecord.at(1);
		}

		this->player->m_vecVelocity() = pAnimationRecord->m_vecAnimationVelocity;

		auto weapon = (C_BaseAttributableItem*)player->m_hActiveWeapon().Get();
		auto weaponWorldModel = weapon ? (C_CSPlayer*)(weapon)->m_hWeaponWorldModel().Get() : nullptr;

		auto animState = player->m_PlayerAnimState();
		if (!animState)
			return;

		// simulate animations
		SimulateAnimations(pAnimationRecord, pPreviousAnimationRecord);

		// update layers
		std::memcpy(player->m_AnimOverlay().Base(), pAnimationRecord->m_serverAnimOverlays, 13 * sizeof(C_AnimationLayer));

		// generate aimbot matrix
		g_BoneSetup.SetupBonesRebuild(player, m_Bones, 128, BONE_USED_BY_ANYTHING & ~BONE_USED_BY_BONE_MERGE, player->m_flSimulationTime(), BoneSetupFlags::UseCustomOutput);

		// generate visual matrix
		g_BoneSetup.SetupBonesRebuild(player, nullptr, 128, 0x7FF00, player->m_flSimulationTime(), BoneSetupFlags::ForceInvalidateBoneCache | BoneSetupFlags::AttachmentHelper);

		this->m_vecSimulationData.clear();
	}

	void C_AnimationData::Collect(C_CSPlayer* player) {
		if (player->IsDead())
			player = nullptr;

		auto pThis = Encrypted_t<C_AnimationData>(this);

		if (pThis->player != player) {
			pThis->m_flSpawnTime = 0.0f;
			pThis->m_flSimulationTime = 0.0f;
			pThis->m_flOldSimulationTime = 0.0f;
			pThis->m_iCurrentTickCount = 0;
			pThis->m_iOldTickCount = 0;
			pThis->m_iTicksAfterDormancy = 0;
			pThis->m_vecSimulationData.clear();
			pThis->m_AnimationRecord.clear();
			pThis->m_bIsDormant = pThis->m_bBonesCalculated = false;
			pThis->player = player;
			pThis->m_bIsAlive = false;
			pThis->m_flLastLby = 1e9f; // FeetWithEyes' timer starts over with the player
			pThis->m_flLbyChangedTime = 0.f;
		}

		if (!player)
			return;

		pThis->m_bIsAlive = true;
		const float flBackupOldSimulationTime = pThis->m_flOldSimulationTime;
		pThis->m_flOldSimulationTime = pThis->m_flSimulationTime;
		pThis->m_flSimulationTime = pThis->player->m_flSimulationTime();

		if (pThis->m_flSimulationTime == 0.0f || pThis->player->IsDormant()) {
			pThis->m_bIsDormant = true;
			Engine::g_ResolverData[player->EntIndex()].m_bWentDormant = true;
			Engine::g_ResolverData[player->EntIndex()].m_sMoveData.m_flSimulationTime = 0.f;
			Engine::g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData = false; // stale last move fed the breaker check
			Engine::g_ResolverData[player->EntIndex()].m_iMoveStartSide = 0;
			Engine::g_ResolverData[player->EntIndex()].m_vecSavedOrigin = pThis->m_vecOrigin;
			return;
		}

		// new server data only arrives when the alive-loop layer (11) advances;
		// simulation time alone misses tickbase shifts and repeats on duplicate packets
		if (!pThis->m_bIsDormant && !pThis->m_AnimationRecord.empty()) {
			const auto& prevAliveLoop = pThis->m_AnimationRecord.front().m_serverAnimOverlays[11];
			const auto& curAliveLoop = player->m_AnimOverlay().Element(11);
			if (curAliveLoop.m_flCycle == prevAliveLoop.m_flCycle && curAliveLoop.m_flPlaybackRate == prevAliveLoop.m_flPlaybackRate) {
				pThis->m_flSimulationTime = pThis->m_flOldSimulationTime;
				pThis->m_flOldSimulationTime = flBackupOldSimulationTime;
				return;
			}
		}
		else if (pThis->m_flOldSimulationTime == pThis->m_flSimulationTime) {
			return;
		}

		if (pThis->m_bIsDormant) {
			pThis->m_iTicksAfterDormancy = 0;
			pThis->m_AnimationRecord.clear();

			Engine::g_ResolverData[player->EntIndex()].m_sMoveData.m_flSimulationTime = 0.f;
			Engine::g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData = false; // stale last move fed the breaker check
			Engine::g_ResolverData[player->EntIndex()].m_iMoveStartSide = 0;
			Engine::g_ResolverData[player->EntIndex()].m_bWentDormant = true;
		}

		pThis->ent_index = player->m_entIndex;

		pThis->m_bUpdated = true;
		pThis->m_bIsDormant = false;

		pThis->m_iOldTickCount = pThis->m_iCurrentTickCount;
		pThis->m_iCurrentTickCount = Interfaces::m_pGlobalVars->tickcount;

		if (pThis->m_flSpawnTime != pThis->player->m_flSpawnTime()) {
			auto animState = pThis->player->m_PlayerAnimState();
			if (animState) {
				animState->m_Player = pThis->player;
				animState->Reset();
			}

			pThis->m_flSpawnTime = pThis->player->m_flSpawnTime();
			// last round's records: the spawn teleport read as running from them
			pThis->m_AnimationRecord.clear();

			// new life: last round's moving LBY means nothing now
			Engine::g_ResolverData[player->EntIndex()].m_sMoveData.m_flSimulationTime = 0.f;
			Engine::g_ResolverData[player->EntIndex()].m_bCollectedValidMoveData = false; // stale last move fed the breaker check
			Engine::g_ResolverData[player->EntIndex()].m_iMoveStartSide = 0;
		}

		int nTickRate = int(1.0f / Interfaces::m_pGlobalVars->interval_per_tick);

		// a second of records, as the lag-compensation history keeps
		while (pThis->m_AnimationRecord.size() > size_t(TIME_TO_TICKS(1.0f))) {
			pThis->m_AnimationRecord.pop_back();
		}

		pThis->m_iTicksAfterDormancy++;

		Encrypted_t<C_AnimationRecord> previous_record = nullptr;
		Encrypted_t<C_AnimationRecord> penultimate_record = nullptr;

		if (pThis->m_AnimationRecord.size() > 0) {
			previous_record = &pThis->m_AnimationRecord.front();
			if (pThis->m_AnimationRecord.size() > 1) {
				penultimate_record = &pThis->m_AnimationRecord.at(1);
			}
		}

		auto record = &pThis->m_AnimationRecord.emplace_front();

		pThis->m_vecOrigin = pThis->player->m_vecOrigin();

		record->m_vecOrigin = pThis->player->m_vecOrigin();
		record->m_angEyeAngles = pThis->player->m_angEyeAngles();
		record->m_flSimulationTime = pThis->m_flSimulationTime;
		// the entity's own field is the server's LBY: only the network and the constructor write it in client.dll, and we
		// only write back a record's. (It read 0 while a hook meant for m_bClientSideAnimation sat on it by mistake.)
		// Not a copy kept per slot: a new player's LBY of 0 may never be sent, and they would inherit the last one's
		record->m_flLowerBodyYawTarget = pThis->player->m_flLowerBodyYawTarget();

		auto weapon = (C_WeaponCSBaseGun*)(player->m_hActiveWeapon().Get());

		if (weapon) {
			auto weaponWorldModel = (C_CSPlayer*)((C_BaseAttributableItem*)weapon)->m_hWeaponWorldModel().Get();

			for (int i = 0; i < player->m_AnimOverlay().Count(); ++i) {
				player->m_AnimOverlay().Element(i).m_pOwner = player;
				player->m_AnimOverlay().Element(i).m_pStudioHdr = player->m_pStudioHdr();

				if (weaponWorldModel) {
					if (player->m_AnimOverlay().Element(i).m_nSequence < 2 || player->m_AnimOverlay().Element(i).m_flWeight <= 0.0f)
						continue;

					using UpdateDispatchLayer = void(__thiscall*)(void*, C_AnimationLayer*, CStudioHdr*, int);
					Memory::VCall< UpdateDispatchLayer >(player, 241)(player, &player->m_AnimOverlay().Element(i),
						weaponWorldModel->m_pStudioHdr(), player->m_AnimOverlay().Element(i).m_nSequence);
				}
			}
		}

		// never read past the overlays the player actually has (a fresh player's may not be allocated yet)
		std::memcpy(record->m_serverAnimOverlays, pThis->player->m_AnimOverlay().Base(),
			std::min<int>(pThis->player->m_AnimOverlay().Count(), 13) * sizeof(C_AnimationLayer));

		record->m_flFeetCycle = record->m_serverAnimOverlays[6].m_flCycle;
		record->m_flFeetYawRate = record->m_serverAnimOverlays[6].m_flWeight;

		record->m_fFlags = player->m_fFlags();
		record->m_flDuckAmount = player->m_flDuckAmount();

		record->m_bFakeWalking = false;

		if (previous_record.IsValid()) {
			const int nSimulationTicks = TIME_TO_TICKS(pThis->m_flSimulationTime - pThis->m_flOldSimulationTime);
			record->m_iChokeTicks = CountChokedTicks(previous_record->m_serverAnimOverlays[11], record->m_serverAnimOverlays[11],
				nSimulationTicks, Interfaces::m_pGlobalVars->interval_per_tick);
			record->m_flChokeTime = TICKS_TO_TIME(record->m_iChokeTicks);
		}
		else {
			record->m_flChokeTime = Interfaces::m_pGlobalVars->interval_per_tick;
			record->m_iChokeTicks = 1;
		}

		if (!previous_record.IsValid()) {
			record->m_bIsInvalid = true;
			record->m_vecVelocity.Init();
			record->m_bTeleportDistance = false;

			//auto animstate = player->m_PlayerAnimState( );
			//if( animstate )
			//	animstate->m_flAbsRotation = record->m_angEyeAngles.yaw;

			return;
		}

		/*auto flPreviousSimulationTime = previous_record->m_flSimulationTime;
		auto nTickcountDelta = pThis->m_iCurrentTickCount - pThis->m_iOldTickCount;
		auto nSimTicksDelta = record->m_iChokeTicks;
		auto nChokedTicksUnk = nSimTicksDelta;
		auto bShiftedTickbase = false;
		if( pThis->m_flOldSimulationTime > pThis->m_flSimulationTime ) {
			record->m_bShiftingTickbase = true;
			record->m_iChokeTicks = nTickcountDelta;
			record->m_flChokeTime = TICKS_TO_TIME( record->m_iChokeTicks );
			flPreviousSimulationTime = record->m_flSimulationTime - record->m_flChokeTime;
			nChokedTicksUnk = nTickcountDelta;
			bShiftedTickbase = true;
		}

		if( bShiftedTickbase || abs( nSimTicksDelta - nTickcountDelta ) <= 2 ) {
			if( nChokedTicksUnk ) {
				if( nChokedTicksUnk != 1 ) {
					pThis->m_iTicksUnknown = 0;
				}
				else {
					pThis->m_iTicksUnknown++;
				}
			}
			else {
				record->m_iChokeTicks = 1;
				record->m_flChokeTime = Interfaces::m_pGlobalVars->interval_per_tick;

				flPreviousSimulationTime = record->m_flSimulationTime - Interfaces::m_pGlobalVars->interval_per_tick;

				pThis->m_iTicksUnknown++;
			}
		}*/

		if (weapon) {
			const float shotTime = weapon->m_fLastShotTime();
			if (record->m_flSimulationTime >= shotTime && shotTime > previous_record->m_flSimulationTime)
				record->m_iAfterShot = TIME_TO_TICKS(record->m_flSimulationTime) - TIME_TO_TICKS(shotTime);
			// the pitch we got is the shot's, their head's is their anti-aim's: the last packet without a shot has it (logs:
			// players who look straight down, level in these packets, hit 39% against 48%)
			if (record->m_iAfterShot >= 0 && !ShotPosedPitch(record->m_iAfterShot))
				for (size_t i = 1; i < pThis->m_AnimationRecord.size(); ++i)
					if (pThis->m_AnimationRecord[i].m_iAfterShot < 0) {
						record->m_angEyeAngles.x = pThis->m_AnimationRecord[i].m_angEyeAngles.x;
						break;
					}
		}

		record->m_bIsInvalid = false;

		// fix velocity
		// https://github.com/VSES/SourceEngine2007/blob/master/se2007/game/client/c_baseplayer.cpp#L659
		const Vector vecOriginDelta = record->m_vecOrigin - previous_record->m_vecOrigin;
		record->m_bInPlace = record->m_iChokeTicks > 1 && vecOriginDelta.Length2D() < 1.f;
		// any choke length: skipped at 16+, a jumping lagger who moved 41 units read 0 velocity, "standing, in air",
		// and the air resolver handed them to the stand one (logs: last move on a target in the air, choke 16)
		if (record->m_iChokeTicks > 0 && pThis->m_AnimationRecord.size() >= 2) {
			record->m_vecVelocity = vecOriginDelta * (1.f / record->m_flChokeTime);
		}

		const bool bRecordOnGround = record->m_fFlags & FL_ONGROUND;

		// moved, yet the server's movement layer (6) isn't playing. Moved by velocity or by origin: a fake-walker's
		// networked velocity reads 0 (logs: "standing", choke 16, 45 units moved since the last update)
		// and not a player who merely stopped on the last ticks of a choke: their movement layer played last update
		const bool movedBetweenUpdates = record->m_iChokeTicks > 1 && vecOriginDelta.Length2D() > 1.f
			&& previous_record->m_serverAnimOverlays[6].m_flPlaybackRate == 0.0f;
		// moved between two updates that both had the movement layer stopped: the velocity is the origin delta now, so
		// "velocity > 0.1" flagged everyone who stopped during a choke, dropping their last-move LBY
		record->m_bFakeWalking = bRecordOnGround && record->m_serverAnimOverlays[6].m_flPlaybackRate == 0.0f && movedBetweenUpdates;

		// the velocity fix below zeroes a fake-walker's speed (the server shows them standing), so their
		// direction comes from how far the origin actually moved between updates
		record->m_flMoveYaw = vecOriginDelta.Length2D() > 1.f ? RAD2DEG(std::atan2(vecOriginDelta.y, vecOriginDelta.x)) : previous_record->m_flMoveYaw;

		const bool bWalking = *(bool*)(uintptr_t(player) + Engine::Displacement.DT_CSPlayer.m_bIsWalking);
		const bool bAccurateVelocity = RefineVelocity(record->m_vecVelocity, record->m_iChokeTicks, vecOriginDelta,
			record->m_serverAnimOverlays, previous_record->m_serverAnimOverlays,
			bRecordOnGround, previous_record->m_fFlags & FL_ONGROUND, record->m_flDuckAmount == 0.0f && !bWalking,
			record->m_flDuckAmount, player->GetMaxSpeed(), Interfaces::m_pGlobalVars->interval_per_tick);
		record->m_flChokeTime = TICKS_TO_TIME(record->m_iChokeTicks);

		// fix CGameMovement::FinishGravity
		if (!(player->m_fFlags() & FL_ONGROUND))
			record->m_vecVelocity.z -= TICKS_TO_TIME(g_Vars.sv_gravity->GetFloat());
		else
			record->m_vecVelocity.z = 0.0f;

		record->m_vecAnimationVelocity = record->m_vecVelocity;

		// delta in time.. (choke time, not simtime: simtime can stand still on tickbase shift)
		float time = record->m_flChokeTime;

		// exact velocity needs no prediction
		if (!bAccurateVelocity) {
			// fix the velocity till the moment of animation.
			Vector velo = record->m_vecVelocity - previous_record->m_vecVelocity;

			// accel per tick.
			Vector accel = (velo / time) * Interfaces::m_pGlobalVars->interval_per_tick;

			// set the anim velocity to the previous velocity.
			// and predict one tick ahead.
			record->m_vecAnimationVelocity = previous_record->m_vecVelocity + accel;

			// server still plays the movement layer (6): don't let the anim state think they stopped
			if (record->m_serverAnimOverlays[6].m_flPlaybackRate != 0.0f && record->m_vecAnimationVelocity.Length() <= 1.0f)
				record->m_vecAnimationVelocity = { 1.1f, 0.0f, 0.0f };
		}

		record->m_bTeleportDistance = record->m_vecOrigin.DistanceSquared(previous_record->m_vecOrigin) > 4096.0f;

		// fake flickers: decided before stepping so every simulated tick sees the zeroed velocity
		if (record->m_iChokeTicks > 1
			&& record->m_vecVelocity.Length() < 18.f
			&& record->m_serverAnimOverlays[6].m_flWeight != 1.0f
			&& record->m_serverAnimOverlays[6].m_flWeight != 0.0f
			&& record->m_serverAnimOverlays[6].m_flWeight != previous_record->m_serverAnimOverlays[6].m_flWeight
			&& (record->m_fFlags & FL_ONGROUND))
			record->m_bFakeFlicking = true;

		if (record->m_bFakeFlicking)
			record->m_vecAnimationVelocity = record->m_vecVelocity = { 0.f, 0.f, 0.f };

		// one simulated tick per choked command, as the server ran them (ChokeMath.hpp). It used to animate a single
		// step at the start of the choke (duck one tick along, the first tick's ground state) and save that as the
		// state at its end, so a player who crouched or landed while choking had their hitboxes where they weren't
		const float interval = Interfaces::m_pGlobalVars->interval_per_tick;
		const int chokeTicks = std::clamp(record->m_iChokeTicks, 1, 16);

		int landTick = 0;
		if (chokeTicks > 1) {
			// landing restarts layer 5 (LAND_OR_CLIMB) at cycle 0; layer 4 is jump/fall (1.36.2.9 client.dll 0x103b73d0)
			const auto& landLayer = record->m_serverAnimOverlays[5];
			if (landLayer.m_flCycle < 0.5f && landLayer.m_flPlaybackRate > 0.0f
				&& (record->m_fFlags & FL_ONGROUND) && !(previous_record->m_fFlags & FL_ONGROUND))
				landTick = LandTick(record->m_flSimulationTime - landLayer.m_flCycle / landLayer.m_flPlaybackRate,
					previous_record->m_flSimulationTime, interval, chokeTicks);
		}

		const bool previousOnGround = previous_record->m_fFlags & FL_ONGROUND;
		const bool currentOnGround = record->m_fFlags & FL_ONGROUND;
		const bool movementLayerPlays = record->m_serverAnimOverlays[6].m_flPlaybackRate != 0.0f;
		const Vector startVelocity = previous_record->m_vecVelocity;

		// an Update that returned early leaves its ticks behind; replayed ahead of these they ran time backward
		pThis->m_vecSimulationData.clear();
		for (int tick = 1; tick <= chokeTicks; ++tick) {
			const float step = StepFraction(tick, chokeTicks);
			C_SimulationInfo& data = pThis->m_vecSimulationData.emplace_back();
			data.m_flTime = previous_record->m_flSimulationTime + TICKS_TO_TIME(tick);
			data.m_flDuckAmount = previous_record->m_flDuckAmount + (record->m_flDuckAmount - previous_record->m_flDuckAmount) * step;
			data.m_vecOrigin = previous_record->m_vecOrigin + (record->m_vecOrigin - previous_record->m_vecOrigin) * step;
			data.m_vecVelocity = bAccurateVelocity || record->m_bFakeFlicking ? record->m_vecVelocity
				: startVelocity + (record->m_vecVelocity - startVelocity) * step;
			// the server still plays the movement layer: don't let the anim state think they stopped
			if (movementLayerPlays && !record->m_bFakeFlicking && data.m_vecVelocity.Length() <= 1.0f)
				data.m_vecVelocity = { 1.1f, 0.0f, 0.0f };
			data.bOnGround = GroundAt(tick, chokeTicks, landTick, previousOnGround, currentOnGround);
			data.m_flLowerBodyYawTarget = record->m_flLowerBodyYawTarget;
		}

		// the record carries the velocity at its own simtime (the last tick), not the first tick's guess
		record->m_vecAnimationVelocity = pThis->m_vecSimulationData.back().m_vecVelocity;
	}

	void C_AnimationData::SimulateAnimations(Encrypted_t<Engine::C_AnimationRecord> current, Encrypted_t<Engine::C_AnimationRecord> previous) {
		// how long the LBY has held: a stale one, far from the eyes, says the feet are with the eyes (FeetWithEyes)
		// (and when simulation time went backwards: a new map starts it over near 0)
		if (current->m_flLowerBodyYawTarget != m_flLastLby || current->m_flSimulationTime < m_flLbyChangedTime) {
			m_flLastLby = current->m_flLowerBodyYawTarget;
			m_flLbyChangedTime = current->m_flSimulationTime;
		}
		const float sinceLbyChange = current->m_flSimulationTime - m_flLbyChangedTime;
		const bool standing = (current->m_fFlags & FL_ONGROUND) && current->m_vecVelocity.Length2D() < 0.1f;

		auto UpdateAnimations = [&](C_CSPlayer* player, float flTime, bool resolve) {
			auto curtime = Interfaces::m_pGlobalVars->curtime;
			auto frametime = Interfaces::m_pGlobalVars->frametime;

			// force to use correct abs origin and velocity ( no CalcAbsolutePosition and CalcAbsoluteVelocity calls )
			player->m_iEFlags() &= ~(EFL_DIRTY_ABSTRANSFORM | EFL_DIRTY_ABSVELOCITY);

			int ticks = TIME_TO_TICKS(flTime);

			// calculate animations based on ticks aka server frames instead of render frames
			Interfaces::m_pGlobalVars->curtime = flTime;
			Interfaces::m_pGlobalVars->frametime = Interfaces::m_pGlobalVars->interval_per_tick;

			auto animstate = player->m_PlayerAnimState();
			if (animstate && animstate->m_nLastFrame >= Interfaces::m_pGlobalVars->framecount)
				animstate->m_nLastFrame = Interfaces::m_pGlobalVars->framecount - 1;

			for (int i = 0; i < player->m_AnimOverlay().Count(); ++i) {
				player->m_AnimOverlay().Base()[i].m_pOwner = player;
				player->m_AnimOverlay().Base()[i].m_pStudioHdr = player->m_pStudioHdr();
			}

			static auto& EnableInvalidateBoneCache = **reinterpret_cast<bool**>(Memory::Scan(XorStr("client.dll"), XorStr("C6 05 ? ? ? ? ? 89 47 70")) + 2);

			// make sure we keep track of the original invalidation state
			const auto oldInvalidationState = EnableInvalidateBoneCache;

			// is player bot?
			auto IsPlayerBot = [&]() -> bool {
				player_info_t info;
				if (Interfaces::m_pEngine->GetPlayerInfo(player->EntIndex(), &info))
					return info.fakeplayer;

				return false;
			};

			// attempt to resolve the player, once per update (the first simulated tick): the eye angles it writes stay
			// for the rest of the choke, and its counters and timers must not run once per choked tick
			if (resolve && !player->IsTeammate(C_CSPlayer::GetLocalPlayer()) && !IsPlayerBot()) {

				player->m_angEyeAngles().x = current->m_angEyeAngles.x; // not what they sent when a shot sat inside the packet
				g_Resolver.DetectLbyBreaker(player, current.Xor(), previous.Xor());
				g_Resolver.ResolveYaw(player, current.Xor());

				// predict lby updates
				g_Resolver.PredictBodyUpdates(player, current.Xor(), previous.Xor());

				bool bValid = previous.Xor();

				// we're sure that we resolved the player.
				if (bValid)
				{

					bool running = current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_WALK && current.Xor()->m_vecVelocity.Length() > 70.f;
					current.Xor()->m_bResolved = current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_LBY_UPDATE ||
						current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_SHOT || running;
				}
				else
				{
					current.Xor()->m_bResolved = current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_LBY_UPDATE || current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_WALK
						|| current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_SHOT;
				}

				bool bResolved = current.Xor()->m_bResolved;
				if (g_Vars.rage.override_resolver_flicks) {
					if (current.Xor()->m_iResolverMode == EResolverModes::RESOLVE_LBY_UPDATE)
						bResolved = false;
				}

				// if the enemy is resolved, why bother overriding?
				g_Resolver.ResolveManual(player, current.Xor(), bResolved);
			}
			else if (resolve) // a bot: nothing to resolve, but the player list's table counts hits by stance
				g_Resolver.NoteStance(player, current.Xor());

			// a player with no fake (a bot, or the resolver found none): their sent yaw is real, so a stale LBY far
			// from it puts the feet with the eyes, as the server has them
			const bool noFake = IsPlayerBot() || current->m_iResolverMode == EResolverModes::RESOLVE_NONE;
			if (animstate && noFake && FeetWithEyes(standing, sinceLbyChange, player->m_angEyeAngles().y, current->m_flLowerBodyYawTarget))
				animstate->m_flAbsRotation = player->m_angEyeAngles().y;

			player->UpdateClientSideAnimationEx();

			// we don't want to enable cache invalidation by accident
			EnableInvalidateBoneCache = oldInvalidationState;

			Interfaces::m_pGlobalVars->curtime = curtime;
			Interfaces::m_pGlobalVars->frametime = frametime;
		};

		SimulationRestore SimulationRecordBackup;
		SimulationRecordBackup.Setup(player);

		auto animState = player->m_PlayerAnimState();

		// seed the anim state from the server layers of the record we animate from
		auto SeedFromLayers = [&](const C_AnimationRecord* from) {
			animState->m_flFeetCycle = from->m_flFeetCycle;

			// move weight (layer 6) only maps to the anim state while grounded, not landing (layer 5), and mid-blend
			const auto& moveLayer = from->m_serverAnimOverlays[6];
			const bool bGrounded = (from->m_fFlags & FL_ONGROUND) && (current->m_fFlags & FL_ONGROUND);
			const bool bLanding = from->m_serverAnimOverlays[5].m_flWeight > 0.0f || current->m_serverAnimOverlays[5].m_flWeight > 0.0f;
			if (bGrounded && !bLanding && moveLayer.m_flWeight > 0.0f && moveLayer.m_flWeight < 1.0f)
				animState->m_flFeetYawRate = moveLayer.m_flWeight;

			// anim state offsets verified in 1.36.2.9 client.dll (SetUpLean / SetUpMovement)
			constexpr uintptr_t ACCELERATION_WEIGHT = 0x180;
			constexpr uintptr_t STRAFE_CHANGE_WEIGHT = 0x190;
			constexpr uintptr_t STRAFE_CHANGE_CYCLE = 0x198;
			constexpr uintptr_t STRAFE_SEQUENCE = 0x19C;

			const auto base = uintptr_t(animState);
			const auto& leanLayer = from->m_serverAnimOverlays[12];
			const auto& strafeLayer = from->m_serverAnimOverlays[7];
			*(float*)(base + ACCELERATION_WEIGHT) = leanLayer.m_flWeight;
			*(float*)(base + STRAFE_CHANGE_WEIGHT) = strafeLayer.m_flWeight;
			*(float*)(base + STRAFE_CHANGE_CYCLE) = strafeLayer.m_flCycle;
			*(int*)(base + STRAFE_SEQUENCE) = strafeLayer.m_nSequence;
		};

		if (previous.IsValid()) {
			if (previous->m_bIsInvalid && current->m_fFlags & FL_ONGROUND) {
				animState->m_bOnGround = true;
				animState->m_bLand = false; // no landing animation after a gap in the records (0x109; m_bHitground is 0x10A)
			}

			SeedFromLayers(previous.Xor());

			std::memcpy(player->m_AnimOverlay().Base(), previous->m_serverAnimOverlays, sizeof(previous->m_serverAnimOverlays));
		}
		else {
			SeedFromLayers(current.Xor());
		}

		if (current->m_iChokeTicks > 1 && !this->m_vecSimulationData.empty()) {
			for (auto it = this->m_vecSimulationData.begin(); it < this->m_vecSimulationData.end(); it++) {
				m_bForceVelocity = true;
				const auto& simData = *it;
				if (simData.bOnGround) {
					player->m_fFlags() |= FL_ONGROUND;
				}
				else {
					player->m_fFlags() &= ~FL_ONGROUND;
				}

				player->m_vecOrigin() = simData.m_vecOrigin;
				player->m_flDuckAmount() = simData.m_flDuckAmount;
				player->m_vecVelocity() = simData.m_vecVelocity;
				player->SetAbsVelocity(simData.m_vecVelocity);
				player->SetAbsOrigin(simData.m_vecOrigin);
				player->m_flLowerBodyYawTarget() = simData.m_flLowerBodyYawTarget;

				UpdateAnimations(player, simData.m_flTime, it == this->m_vecSimulationData.begin());

				m_bForceVelocity = false;

				// the server animates a packet ONCE, on its first command, with the whole gap since its last update as the
				// step (server.dll: CCSGOPlayerAnimState::Update 0x104330C0 skips the frame's other commands), and lag
				// compensation keeps that pose with the position after the last command. Stepping every choked tick put
				// the feet and body where the server never had them (a 13-tick runner missed inside the cone). The record's
				// own origin goes back on before the bones (SimulationRecordBackup below)
				// ... and the packet's end state back on the player: the record copies velocity and flags from it, and the
				// first tick's (part way through a speed-up) skewed extrapolation and the next record's previous velocity
				const auto& last = this->m_vecSimulationData.back();
				if (last.bOnGround)
					player->m_fFlags() |= FL_ONGROUND;
				else
					player->m_fFlags() &= ~FL_ONGROUND;
				player->m_vecOrigin() = last.m_vecOrigin;
				player->m_flDuckAmount() = last.m_flDuckAmount;
				player->m_vecVelocity() = last.m_vecVelocity;
				player->SetAbsVelocity(last.m_vecVelocity);
				player->SetAbsOrigin(last.m_vecOrigin);
				break;
			}
		}
		else {
			m_bForceVelocity = true;
			this->player->SetAbsVelocity(current->m_vecAnimationVelocity);
			this->player->SetAbsOrigin(current->m_vecOrigin);
			this->player->m_flLowerBodyYawTarget() = current->m_flLowerBodyYawTarget;

			UpdateAnimations(player, this->m_flOldSimulationTime + Interfaces::m_pGlobalVars->interval_per_tick, true);

			m_bForceVelocity = false;
		}

		SimulationRecordBackup.Apply(player);
		player->InvalidatePhysicsRecursive(8);
	}
}