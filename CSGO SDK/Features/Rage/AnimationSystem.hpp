#pragma once
#include "../../SDK/sdk.hpp"

#include "../../SDK/Classes/Weapon.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "PlayerPattern.hpp"
#include "ResolverMath.hpp"

#include <map>
#include <deque>


namespace Engine
{
	class C_SideAnimation {
	public:
		alignas(16) matrix3x4_t m_Bones[128]{ };
		float m_flAbsRotation;

		void Update(C_CSPlayer* player) {
			if (!player)
				return;

			auto animState = player->m_PlayerAnimState();
			if (animState)
				m_flAbsRotation = animState->m_flAbsRotation;
		}
	};

	class C_SimulationInfo {
	public:
		bool bOnGround = false;
		float m_flTime = 0.f;
		float m_flDuckAmount = 0.f;
		float m_flLowerBodyYawTarget = 0.f;
		Vector m_vecOrigin{ };
		Vector m_vecVelocity{ };
		QAngle m_angEyeAngles{ };
	};

	class C_AnimationRecord {
	public:
		bool m_bIsInvalid;
		bool m_bTeleportDistance;
		bool m_bShiftingTickbase;
		bool m_bResolved;

		bool m_bNoFakeAngles;
		bool m_bFakeWalking;
		bool m_bFakeFlicking;
		// choked several ticks yet the origin didn't move: standing (fake duck, in-place layers), whatever the
		// velocity estimate says. Logs: "running, last update moved 0 units" targets missed via walk / LBY
		bool m_bInPlace = false;

		Vector m_vecOrigin;
		Vector m_vecVelocity;
		Vector m_vecAnimationVelocity;
		QAngle m_angEyeAngles;
		float m_flNetworkedEyeYaw = 0.f; // what they sent, before the resolver replaces it
		float m_flMoveYaw = 0.f;         // direction their origin moved since the last update (kept when they stand)
		int m_iResolverStep = -1;        // which guess of the mode's rotation the resolver used
		int m_iGuessMisses = 0;          // the mode's miss count it was picked with (CountGuessMiss)
		players::Stance m_Stance = players::Stance::Standing; // when it was resolved, with the yaws a pattern can hang on
		players::References m_References;

		int m_fFlags;
		int m_iChokeTicks;

		float m_flChokeTime;
		float m_flSimulationTime;
		int m_iAfterShot = -1; // commands their packet ran after a shot in it (-1: none), see ShotPosedPitch
		float m_flDuckAmount;
		float m_flDelta;
		float m_flLowerBodyYawTarget;
		float m_flAbsRotation;

		float m_flFeetYawRate;
		float m_flFeetCycle;

		int m_iResolverMode;
		LbyTiming m_LbyTiming = LbyTiming::NoChange; // an LBY change seen on this record while standing or fake walking
		bool m_bEarlyLby = false; // LAST_LBY from an early LBY change, not the last move
		std::string m_resolver_mode;
		std::string m_resolver_mode2;
		C_AnimationLayer m_serverAnimOverlays[13];
	};

	class C_AnimationData {
	public:
		void Update();
		void Collect(C_CSPlayer* player);

		void SimulateAnimations(Encrypted_t<Engine::C_AnimationRecord> current, Encrypted_t<Engine::C_AnimationRecord> previous);

		C_CSPlayer* player;
		int ent_index;

		float m_flSpawnTime;
		float m_flSimulationTime;
		float m_flOldSimulationTime;

		Vector m_vecOrigin;

		bool m_bIsDormant = false;
		bool m_bBonesCalculated = false;
		bool m_bUpdated = false;
		bool m_bForceVelocity = false;
		bool m_bDidForceVelocity = false;

		bool m_bResolved = false;
		bool m_bIsAlive = false;
		bool m_bInvertedSide = false;
		bool m_bForceFake = false;
		float m_flLastScannedYaw = 0.0f;

		int m_iCurrentTickCount = 0;
		int m_iOldTickCount = 0;
		int m_iTicksAfterDormancy = 0;
		int m_iTicksUnknown = 0;
		int m_iLastLowDeltaTick = 0;

		Vector m_vecOldVelocity;

		std::deque<C_AnimationRecord> m_AnimationRecord;
		std::vector<C_SimulationInfo> m_vecSimulationData;

		alignas(16) matrix3x4_t m_Bones[128]{ };
		float m_flAbsRotation;

		// when this player's LBY last changed, by simulation time (FeetWithEyes)
		float m_flLastLby = 1e9f;
		float m_flLbyChangedTime = 0.f;
	};

	class __declspec(novtable) AnimationSystem : public NonCopyable {
	public:
		static Encrypted_t<AnimationSystem> Get();

		virtual void CollectData() = 0;
		virtual void Update() = 0;
		virtual C_AnimationData* GetAnimationData(int index) = 0;

	protected:
		AnimationSystem() { };
		virtual ~AnimationSystem() { };
	};
}
