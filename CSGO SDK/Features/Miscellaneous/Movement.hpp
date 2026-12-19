#pragma once
#include "../../SDK/sdk.hpp"

class CCSGOPlayerAnimState;

class C_SimulationData {
public:
	Vector m_vecVeloctity;
	Vector m_vecOrigin;

	int m_iFlags;

	bool m_bJumped;

	C_CSPlayer* m_player;
};

extern void RotateMovement(Encrypted_t<CUserCmd> cmd, QAngle wish_angle, QAngle old_angles);
extern void SimulateMovement(C_SimulationData& data);
extern void ExtrapolatePlayer(C_SimulationData& data, int ticks, const Vector& wishvel, float wishspeed, float maxSpeed);

class C_AnimationLayer;
namespace Interfaces
{
	// auto stop mode bits, in the order of AUTOSTOP_OPTIONS in Vintage/defs.cpp
	enum AutoStopMode { AUTOSTOP_BETWEEN_SHOTS = 1 << 0, AUTOSTOP_FULL = 1 << 1, AUTOSTOP_DUCK = 1 << 2, AUTOSTOP_EARLY = 1 << 3 };

	// Fake duck, after Fatality 2018 (antiaim.cpp fakeduck): 15 commands a packet (14 choked, then the sent one), duck
	// held by phase (below). Sixteen a packet sat at the server's limit and
	// every ~1.5 s a packet ended standing (logs: anim duck back to 0 every 6th cycle).
	// The server runs a packet's commands in one tick, animates the first, and everyone sees the end state. It pulls a
	// shot's eye toward the head of the pose it animated (logs: anim duck 0.675, shots aimed from 64 hit our own cover),
	// and that pose is where the last packet ended. So a crouch shown every packet drags every shot to crouch height.
	// Rise only to shoot, packet by packet: CROUCH holds the duck all packet (everyone sees a full crouch); when the
	// aimbot finds a shot from standing height, RISE lets go of it and is sent as soon as we are nearly up
	// (FAKE_DUCK_RISE_SEND), so SHOT's first command finishes standing and the server animates that; SHOT fires on its
	// first standing commands, ducks right after the shot (or after FAKE_DUCK_SHOT_STAND without one) and is sent once
	// crouched again. Short packets either side of the shot: the near-standing pose shows only until SHOT arrives
	constexpr int FAKE_DUCK_CHOKE = 14;
	constexpr int FAKE_DUCK_SHOT_STAND = 7; // SHOT's most standing commands without a shot; 8 ducked after reach a full crouch
	constexpr float FAKE_DUCK_RISE_SEND = 0.15f;  // RISE is sent at this duck amount: SHOT's first command reaches 0 from it
	// ...and no sooner than this many commands. The server's anim state eases its duck at 6 a second and updates once a
	// packet, on the first command, with the packet's length as its time step: SHOT's first command only animates fully
	// standing when RISE lasted 1/6 s (10.7 ticks). Sent after 7, the server still had us 22% crouched and pulled the
	// shot's eye down into the cover (logs: eye 47.5 on SHOT's first command, anim duck 0.219). The standing pose shows
	// no longer for it: only from RISE arriving until SHOT does
	constexpr int FAKE_DUCK_RISE_COMMANDS = 12;
	constexpr float FAKE_DUCK_CROUCHED = 0.99f;   // SHOT is sent once back down to this
	inline bool fakeDuckShotFired = false;        // SHOT's shot went: its next commands duck
	// SHOT packet's eye height on its first command: the server animates the packet once, on that command, and pulls the
	// shot's eye toward that pose's head, so this is the height the bullet leaves from (logs: 47.5 there, 63.8 when it
	// fired, and the bullet stopped in the cover we were ducking behind)
	inline float fakeDuckShotEye = 0.f;
	constexpr float STANDING_EYE_HEIGHT = 64.0625f; // the game's standing view offset (VEC_VIEW)
	enum class FakeDuckPhase { Crouch, Rise, Shot };
	inline FakeDuckPhase fakeDuckPhase = FakeDuckPhase::Crouch;
	inline bool fakeDuckRiseWanted = false; // set by the aimbot during CROUCH: a target from standing height, gun ready

	class __declspec(novtable) Movement : public NonCopyable {
	public:
		static Movement* Get();
		virtual void PrePrediction(Encrypted_t<CUserCmd> cmd, C_CSPlayer* pLocal, bool* pSendPacket, bool* bFinalPacket, uintptr_t* cl_move) = 0;
		virtual void InPrediction() = 0;
		virtual void PostPrediction() = 0;
		virtual void ThirdPerson() = 0;
		virtual float GetLBYUpdateTime() = 0;
		virtual int GetButtons() = 0;
		virtual QAngle& GetMovementAngle() = 0;
		virtual bool StopPlayer() = 0;
		virtual bool GetStopState() = 0;
		virtual void StopPlayerAtMinimalSpeed() = 0;
		virtual bool CreateMoveRecursion() = 0;
		virtual void AutoStop(int ticks = 1) = 0;
		virtual void InstantStop(CUserCmd* cmd = nullptr) = 0;
		virtual bool AdjustVelocity() = 0;
		virtual void RageStop(int modes, bool fullStop = false) = 0;
		virtual void MoveExploit() = 0;
	protected:
		Movement() { };
		virtual ~Movement() { };
	};
}
