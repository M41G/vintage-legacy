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
	// released on the first and held on the last FakeDuckDuckedTicks(). Sixteen a packet sat at the server's limit and
	// every ~1.5 s a packet ended standing (logs: anim duck back to 0 every 6th cycle).
	// Depth: the server pulls the shot's eye toward the head of the pose it animated, mid-crouch for the whole cycle
	// (logs: anim duck 0.675 with 8 ducked ticks, shots aimed from 64 hit our own cover). Fewer ducked ticks keep that
	// pose higher and the shot with it, at the cost of looking less crouched; 8 is the full crouch (duck 1.0)
	// The server runs them all in one tick and everyone sees the end state, crouched (duck ~0.875); a shot on the last
	// standing command leaves from standing eye height (Fatality 2018 antiaim.cpp and VeryElusive/csgo-legacy misc.cpp)
	constexpr int FAKE_DUCK_CHOKE = 14;
	inline int FakeDuckDuckedTicks() { return std::clamp(g_Vars.misc.fakeduck_depth, 2, 8); }
	inline int FakeDuckStandTicks() { return FAKE_DUCK_CHOKE + 1 - FakeDuckDuckedTicks(); } // choked 0 .. this - 1 stand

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
