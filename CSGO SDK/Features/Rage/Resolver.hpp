#pragma once
#include "LagCompensation.hpp"
#include <vector>
#include <deque>

namespace Engine {
	// taken from supremacy
	enum EResolverModes : size_t {
		RESOLVE_NONE = 0,
		RESOLVE_WALK,
		RESOLVE_STAND,
		RESOLVE_FREESTAND,
		RESOLVE_LAST_LBY,
		RESOLVE_BRUTEFORCE,
		RESOLVE_AIR,
		RESOLVE_LBY_UPDATE,
		RESOLVE_FAKEWALK,
		RESOLVE_SHOT,      // fired on the tick they sent: the networked angles are their aim, nothing to resolve
		RESOLVE_PATTERN,   // the angle our head hits proved for this player (the player list's Match pattern)
	};

	struct CResolverData {
		struct LastMoveData_t {
			float m_flLowerBodyYawTarget;
			float m_flSimulationTime;
			float m_flAnimTime;
			Vector m_vecOrigin;
		};

		bool m_bCollectedValidMoveData;
		bool m_bWentDormant;
		bool m_bPredictingUpdates;

		Vector m_vecSavedOrigin;
		LastMoveData_t m_sMoveData;

		float m_flBestYaw;
		float m_flBestDistance;

		LbyTimer m_LbyTimer; // when the server next updates their standing LBY, and whether the one they have is their real
		float m_flFinalResolverYaw;
		float m_flOldLowerBodyYawTarget;
		bool  m_bCollectedFreestandData;
		int m_iMissedShots = 0;
		int m_iMissedShotsLBY = 0;

		// LBY breaker detection (layer 3 balance adjust); cleared when they move again
		bool m_bBreaksLby = false;
		int m_iBalanceAdjusts = 0;
		bool m_bFakeOnLby = false; // standing with a choked fake sent on their LBY: Deatomizer's signature
		int m_iFakeOnLbyRecords = 0; // standing choked records in a row with the fake on their LBY
		int m_iStillAdjusts = 0;     // balance adjusts in a row with the yaw they send unchanged: LBY flicks, not a turning view
		static constexpr float NO_ADJUST_YAW = 1000.f; // no adjust seen yet: never near a real yaw (SentYawHeld)
		float m_flAdjustYaw = NO_ADJUST_YAW; // the yaw they sent at the last one
		float m_flLbyChangeTime = 0.f; // simulation time their LBY last changed (or they last moved)
		bool m_bLbyHeld = false;   // standing with no LBY update well past 1.1 s
		AirLby m_AirLby;           // whether the LBY is a yaw they had in the air
		LbyWrite m_LbyWrite;       // whether a mover's LBY on this record is its pose's
		bool m_bLanding = false;   // just landed and running: the LBY is still the takeoff's
		int m_iMoveStartSide = 0;  // side of their standing LBY their feet were on at their last move start (MoveStartSide)
	};

	class CResolver {
	private:
		void ResolveAngles(C_CSPlayer* player, C_AnimationRecord* record);
		void ResolveWalk(C_CSPlayer* player, C_AnimationRecord* record);
		void StoreMove(C_CSPlayer* player, C_AnimationRecord* record);
		void ResolveStand(C_CSPlayer* player, C_AnimationRecord* record);
		void ResolveAir(C_CSPlayer* player, C_AnimationRecord* record);
		void ResolveFakewalk(C_CSPlayer* player, C_AnimationRecord* record);
		bool ShouldUseFreestand(C_CSPlayer* player, C_AnimationRecord* record);
		bool Freestand(C_CSPlayer* player, C_AnimationRecord* record);
		bool CoverYaw(C_CSPlayer* player, float& yaw);
		void LearnMoveStart(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev);
		bool bFacingright;
		bool bFacingleft;
	public:
		void ResolveManual(C_CSPlayer* player, C_AnimationRecord* record, bool bDisallow = false);
		void NoteStance(C_CSPlayer* player, C_AnimationRecord* record);
		static bool IsGuess(int mode); // a yaw we guessed, not one we saw
		void ResolveYaw(C_CSPlayer* player, C_AnimationRecord* record);
		void PredictBodyUpdates(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev);
		void DetectLbyBreaker(C_CSPlayer* player, C_AnimationRecord* record, C_AnimationRecord* prev);
	public:
		// check if the players yaw is sideways.
		bool IsLastMoveValid(C_AnimationRecord* record, float m_yaw) {
			auto local = C_CSPlayer::GetLocalPlayer();
			if (!local)
				return false;
			Vector angAway;
			Math::VectorAngles(local->m_vecOrigin() - record->m_vecOrigin, angAway);
			const float delta = fabs(Math::AngleNormalize(angAway.y - m_yaw));
			return delta > 20.f && delta < 160.f;
		}

		// freestanding.
		class AdaptiveAngle {
		public:
			float m_yaw;
			float m_dist;

		public:
			// ctor.
			__forceinline AdaptiveAngle() :
				m_yaw{ },
				m_dist{ }
			{ };

			__forceinline AdaptiveAngle(float yaw, float penalty = 0.f) {
				// set yaw.
				m_yaw = Math::AngleNormalize(yaw);

				// init distance.
				m_dist = 0.f;

				// remove penalty.
				m_dist -= penalty;
			}
		};
		void FindBestAngle(C_CSPlayer* player);
	};

	extern CResolver g_Resolver;
	extern CResolverData g_ResolverData[65];
}