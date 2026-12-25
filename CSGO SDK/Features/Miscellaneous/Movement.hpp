#pragma once
#include "../../SDK/sdk.hpp"
#include "../Rage/SpreadPlan.hpp"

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

// the gun's spread numbers for our stance; `scoped`, `onGround`: as it will be when we fire
extern SpreadGun GunSpread(C_CSPlayer* local, C_WeaponCSBaseGun* weapon, bool scoped, bool onGround);

class C_AnimationLayer;
namespace Interfaces
{
	// auto stop mode bits, in the order of AUTOSTOP_OPTIONS in Vintage/defs.cpp
	enum AutoStopMode { AUTOSTOP_BETWEEN_SHOTS = 1 << 0, AUTOSTOP_FULL = 1 << 1, AUTOSTOP_DUCK = 1 << 2, AUTOSTOP_EARLY = 1 << 3 };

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
		// `frame`: the angles the moves are written for (default the command's view angles)
		virtual void InstantStop(CUserCmd* cmd = nullptr, const QAngle* frame = nullptr) = 0;
		virtual bool AdjustVelocity() = 0;
		virtual void RageStop(int modes) = 0;
		// in the air: slows to accurate speed in time for the jump's best shot at something this far away; false: didn't
		virtual bool AirStop(float targetDistance, bool scoped, float neededHitchance) = 0;
	protected:
		Movement() { };
		virtual ~Movement() { };
	};
}
