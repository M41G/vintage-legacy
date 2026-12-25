#include "StrafeMath.hpp"
#include "EyePullMath.hpp"
#include "BulletBeamTracer.hpp"
#include "ServerPose.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "Movement.hpp"
#include "../../Utils/Math.h"
#include "../Rage/AntiAim.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../Utils/InputSys.hpp"
#include "../Rage/FakeLag.hpp"
#include "../Rage/Ragebot.hpp"
#include "../Rage/Zeusbot.hpp"
#include "../Rage/AntiAim.hpp"
#include "../Rage/KnifeBot.hpp"
#include "../Game/Prediction.hpp"
#include "../../SDK/Displacement.hpp"
#include "../Game/SetupBones.hpp"
#include "../../Utils/Threading/threading.h"
#include "../Rage/TickbaseShift.hpp"
#include "../Rage/CommandLimit.hpp"
#include "../Visuals/NadeHelper.hpp"
#include "../Visuals/EventLogger.hpp"
#include "../Rage/Ragebot.hpp"

// todo: move this
C_AnimationLayer FakeAnimLayers[13];

extern Vector AutoPeekPos;

extern matrix3x4_t HeadBone;

void SimulateMovement(C_SimulationData& data) {
	if (!(data.m_iFlags & FL_ONGROUND)) {
		data.m_vecVeloctity.z -= (Interfaces::m_pGlobalVars->interval_per_tick * g_Vars.sv_gravity->GetFloat() * 0.5f);
	}
	else if (data.m_bJumped) {
		data.m_bJumped = false;
		data.m_vecVeloctity.z = g_Vars.sv_jump_impulse->GetFloat();
		data.m_iFlags &= ~FL_ONGROUND;
	}

	// can't step up onto very steep slopes
	static const float MIN_STEP_NORMAL = 0.7f;

	if (!data.m_vecVeloctity.IsZero()) {
		auto collidable = data.m_player->GetCollideable();
		const Vector mins = collidable->OBBMins();
		const Vector max = collidable->OBBMaxs();

		const Vector src = data.m_vecOrigin;
		Vector end = src + (data.m_vecVeloctity * Interfaces::m_pGlobalVars->interval_per_tick);

		Ray_t ray;
		ray.Init(src, end, mins, max);

		CGameTrace trace;
		CTraceFilter filter;
		filter.pSkip = data.m_player;

		Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &trace);

		// CGameMovement::TryPlayerMove
		if (trace.fraction != 1.f) {
			// BUGFIXME: is it should be 4? ( not 2 )
			for (int i = 0; i < 2; i++) {
				// decompose velocity into plane
				data.m_vecVeloctity -= trace.plane.normal * data.m_vecVeloctity.Dot(trace.plane.normal);

				const float dot = data.m_vecVeloctity.Dot(trace.plane.normal);
				if (dot < 0.f) { // moving against plane
					data.m_vecVeloctity.x -= dot * trace.plane.normal.x;
					data.m_vecVeloctity.y -= dot * trace.plane.normal.y;
					data.m_vecVeloctity.z -= dot * trace.plane.normal.z;
				}

				end = trace.endpos + (data.m_vecVeloctity * (Interfaces::m_pGlobalVars->interval_per_tick * (1.f - trace.fraction)));

				ray.Init(trace.endpos, end, mins, max);
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &trace);
				if (trace.fraction == 1.f)
					break;
			}
		}

		data.m_vecOrigin = trace.endpos;
		end = trace.endpos;
		end.z -= 2.f;

		ray.Init(data.m_vecOrigin, end, mins, max);
		Interfaces::m_pEngineTrace->TraceRay(ray, MASK_SOLID, &filter, &trace);

		data.m_iFlags &= ~FL_ONGROUND;

		if (trace.DidHit() && trace.plane.normal.z >= MIN_STEP_NORMAL) {
			data.m_iFlags |= FL_ONGROUND;
		}

		if (data.m_iFlags & FL_ONGROUND)
			data.m_vecVeloctity.z = 0.0f;
		else
			data.m_vecVeloctity.z -= Interfaces::m_pGlobalVars->interval_per_tick * g_Vars.sv_gravity->GetFloat() * 0.5f;
	}
}

void ExtrapolatePlayer(C_SimulationData& data, int simulationTicks, const Vector& wishvel, float wishspeed, float maxSpeed) {
	for (int i = 0; i < simulationTicks; ++i) {
		SimulateMovement(data);

		if (data.m_vecVeloctity.IsZero())
			break;

		auto Accelerate = [&data](const Vector& wishdir, float wishspeed, float maxSpeed) {
			float addspeed, accelspeed, currentspeed;

			// See if we are changing direction a bit
			currentspeed = data.m_vecVeloctity.Dot(wishdir);

			// Reduce wishspeed by the amount of veer.
			addspeed = wishspeed - currentspeed;

			// If not going to add any speed, done.
			if (addspeed <= 0)
				return;

			// Determine amount of accleration.
			static int playerSurfaceFrictionOffset = SDK::Memory::FindInDataMap(data.m_player->GetPredDescMap(), XorStr("m_surfaceFriction"));
			float playerSurfaceFriction = *(float*)(uintptr_t(data.m_player) + playerSurfaceFrictionOffset);
			accelspeed = g_Vars.sv_accelerate->GetFloat() * Interfaces::m_pGlobalVars->interval_per_tick * maxSpeed * playerSurfaceFriction;

			// Cap at addspeed
			if (accelspeed > addspeed)
				accelspeed = addspeed;

			// Adjust velocity.
			for (int i = 0; i < 3; i++) {
				data.m_vecVeloctity[i] += accelspeed * wishdir[i];
			}

			float len = data.m_vecVeloctity.Length2D();
			if (len > ((data.m_iFlags & FL_ONGROUND) ? (maxSpeed) : 320.0f)) {
				float z = data.m_vecVeloctity.z;
				data.m_vecVeloctity.z = 0.0f;
				data.m_vecVeloctity = data.m_vecVeloctity.Normalized() * ((data.m_iFlags & FL_ONGROUND) ? (maxSpeed) : 320.0f);
				data.m_vecVeloctity.z = z;
			}
		};

		Accelerate(wishvel, wishspeed, maxSpeed);
	}
}

void RotateMovement(Encrypted_t<CUserCmd> cmd, QAngle wish_angle, QAngle old_angles) {
	// aimware movement fix, reversed by ph4ge/senator for gucci
	if (old_angles.x != wish_angle.x || old_angles.y != wish_angle.y || old_angles.z != wish_angle.z) {
		Vector wish_forward, wish_right, wish_up, cmd_forward, cmd_right, cmd_up;

		auto viewangles = old_angles;
		auto movedata = Vector(cmd->forwardmove, cmd->sidemove, cmd->upmove);
		viewangles.Normalize();

		wish_forward = wish_angle.ToVectors(&wish_right, &wish_up);
		cmd_forward = viewangles.ToVectors(&cmd_right, &cmd_up);

		auto v8 = sqrt(wish_forward.x * wish_forward.x + wish_forward.y * wish_forward.y), v10 = sqrt(wish_right.x * wish_right.x + wish_right.y * wish_right.y), v12 = sqrt(wish_up.z * wish_up.z);

		Vector wish_forward_norm(1.0f / v8 * wish_forward.x, 1.0f / v8 * wish_forward.y, 0.f),
			wish_right_norm(1.0f / v10 * wish_right.x, 1.0f / v10 * wish_right.y, 0.f),
			wish_up_norm(0.f, 0.f, 1.0f / v12 * wish_up.z);

		auto v14 = sqrt(cmd_forward.x * cmd_forward.x + cmd_forward.y * cmd_forward.y), v16 = sqrt(cmd_right.x * cmd_right.x + cmd_right.y * cmd_right.y), v18 = sqrt(cmd_up.z * cmd_up.z);

		Vector cmd_forward_norm(1.0f / v14 * cmd_forward.x, 1.0f / v14 * cmd_forward.y, 1.0f / v14 * 0.0f),
			cmd_right_norm(1.0f / v16 * cmd_right.x, 1.0f / v16 * cmd_right.y, 1.0f / v16 * 0.0f),
			cmd_up_norm(0.f, 0.f, 1.0f / v18 * cmd_up.z);

		auto v22 = wish_forward_norm.x * movedata.x, v26 = wish_forward_norm.y * movedata.x, v28 = wish_forward_norm.z * movedata.x, v24 = wish_right_norm.x * movedata.y, v23 = wish_right_norm.y * movedata.y, v25 = wish_right_norm.z * movedata.y, v30 = wish_up_norm.x * movedata.z, v27 = wish_up_norm.z * movedata.z, v29 = wish_up_norm.y * movedata.z;

		cmd->forwardmove = cmd_forward_norm.x * v24 + cmd_forward_norm.y * v23 + cmd_forward_norm.z * v25 + (cmd_forward_norm.x * v22 + cmd_forward_norm.y * v26 + cmd_forward_norm.z * v28) + (cmd_forward_norm.y * v30 + cmd_forward_norm.x * v29 + cmd_forward_norm.z * v27);
		cmd->sidemove = cmd_right_norm.x * v24 + cmd_right_norm.y * v23 + cmd_right_norm.z * v25 + (cmd_right_norm.x * v22 + cmd_right_norm.y * v26 + cmd_right_norm.z * v28) + (cmd_right_norm.x * v29 + cmd_right_norm.y * v30 + cmd_right_norm.z * v27);
		cmd->upmove = cmd_up_norm.x * v23 + cmd_up_norm.y * v24 + cmd_up_norm.z * v25 + (cmd_up_norm.x * v26 + cmd_up_norm.y * v22 + cmd_up_norm.z * v28) + (cmd_up_norm.x * v30 + cmd_up_norm.y * v29 + cmd_up_norm.z * v27);


		/*
		cmd->forwardmove = Math::Clamp( cmd->forwardmove, -g_Vars.cl_forwardspeed->GetFloat( ), g_Vars.cl_forwardspeed->GetFloat( ) );
		cmd->sidemove = Math::Clamp( cmd->sidemove, -g_Vars.cl_sidespeed->GetFloat( ), g_Vars.cl_sidespeed->GetFloat( ) );
		cmd->upmove = Math::Clamp( cmd->upmove, -g_Vars.cl_upspeed->GetFloat( ), g_Vars.cl_upspeed->GetFloat( ) );*/
	}
}

SpreadGun GunSpread(C_CSPlayer* local, C_WeaponCSBaseGun* weapon, bool scoped, bool onGround) {
	static ConVar* airScale = Interfaces::m_pCvar->FindVar(XorStr("weapon_air_spread_scale"));
	static ConVar* jumpImpulse = Interfaces::m_pCvar->FindVar(XorStr("sv_jump_impulse"));
	static ConVar* gravity = Interfaces::m_pCvar->FindVar(XorStr("sv_gravity"));
	auto info = weapon->GetCSWeaponData();
	const bool alt = scoped || weapon->m_weaponMode() != 0; // the second set of numbers: a scope, burst fire, a silencer
	const bool crouched = local->m_fFlags() & FL_DUCKING;
	// not our header's names for these two: its fields are 4 bytes off from here on (client.dll 0x105141b0 reads them)
	const auto field = [&](int offset) { return reinterpret_cast<const void*>(uintptr_t(info.Xor()) + offset); };
	const auto number = [&](int offset) { return *static_cast<const float*>(field(offset)); };
	const auto bullets = [&](int offset) { return float(*static_cast<const int*>(field(offset))); };
	constexpr int RECOVERY_CROUCH = 0x1A4, RECOVERY_STAND = 0x1A8, FINAL = 8; // the late-spray value sits 8 bytes on
	constexpr int SPRAY_START = 0x1B4, SPRAY_END = 0x1B8;

	SpreadGun gun;
	gun.spread = alt ? info->m_flSpreadAlt : info->m_flSpread;
	gun.settled = onGround && crouched ? (alt ? info->m_flInaccuracyCrouchAlt : info->m_flInaccuracyCrouch)
		: (alt ? info->m_flInaccuracyStandAlt : info->m_flInaccuracyStand);
	gun.move = alt ? info->m_flInaccuracyMoveAlt : info->m_flInaccuracyMove;
	gun.maxSpeed = alt ? info->m_flMaxSpeed2 : info->m_flMaxSpeed;
	gun.jumpInitial = info->m_flInaccuracyJumpInitial;
	gun.landing = alt ? info->m_flInaccuracyLandAlt : info->m_flInaccuracyLand;
	if (airScale)
		gun.airScale = airScale->GetFloat();
	if (jumpImpulse)
		gun.jumpImpulse = jumpImpulse->GetFloat();
	if (gravity)
		gun.gravity = gravity->GetFloat();
	if (!onGround)
		gun.settled += (alt ? info->m_flInaccuracyJumpAlt : info->m_flInaccuracyJump) * gun.airScale;
	gun.recovery = number(onGround && !crouched ? RECOVERY_STAND : RECOVERY_CROUCH) * (onGround ? 1.f : 4.f);
	if (const float late = number((crouched ? RECOVERY_CROUCH : RECOVERY_STAND) + FINAL); onGround && late != -1.f) {
		const float start = bullets(SPRAY_START), length = bullets(SPRAY_END) - start, fired = std::floor(weapon->m_flRecoilIndex());
		gun.recovery += (late - gun.recovery) * (length > 0.f ? std::clamp((fired - start) / length, 0.f, 1.f) : fired >= start ? 1.f : 0.f);
	}
	gun.recovery = std::max(gun.recovery, 0.001f);
	gun.airAccelerate = g_Vars.sv_airaccelerate->GetFloat();
	gun.interval = Interfaces::m_pGlobalVars->interval_per_tick;
	return gun;
}

namespace Interfaces
{
	struct MovementData {
		Encrypted_t<CUserCmd> m_pCmd = nullptr;
		C_CSPlayer* m_pLocal = nullptr;
		bool* m_pSendPacket = nullptr;
		bool* m_pFinalPacket = nullptr;

		uintptr_t* m_pCLMoveReturn = nullptr;

		bool m_bInRecursion = false;
		int m_iRecursionTicks = 0;

		QAngle m_angRenderViewangles{ };
		QAngle m_angPreviousAngles{ };
		QAngle m_angMovementAngle{ };
		float m_flJumpFall = 0.0f;

		int nBhops = 0;
		int m_fPrePredFlags = 0;

		C_AnimationLayer* ANIMATION_LAYER_MOVEMENT_LAND_OR_CLIMB;
		C_AnimationLayer* ANIMATION_LAYER_MOVEMENT_JUMP_OR_FALL;

		int   m_bStopPlayer = 0;
		bool  m_bMinimalSpeed = false;
		bool  m_bFastStop = false;
		bool  m_bStoppedTick = false;
		bool  m_bStopOk = false;

		float m_flLowerBodyUpdateTime = 0.0f;

		int m_iLatency = 0;
	};

	static MovementData _move_data;

	class C_Movement : public Movement {
	public:
		virtual void PrePrediction(Encrypted_t<CUserCmd> cmd, C_CSPlayer* pLocal, bool* pSendPacket, bool* bFinalPacket, uintptr_t* cl_move);
		virtual void InPrediction();
		virtual void PostPrediction();
		virtual void InstantStop(CUserCmd* cmd = nullptr, const QAngle* frame = nullptr);
		virtual void ThirdPerson();

		virtual float GetLBYUpdateTime() {
			return  m_movement_data->m_flLowerBodyUpdateTime;
		}

		virtual int GetButtons() {
			return m_movement_data->m_pCmd->buttons;
		}

		virtual QAngle& GetMovementAngle() {
			return m_movement_data->m_angMovementAngle;
		}

		virtual bool StopPlayer() {
			if (m_movement_data->m_bStoppedTick) {
				return false;
			}

			return AutoStopInternal();
		}

		virtual void StopPlayerAtMinimalSpeed() {
			m_movement_data->m_bMinimalSpeed = true;
		}

		virtual void AutoStop(int ticks = 1);
		virtual void RageStop(int modes);
		virtual bool AirStop(float targetDistance, bool scoped, float neededHitchance);
		virtual bool GetStopState();
		virtual bool CreateMoveRecursion();

		C_Movement() : m_movement_data(&_move_data) { ; };
		virtual ~C_Movement() { };

	private:
		Encrypted_t<MovementData> m_movement_data;

		bool AutoStopInternal();
		bool AdjustVelocity();
		// startVelocity: the speed the command starts from; null = the player's (fine before prediction has run)
		void Brake(CUserCmd* cmd, float targetSpeed, const Vector* startVelocity = nullptr, const QAngle* frame = nullptr);
		void AutoJump();
		void AutoStrafe();
		void SlowWalk(float speed, bool force_accurate = false);
	};

	Movement* Movement::Get() {
		static C_Movement movement;
		return &movement;
	}

	void C_Movement::PrePrediction(Encrypted_t<CUserCmd> cmd, C_CSPlayer* pLocal, bool* pSendPacket, bool* bFinalPacket, uintptr_t* cl_move) {
		m_movement_data->m_pCmd = cmd;
		m_movement_data->m_pLocal = pLocal;
		m_movement_data->m_pSendPacket = pSendPacket;
		m_movement_data->m_pFinalPacket = bFinalPacket;
		m_movement_data->m_angRenderViewangles = m_movement_data->m_pCmd->viewangles;

		m_movement_data->m_pCLMoveReturn = cl_move;
		m_movement_data->m_bStopOk = false;
		m_movement_data->m_bStoppedTick = false;

		// static int autostop_ticks = 0;

		if (!pLocal || pLocal->IsDead())
			return;

		{
			float delta = std::fabsf(Interfaces::m_pEngine->GetNetChannelInfo()->GetLatency(FLOW_OUTGOING) - Interfaces::m_pEngine->GetNetChannelInfo()->GetAvgLatency(FLOW_OUTGOING));
			m_movement_data->m_iLatency = TIME_TO_TICKS(delta) + 1 - **(int**)Engine::Displacement.Data.m_uHostFrameTicks;
		}

		m_movement_data->m_angMovementAngle = m_movement_data->m_pCmd->viewangles;
		m_movement_data->m_fPrePredFlags = m_movement_data->m_pLocal->m_fFlags();

		// a recorded run-up already has all of this in its commands: done twice it would be another movement
		const bool replaying = nade::Replaying();

		if (g_Vars.misc.fastduck && !replaying)
			m_movement_data->m_pCmd->buttons |= IN_BULLRUSH;

		if (g_Vars.misc.duckjump && !replaying) {
			if (m_movement_data->m_pCmd->buttons & IN_JUMP) {
				if (!(m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND))
					m_movement_data->m_pCmd->buttons |= IN_DUCK;
			}
		}

		if (g_Vars.misc.minijump && !replaying && !((m_movement_data->m_pCmd->buttons & IN_DUCK))) {
			if (!(m_movement_data->m_pCmd->buttons & IN_JUMP) || (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND) || m_movement_data->m_pLocal->m_vecVelocity().z >= -140.0f)
				m_movement_data->m_pCmd->buttons &= ~IN_DUCK;
			else
				m_movement_data->m_pCmd->buttons |= IN_DUCK;
		}

		const bool wasFakeWalking = g_Vars.globals.Fakewalking;
		g_Vars.globals.Fakewalking = false;

		// autostop reads this: on the landing command auto jump has already taken IN_JUMP away (it starts in the air)
		g_Vars.globals.m_bJumpHeld = g_Vars.misc.autojump && (m_movement_data->m_pCmd->buttons & IN_JUMP);
		if (g_Vars.misc.autojump || replaying)
			AutoJump();

		// a jump-throw from the nade helper flies on the lineup's own input
		if (g_Vars.misc.autostrafer && !nade::Busy())
			AutoStrafe();

		bool instant_stop = (g_Vars.misc.instant_stop && g_Vars.misc.instant_stop_key.enabled) && !replaying;
		if (instant_stop || (!replaying && g_Vars.misc.quickstop && !g_Vars.globals.WasShootingInPeek && m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND && !(m_movement_data->m_pCmd->buttons & IN_JUMP) && m_movement_data->m_pLocal->m_vecVelocity().Length() >= 1.2f)) {
			if (instant_stop || (!(m_movement_data->m_pCmd->buttons & IN_JUMP) && m_movement_data->m_pCmd->forwardmove == m_movement_data->m_pCmd->sidemove && m_movement_data->m_pCmd->sidemove == 0.0f)) {
				m_movement_data->m_bStopPlayer = 1;
				m_movement_data->m_bMinimalSpeed = false;
			}
		}

		bool peek = true;
		// give up walking back after 1.5 s: a spot behind a ledge or a wall we can't reach kept us running into it
		// with our own keys overridden until the bind was released
		static float walkBackSince = -1.f;
		static SpotWalker peekWalker; // the nade helper's exact walk: lands on the spot instead of braking 11 units out
		const float now = Interfaces::m_pGlobalVars->curtime;
		if (!g_Vars.globals.WasShootingInPeek)
			walkBackSince = -1.f;
		else if (walkBackSince < 0.f || walkBackSince > now) {
			walkBackSince = now;
			peekWalker = {};
		}
		else if (now - walkBackSince > 1.5f) {
			g_Vars.globals.WasShootingInPeek = false;
			walkBackSince = -1.f;
		}

		if (g_Vars.misc.autopeek && g_Vars.globals.WasShootingInPeek && !AutoPeekPos.IsZero()) {
			cmd->buttons &= ~IN_JUMP;

			static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
			static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
			static int surfaceFrictionOffset = SDK::Memory::FindInDataMap(m_movement_data->m_pLocal->GetPredDescMap(), XorStr("m_surfaceFriction"));
			peekWalker.friction = sv_friction->GetFloat();
			peekWalker.stopSpeed = sv_stopspeed->GetFloat();
			peekWalker.accelerate = g_Vars.sv_accelerate->GetFloat();
			peekWalker.surfaceFriction = *(float*)(uintptr_t(m_movement_data->m_pLocal) + surfaceFrictionOffset);
			peekWalker.interval = Interfaces::m_pGlobalVars->interval_per_tick;
			peekWalker.maxSpeed = m_movement_data->m_pLocal->GetMaxSpeed();

			const Vector delta = AutoPeekPos - m_movement_data->m_pLocal->GetAbsOrigin();
			const Vector velocity = m_movement_data->m_pLocal->m_vecVelocity();
			float wishX, wishY, distance, speed;
			peekWalker.Next(delta.x, delta.y, velocity.x, velocity.y, wishX, wishY, distance, speed);

			peek = false;
			m_movement_data->m_angMovementAngle = QAngle(0.f, RAD2DEG(std::atan2(wishY, wishX)), 0.f);
			m_movement_data->m_pCmd->forwardmove = std::hypot(wishX, wishY);
			m_movement_data->m_pCmd->sidemove = 0.0f;

			// back on the spot and nearly still: hand the keys back
			if (distance < 1.f && speed < 5.f) {
				peek = true;
				g_Vars.globals.WasShootingInPeek = false;
			}
		}
		else {
			g_Vars.globals.WasShootingInPeek = false;
		}

		if (peek) {
			if (m_movement_data->m_bStopPlayer && AdjustVelocity()) {
				m_movement_data->m_bStoppedTick = true;
			}
		}

		if (!m_movement_data->m_bStoppedTick) {
			C_WeaponCSBaseGun* Weapon = (C_WeaponCSBaseGun*)m_movement_data->m_pLocal->m_hActiveWeapon().Get();
			if (Weapon) {
				auto weaponInfo = Weapon->GetCSWeaponData();
				// the nade helper walks and runs lineups at their own speed
				// fake-walk when seen: moving, the server sets our LBY to the packet's first command (our real) every packet,
				// so any resolver reads the head; fake-walking we count as standing and the breaker works. Latched half a
				// second past the last exposure so a corner doesn't flick it on and off every tick
				static float s_exposedUntil = 0.f;
				const float realtime = Interfaces::m_pGlobalVars->realtime;
				if (s_exposedUntil - realtime > 1.f) // realtime restarted (a new game)
					s_exposedUntil = 0.f;
				// on foot with a gun out (not a ladder, not rushing with the knife), and not with a double tap charge held:
				// its budget sends every other command, which breaks the cycle into a crawl (audit)
				const bool canAutoWalk = g_Vars.misc.auto_fake_walk && (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND)
					&& m_movement_data->m_pLocal->m_MoveType() == MOVETYPE_WALK && weaponInfo.IsValid()
					&& weaponInfo->m_iWeaponType != WEAPONTYPE_KNIFE && weaponInfo->m_iWeaponType != WEAPONTYPE_GRENADE
					&& g_DoubleTap.charged <= 0 && g_DoubleTap.shiftAmount <= 0
					&& !g_DoubleTap.JustReleased(m_movement_data->m_pCmd->command_number)
					&& !g_Vars.globals.WasShootingInPeek
					// not while the aimbot brakes for a shot (NoteStop): autostop stands aside for fake walk
					&& (realtime >= g_Vars.globals.RageStopUntil || g_Vars.globals.RageStopUntil - realtime > 1.f)
					// the keys, not our speed: fake walk itself stops us every cycle, and on speed it switched itself off. Let go
					// of, it still brings us to a stop: coasting on as a runner put the LBY on our head
					&& (m_movement_data->m_pCmd->forwardmove != 0.f || m_movement_data->m_pCmd->sidemove != 0.f
						|| (wasFakeWalking && m_movement_data->m_pLocal->m_vecVelocity().Length2D() > 0.1f));
				if (canAutoWalk && Interfaces::FakeLag::Get()->Exposed())
					s_exposedUntil = realtime + 0.5f;
				const bool autoFakeWalk = canAutoWalk && realtime < s_exposedUntil;

				// the key held while standing still is standing, and in the air a jump: it put the Fake-walking tab's anti-aim on
				// a player who stood, and braked and choked over fake lag's own conditions in the air
				const bool walking = (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND)
					&& (m_movement_data->m_pCmd->forwardmove != 0.f || m_movement_data->m_pCmd->sidemove != 0.f
						|| m_movement_data->m_pLocal->m_vecVelocity().Length2D() > 0.1f);

				if (((g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled && walking) || autoFakeWalk) && !nade::Busy()) {

					if (Weapon) {
						if (weaponInfo.IsValid()) {
							float flMaxSpeed = m_movement_data->m_pLocal->m_bIsScoped() > 0 ? weaponInfo.Xor()->m_flMaxSpeed2 : weaponInfo.Xor()->m_flMaxSpeed;
							float flDesiredSpeed = (flMaxSpeed * 0.33000001);
							if (g_Vars.misc.slow_walk_custom) {
								SlowWalk(flDesiredSpeed * (g_Vars.misc.slow_walk_speed / 100.f));
							}
							else {
								SlowWalk(flDesiredSpeed);
							}
						}
					}
				}
				else if (g_Vars.misc.accurate_walk && m_movement_data->m_pCmd->buttons & IN_SPEED && !nade::Busy()) {
					if (Weapon) {
						if (weaponInfo.IsValid()) {
							float flMaxSpeed = m_movement_data->m_pLocal->m_bIsScoped() > 0 ? weaponInfo.Xor()->m_flMaxSpeed2 : weaponInfo.Xor()->m_flMaxSpeed;
							float flDesiredSpeed = (flMaxSpeed * 0.33000001);

							SlowWalk(flDesiredSpeed, true);
						}
					}
				}
			}
		}

		m_movement_data->m_bStopPlayer--;
		m_movement_data->m_bMinimalSpeed = false;
		if (m_movement_data->m_bStopPlayer < 0)
			m_movement_data->m_bStopPlayer = 0;

		Interfaces::AntiAimbot::Get()->PrePrediction(m_movement_data->m_pSendPacket, cmd);

		m_movement_data->m_pCmd->viewangles.Normalize();

		RotateMovement(m_movement_data->m_pCmd, m_movement_data->m_angMovementAngle, m_movement_data->m_pCmd->viewangles);
	}

	void C_Movement::InPrediction() {
		if (!m_movement_data->m_pLocal || m_movement_data->m_pLocal->IsDead() || !m_movement_data->m_pSendPacket)
			return;

		if (g_Vars.misc.edgejump && g_Vars.misc.edgejump_bind.enabled && !nade::Replaying() &&
			Engine::Prediction::Instance().GetFlags() & FL_ONGROUND && !(m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND)) {
			m_movement_data->m_pCmd->buttons |= IN_JUMP;
			Engine::Prediction::Instance()->Repredict(); // with the jump, as the server runs it
		}

		auto animState = m_movement_data->m_pLocal->m_PlayerAnimState();
		if (!animState)
			return;

		static const auto lookupBone = reinterpret_cast<int(__thiscall*)(void*, const char*)>(
			Memory::Scan(XorStr("client.dll"), XorStr("55 8B EC 53 56 8B F1 57 83 BE ?? ?? ?? ?? ?? 75 14")));
		const int head = lookupBone ? lookupBone(m_movement_data->m_pLocal, XorStr("head_0")) : -1;
		const float originZ = m_movement_data->m_pLocal->m_vecOrigin().z;
		const float unpulled = m_movement_data->m_pLocal->C_BasePlayer::GetEyePosition().z - originZ;
		// before our own pose is built below: that is the one everything after this reads
		g_Vars.globals.m_flLegsEyeHeight = ServerPose::EyeHeight(m_movement_data->m_pLocal, head, unpulled);

		m_movement_data->m_pLocal->SetAbsAngles(QAngle(0.f, animState->m_flAbsRotation, 0.f));
		m_movement_data->m_pLocal->InvalidateBoneCache();

		const float PitchPosBackup = *(float*)(uintptr_t(m_movement_data->m_pLocal) + Engine::Displacement.DT_BaseAnimating.m_flPoseParameter + 48);

		// landing, ducking or in air the game clamps the eye to the head bone. Posed with the previous command's pitch
		// (the anti-aim's): the server uses the shot's own, 5 to 8 units higher, but LandingEyeHeight is fitted on this pose
		*(float*)(uintptr_t(m_movement_data->m_pLocal) + Engine::Displacement.DT_BaseAnimating.m_flPoseParameter + 48) =
			std::clamp((Math::AngleNormalize(g_Vars.globals.m_flLastCmdPitch) + 90.f) / 180.f, 0.f, 1.f);

		g_BoneSetup.BuildBones(m_movement_data->m_pLocal, BONE_USED_BY_ANYTHING, BoneSetupFlags::None);

		g_Vars.globals.m_vecFixedEyePosition = m_movement_data->m_pLocal->GetEyePosition();

		// The packet-pose model (measured in the shot report, not used to aim yet). The server animates us once a packet,
		// on its first command, after that command's shot: so a shot on a packet's first command is fired from the pose
		// of the PREVIOUS packet's first command, and a later one from this packet's. The eye above is pulled toward
		// this tick's head, which while choking is not the pose the server holds (logs: landing shots 3.5 and 12.8 units
		// off aim). Kept: the head height (+1.7, as the game adds) and whether the pull applies, at each first command
		{
			struct PacketPose { float head = 0.f; bool pulls = false; };
			static PacketPose s_pose[2]; // [0] the previous packet's first command, [1] this packet's
			const float headNow = head != -1 ? m_movement_data->m_pLocal->GetBonePos(head).z + 1.7f - originZ : 0.f;
			// a new life: the last life's poses (or none, right after injecting) say nothing about this one
			static float s_spawnTime = -1.f;
			if (m_movement_data->m_pLocal->m_flSpawnTime() != s_spawnTime) {
				s_spawnTime = m_movement_data->m_pLocal->m_flSpawnTime();
				s_pose[0] = s_pose[1] = { headNow, false };
			}
			if (Interfaces::m_pClientState->m_nChokedCommands() == 0) {
				s_pose[0] = s_pose[1];
				s_pose[1].pulls = head != -1 && (animState->m_bLand || animState->m_fDuckAmount != 0.f);
				s_pose[1].head = headNow;
			}
			const PacketPose& pose = s_pose[Interfaces::m_pClientState->m_nChokedCommands() == 0 ? 0 : 1];
			g_Vars.globals.m_flHeadHeightNow = headNow;
			g_Vars.globals.m_flHeadHeightPacket = pose.head;
			g_Vars.globals.m_flPacketPoseEyeHeight = pose.pulls ? PulledEyeHeight(unpulled, pose.head) : unpulled;

			// landing: aim from where the server's eye was measured, not from this pose's pull (LandingEyeHeight).
			// Standing only: that is all it was fitted on, and crouched the +4.4 cancelled the pull (aimed from 46, fired ~42)
			if (head != -1 && animState->m_bLand && (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND)
				&& m_movement_data->m_pLocal->m_flDuckAmount() == 0.f) {
				g_Vars.globals.m_vecFixedEyePosition.z = originZ + LandingEyeHeight(unpulled, headNow, pose.head, g_Vars.globals.m_iGroundTicks);
				if (g_Vars.globals.m_iGroundTicks < LAND_PULL_OVER_TICKS) // past it the eye is known: no error band (Ragebot)
					g_Vars.globals.m_iLandingEyeCommand = m_movement_data->m_pCmd->command_number;
			}

			// proved right by the server's own answers: the eye of our run of its legs, landing, un-ducking or crouched
			if (ServerPose::Trusted() && (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND))
				g_Vars.globals.m_vecFixedEyePosition.z = originZ + g_Vars.globals.m_flLegsEyeHeight;
		}
		IBulletBeamTracer::Get()->NoteLocalEye(g_Vars.globals.m_vecFixedEyePosition);

		*(float*)(uintptr_t(m_movement_data->m_pLocal) + Engine::Displacement.DT_BaseAnimating.m_flPoseParameter + 48) = PitchPosBackup;

		if (g_Vars.fakelag.enabled)
			Interfaces::FakeLag::Get()->Main(m_movement_data->m_pSendPacket, m_movement_data->m_pCmd);
		else
			g_Vars.globals.m_bFakeLagChoking = g_Vars.globals.Fakewalking; // fake-walk chokes without fake lag

		// With tick shift or hide shots on, fake lag chokes one tick at most, as other cheats do it (Fatality's shift:
		// "shift tick-base and disable fakelag"): a long choke shows to everyone as lag (a player who saw ours called it
		// out) and spends the ticks the shift needs. One tick is what the anti-aim needs to keep its real and fake apart,
		// and what hide shots needs to choke the shot. Fake-walk chokes on its own and keeps its choke
		// (a charge Fast nades holds with the key off too: a long choke made the server run our last command ~12 times)
		const bool shifting = (g_Vars.rage.exploit && g_Vars.rage.double_tap_bind.enabled) || g_Vars.rage.hide_shots
			|| g_DoubleTap.charged > 0
			|| g_DoubleTap.JustReleased(m_movement_data->m_pCmd->command_number); // also when the key goes off right after a shift
		// ... except fake lag's on-peek choke with no charge held: the enemy's first look at us is then a stale position (as
		// Fatality chokes on peek). With a charge held the choke would eat the shift's room, so the cap stays; so it does right after the shift (JustReleased)
		const bool peekChoke = g_Vars.fakelag.enabled && g_Vars.globals.PeekChoking && g_DoubleTap.charged <= 0 && g_DoubleTap.shiftAmount <= 0
			&& !g_DoubleTap.JustReleased(m_movement_data->m_pCmd->command_number)
			&& g_DoubleTap.server.RoomToChoke(Engine::g_serverCommandLimit);
		if (shifting && !peekChoke && !g_Vars.globals.Fakewalking && Interfaces::m_pClientState->m_nChokedCommands() >= 1) {
			*m_movement_data->m_pSendPacket = true;
			// fake lag never sees this send as its own cycle ending: a peek choke flagged under the cap would start,
			// stale, the moment the charge was spent, and its latch kept new peeks from being seen until then
			Interfaces::FakeLag::Get()->EndCycle();
		}

		// the shot choked last command goes out with this one
		// not fake-walking: its packet has to end standing still, and it times that to its own send (SlowWalk)
		if (g_chokedShotCommand && m_movement_data->m_pCmd->command_number == g_chokedShotCommand + 1 && !g_Vars.globals.Fakewalking
			&& Interfaces::m_pClientState->m_nChokedCommands() >= 1) {
			*m_movement_data->m_pSendPacket = true;
			Interfaces::FakeLag::Get()->EndCycle();
		}

		g_Vars.globals.bInRagebot = Interfaces::Ragebot::Get()->Run(m_movement_data->m_pCmd, m_movement_data->m_pLocal, m_movement_data->m_pSendPacket);


		// don't lag when shooting, this way events are instant
		if (!g_Vars.globals.Fakewalking)
			if (g_Vars.globals.m_bOldShot) {
				*m_movement_data->m_pSendPacket = true;
			}

		// a held double tap charge and choked commands share the server's 16-command budget: send before the
		// choke eats the room the shift needs, and so does a releasing charge (CreateMove). Decided BEFORE the
		// anti-aim, which puts the fake on sent ticks and the real on choked ones: forcing the send after it
		// sent the real yaw on every packet while a charge was held
		const int held = g_DoubleTap.charged + g_DoubleTap.shiftAmount;
		if (held > 0
			&& Interfaces::m_pClientState->m_nChokedCommands() >= Engine::g_serverCommandLimit - 1 - held)
			*m_movement_data->m_pSendPacket = true;
		if (g_DoubleTap.shiftAmount > 0)
			*m_movement_data->m_pSendPacket = true;

		Interfaces::AntiAimbot::Get()->Main(m_movement_data->m_pSendPacket, m_movement_data->m_pFinalPacket, m_movement_data->m_pCmd, g_Vars.globals.bInRagebot);

		g_Vars.globals.m_StoredAngle = m_movement_data->m_pCmd->viewangles;

		Interfaces::KnifeBot::Get()->Main(m_movement_data->m_pCmd, m_movement_data->m_pSendPacket);
		Interfaces::ZeusBot::Get()->Main(m_movement_data->m_pCmd, m_movement_data->m_pSendPacket);

		g_Vars.globals.m_bInCreateMove = false;
	}

	void C_Movement::PostPrediction() {
		if (!m_movement_data->m_pLocal)
			return;

		if (!m_movement_data->m_pCmd.IsValid())
			return;

		//	m_movement_data->m_pCmd->forwardmove = Math::Clamp( m_movement_data->m_pCmd->forwardmove, -g_Vars.cl_forwardspeed->GetFloat( ), g_Vars.cl_forwardspeed->GetFloat( ) );
		//	m_movement_data->m_pCmd->sidemove = Math::Clamp( m_movement_data->m_pCmd->sidemove, -g_Vars.cl_sidespeed->GetFloat( ), g_Vars.cl_sidespeed->GetFloat( ) );
		//	m_movement_data->m_pCmd->upmove = Math::Clamp( m_movement_data->m_pCmd->upmove, -g_Vars.cl_upspeed->GetFloat( ), g_Vars.cl_upspeed->GetFloat( ) );
		m_movement_data->m_pCmd->viewangles.Normalize();
		m_movement_data->m_pCmd->viewangles.Clamp();

		float delta_x = std::remainderf(m_movement_data->m_pCmd->viewangles.x - m_movement_data->m_angPreviousAngles.x, 360.0f);
		float delta_y = std::remainderf(m_movement_data->m_pCmd->viewangles.y - m_movement_data->m_angPreviousAngles.y, 360.0f);

		if (delta_x != 0.0f) {
			float mouse_y = -((delta_x / g_Vars.m_pitch->GetFloat()) / g_Vars.sensitivity->GetFloat());
			short mousedy;
			if (mouse_y <= 32767.0f) {
				if (mouse_y >= -32768.0f) {
					if (mouse_y >= 1.0f || mouse_y < 0.0f) {
						if (mouse_y <= -1.0f || mouse_y > 0.0f)
							mousedy = static_cast<short>(mouse_y);
						else
							mousedy = -1;
					}
					else {
						mousedy = 1;
					}
				}
				else {
					mousedy = 0x8000u;
				}
			}
			else {
				mousedy = 0x7FFF;
			}

			m_movement_data->m_pCmd->mousedy = mousedy;
		}

		if (delta_y != 0.0f) {
			float mouse_x = -((delta_y / g_Vars.m_yaw->GetFloat()) / g_Vars.sensitivity->GetFloat());
			short mousedx;
			if (mouse_x <= 32767.0f) {
				if (mouse_x >= -32768.0f) {
					if (mouse_x >= 1.0f || mouse_x < 0.0f) {
						if (mouse_x <= -1.0f || mouse_x > 0.0f)
							mousedx = static_cast<short>(mouse_x);
						else
							mousedx = -1;
					}
					else {
						mousedx = 1;
					}
				}
				else {
					mousedx = 0x8000u;
				}
			}
			else {
				mousedx = 0x7FFF;
			}

			m_movement_data->m_pCmd->mousedx = mousedx;
		}

		RotateMovement(m_movement_data->m_pCmd, m_movement_data->m_angRenderViewangles, m_movement_data->m_pCmd->viewangles);

		m_movement_data->m_angPreviousAngles = m_movement_data->m_pCmd->viewangles;
	}

	bool C_Movement::AdjustVelocity() {
		if (g_Vars.globals.Fakewalking)
			return true;

		if (m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND)
			Brake(m_movement_data->m_pCmd.Xor(), 0.f);

		return false;
	}

	void C_Movement::Brake(CUserCmd* cmd, float targetSpeed, const Vector* startVelocity, const QAngle* frame) {
		C_CSPlayer* local = m_movement_data->m_pLocal;
		const Vector velocity = startVelocity ? *startVelocity : local->m_vecVelocity();
		const float speed = velocity.Length2D();

		static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
		static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
		static int surfaceFrictionOffset = SDK::Memory::FindInDataMap(local->GetPredDescMap(), XorStr("m_surfaceFriction"));
		const float surfaceFriction = *(float*)(uintptr_t(local) + surfaceFrictionOffset);

		const float wish = BrakeWishSpeed(speed, targetSpeed, sv_friction->GetFloat(), sv_stopspeed->GetFloat(),
			g_Vars.sv_accelerate->GetFloat(), surfaceFriction, Interfaces::m_pGlobalVars->interval_per_tick, local->GetMaxSpeed());

		if (wish <= 0.f) {
			// already at the target after friction: hold it by capping our own input to the target speed
			const float input = std::sqrt(cmd->forwardmove * cmd->forwardmove + cmd->sidemove * cmd->sidemove);
			const float scale = input > targetSpeed ? targetSpeed / input : 1.f;
			cmd->forwardmove *= scale;
			cmd->sidemove *= scale;
			return;
		}

		cmd->forwardmove = wish;
		cmd->sidemove = 0.f;

		QAngle againstVelocity = m_movement_data->m_angMovementAngle;
		againstVelocity.yaw = std::remainderf(ToDegrees(std::atan2(velocity.y, velocity.x)) + 180.f, 360.f);
		RotateMovement(cmd, againstVelocity, frame ? *frame : cmd->viewangles);
	}

	void C_Movement::RageStop(int modes) {
		C_CSPlayer* local = m_movement_data->m_pLocal;
		// fake walking we stand aside; fake-walk when seen is told to pause (next tick the brake runs) when the gun can
		// fire now, not through a bolt or a reload
		if (g_Vars.globals.Fakewalking && (local->m_fFlags() & FL_ONGROUND) && local->CanShoot())
			g_Vars.globals.RageStopUntil = Interfaces::m_pGlobalVars->realtime + 0.25f;
		if (g_Vars.globals.Fakewalking || !(local->m_fFlags() & FL_ONGROUND))
			return;

		auto weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
		if (!weapon)
			return;
		auto weaponInfo = weapon->GetCSWeaponData();
		if (!weaponInfo.IsValid())
			return;

		// the gun is fully accurate under 34% of its max speed; aim a little under
		const float accurateSpeed = 0.33f * (local->m_bIsScoped() ? weaponInfo->m_flMaxSpeed2 : weaponInfo->m_flMaxSpeed);
		// this runs after prediction: the player's velocity is already this command's END speed under their own keys,
		// and braking from it as if it were the start over-braked, sped up again and steered against the wrong direction
		const Vector& startVelocity = g_Vars.globals.m_vecUnpredictedVel;

		if (!local->CanShoot()) {
			if (!(modes & AUTOSTOP_BETWEEN_SHOTS))
				return;

			// auto peek is taking us back after a shot: braking between shots would pin us in the open
			if (g_Vars.globals.WasShootingInPeek)
				return;

			// between shots: brake only once the gun will be ready by the time we are slow. Braking through a
			// scout or AWP's whole bolt (1-1.5 s) just stands us still in the open; an empty clip has no next shot
			if (weapon->m_iClip1() < 1 && !local->IsReloading())
				return;
			static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
			static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
			const float interval = Interfaces::m_pGlobalVars->interval_per_tick;
			int brakeTicks = 0;
			BrakeDistance(startVelocity.Length2D(), accurateSpeed, sv_friction->GetFloat(), sv_stopspeed->GetFloat(),
				g_Vars.sv_accelerate->GetFloat(), 1.f, interval, local->GetMaxSpeed(), &brakeTicks);
			// a held double tap charge puts the server's clock for us that far behind (as CanShoot)
			const float readyIn = std::max(local->m_flNextAttack(), weapon->m_flNextPrimaryAttack())
				- TICKS_TO_TIME(local->m_nTickBase() - g_DoubleTap.charged);
			if (readyIn > (brakeTicks + 2) * interval)
				return;
		}
		Brake(m_movement_data->m_pCmd.Xor(), (modes & AUTOSTOP_FULL) ? 0.f : accurateSpeed, &startVelocity);
		// fake-walk when seen pauses while we brake (autostop stands aside for fake walk, and its cycle kept our speed
		// rising and falling: logs "holding a kill ... slowing 20"). Only when a brake really ran: marked on every
		// shootable tick it also held fake walk off through an AWP's whole bolt, out in the open (audit)
		g_Vars.globals.RageStopUntil = Interfaces::m_pGlobalVars->realtime + 0.25f;

		// the speed we braked from, not the one our own keys predicted: holding W that stays over accurate even once slow
		if ((modes & AUTOSTOP_DUCK) && startVelocity.Length2D() <= accurateSpeed * 1.1f)
			m_movement_data->m_pCmd->buttons |= IN_DUCK;
	}

	bool C_Movement::AirStop(float targetDistance, bool scoped, float neededHitchance) {
		C_CSPlayer* local = m_movement_data->m_pLocal;
		auto weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
		if (!weapon || (local->m_fFlags() & FL_ONGROUND) || local->m_MoveType() != MOVETYPE_WALK || nade::Busy()
			|| !weapon->GetCSWeaponData().IsValid() || (weapon->m_iClip1() < 1 && !local->IsReloading()))
			return false;
		// auto peek is walking us back between shots, as in RageStop
		if (g_Vars.globals.WasShootingInPeek && !local->CanShoot())
			return false;

		const SpreadGun gun = GunSpread(local, weapon, scoped, false);
		const Vector start = g_Vars.globals.m_vecUnpredictedVel, end = local->m_vecVelocity();
		const float penaltyBefore = *(float*)(uintptr_t(weapon) + Engine::Displacement.DT_WeaponCSBase.m_fAccuracyPenalty);
		const float penaltyAfter = Engine::Prediction::Instance()->GetAccuracyPenalty();
		const float readyIn = local->CanShoot() ? 0.f : std::max(local->m_flNextAttack(), weapon->m_flNextPrimaryAttack())
			- TICKS_TO_TIME(local->m_nTickBase() - g_DoubleTap.charged);
		if (!ShouldAirBrake(gun, { start.Length2D(), start.z, penaltyBefore }, { end.Length2D(), end.z, penaltyAfter },
			(int)std::ceil(readyIn / gun.interval), targetDistance, neededHitchance))
			return false;

		// just enough push to end the tick at accurate speed: we keep drifting, and the shot is as good as standing still
		const float control = AirAccel(gun.airAccelerate, 1.f, SpeedWhenJudged(start.z, gun.gravity, gun.interval), gun.interval); // u/s per u/s of wish
		CUserCmd* cmd = m_movement_data->m_pCmd.Xor();
		cmd->forwardmove = std::clamp((start.Length2D() - gun.AccurateSpeed()) / control, 0.f, gun.maxSpeed);
		cmd->sidemove = 0.f;
		QAngle againstVelocity = m_movement_data->m_angMovementAngle;
		againstVelocity.yaw = std::remainderf(ToDegrees(std::atan2(start.y, start.x)) + 180.f, 360.f);
		RotateMovement(cmd, againstVelocity, cmd->viewangles);
		return true;
	}

	void C_Movement::InstantStop(CUserCmd* cmd, const QAngle* frame) {
		Brake(cmd ? cmd : m_movement_data->m_pCmd.Xor(), 0.f, nullptr, frame);
	}

	bool C_Movement::AutoStopInternal() {
		return false;
	}

	void C_Movement::AutoJump() {
		if (m_movement_data->m_pLocal->m_MoveType() == MOVETYPE_LADDER || m_movement_data->m_pLocal->m_MoveType() == MOVETYPE_NOCLIP)
			return;

		// the jump goes through on the command that starts on the ground, before friction runs, so holding
		// jump and releasing it in the air lands every hop with no speed lost
		if (!(m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND))
			m_movement_data->m_pCmd->buttons &= ~IN_JUMP;
	}

	void C_Movement::AutoStrafe() {
		if ((g_Vars.misc.instant_stop && g_Vars.misc.instant_stop_key.enabled))
			return;

		if ((m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND) && !(m_movement_data->m_pCmd->buttons & IN_JUMP))
			return;

		if (m_movement_data->m_pLocal->m_MoveType() != MOVETYPE_WALK)
			return;

		const Vector velocity = m_movement_data->m_pLocal->m_vecVelocity();
		const float speed = velocity.Length2D();

		// no movement key held and nearly still: leave the jump alone (a standing jump-scout goes straight up,
		// it doesn't drift). Already moving: keep strafing toward where we look
		const int keys = IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT;
		if (!(m_movement_data->m_pCmd->buttons & keys) && m_movement_data->m_pCmd->forwardmove == 0.0f && m_movement_data->m_pCmd->sidemove == 0.0f
			&& speed < 80.f)
			return;

		if (g_Vars.misc.autostrafer_wasd && (m_movement_data->m_pCmd->forwardmove != 0.0f || m_movement_data->m_pCmd->sidemove != 0.0f)) {
			// took this idea from exon, thank u !!!!
			enum EDirections {
				FORWARDS = 0,
				BACKWARDS = 180,
				LEFT = 90,
				RIGHT = -90,
				BACK_LEFT = 135,
				BACK_RIGHT = -135
			};

			float wish_dir{ };

			// get our key presses.
			bool holding_w = m_movement_data->m_pCmd->buttons & IN_FORWARD;
			bool holding_a = m_movement_data->m_pCmd->buttons & IN_MOVELEFT;
			bool holding_s = m_movement_data->m_pCmd->buttons & IN_BACK;
			bool holding_d = m_movement_data->m_pCmd->buttons & IN_MOVERIGHT;

			// move in the appropriate direction.
			if (holding_w) {
				//	forward left
				if (holding_a) {
					wish_dir += (EDirections::LEFT / 2);
				}
				//	forward right
				else if (holding_d) {
					wish_dir += (EDirections::RIGHT / 2);
				}
				//	forward
				else {
					wish_dir += EDirections::FORWARDS;
				}
			}
			else if (holding_s) {
				//	back left
				if (holding_a) {
					wish_dir += EDirections::BACK_LEFT;
				}
				//	back right
				else if (holding_d) {
					wish_dir += EDirections::BACK_RIGHT;
				}
				//	back
				else {
					wish_dir += EDirections::BACKWARDS;
				}

				// cancel out any forwardmove values.
				m_movement_data->m_pCmd->forwardmove = 0.f;
			}
			else if (holding_a) {
				//	left
				wish_dir += EDirections::LEFT;
			}
			else if (holding_d) {
				//	right
				wish_dir += EDirections::RIGHT;
			}

			m_movement_data->m_angMovementAngle.yaw += std::remainderf(wish_dir, 360.f);

			m_movement_data->m_pCmd->sidemove = 0.f;
		}

		// the movement angle now points where the player wants to go; strafe there along the best air angle.
		// Too slow to steer by strafing: push straight toward it instead
		static bool flip = false;
		if (speed > AIR_WISH_SPEED) {
			const float velocityYaw = ToDegrees(std::atan2(velocity.y, velocity.x));
			static ConVar* sv_gravity = Interfaces::m_pCvar->FindVar(XorStr("sv_gravity"));
			const float interval = Interfaces::m_pGlobalVars->interval_per_tick;
			m_movement_data->m_angMovementAngle.yaw = StrafeWishYaw(velocityYaw, speed, m_movement_data->m_angMovementAngle.yaw,
				AirAccel(g_Vars.sv_airaccelerate->GetFloat(), std::min(m_movement_data->m_pLocal->GetMaxSpeed(), 450.f),
					m_movement_data->m_pLocal->m_fFlags() & FL_ONGROUND ? 0.f : SpeedWhenJudged(velocity.z, sv_gravity->GetFloat(), interval), interval), flip);
		}
		m_movement_data->m_pCmd->forwardmove = 450.f;
		m_movement_data->m_pCmd->sidemove = 0.f;

		m_movement_data->m_angMovementAngle.Normalize();
	}

	void C_Movement::SlowWalk(float speed, bool force_accurate) {
		C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();

		if (!LocalPlayer || LocalPlayer->IsDead())
			return;

		if (g_TickbaseController.s_nExtraProcessingTicks) {
			g_Vars.globals.Fakewalking = false;
			return;
		}

		// accurate walk: just cap the wish speed at `speed` (33% of max, under the inaccuracy threshold). It used to
		// fall through into the fake-walk choke cycle at full speed
		if (force_accurate) {
			auto cmd = m_movement_data->m_pCmd;
			const float wish = std::sqrt(cmd->forwardmove * cmd->forwardmove + cmd->sidemove * cmd->sidemove);
			if (wish > speed && wish > 0.f) {
				cmd->forwardmove *= speed / wish;
				cmd->sidemove *= speed / wish;
			}
			cmd->buttons &= ~IN_SPEED;
			return;
		}

		// the server runs at most 16 commands per packet (sv_maxusrcmdprocessticks); 14 choked + 1 keeps a spare.
		// More and it drops the rest and snaps us back.
		const int chokeLimit = std::min(g_Vars.misc.slow_walk_speed, Engine::MaxChoke());
		*m_movement_data->m_pSendPacket = Interfaces::m_pClientState->m_nChokedCommands() >= chokeLimit;

		g_Vars.globals.Fakewalking = true;

		m_movement_data->m_pCmd->buttons &= ~IN_SPEED;

		// The packet has to end standing still: the server animates us on the next packet's first command and must read
		// "standing" there (speed 0: feet not animated, LBY on its 1.1 s standing rule). So: the first command stands,
		// and each later one pushes only while Brake can still stop us in the commands left (FakeWalkMayPush). It used
		// to brake for the whole second half and stood still for the last few ticks; braking as late as the rule allows
		// is about half again as fast (self-test: 41 to 64 u/s at 14 choked with a 250 u/s gun)
		static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
		static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
		static int surfaceFrictionOffset = SDK::Memory::FindInDataMap(LocalPlayer->GetPredDescMap(), XorStr("m_surfaceFriction"));
		const int chokedNow = Interfaces::m_pClientState->m_nChokedCommands();
		const bool mayPush = chokedNow > 0 && !*m_movement_data->m_pSendPacket
			&& FakeWalkMayPush(LocalPlayer->m_vecVelocity().Length2D(), chokeLimit - chokedNow, sv_friction->GetFloat(), sv_stopspeed->GetFloat(),
				g_Vars.sv_accelerate->GetFloat(), *(float*)(uintptr_t(LocalPlayer) + surfaceFrictionOffset),
				Interfaces::m_pGlobalVars->interval_per_tick, LocalPlayer->GetMaxSpeed());

		// stop when necessary
		if (!mayPush) {
			// in the movement angle's frame: PrePrediction rotates from it to the view afterwards, and a brake already
			// written for the view got turned twice (auto peek's walk-back: pushed along our velocity, not against it)
			InstantStop(nullptr, &m_movement_data->m_angMovementAngle);
		}

		// fix event delay
		g_Vars.globals.FakeWalkWillChoke = chokeLimit - Interfaces::m_pClientState->m_nChokedCommands();

		if (!g_Vars.globals.Fakewalking) {
			g_Vars.globals.FakeWalkWillChoke = 0;
		}
	}

	void C_Movement::ThirdPerson() {
		if (!m_movement_data->m_pLocal)
			return;

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local != m_movement_data->m_pLocal)
			return;

		// for whatever reason overrideview also gets called from the main menu.
		if (!Interfaces::m_pEngine->IsInGame())
			return;

		// check if we have a local player and he is alive.
		bool alive = !local->IsDead();

		static bool bThirdPerson = false;

		if (alive) {
			C_WeaponCSBaseGun* Weapon = (C_WeaponCSBaseGun*)m_movement_data->m_pLocal->m_hActiveWeapon().Get();

			if (!Weapon)
				return;

			auto weaponInfo = Weapon->GetCSWeaponData();
			if (!weaponInfo.IsValid())
				return;

			if (weaponInfo->m_iWeaponType == WEAPONTYPE_GRENADE && g_Vars.misc.third_person_on_grenade) {
				Interfaces::m_pInput->CAM_ToFirstPerson();
				Interfaces::m_pInput->m_fCameraInThirdPerson = false;
				return;
			}
		}

		// camera should be in thirdperson.
		if (g_Vars.misc.third_person && g_Vars.misc.third_person_bind.enabled) {

			// if alive and not in thirdperson already switch to thirdperson.
			if (alive && !Interfaces::m_pInput->CAM_IsThirdPerson()) {
				Interfaces::m_pInput->CAM_ToThirdPerson();
			}
			// fix the dogshit spectate bug.
			if (!alive)
			{
				g_Vars.misc.third_person_bind.enabled = false;
				Interfaces::m_pInput->m_fCameraInThirdPerson = false;
			}
			// if dead and spectating in thirdperson switch to firstperson.
			else if (m_movement_data->m_pLocal->m_iObserverMode() == 4) {

				// if in thirdperson, switch to firstperson.
				// we need to disable thirdperson to spectate properly.
				if (Interfaces::m_pInput->CAM_IsThirdPerson()) {
					Interfaces::m_pInput->CAM_ToFirstPerson();
				}

				m_movement_data->m_pLocal->m_iObserverMode() = 5;
			}
		}
		// camera should be in firstperson.
		else {
			Interfaces::m_pInput->CAM_ToFirstPerson();
		}

		// if after all of this we are still in thirdperson.
		if (Interfaces::m_pInput->CAM_IsThirdPerson()) {
			// get camera angles.
			QAngle offset;
			Interfaces::m_pEngine->GetViewAngles(offset);

			// get our viewangle's forward directional vector.
			Vector forward;
			Math::AngleVectors(offset, forward);

			offset.z = g_Vars.misc.third_person_dist;

			Vector offsetd = m_movement_data->m_pLocal->m_vecViewOffset();

			// start pos.
			Vector origin = m_movement_data->m_pLocal->GetAbsOrigin() + offsetd;

			// setup trace filter and trace.
			CTraceFilterWorldAndPropsOnly filter;
			CGameTrace tr;

			Interfaces::m_pEngineTrace->TraceRay(
				Ray_t(origin, origin - (forward * offset.z), { -16.f, -16.f, -16.f }, { 16.f, 16.f, 16.f }),
				MASK_NPCWORLDSTATIC,
				(ITraceFilter*)&filter,
				&tr
			);

			// adapt distance to travel time.
			Math::Clamp(tr.fraction, 0.f, 1.f);
			offset.z *= tr.fraction;

			// override camera angles.
			Interfaces::m_pInput->m_vecCameraOffset = { offset.x, offset.y, offset.z };

			m_movement_data->m_pLocal->UpdateVisibilityAllEntities();
		}
	}

	void C_Movement::AutoStop(int ticks) {
		m_movement_data->m_bStopPlayer = ticks;
	}

	bool C_Movement::GetStopState() {
		return m_movement_data->m_bStopOk;
	}

	bool C_Movement::CreateMoveRecursion() {
		if (!m_movement_data->m_bInRecursion || m_movement_data->m_iRecursionTicks <= 0) {
			m_movement_data->m_bInRecursion = false;
			m_movement_data->m_iRecursionTicks = 0;
			return false;
		}

		m_movement_data->m_iRecursionTicks--;
		return true;
	}
}