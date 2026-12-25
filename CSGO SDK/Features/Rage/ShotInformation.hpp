#pragma once
#include "LagCompensation.hpp"
#include "HitPointMath.hpp"
#include "../Miscellaneous/ServerPoseMath.hpp"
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
		TwistPoses poses; // the target's hitboxes per body twist, for the yaw a hit point proves; empty on a backtracked shot
		bool feetAtLby = false; // their feet had settled toward the LBY of the record (YawFromHit)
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
		float pointScale = -1.f;   // the multipoint scale of the edge we aimed at, 0-1, after the spread cap (thigh and foot points ignore it); -1: the centre
		float cone = 0.f;          // inaccuracy + spread, radians
		float inaccuracy = 0.f, spread = 0.f; // the cone's two parts, for the seed check
		int seed = -1;             // our command's random seed & 255: the spread roll, if the server uses it
		bool pellets = false;      // a shotgun: its impacts are different pellets'
		bool retroMoved = false;   // retro-fire moved the shot to an older command (another seed and cone)
		float speed = 0.f;
		float accurateSpeed = 0.f;
		bool scoped = false;
		float lagCompMargin = 0.f; // seconds inside the server's backtrack limit (small = risky)
		float latency = 0.f;       // our outgoing + incoming latency, seconds
		float serverEvalTime = -1.f; // the moment the server will rewind this player to (LagCompMath ServerEvalTime)
		bool ranThere = false;     // a snapshot acknowledged the shot's command
		float serverSim = -1.f;    // their simulation time and origin on the server as it ran the shot (the snapshot that
		float serverTime = 0.f;    // and the server's own time in that snapshot
		Vector serverOrigin;       // acknowledged it); -1: not known
		float updateMove = 0.f;    // units the target moved in its newest update (lag comp breaks past 64)
		float eyeHeight = 0.f;     // eye above our origin when the shot was aimed
		float packetPoseEyeHeight = 0.f; // the second model's eye for the same shot (see Movement.cpp), logged to compare
		float legsEyeHeight = 0.f; // the eye our run of the server's legs has (ServerPose)
		bool legsTrusted = false;  // ... and it was the one aimed from, after this many matching answers
		int legsAgreed = 0;
		ServerPoseMath::Legs legs; // what it animates
		float headNow = 0.f, headPacket = 0.f; // head bone + 1.7 above our origin: this tick's pose, and the packet's first command's
		float landCycle = 0.f, landWeight = 0.f; // our land animation layer (5) when aimed
		int landAirTicks = 0; float landFallSpeed = 0.f; // the last landing: ticks in the air before it, fall speed at touchdown
		float viewHeight = 0.f;    // the unpulled eye (view offset): eyeHeight below it means the head-bone pull was applied
		int command = 0;           // the shot's command, to find the packet that carried it (g_sentPackets)
		int chokedAtShot = 0;      // commands choked when aimed: our anim state (and so the pull) is that many ticks old
		bool landFlag = false;     // our anim state's landing flag (0x109) when aimed: one of the two pull triggers
		float animDuck = 0.f;      // our anim state's duck amount when aimed: the other (any value above 0 pulls)
		bool fired = false;        // the server sent weapon_fire for it; still false at expiry = it never fired there
		float firedTime = 0.f;     // when that came (realtime)
		bool hitFirst = false;     // the server ran a hit on us before it, too late for our prediction to count it in
		int tickbase = 0;          // our predicted tickbase on the shot command
		float nextAttack = 0.f;    // the gun's next primary attack time as we saw it then
		int dtCharged = 0;         // double tap ticks banked when we fired
		float penalty = 0.f;       // the gun's predicted accuracy penalty that the cone was built from
		int weaponMode = 0;        // the gun's own scope mode (picks the scoped or unscoped accuracy values)
		int groundTicks = 0;       // ticks we had been on the ground before the shot (0 = just landed or in air)

		// damage inputs at the shot, for checking the predicted damage
		int baseDamage = 0;
		float distance = 0.f;
		int targetArmor = 0;
		bool targetHelmet = false;

		// recoil at the shot: spray position and the punch we compensated for
		float recoilIndex = 0.f;
		float punch = 0.f;

		// timing: how long the ragebot worked on the shot tick, and how long it waited before firing
		float scanMs = 0.f;        // CPU time from the start of the hitscan to the shot, this tick
		int scanPoints = 0;
		int scanTargets = 0;
		int waitTicks = 0;         // commands between a point first passing minimum damage and the shot
		int waitGun = 0, waitSpeed = 0, waitHitchance = 0, waitEye = 0, waitBody = 0; // of those, ticks blocked by each reason
		int health = 0;            // theirs at the shot
		char stopNote[160] = "none";  // auto stop before this shot: kind, length, speeds
		char wallNote[240] = "none";  // each wall our autowall went through for the aimed point
		char peekNote[200] = "nothing sent yet"; // whether they could hit us at the last spot we sent (DescribePeek)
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
		void ExpireSnapshots();

		void EventCallback(IGameEvent* gameEvent, uint32_t hash);
		void CreateSnapshot(C_CSPlayer* player, const Vector& shootPosition, const Vector& aimPoint, Engine::C_LagRecord* record, int resolverSide, int hitgroup, int hitbox, int nDamage, bool doubleTap = false);
		void CorrectSnapshots(bool is_sending_packet);

		std::deque< ShotSnapshot > m_Shapshots;
		std::vector< WeaponFire_t > m_Weaponfire;

		bool m_GetEvents = false;
		float m_diedAt = 0.f; // our last death (realtime): a shot still on its way then never runs
	};
}