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

	// Fake duck: 15 commands a packet (14 choked, then the sent one), duck released on the first 8 and held on the rest.
	// The server runs them all in one tick and everyone sees the end state, crouched (duck ~0.875); a shot on the last
	// standing command leaves from standing eye height (Fatality 2018 antiaim.cpp and VeryElusive/csgo-legacy misc.cpp)
	constexpr int FAKE_DUCK_CHOKE = 14;
	constexpr int FAKE_DUCK_STAND_TICKS = 8;                     // choked 0..7 stand
	constexpr int FAKE_DUCK_SHOT_TICK = FAKE_DUCK_STAND_TICKS - 1; // the last standing one, its duck amount settled at 0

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
