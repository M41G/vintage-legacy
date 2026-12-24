#include "LagCompensation.hpp"
#include "Resolver.hpp"
#include "LagCompMath.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/sdk.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"

#include "../../SDK/CVariables.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/core.hpp"
#include "TickbaseShift.hpp"
#include "../../Utils/FnvHash.hpp"

#include "../Visuals/EventLogger.hpp"

#include "Autowall.h"
#include "../Miscellaneous/Movement.hpp"

#include "../Game/SetupBones.hpp"
#include "../../Utils/Threading/Threading.h"
#include "../../Utils/Threading/shared_mutex.h"

#include "../../Utils/InputSys.hpp"

#include "../Rage/FakeLag.hpp"

#include "../../Hooking/Hooked.hpp"

#include "AnimationSystem.hpp"
#include "TickbaseShift.hpp"

#include <sstream>

#define MT_SETUP_BONES
//#define DEBUG_RESOLVER
namespace Engine
{
	struct LagCompData {
		std::map< int, Engine::C_EntityLagData > m_PlayerHistory;

		float m_flLerpTime, m_flOutLatency, m_flServerLatency;
		bool m_GetEvents = false;
	};

	static LagCompData _lagcomp_data;

	class C_LagCompensation : public Engine::LagCompensation {
	public:
		virtual void Update();
		virtual bool IsRecordInBounds(const Engine::C_LagRecord& record, float target_time = 0.2f, int tickbase_shift = -1, bool bDeadTimeCheck = true) const;
		virtual void SetupLerpTime();

		virtual Encrypted_t<C_EntityLagData> GetLagData(int entindex) {
			C_EntityLagData* data = nullptr;
			if (lagData->m_PlayerHistory.count(entindex) > 0)
				data = &lagData->m_PlayerHistory.at(entindex);
			return Encrypted_t<C_EntityLagData>(data);
		}



		virtual float GetLerp() const {
			return LerpTime(g_Vars.cl_interp->GetFloat(), g_Vars.cl_interp_ratio->GetFloat(), g_Vars.cl_updaterate->GetFloat(),
				g_Vars.sv_client_min_interp_ratio->GetFloat(), g_Vars.sv_client_max_interp_ratio->GetFloat(),
				g_Vars.sv_minupdaterate->GetFloat(), g_Vars.sv_maxupdaterate->GetFloat());
		}

		virtual void ClearLagData() {
			lagData->m_PlayerHistory.clear();
		}

		C_LagCompensation() : lagData(&_lagcomp_data) { };
		virtual ~C_LagCompensation() { };
	private:

		Encrypted_t<LagCompData> lagData;
	};

	C_LagCompensation g_LagComp;
	Engine::LagCompensation* Engine::LagCompensation::Get() {
		return &g_LagComp;
	}

	Engine::C_EntityLagData::C_EntityLagData() {
		;
	}

	void C_LagCompensation::Update() {
		if (!Interfaces::m_pEngine->IsInGame() || !Interfaces::m_pEngine->GetNetChannelInfo()) {
			lagData->m_PlayerHistory.clear();
			return;
		}

		auto updateReason = 0;

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || !g_Vars.globals.HackIsReady)
			return;



		for (int i = 1; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			auto player = C_CSPlayer::GetPlayerByIndex(i);
			if (!player || player == local || !player->IsPlayer())
				continue;

			player_info_t player_info;
			if (!Interfaces::m_pEngine->GetPlayerInfo(player->m_entIndex, &player_info)) {
				continue;
			}

			if (!player->GetClientRenderable())
				continue;

			if (Hooked::player_hooks.count(player->m_entIndex) < 1)
				continue;

			auto lag_data = Encrypted_t<C_EntityLagData>(&lagData->m_PlayerHistory[player->m_entIndex]);
			lag_data->UpdateRecordData(lag_data, player, player_info, updateReason);
		}
	}

	bool C_LagCompensation::IsRecordInBounds(const Engine::C_LagRecord& record, float flTargetTime, int nTickbaseShiftTicks, bool bDeadTimeCheck) const {
		Encrypted_t<INetChannel> pNetChannel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		if (!pNetChannel.IsValid())
			return false;

		C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal)
			return false;

		// the server runs our command at about our predicted tickbase time, less a held double tap charge (its dropped
		// commands never ran on the server, as in CanShoot): with 14 held every limit here was 219 ms off
		const float arrival = TICKS_TO_TIME(pLocal->m_nTickBase() - g_DoubleTap.charged);
		const float maxUnlag = g_Vars.sv_maxunlag->GetFloat();
		// the server adds our lerp unrounded. Its latency towards us is measured on its side as the round trip,
		// which is our outgoing plus incoming (incoming alone is ~0 without fake latency, so records the server
		// accepts at 100+ ms ping were judged too old)
		const float lerp = g_Vars.globals.m_lerp; // the 2018 server adds its m_fLerpTime as a float, not in ticks
		const float serverOut = pNetChannel->GetLatency(FLOW_OUTGOING) + pNetChannel->GetLatency(FLOW_INCOMING);
		const float simTime = record.m_flSimulationTime;
		const float tickDelta = std::abs(std::clamp(serverOut + lerp, 0.f, maxUnlag) - (arrival - simTime));

		if (!bDeadTimeCheck)
			return tickDelta <= 0.2f;

		// valid only if the server rewinds to exactly this record. The margin (logged per shot) is how far
		// inside the limits it sat, or, when negative, how much newer a moment the server will use instead
		const float evalTime = ServerEvalTime(arrival, serverOut, lerp, simTime, maxUnlag);
		const bool exact = std::abs(evalTime - simTime) < Interfaces::m_pGlobalVars->interval_per_tick * 0.5f;
		g_Vars.globals.m_flLastLagCompMargin = exact ? std::min(0.2f - tickDelta, simTime - std::trunc(arrival - maxUnlag)) : simTime - evalTime;
		// room for our ping to wobble before the server sees the shot: a record 10 ms inside the limits at 185 ms
		// ping missed as "resolver" (the server rewound to a newer moment). One tick, or 10% of the round trip
		const float jitterRoom = std::max(Interfaces::m_pGlobalVars->interval_per_tick, 0.1f * serverOut);
		return exact && g_Vars.globals.m_flLastLagCompMargin >= jitterRoom;
	}


	float GetClientInterpAmount() {
		return Engine::LagCompensation::Get()->GetLerp();
	}

	void C_LagCompensation::SetupLerpTime() {


		lagData->m_flLerpTime = GetClientInterpAmount();

		auto netchannel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
		lagData->m_flOutLatency = netchannel->GetLatency(FLOW_OUTGOING);
		lagData->m_flServerLatency = netchannel->GetLatency(FLOW_INCOMING);
	}

	void Engine::C_EntityLagData::UpdateRecordData(Encrypted_t< C_EntityLagData > pThis, C_CSPlayer* player, const player_info_t& info, int updateType) {
		auto local = C_CSPlayer::GetLocalPlayer();
		auto team_check = g_Vars.rage.enabled && !g_Vars.rage.team_check && player->IsTeammate(C_CSPlayer::GetLocalPlayer());
		if (player->IsDead() || team_check) {
			pThis->m_History.clear();
			pThis->m_flLastUpdateTime = 0.0f;
			pThis->m_flLastScanTime = 0.0f;
			return;
		}

		bool isDormant = player->IsDormant();

		// a second of records: the server rewinds at most 200 ms, and 256 of these (6 KB each, the bone matrices)
		// came to ~2 MB a player, churned every tick
		while (pThis->m_History.size() > size_t(TIME_TO_TICKS(1.0f))) {
			pThis->m_History.pop_back();
		}

		if (isDormant) {
			pThis->m_flLastUpdateTime = 0.0f;
			// broke lag compensation: the older records are unreachable, but the newest is where they are
			if (pThis->m_History.size() > 1 && pThis->m_History.front().m_bTeleportDistance)
				pThis->m_History.resize(1);

			return;
		}

		// the live player, not the record's stored pointer: a slot whose player left can hold a freed one
		if (pThis->m_History.size() > 1 && pThis->m_History.front().m_bTeleportDistance && !(player->m_fFlags() & FL_ONGROUND))
			pThis->m_History.resize(1);

		if (info.userId != pThis->m_iUserID) {
			pThis->Clear();
			pThis->m_iUserID = info.userId;
			// a different player in this slot: the last one's resolver memory (LBY breaker flags, balance adjusts) is not theirs
			Engine::g_ResolverData[player->m_entIndex] = {};
		}

		auto anim_data = AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
		if (!anim_data)
			return;

		if (anim_data->m_AnimationRecord.empty())
			return;

		auto anim_record = &anim_data->m_AnimationRecord.front();
		if (anim_record->m_bShiftingTickbase)
			return;

		// did player update? Only when the animation system took a server update (alive-loop layer moved):
		// the engine's sim time also changes on a wire-0 split, with no new origin behind it
		float simTime = anim_record->m_flSimulationTime;
		if (pThis->m_flLastUpdateTime == simTime)
			return;
		// their simulation time went back (a double tap pulled their tickbase): the records from the old timeline are
		// out of the server's reach, since its newest-first walk stops at the lower one. Drop them, and take this one,
		// instead of adding nothing until the new time climbed past the old peak (up to 14 ticks of stale aim)
		while (!pThis->m_History.empty() && pThis->m_History.front().m_flSimulationTime >= simTime)
			pThis->m_History.pop_front();

		pThis->m_flLastUpdateTime = simTime;

		bool isTeam = local->IsTeammate(player);


		// the newest record so far, before this one goes in front of it
		const bool hadPrev = !pThis->m_History.empty();
		const Vector prevVelocity = hadPrev ? pThis->m_History.front().m_vecVelocity : Vector{};
		const float prevSimTime = hadPrev ? pThis->m_History.front().m_flSimulationTime : 0.f;
		const bool prevInAir = hadPrev && !(pThis->m_History.front().m_iFlags & FL_ONGROUND);

		const float prevEndVz = hadPrev && prevInAir ? pThis->m_History.front().m_flEndVz : NAN;
		const bool prevDucked = hadPrev && (pThis->m_History.front().m_iFlags & FL_DUCKING);
		const float prevHeight = hadPrev ? pThis->m_History.front().m_vecOrigin.z : 0.f;
		const float prevTime = hadPrev ? pThis->m_History.front().m_flPrevSimulationTime : 0.f;
		const int prevTicks = prevTime > 0.f && prevSimTime - prevTime < 0.5f ? TIME_TO_TICKS(prevSimTime - prevTime) : 0;

		// add new record and get reference to newly added record.
		auto record = Encrypted_t<C_LagRecord>(&pThis->m_History.emplace_front());
		record->m_vecPrevVelocity = prevVelocity;
		record->m_flPrevSimulationTime = prevSimTime;
		record->m_bPrevInAir = prevInAir;

		record->Setup(player);
		record->m_iPrevTicks = prevTicks;
		record->m_flRealTime = Interfaces::m_pEngine->GetLastTimeStamp();
		record->m_flServerLatency = Engine::LagCompensation::Get()->m_flServerLatency;
		record->m_flDuckAmount = anim_record->m_flDuckAmount;
		const int packet = hadPrev ? TIME_TO_TICKS(simTime - prevSimTime) : 0;
		if (packet > 0 && packet <= 32 && !(record->m_iFlags & FL_ONGROUND))
			record->m_flEndVz = EndOfPacketVz(record->m_vecOrigin.z - prevHeight, packet, !prevInAir, prevEndVz,
				int((record->m_iFlags & FL_DUCKING) != 0) - int(prevDucked),
				g_Vars.sv_gravity->GetFloat(), Interfaces::m_pGlobalVars->interval_per_tick);
		record->m_flEyeYaw = anim_record->m_angEyeAngles.yaw;
		record->m_flNetworkedEyeYaw = anim_record->m_flNetworkedEyeYaw;
		record->m_flMoveYaw = anim_record->m_flMoveYaw;
		record->m_iResolverStep = anim_record->m_iResolverStep;
		record->m_iGuessMisses = anim_record->m_iGuessMisses;
		record->m_Stance = anim_record->m_Stance;
		record->m_References = anim_record->m_References;
		record->m_flEyePitch = anim_record->m_angEyeAngles.pitch;
		record->m_iAfterShot = anim_record->m_iAfterShot;
		record->m_bIsValid = !anim_record->m_bIsInvalid;
		record->m_bBonesCalculated = anim_data->m_bBonesCalculated;
		record->m_flAnimationVelocity = player->m_PlayerAnimState()->m_velocity;
		record->m_bTeleportDistance = anim_record->m_bTeleportDistance;
		record->m_flAbsRotation = player->m_PlayerAnimState()->m_flAbsRotation;
		record->m_iLaggedTicks = TIME_TO_TICKS(anim_data->m_flSimulationTime - anim_data->m_flOldSimulationTime);
		record->m_bResolved = anim_record->m_bResolved;
		record->m_iResolverMode = anim_record->m_iResolverMode;
		record->m_bEarlyLby = anim_record->m_bEarlyLby;
		record->m_iChokeTicks = anim_record->m_iChokeTicks;
		record->m_flLowerBodyYaw = anim_record->m_flLowerBodyYawTarget;

		std::memcpy(record->m_BoneMatrix, anim_data->m_Bones, std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));
	}

	void Engine::C_EntityLagData::Clear() {
		this->m_History.clear();
		m_iUserID = -1;
		std::fill(std::begin(m_iLearnedStep), std::end(m_iLearnedStep), 0); // a different player now
		ResetMisses(); // and nothing we missed on the last one in this slot carries over
		m_flLastScanTime = 0.0f;
		m_flLastUpdateTime = 0.0f;
	}

	void Engine::C_EntityLagData::ResetMisses() {
		m_iMissedShots = m_iMissedShotsLBY = m_iMissedShotsLastmove = m_iMissedShotsFreestand = 0;
		m_iMissedShotsBrute = m_iMissedShotsAir = m_iMissedShotsWalk = m_iMissedShotsFakewalk = m_iMissedShotsDistort = 0;
		for (auto& ruled : m_RuledOut)
			ruled.Clear();
	}

	float C_LagRecord::GetAbsYaw() {
		return this->m_angAngles.yaw;
	}

	matrix3x4_t* C_LagRecord::GetBoneMatrix() {
		if (!this->m_bBonesCalculated)
			return this->m_BoneMatrix;

		return this->m_BoneMatrix;
	}

	void Engine::C_LagRecord::Setup(C_CSPlayer* player) {
		auto collidable = player->m_Collision();
		this->m_vecMins = collidable->m_vecMins;
		this->m_vecMaxs = collidable->m_vecMaxs;

		this->m_vecOrigin = player->m_vecOrigin();
		this->m_angAngles = player->GetAbsAngles();

		this->m_vecVelocity = player->m_vecVelocity();
		this->m_flSimulationTime = player->m_flSimulationTime();

		this->m_iFlags = player->m_fFlags();

		std::memcpy(this->m_BoneMatrix, player->m_CachedBoneData().Base(),
			std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));

		this->player = player;
	}

	void Engine::C_LagRecord::Apply(C_CSPlayer* player) {
		auto collidable = player->m_Collision();
		collidable->SetCollisionBounds(this->m_vecMins, this->m_vecMaxs);

		player->m_flSimulationTime() = this->m_flSimulationTime;

		QAngle absAngles = this->m_angAngles;
		absAngles.yaw = this->GetAbsYaw();

		player->m_fFlags() = this->m_iFlags;

		player->SetAbsAngles(absAngles);
		player->SetAbsOrigin(this->m_vecOrigin);

		matrix3x4_t* matrix = GetBoneMatrix();

		if (matrix) {
			std::memcpy(player->m_CachedBoneData().Base(), matrix,
				std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));

			// force bone cache
			player->m_iMostRecentModelBoneCounter() = *(int*)Engine::Displacement.Data.m_uModelBoneCounter;
			player->m_BoneAccessor().m_ReadableBones = player->m_BoneAccessor().m_WritableBones = 0xFFFFFFFF;
			player->m_flLastBoneSetupTime() = FLT_MAX;
		}
	}

	void C_BaseLagRecord::Setup(C_CSPlayer* player) {
		auto collidable = player->m_Collision();
		this->m_vecMins = collidable->m_vecMins;
		this->m_vecMaxs = collidable->m_vecMaxs;

		this->m_flSimulationTime = player->m_flSimulationTime();

		this->m_angAngles = player->GetAbsAngles();
		this->m_vecOrigin = player->m_vecOrigin();
		this->m_fFlags = player->m_fFlags();

		if (player->m_PlayerAnimState() != nullptr)
			this->m_flAbsRotation = player->m_PlayerAnimState()->m_flAbsRotation;

		std::memcpy(this->m_BoneMatrix, player->m_CachedBoneData().Base(),
			std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));

		this->player = player;
	}

	void C_BaseLagRecord::Apply(C_CSPlayer* player) {
		auto collidable = player->m_Collision();
		collidable->SetCollisionBounds(this->m_vecMins, this->m_vecMaxs);

		player->m_flSimulationTime() = this->m_flSimulationTime;

		player->SetAbsAngles(this->m_angAngles);
		player->SetAbsOrigin(this->m_vecOrigin);
		player->m_fFlags() = this->m_fFlags;

		if (player->m_PlayerAnimState() != nullptr)
			player->m_PlayerAnimState()->m_flAbsRotation = this->m_flAbsRotation;

		std::memcpy(player->m_CachedBoneData().Base(), this->m_BoneMatrix,
			std::min(player->m_CachedBoneData().Count(), 128) * sizeof(matrix3x4_t));

		// force bone cache
		player->m_iMostRecentModelBoneCounter() = *(int*)Engine::Displacement.Data.m_uModelBoneCounter;
		player->m_BoneAccessor().m_ReadableBones = player->m_BoneAccessor().m_WritableBones = 0xFFFFFFFF;
		player->m_flLastBoneSetupTime() = FLT_MAX;
	}
}
