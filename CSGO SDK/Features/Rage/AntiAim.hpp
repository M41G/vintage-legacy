#pragma once
#include "../../SDK/sdk.hpp"

namespace Interfaces
{

	// what our anti-aim showed the server on one command, for the "hit taken" log
	struct AntiAimSnapshot {
		int         command = 0;
		float       time = 0.f;         // realtime when it was made
		const char* condition = "";
		bool        ownSettings = true; // false: an unset condition fell back to standing's
		float       view = 0.f, real = 0.f, fake = 0.f, lby = 0.f;
		float       serverLby = 0.f;    // the LBY the server last sent us (lby is our prediction of it)
		Vector      origin{}, eye{};    // where we stood: an enemy's miss is measured against this, not where we are now
		float       sinceFlick = -1.f;  // seconds since our last LBY flick tick, -1 if none yet
		float       stillFor = 0.f;     // seconds we've stood still on the ground (0 while moving or in air)
		float       untilUpdate = 0.f;  // seconds until our predicted LBY update (negative: overdue)
		bool        freestand = false, onGround = true;
		int         choked = 0;
		float       speed = 0.f, duck = 0.f, pitch = 0.f;
		bool        realShown = false;  // the packet's first command moved (the LBY is our real), or it was one command (no fake)
		const char* spot = "none";     // misdirection's head spot that packet (left and right as we face the enemy)
	};

	class __declspec(novtable) AntiAimbot : public NonCopyable {
	public:
		static Encrypted_t<AntiAimbot> Get();
		// what `shooter` was aiming at when the shot we heard about at `heardAt` (realtime) was fired: older than when the
		// server ran it, by their own round trip. An estimate (their ping, 2 ticks of interpolation). False: nothing recorded
		virtual bool SnapshotForShot(C_CSPlayer* shooter, float heardAt, AntiAimSnapshot& out) = 0;
		// an enemy bullet's path (from bullet_impact) and our taking damage (attacker's index), for "hide in last miss"
		virtual void OnEnemyBullet(C_CSPlayer* shooter, const Vector& impact) = 0;
		virtual void OnHitTaken(int attacker, bool head) = 0;
		virtual void OnRoundStart() = 0; // drops the misses and their reactions: new round, new spawn
		virtual void OnNewMap() = 0;     // forgets the Auto pitch's memory: user ids start over on another server
		virtual void Main(bool* bSendPacket, bool* bFinalPacket, Encrypted_t<CUserCmd> cmd, bool ragebot) = 0;
		virtual void PrePrediction(bool* bSendPacket, Encrypted_t<CUserCmd> cmd) = 0;
	protected:
		AntiAimbot() { };
		virtual ~AntiAimbot() { };
	};
}
