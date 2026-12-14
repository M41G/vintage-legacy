#pragma once
#include "LagCompensation.hpp"
#include <vector>
#include <deque>

namespace Engine
{
	struct ShotSnapshot {
		int id = 0;           // stable handle: weapon fires find their snapshot by this, never by a stored iterator
		int playerIdx;
		int outSequence;
		bool correctEyePos;
		bool correctSequence;
		C_CSPlayer* player;
		Engine::C_LagRecord resolve_record;
		Vector eye_pos;
		float time;
		bool doubleTap;

		// onepaste
		Vector AimPoint;

		int Hitgroup;
		int Hitbox;
		int ResolverType;

		int m_nSelectedDamage;
		int backtrackTicks;   // how far behind the newest record the shot record was

		// our side of the shot, for telling real spread from aim that never applied
		float hitchance = 0.f;
		float cone = 0.f;          // inaccuracy + spread, radians
		float speed = 0.f;
		float accurateSpeed = 0.f;
		bool scoped = false;
		float lagCompMargin = 0.f; // seconds inside the server's backtrack limit (small = risky)
		float latency = 0.f;       // our outgoing + incoming latency, seconds
		float updateMove = 0.f;    // units the target moved in its newest update (lag comp breaks past 64)
		float eyeHeight = 0.f;     // eye above our origin when the shot was aimed

		// damage inputs at the shot, for checking the predicted damage
		int baseDamage = 0;
		float distance = 0.f;
		int targetArmor = 0;
		bool targetHelmet = false;

		// recoil at the shot: spray position and the punch we compensated for
		float recoilIndex = 0.f;
		float punch = 0.f;
	};

	struct PlayerHurt_t {
		int damage;
		int hitgroup;
		C_CSPlayer* player;
		int playerIdx;
	};

	struct WeaponFire_t {
		std::vector< Vector > impacts;
		std::vector< PlayerHurt_t > damage;
		int snapshotId = 0;
		std::deque< ShotSnapshot >::iterator snapshot; // looked up from snapshotId each time; never kept across erases
		bool didDraw = false;
	};

	class C_ShotInformation {
	public:
		static Encrypted_t<C_ShotInformation> Get();

		void Start();
		void ProcessEvents();

		void EventCallback(IGameEvent* gameEvent, uint32_t hash);
		void CreateSnapshot(C_CSPlayer* player, const Vector& shootPosition, const Vector& aimPoint, Engine::C_LagRecord* record, int resolverSide, int hitgroup, int hitbox, int nDamage, bool doubleTap = false);
		void CorrectSnapshots(bool is_sending_packet);

		std::deque< ShotSnapshot > m_Shapshots;
		std::vector< WeaponFire_t > m_Weaponfire;

		bool m_GetEvents = false;
	};
}