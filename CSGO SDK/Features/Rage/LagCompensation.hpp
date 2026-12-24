#pragma once
#include "../../SDK/sdk.hpp"

#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Classes/Player.hpp"

#include "ResolverMath.hpp"
#include <map>
#include <deque>
#include "AnimationSystem.hpp"

#define RESOLVER_SIDE_FAKE 0
#define RESOLVER_SIDE_LEFT 1
#define RESOLVER_SIDE_RIGHT -1

#define ANIMATION_RESOLVER_FAKE 1
#define ANIMATION_RESOLVER_LEFT 2
#define ANIMATION_RESOLVER_RIGHT 4

namespace Engine
{
	// base lag record, generally used for backup and restore
	class C_BaseLagRecord {
	public:
		C_CSPlayer* player = nullptr;
		Vector m_vecMins, m_vecMaxs;
		Vector m_vecOrigin;
		QAngle m_angAngles;
		float m_flAbsRotation;
		int m_fFlags = 0; // restored with the rest: scanning an old record writes its flags onto the player

		float m_flSimulationTime;

		alignas(16) matrix3x4_t m_BoneMatrix[128];

		void Setup(C_CSPlayer* player);
		void Apply(C_CSPlayer* player);
	};

	// full lag record, will be stored in lag compensation history
	class C_LagRecord : public C_BaseLagRecord {
	public:
		float m_flServerLatency;
		float m_flRealTime;
		float m_flLastShotTime;
		float m_flEyeYaw;
		float m_flEyePitch;
		float m_flAnimationVelocity;

		bool m_bIsValid;
		bool m_bBonesCalculated;
		bool m_bResolved;
		bool m_bIsWalking;
		bool m_bIsRunning;
		bool m_bIsSideways;
		float m_flAbsRotation;

		int m_iFlags;
		int m_iLaggedTicks = 0;
		int m_iResolverMode;
		bool m_bEarlyLby = false;
		int m_iChokeTicks = 0;          // from the alive-loop layer (AnimationSystem)
		int m_iAfterShot = -1;          // commands their packet ran after a shot in it (-1: none), for the shot log
		float m_flLowerBodyYaw = 0.f;
		float m_flNetworkedEyeYaw = 0.f; // what they sent; m_flEyeYaw is our resolved guess
		float m_flMoveYaw = 0.f;         // direction their origin moved (air / fake-walk guesses hang off it)
		int m_iResolverStep = -1;        // which guess of the mode's rotation this record used (-1: none)
		int m_iGuessMisses = 0;          // the mode's miss count it was picked with (CountGuessMiss)
		players::Stance m_Stance = players::Stance::Standing; // when it was resolved, with the yaws a pattern can hang on
		players::References m_References;

		float m_flInterpolateTime = 0.f;

		// for sorting
		Vector m_vecVelocity;
		float m_flDuckAmount;

		bool m_bSkipDueToResolver = false; // skip record in hitscan
		bool m_bTeleportDistance = false; // teleport distance was broken
		bool m_bExtrapolated = false;     // copy moved forward to where the server will rewind to (high ping)
		int m_iPredictedTicks = 0;        // lag breaker: copy moved this far ahead, to where their next packets put them
		// the record before this one, as it was when this one came in: an air lag breaker's history is cut to the newest
		// record every frame, so the strafe curve (StrafeTurn) reads it from here
		Vector m_vecPrevVelocity{};
		float m_flPrevSimulationTime = 0.f;
		bool m_bPrevInAir = false;
		int m_iPrevTicks = 0;             // how many ticks that one's own packet carried (0: not known)
		float m_flEndVz = NAN;            // in the air: vertical speed where their packet ended (EndOfPacketVz); NAN: not known
		// for the shot log, lag breakers only
		float m_flShotElapsed = 0.f;      // server time we counted from their packet running to our shot running
		bool m_bReplayed = false;         // the record before, moved on as a shot's would be: how far off it came out
		Vector m_vecReplayOff{};

		float GetAbsYaw();
		matrix3x4_t* GetBoneMatrix();
		void Setup(C_CSPlayer* player);
		void Apply(C_CSPlayer* player);
	};

	class C_EntityLagData {
	public:
		C_EntityLagData();

		static void UpdateRecordData(Encrypted_t< C_EntityLagData > pThis, C_CSPlayer* player, const player_info_t& info, int updateType);

		void Clear();
		void ResetMisses(); // miss counters and ruled-out yaws: new round or new player

		std::deque<Engine::C_LagRecord> m_History = {};
		int m_iUserID = -1;

		float m_flLastUpdateTime = 0.0f;
		float m_flRate = 0.0f;

		int m_iMissedShots = 0;
		int m_iMissedShotsLBY = 0;
		int m_iMissedShotsLastmove = 0;
		int m_iMissedShotsFreestand = 0;
		int m_iMissedShotsBrute = 0;
		int m_iMissedShotsAir = 0;
		int m_iMissedAirGuess = -1;   // which air guess missed last (while m_iMissedShotsAir > 0)
		int m_iMissedShotsWalk = 0;   // kept while they move; cleared at round start
		int m_iMissedShotsFakewalk = 0;
		// per resolver mode, the guess step that last hit this player; rotations start there (kept across rounds)
		int m_iLearnedStep[9] = { };
		// per resolver mode, yaws missed bullets proved wrong (standing modes share the bruteforce slot)
		RuledOutYaws m_RuledOut[9];
		int m_iMissedShotsDistort = 0;
		bool m_bHitLastMove = false;
		std::deque< float > m_flLastMoveYaw;

		bool m_bGotAbsYaw = false;
		bool m_bGotAbsYawShot = false;
		bool m_bNotResolveIfShooting = false;
		bool m_bRateCheck = false;
		float m_flAbsYawHandled = 0.f;

		// ragebot scan data
		float m_flLastSpread, m_flLastInaccuracy;
		float m_flLastScanTime;
		Vector m_vecLastScanPos;

		// autowall resolver stuff
		float m_flEdges[4];
		float m_flDirection;
	};

	class __declspec(novtable) LagCompensation : public NonCopyable {
	public:
		static LagCompensation* Get();

		virtual void Update() = 0;
		virtual bool IsRecordInBounds(const Engine::C_LagRecord& record, float target_time = 0.2f, int tickbase_shift = -1, bool tick_count_check = true) const = 0;;
		virtual float GetLerp() const = 0;

		virtual Encrypted_t<C_EntityLagData> GetLagData(int entindex) = 0;

		virtual void ClearLagData() = 0;

		float m_flOutLatency;
		float m_flServerLatency;
	protected:
		LagCompensation() { };
		virtual ~LagCompensation() { };
	};
}
