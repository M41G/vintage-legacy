#include "../Hooked.hpp"
#include "../../Utils/LogSystem.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Features/Game/Prediction.hpp"
#include "../../Features/Miscellaneous/Movement.hpp"
#include "../../Features/Miscellaneous/ServerPose.hpp"
#include <intrin.h>
#include "../../Features/Rage/Ragebot.hpp"
#include "../../Features/Miscellaneous/Miscellaneous.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/Exploits.hpp"
#include "../../Features/Rage/FakeLag.hpp"
#include "../../Features/Rage/LagCompensation.hpp"
#include "../../Utils/Threading/threading.h"
#include "../../SDK/Classes/CCSGO_HudDeathNotice.hpp"
#include "../../Features/Rage/ShotInformation.hpp"
#include <thread>
#include "../../Features/Visuals/GrenadePrediction.hpp"
#include "../../Features/Rage/TickbaseShift.hpp"
#include "../../Features/Rage/AirJumpMath.hpp"
extern Vector AutoPeekPos;
#include "../../Features/Miscellaneous/StrafeMath.hpp"
#include "../../Features/Game/SetupBones.hpp"
#include "../../Features/Visuals/Hitmarker.hpp"
#include "../../Features/Rage/AntiAim.hpp"
#include "../../Features/Visuals/NadeHelper.hpp"
#include "../../Features/Visuals/ShownPose.hpp"
#include "../../Features/Miscellaneous/AutoBuy.hpp"

extern float fl_Override;
extern bool g_Override;

Vector AutoPeekPos;

int LastShotTime = 0;
int OutgoingTickcount = 0;

// hide shots' manual click: a click held off a packet's first command, fired on the next; the player's own attack key
// last command (a semi-auto only fires on a fresh press); the buttons the last command went out with
static bool s_heldClick = false;
static bool s_userAttackBefore = false;
static int  s_lastButtons = 0;

// Retro-fire (FamilyHook's "increase fire-rate"): what each command looked like when it was built, so a shot can move
// back into an older choked command that could already have taken it. The server runs a packet's commands in order, so
// the shot then happens that many ticks earlier on its clock and the gun's cooldown starts that much sooner
struct RetroFireHistory {
	int command = 0;
	Vector eye;
	bool gunReady = false;
	float cone = 0.f; // spread + inaccuracy
	int tickbase = 0;
	QAngle punch;     // aim punch: the shot's angles carry this tick's recoil correction
};
static RetroFireHistory s_retroFire[MULTIPLAYER_BACKUP];

// Moves this command's shot into the oldest choked command that matches it, never the packet's first (the server
// animates that one with its angles: the aim would show). Returns how many ticks earlier the shot now goes, 0 if none
// This command KEEPS its attack: the client predicts the shot from it (the older command was predicted without one, so
// with the attack taken off our gun looked ready again and the aimbot fired shots that never happened). On the server
// the older command fires and this one finds the gun still cycling, so `back` stays under the gun's cycle time.
static int RetroFire(CUserCmd* cmd, const Vector& eye, float cone, const QAngle& punch, float cycleTime) {
	const int choked = Interfaces::m_pClientState->m_nChokedCommands();
	const int lerpTicks = TIME_TO_TICKS(g_Vars.globals.m_lerp);
	auto netChannel = Interfaces::m_pEngine->GetNetChannelInfo();
	if (!netChannel)
		return 0;
	// the server's lag compensation, judged at the tick the shot really fires: |correct - (curtime - target)| <= 0.2
	// (with a margin), as LagCompensation does for the tick we aimed on. Moved back, curtime is earlier
	static ConVar* sv_maxunlag = Interfaces::m_pCvar->FindVar(XorStr("sv_maxunlag"));
	const float maxUnlag = sv_maxunlag ? sv_maxunlag->GetFloat() : 0.2f;
	// its latency towards us is the round trip, outgoing plus incoming (as IsRecordInBounds)
	const float correct = std::clamp(netChannel->GetLatency(FLOW_OUTGOING) + netChannel->GetLatency(FLOW_INCOMING)
		+ g_Vars.globals.m_lerp, 0.f, maxUnlag);
	const float target = TICKS_TO_TIME(cmd->tick_count) - g_Vars.globals.m_lerp;
	for (int back = choked - 1; back >= 1; --back) {
		if (TICKS_TO_TIME(back) >= cycleTime - Interfaces::m_pGlobalVars->interval_per_tick)
			continue; // this command's kept attack would fire a second shot on the server
		const int number = cmd->command_number - back;
		const RetroFireHistory& then = s_retroFire[number % MULTIPLAYER_BACKUP];
		// the same spot (we stood still), the gun ready, no wider a cone, and the enemy record already on the server
		if (then.command != number || !then.gunReady || (then.eye - eye).LengthSquared() > 0.01f
			|| then.cone > cone * 1.05f || cmd->tick_count - lerpTicks > then.tickbase - 1
			// the same recoil: the older command fires with its own punch, and the angles carry this one's correction
			|| std::fabs(then.punch.pitch - punch.pitch) > 0.05f || std::fabs(then.punch.yaw - punch.yaw) > 0.05f
			|| std::fabs(correct - (TICKS_TO_TIME(then.tickbase) - target)) > 0.19f)
			continue;
		CUserCmd* old = Interfaces::m_pInput->GetUserCmd(number);
		const QAngle movementFrame = old->viewangles; // its move keys were made against its own angles
		old->buttons |= IN_ATTACK;
		old->viewangles = cmd->viewangles;
		old->tick_count = cmd->tick_count;
		RotateMovement(old, movementFrame, old->viewangles);
		auto& verified = Interfaces::m_pInput->m_pVerifiedCommands[number % MULTIPLAYER_BACKUP];
		verified.m_cmd = *old;
		verified.m_crc = old->GetChecksum();
		return back;
	}
	return 0;
}

void PreserveKillfeed() {
	auto local = C_CSPlayer::GetLocalPlayer();

	if (!local || !Interfaces::m_pEngine->IsInGame() || !Interfaces::m_pEngine->IsConnected()) {
		return;
	}

	static auto status = false;
	static float m_spawn_time = local->m_flSpawnTime();

	auto set = false;
	if (m_spawn_time != local->m_flSpawnTime() || status != g_Vars.esp.preserve_killfeed) {
		set = true;
		status = g_Vars.esp.preserve_killfeed;
		m_spawn_time = local->m_flSpawnTime();
	}

	for (int i = 0; i < Interfaces::g_pDeathNotices->m_vecDeathNotices.Count(); i++) {
		auto cur = &Interfaces::g_pDeathNotices->m_vecDeathNotices[i];
		if (!cur) {
			continue;
		}

		if (local->IsDead() || set) {
			if (cur->set != 1.f && !set) {
				continue;
			}

			cur->m_flStartTime = Interfaces::m_pGlobalVars->curtime;
			cur->m_flStartTime -= local->m_iHealth() <= 0 ? 2.f : 7.5f;
			cur->set = 2.f;

			continue;
		}

		if (cur->set == 2.f) {
			continue;
		}

		if (!status) {
			cur->set = 1.f;
			return;
		}

		if (cur->set == 1.f) {
			continue;
		}

		if (cur->m_flLifeTimeModifier == 1.5f) {
			cur->m_flStartTime = FLT_MAX;
		}

		cur->set = 1.f;
	}
}

namespace Hooked
{
	inline float anglemod(float a)
	{
		a = (360.f / 65536) * ((int)(a * (65536.f / 360.0f)) & 65535);
		return a;
	}

	// BUGBUG: Why doesn't this call angle diff?!?!?
	float ApproachAngle(float target, float value, float speed)
	{
		target = anglemod(target);
		value = anglemod(value);

		float delta = target - value;

		// Speed is assumed to be positive
		if (speed < 0)
			speed = -speed;

		if (delta < -180)
			delta += 360;
		else if (delta > 180)
			delta -= 360;

		if (delta > speed)
			value += speed;
		else if (delta < -speed)
			value -= speed;
		else
			value = target;

		return value;
	}


	// BUGBUG: Why do we need both of these?
	float AngleDiff(float destAngle, float srcAngle)
	{
		float delta;

		delta = fmodf(destAngle - srcAngle, 360.0f);
		if (destAngle > srcAngle)
		{
			if (delta >= 180)
				delta -= 360;
		}
		else
		{
			if (delta <= -180)
				delta += 360;
		}
		return delta;
	}

	class NetPos {
	public:
		float  m_time;
		Vector m_pos;

	public:
		__forceinline NetPos() : m_time{ }, m_pos{ } {};
		__forceinline NetPos(float time, Vector pos) : m_time{ time }, m_pos{ pos } {};
	};

	void UpdateInformation(CUserCmd* cmd) {

		auto local = C_CSPlayer::GetLocalPlayer();

		if (!local)
			return;

		if (Interfaces::m_pClientState->m_nChokedCommands() > 0)
			return;

		local->m_fEffects() &= ~EF_NOINTERP;


		CCSGOPlayerAnimState* state = local->m_PlayerAnimState();
		if (!state)
			return;

		// update time.
		g_Vars.globals.m_flAnimFrame = TICKS_TO_TIME(local->m_nTickBase()) - g_Vars.globals.m_flAnimTime;
		g_Vars.globals.m_flAnimTime = TICKS_TO_TIME(local->m_nTickBase());

		// current angle will be animated.
		g_Vars.globals.RegularAngles = cmd->viewangles;


		g_Vars.globals.RegularAngles.x = Math::Clamp(g_Vars.globals.RegularAngles.x, -90.f, 90.f);
		g_Vars.globals.RegularAngles.Normalize();

		// write angles to model.
		Interfaces::m_pPrediction->SetLocalViewAngles(g_Vars.globals.RegularAngles);

		// set lby to predicted value.
		local->m_flLowerBodyYawTarget() = g_Vars.globals.m_flBody;

		// CCSGOPlayerAnimState::Update, bypass already animated checks.
		if (state->m_nLastFrame == Interfaces::m_pGlobalVars->framecount)
			state->m_nLastFrame -= 1;

		local->m_iEFlags() &= ~(EFL_DIRTY_ABSTRANSFORM | EFL_DIRTY_ABSVELOCITY);

		ServerPose::Update(local, *cmd); // before ours, which starts from what the last snapshot left

		state->m_flFeetYawRate = 0.f;

		local->UpdateClientSideAnimationEx();

		auto flWeight12Backup = local->m_AnimOverlay().Element(12).m_flWeight;

		local->m_AnimOverlay().Element(12).m_flWeight = 0.f;

		// no "land fall fix" here: forcing m_bOnGround and clearing m_bLand stopped our anim state from ever
		// playing a landing, while the server's does, and the server pulls the eye down for it (ModifyEyePosition)

		bool bOnGround = local->m_fFlags() & FL_ONGROUND;
		bool bJumped = false;
		bool bLandedOnServer = false;
		float flLandTime = 0.f;
		float m_anim_time = Interfaces::m_pGlobalVars->curtime;

		// time spent in the land layer = cycle / playback rate (layer 5, LAND_OR_CLIMB; 4 is jump/fall)
		const auto& landLayer = local->m_AnimOverlay().Element(5);
		if (bOnGround && landLayer.m_flPlaybackRate > 0.f) {
			flLandTime = m_anim_time - landLayer.m_flCycle / landLayer.m_flPlaybackRate;
			bLandedOnServer = flLandTime >= m_anim_time;
		}

		if (bLandedOnServer && !bJumped) {
			if (flLandTime <= m_anim_time) {
				bJumped = true;
				bOnGround = true;
			}
			else {
				bOnGround = local->m_fFlags() & FL_ONGROUND;
			}
		}

		if (bOnGround) {
			local->m_fFlags() |= FL_ONGROUND;
		}
		else {
			local->m_fFlags() &= ~FL_ONGROUND;
		}

		local->UpdateClientSideAnimation();


		// pull the lower body direction towards the eye direction, but only when the player is moving
		// we landed. (Anti-aim on: it keeps the body itself; landing without speed the server doesn't move the LBY)
		if (!g_Vars.antiaim.enabled && !g_Vars.globals.m_bGround && state->m_bOnGround) {
			g_Vars.globals.m_flBody = g_Vars.globals.RegularAngles.y;
			g_Vars.globals.m_flBodyPred = g_Vars.globals.m_flAnimTime;
		}

		// with anti-aim on, AntiAim sets the body per command from its own timer, flicks on choked commands included
		else if (g_Vars.antiaim.enabled) {
		}

		// walking, delay lby update by .22.
		else if (local->m_vecVelocity().Length() > 0.1f) {
			if (state->m_bOnGround)
				g_Vars.globals.m_flBody = g_Vars.globals.RegularAngles.y;

			g_Vars.globals.m_flBodyPred = g_Vars.globals.m_flAnimTime + 0.22f;
		}

		// standing update every 1.1s
		else if (g_Vars.globals.m_flAnimTime > g_Vars.globals.m_flBodyPred && state->m_bOnGround) {
			g_Vars.globals.m_flBody = g_Vars.globals.RegularAngles.y;
			g_Vars.globals.m_flBodyPred = g_Vars.globals.m_flAnimTime + 1.1f;
		}



		// build bones at the end of everything
		{
			g_BoneSetup.BuildBones(local, BONE_USED_BY_ANYTHING, BoneSetupFlags::None);

			g_Vars.globals.flRealYaw = state->m_flAbsRotation;
			g_Vars.globals.angViewangles = cmd->viewangles;

			// copy real bone positions
			auto boneCount = local->m_CachedBoneData().Count();
			std::memcpy(g_Vars.globals.m_RealBonesPositions, local->m_vecBonePos(), boneCount * sizeof(Vector));
			std::memcpy(g_Vars.globals.m_RealBonesRotations, local->m_quatBoneRot(), boneCount * sizeof(Quaternion));

			ShownPose::Build(local); // from what the real bones were just built from, the lean at 0 included

			local->m_AnimOverlay().Element(12).m_flWeight = flWeight12Backup;
			if (local->m_CachedBoneData().Base() != local->m_BoneAccessor().m_pBones) {
				std::memcpy(local->m_BoneAccessor().m_pBones, local->m_CachedBoneData().Base(), local->m_CachedBoneData().Count() * sizeof(matrix3x4_t));
			}
		}

		// save updated data.
		g_Vars.globals.m_bGround = state->m_bOnGround;
		g_Vars.globals.m_fFlags = local->m_fFlags();
		g_Vars.globals.m_speed = local->m_PlayerAnimState()->m_velocity;
	}

	std::deque< NetPos >   m_net_pos;

	// double tap is on and the held weapon is a gun
	bool DoubleTapActive(C_WeaponCSBaseGun* weapon) {
		auto weaponData = weapon->GetCSWeaponData();
		// fake-walk times its own choke cycle; recharge commands and shift copies would break it
		const bool fakeWalking = g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled;
		// fast guns fire again within the 14-tick shift (real double tap); the rest teleport after
		// the shot. By type, since the weapon-data cycle-time offset is unverified for this build
		const int type = weaponData.IsValid() ? weaponData->m_iWeaponType : -1;
		const short id = weapon->m_iItemDefinitionIndex();
		// the knife's swing cycle is longer than the shift, so it only teleports: the extras carry us at the enemy.
		// The Zeus is knife-typed in this build's weapon data but fires once: not a tick shift weapon
		const bool knife = type == WEAPONTYPE_KNIFE && id != WEAPON_ZEUS;
		// not the revolver: its shot must finish cocking on the server's clock, which a held charge keeps behind ours, so
		// with a charge it almost never fired
		const bool gun = id != WEAPON_REVOLVER && (knife || (type > WEAPONTYPE_KNIFE && type <= WEAPONTYPE_MACHINEGUN));
		const bool autoSniper = id == WEAPON_SCAR20 || id == WEAPON_G3SG1;
		const bool fastGun = gun && !knife && type != WEAPONTYPE_SHOTGUN
			&& (type != WEAPONTYPE_SNIPER_RIFLE || autoSniper)
			&& id != WEAPON_DEAGLE && id != WEAPON_REVOLVER;
		g_DoubleTap.weaponOk = gun;
		g_DoubleTap.teleport = gun && !fastGun;
		return g_Vars.rage.exploit && g_Vars.rage.double_tap_bind.enabled && !fakeWalking && gun;
	}

	// spend the whole charge on the next move message; ideal: the extras run toward the auto peek start
	void ReleaseCharge(C_CSPlayer* pLocal, int command, bool ideal) {
		g_DoubleTap.followUp = false; // every release opens the trace window; only a fast gun's shot sets this again
		g_DoubleTap.traceShotCommand = command;
		g_DoubleTap.traceUntilCommand = command + DoubleTap_t::MAX_NEW_COMMANDS;
		g_DoubleTap.shiftAmount = g_DoubleTap.charged;
		g_DoubleTap.charged = 0;
		g_DoubleTap.shotCommand = command;
		g_DoubleTap.shotTickbase = pLocal->m_nTickBase();
		g_DoubleTap.shotOrigin = pLocal->m_vecOrigin();
		g_DoubleTap.idealTick = ideal;
		g_DoubleTap.idealPushTicks = 0;

		Vector delta = AutoPeekPos - pLocal->GetAbsOrigin();
		if (!ideal || delta.Length2D() <= 2.f)
			return;

		g_DoubleTap.inputForward = g_Vars.cl_forwardspeed->GetFloat();
		g_DoubleTap.inputSide = 0.f;
		g_DoubleTap.inputAngles = delta.ToEulerAngles();

		static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
		static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
		static int surfaceFrictionOffset = SDK::Memory::FindInDataMap(pLocal->GetPredDescMap(), XorStr("m_surfaceFriction"));
		const Vector2D direction = Vector2D(delta.x, delta.y) / delta.Length2D();
		const Vector velocity = pLocal->m_vecVelocity();
		g_DoubleTap.idealPushTicks = PushTicksToReach(delta.Length2D(), velocity.x * direction.x + velocity.y * direction.y,
			g_DoubleTap.shiftAmount, sv_friction->GetFloat(), sv_stopspeed->GetFloat(), g_Vars.sv_accelerate->GetFloat(),
			*(float*)(uintptr_t(pLocal) + surfaceFrictionOffset), Interfaces::m_pGlobalVars->interval_per_tick, pLocal->GetMaxSpeed());
		DoubleTapLog("IDEAL TICK: teleport toward peek start (%.0f, %.0f, %.0f), distance %.0f units, push %d ticks then coast",
			AutoPeekPos.x, AutoPeekPos.y, AutoPeekPos.z, delta.Length2D(), g_DoubleTap.idealPushTicks);
	}

	bool CreateMoveHandler(float ft, CUserCmd* _cmd, bool* bSendPacket, bool* bFinalTick) {
		auto bRet = oCreateMove(ft, _cmd);

		g_Vars.globals.m_bInCreateMove = true;

		g_DoubleTap.inputForward = _cmd->forwardmove;
		g_DoubleTap.inputSide = _cmd->sidemove;
		g_DoubleTap.inputAngles = _cmd->viewangles;

		auto pLocal = C_CSPlayer::GetLocalPlayer();

		// the knife drop let through to learn whether this server allows it: a second later, has it left our hands?
		if (g_Vars.globals.KnifeDropProbe && Interfaces::m_pGlobalVars->tickcount - g_Vars.globals.KnifeDropProbeTick > 64) {
			auto knife = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(g_Vars.globals.KnifeDropProbe);
			if (pLocal && !pLocal->IsDead() && (!knife || knife->m_hOwnerEntity().Get() != pLocal))
				g_Vars.globals.KnifeDroppable = true;
			g_Vars.globals.KnifeDropProbe = 0;
		}

		// a weapon drop left half done (died, map change, a path below that returns early): let it go after a second
		if (g_Vars.globals.BombDropState != 0 && (!pLocal || pLocal->IsDead()
			|| Interfaces::m_pGlobalVars->tickcount - g_Vars.globals.BombDropStartTick > 64))
			g_Vars.globals.BombDropState = 0;

		// the server resets our tickbase on spawn, and surviving players respawn each round without dying
		static float doubleTapSpawn = 0.f;
		if (pLocal && pLocal->m_flSpawnTime() != doubleTapSpawn) {
			doubleTapSpawn = pLocal->m_flSpawnTime();
			g_DoubleTap = DoubleTap_t{ };
			AutoPeekPos.Set(); // last round's auto peek spot means nothing now
			g_Vars.globals.WasShootingInPeek = false;
		}

		if (!pLocal || pLocal->IsDead()) {
			g_Vars.globals.WasShootingInPeek = false;
			AutoPeekPos.Set();
			s_heldClick = s_userAttackBefore = false; // a click from the last life fires nothing in the next
			g_Vars.globals.m_iAirTicks = 0; // dying mid-air is no landing in the next life
			s_lastButtons = 0;

			// the server resets our tickbase on spawn
			g_DoubleTap = DoubleTap_t{ };

			Engine::Prediction::Instance().Invalidate();
			g_Vars.globals.m_bInCreateMove = false;
			return bRet;
		}

		auto weapon = (C_WeaponCSBaseGun*)(pLocal->m_hActiveWeapon().Get());
		if (!weapon) {
			Engine::Prediction::Instance().Invalidate();
			g_Vars.globals.m_bInCreateMove = false;

			return bRet;
		}

		nade::CreateMove(_cmd, pLocal, weapon);
		// fast throw: the nade helper spends part of the charge on its strength slide (not with fake walk, so no
		// hand-back below takes the charge this command). Sent at once, like a charged shot
		if (const int ticks = nade::TakeFastThrow()) {
			const int left = g_DoubleTap.charged - ticks;
			ReleaseCharge(pLocal, _cmd->command_number, false);
			g_DoubleTap.shiftAmount = ticks;
			g_DoubleTap.charged = left;
			g_DoubleTap.fastThrow = true;
		}
		IAutoBuy::Get()->Think();

		// Fast nades keeps a charge without the double tap key: standing still with a grenade out and nothing pressed,
		// never during the auto throw. Each charge tick is a command the server drops, so it would freeze any move,
		// switch or press. Charging during the throw itself would cost the ticks it later wins back
		const bool doubleTap = DoubleTapActive(weapon);
		const bool fakeWalking = g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled;
		const bool still = (pLocal->m_fFlags() & FL_ONGROUND) && pLocal->m_MoveType() == MOVETYPE_WALK
			&& pLocal->m_vecVelocity().Length2D() < 0.1f && pLocal->m_flDuckAmount() == 0.f;
		auto heldData = weapon->GetCSWeaponData();
		const bool grenade = heldData.IsValid() && heldData->m_iWeaponType == WEAPONTYPE_GRENADE;
		const bool nadeCharge = !doubleTap && g_Vars.misc.nade_fast && grenade
			&& !fakeWalking && !nade::Busy() && still
			&& _cmd->forwardmove == 0.f && _cmd->sidemove == 0.f && _cmd->weaponselect == 0
			&& !(_cmd->buttons & (IN_ATTACK | IN_ATTACK2 | IN_JUMP | IN_DUCK | IN_USE | IN_RELOAD));
		if (!doubleTap && !nadeCharge) {
			// switched off while charged: hand the server its ticks back. Not on a weapon switch: the charge stays
			// good on the server, and handing it back ran 14 ticks of friction at once (~33 units at full speed)
			// a Fast nades charge (key off) is held while a grenade is out or thrown, and until we stand still: handed back
			// moving, its extras would brake us. Held, it keeps fake lag and hide shots off, so it isn't kept longer
			const bool keyOff = !(g_Vars.rage.exploit && g_Vars.rage.double_tap_bind.enabled);
			// moving after the grenade is put away: held a moment for a stop, then handed back anyway (held while running,
			// fake lag and hide shots stayed off for as long as we kept moving)
			static float lastNadeOut = 0.f;
			if (grenade || nade::Busy())
				lastNadeOut = Interfaces::m_pGlobalVars->realtime;
			const bool nadeHold = g_Vars.misc.nade_fast && (grenade || nade::Busy()
				|| (!still && Interfaces::m_pGlobalVars->realtime - lastNadeOut < 1.f));
			// never during the auto throw: the extras run with no input and no attack, so a pulled pin would let go
			const bool switchedOff = !nade::Busy() && ((keyOff && !nadeHold) || fakeWalking
				|| weapon->m_iItemDefinitionIndex() == WEAPON_REVOLVER);
			if (g_DoubleTap.charged > 0 && switchedOff) {
				DoubleTapLog("off with %d charged (bind/fake-walk/weapon %d): handing the ticks back on cmd %d", g_DoubleTap.charged,
					weapon->m_iItemDefinitionIndex(), _cmd->command_number);
				// hand them back as commands that run with no input: skipped (far-future) ones weren't counted by the
				// server (logs: tickbase 26 short of the pin, then a snap back); run with our input they carried us ~55 units
				// bunny hopping (auto jump on, jump held, in the air): the extras carry us down with the jump button
				// stripped, and landing inside them ran ground friction tick after tick (the hop "stops being perfect").
				// Find the extra that starts on the ground and press jump there. State here is before this command
				// runs: landing during tick L of (this command + extras) means extra L starts on the ground
				g_DoubleTap.handBackJump = 0;
				if (g_Vars.misc.autojump && (_cmd->buttons & IN_JUMP) && !(pLocal->m_fFlags() & FL_ONGROUND)
					&& pLocal->m_MoveType() == MOVETYPE_WALK) {
					auto collidable = pLocal->GetCollideable();
					const Vector origin = pLocal->m_vecOrigin();
					Ray_t ray;
					ray.Init(origin, origin - Vector(0.f, 0.f, 512.f), collidable->OBBMins(), collidable->OBBMaxs());
					CGameTrace trace;
					CTraceFilter filter;
					filter.pSkip = pLocal;
					Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
					const int landTick = trace.fraction < 1.f ? TicksToLand(origin.z - trace.endpos.z, pLocal->m_vecVelocity().z,
						g_Vars.sv_gravity->GetFloat(), Interfaces::m_pGlobalVars->interval_per_tick, g_DoubleTap.charged + 1) : -1;
					if (landTick >= 1 && landTick <= g_DoubleTap.charged) {
						g_DoubleTap.handBackJump = landTick;
						DoubleTapLog("hand-back while bunny hopping: lands in tick %d, extra %d presses jump", landTick, landTick);
					}
				}
				ReleaseCharge(pLocal, _cmd->command_number, false);
				g_DoubleTap.handBack = true;
			}
		}
		// peak hover: with air jump held, don't recharge on the way up. Charge ticks freeze us on the server,
		// so starting at the top of the jump hangs us at full height for the charge (~0.22 s)
		else if (g_DoubleTap.charged == 0 && g_DoubleTap.shiftAmount == 0 && g_Vars.misc.air_jump && g_Vars.misc.air_jump_bind.enabled
			&& !(pLocal->m_fFlags() & FL_ONGROUND) && pLocal->m_MoveType() == MOVETYPE_WALK && pLocal->m_vecVelocity().z > 0.f) {
			const char* wait = "rising: air jump holds the charge for the peak";
			if (wait != g_DoubleTap.lastWait)
				DoubleTapLog("charge paused at 0: %s (cmd %d, %.0f u/s up)", wait, _cmd->command_number, pLocal->m_vecVelocity().z);
			g_DoubleTap.lastWait = wait;
		}
		else if (g_DoubleTap.charged < DoubleTap_t::ChargeLimit() && g_DoubleTap.shiftAmount == 0
			// a weapon switch is on one command only: dropped, the key press was lost
			&& !(_cmd->buttons & (IN_ATTACK | IN_RELOAD)) && _cmd->weaponselect == 0
			&& Interfaces::m_pGlobalVars->realtime - g_Vars.globals.m_flLastShotTime > 0.2f
			// a charge starts on the tick after a send, never mid-choke: the choked commands carry the real, the
			// charge commands after them are dropped, and the real then stayed networked for the whole 0.22 s charge.
			// The same for a charge going on after a switch or reload: that command may have been choked
			&& Interfaces::m_pClientState->m_nChokedCommands() == 0
			// the server doesn't move us on charge ticks: wait until auto peek has walked us back, and time it to
			// finish as the gun is ready again (a slow gun's charge is no use before that)
			// (start only: charge ticks don't advance our tickbase, so rechecking would stall every other tick)
			&& (g_DoubleTap.charged > 0 || (!g_Vars.globals.WasShootingInPeek
				&& weapon->m_flNextPrimaryAttack() - TICKS_TO_TIME(pLocal->m_nTickBase()) <= TICKS_TO_TIME(DoubleTap_t::ChargeLimit()))
				|| nadeCharge)) {
			// recharge: dropped by the server (tick_count INT_MAX), so its tickbase falls a tick
			// behind. Sent at once, together with any choked commands (those still run), so a full
			// charge takes 14 ticks instead of waiting for fakelag cycles. Nothing else runs for it.
			if (g_DoubleTap.charged == 0) {
				if (g_Vars.misc.air_jump && g_Vars.misc.air_jump_bind.enabled && !(pLocal->m_fFlags() & FL_ONGROUND))
					DoubleTapLog("PEAK HOVER: charging from the top of the jump, %.0f u/s vertical", pLocal->m_vecVelocity().z);
				g_DoubleTap.chargeStart = Interfaces::m_pGlobalVars->realtime;
				g_DoubleTap.chargeStartTickbase = pLocal->m_nTickBase();
				DoubleTapLog("charging (%s, weapon %d): cmd %d, tickbase %d, choked %d", g_DoubleTap.teleport ? "TP" : "DT",
					weapon->m_iItemDefinitionIndex(), _cmd->command_number, pLocal->m_nTickBase(), Interfaces::m_pClientState->m_nChokedCommands());
			}
			g_DoubleTap.lastWait = nullptr;
			++g_DoubleTap.charged;
			g_DoubleTap.lastChargeCommand = _cmd->command_number;
			DoubleTapLog("  charge %d/%d: cmd %d dropped (tick_count INT_MAX), tickbase %d, sent with %d choked", g_DoubleTap.charged,
				DoubleTap_t::ChargeLimit(), _cmd->command_number, pLocal->m_nTickBase(), Interfaces::m_pClientState->m_nChokedCommands());
			if (g_DoubleTap.charged == DoubleTap_t::ChargeLimit())
				DoubleTapLog("charged %d in %.0f ms (tickbase %d -> %d); holding until a shot", g_DoubleTap.charged,
					(Interfaces::m_pGlobalVars->realtime - g_DoubleTap.chargeStart) * 1000.f, g_DoubleTap.chargeStartTickbase, pLocal->m_nTickBase());
			_cmd->tick_count = INT_MAX;
			_cmd->buttons &= ~(IN_ATTACK | IN_ATTACK2 | IN_USE | IN_JUMP);
			*bSendPacket = true;
			g_lastSendTime = Interfaces::m_pGlobalVars->realtime;
			g_DoubleTap.server.Tick(0, Engine::g_serverCommandLimit); // dropped, so it spends no credit
			g_DoubleTap.server.forward = _cmd->forwardmove;
			g_DoubleTap.server.side = _cmd->sidemove;

			g_Vars.globals.m_bInCreateMove = false;
			return false;
		}


		else if (g_DoubleTap.charged < DoubleTap_t::ChargeLimit()) {
			// not charging although not full: say why, once per reason
			const char* wait = g_DoubleTap.shiftAmount ? "a shift is still waiting to be sent"
				: (_cmd->buttons & IN_ATTACK) ? "attack is held"
				: (_cmd->buttons & IN_RELOAD) || _cmd->weaponselect ? "a reload or weapon switch goes first"
				: Interfaces::m_pGlobalVars->realtime - g_Vars.globals.m_flLastShotTime <= 0.2f ? "less than 0.2 s since the last shot"
				: g_Vars.globals.WasShootingInPeek ? "auto peek is walking us back"
				: nadeCharge ? "waiting for a send to start on"
				: "the gun is not ready soon enough to need it";
			if (wait != g_DoubleTap.lastWait)
				DoubleTapLog("charge paused at %d: %s (cmd %d)", g_DoubleTap.charged, wait, _cmd->command_number);
			g_DoubleTap.lastWait = wait;
		}

		// air jump: once the ground is within the charge, spend it so the server runs our fall, lands us and
		// jumps again in one tick (VeryElusive's real-command shift). Not a jump in mid-air: it can't fire higher up
		// waits for the charge's acks: before them our prediction has run the dropped commands the server held us
		// through (after a peak hover, up to ~19 units below where it has us), so the landing math would be short
		// not during the auto throw, nor while Record throws watches: its extras would add their own movement to a run-up
		if (g_Vars.misc.air_jump && g_Vars.misc.air_jump_bind.enabled && !nade::Busy() && !(grenade && g_Vars.misc.nade_record) && g_DoubleTap.charged > 0 && g_DoubleTap.shiftAmount == 0
			&& !(pLocal->m_fFlags() & FL_ONGROUND) && pLocal->m_MoveType() == MOVETYPE_WALK
			&& Interfaces::m_pClientState->m_nLastCommandAck() >= g_DoubleTap.lastChargeCommand) {
			auto collidable = pLocal->GetCollideable();
			const Vector origin = pLocal->m_vecOrigin();
			Ray_t ray;
			ray.Init(origin, origin - Vector(0.f, 0.f, 512.f), collidable->OBBMins(), collidable->OBBMaxs());
			CGameTrace trace;
			CTraceFilter filter;
			filter.pSkip = pLocal;
			Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);

			// a tick to land, then one to jump (the extras alternate the button, so the press may wait a tick)
			const int landTicks = trace.fraction < 1.f ? TicksToLand(origin.z - trace.endpos.z, pLocal->m_vecVelocity().z,
				g_Vars.sv_gravity->GetFloat(), Interfaces::m_pGlobalVars->interval_per_tick, g_DoubleTap.charged) : -1;
			if (landTicks >= 0 && landTicks + 2 <= g_DoubleTap.charged) {
				DoubleTapLog("AIR JUMP: ground %.1f units below, falling %.0f u/s, lands in %d of %d charged ticks (cmd %d)",
					origin.z - trace.endpos.z, pLocal->m_vecVelocity().z, landTicks, g_DoubleTap.charged, _cmd->command_number);
				ReleaseCharge(pLocal, _cmd->command_number, false);
				g_DoubleTap.airJump = true;
				*bSendPacket = true;
			}
		}

		g_Vars.globals.m_vecUnpredictedVel = pLocal->m_vecVelocity();

		g_Vars.globals.m_flCurtime = Interfaces::m_pGlobalVars->curtime;

		Encrypted_t<CUserCmd> cmd(_cmd);

		static auto m_iCrosshairData = Interfaces::m_pCvar->FindVar(XorStr("weapon_debug_spread_show"));
		if (g_Vars.esp.force_sniper_crosshair && m_iCrosshairData) {
			m_iCrosshairData->SetValue(!pLocal->m_bIsScoped() ? 3 : 0);
		}
		else {
			if (m_iCrosshairData)
				m_iCrosshairData->SetValue(0);
		}

		static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
		bool invalid = g_GameRules && Engine::GameRulesBool(0x20) || (pLocal->m_fFlags() & (1 << 6));

		Encrypted_t<CVariables::GLOBAL> globals(&g_Vars.globals);

		static QAngle lockedAngles = QAngle();


		auto movement = Interfaces::Movement::Get();

		if (g_Vars.globals.menuOpen) {
			// just looks nicer
			auto RemoveButtons = [&](int key) { cmd->buttons &= ~key; };
			// not the nade helper's own clicks: the menu's Test throw pulls the pin and throws with it open
			if (!nade::Busy()) {
				RemoveButtons(IN_ATTACK);
				RemoveButtons(IN_ATTACK2);
			}
			RemoveButtons(IN_USE);

			if (GUI::ctx->typing) {
				RemoveButtons(IN_MOVERIGHT);
				RemoveButtons(IN_MOVELEFT);
				RemoveButtons(IN_FORWARD);
				RemoveButtons(IN_BACK);

				movement->InstantStop(cmd.Xor());
			}
		}

		g_Vars.globals.m_pCmd = cmd.Xor();

		auto weaponInfo = weapon->GetCSWeaponData();
		if (!weaponInfo.IsValid()) { // as with no weapon: everything below reads it, and prediction skips such a command
			Engine::Prediction::Instance().Invalidate();
			g_Vars.globals.m_bInCreateMove = false;
			return bRet;
		}

		g_Vars.globals.bCanWeaponFire = pLocal->CanShoot();

		// a held charge keeps the server's gun clock behind ours (CanShoot): attack held in that gap (a spray after a
		// reload or deploy) would reach the server as a shot we never aimed, on the anti-aim's angles. Hold it back
		if (g_DoubleTap.charged > 0 && !g_Vars.globals.bCanWeaponFire && (cmd->buttons & IN_ATTACK)
			&& weaponInfo.IsValid() && ((weaponInfo->m_iWeaponType > WEAPONTYPE_KNIFE && weaponInfo->m_iWeaponType <= WEAPONTYPE_MACHINEGUN)
				|| weapon->m_iItemDefinitionIndex() == WEAPON_ZEUS)) // (the Zeus is knife-typed here and fires once)
			cmd->buttons &= ~IN_ATTACK;

		// hide shots, a manual click: never on a packet's first command, the one the server animates (its pose would face
		// the aim). Hold it one command, choked, and fire on the next. Not a double tap shot, which isn't hidden
		// Only a fresh press: holding a semi-auto, stripping attack for a command reads as a release to the server and
		// putting it back as a new press, so it fired again every time the gun was ready
		// Not the revolver: letting go of attack for a command restarts its cocking
		const bool userAttack = cmd->buttons & IN_ATTACK;
		const bool freshClick = weaponInfo.IsValid() && (weaponInfo->m_bFullAuto || !s_userAttackBefore);
		s_userAttackBefore = userAttack;
		bool holdClickHere = false;
		if (s_heldClick) {
			cmd->buttons |= IN_ATTACK;
			s_heldClick = false;
		}
		else if (g_Vars.rage.hide_shots && userAttack && freshClick && g_Vars.globals.bCanWeaponFire
			&& weapon->m_iItemDefinitionIndex() != WEAPON_REVOLVER
			&& Interfaces::m_pClientState->m_nChokedCommands() == 0 && g_DoubleTap.charged <= 0 && g_DoubleTap.shiftAmount <= 0
			&& weaponInfo.IsValid() && weaponInfo->m_iWeaponType > WEAPONTYPE_KNIFE && weaponInfo->m_iWeaponType <= WEAPONTYPE_MACHINEGUN) {
			cmd->buttons &= ~IN_ATTACK;
			s_heldClick = holdClickHere = true;
		}

		//g_TickbaseController.PreMovement( );

		g_Vars.globals.m_lerp = Engine::LagCompensation::Get()->GetLerp();


		Engine::Prediction::Instance()->RunGamePrediction();

		auto& prediction = Engine::Prediction::Instance();

		movement->PrePrediction(cmd, pLocal, bSendPacket, bFinalTick, nullptr);
		bool hidingShot = false; // this command fires with hide shots on: choked, and checked once the packet goes
		prediction.Begin(cmd, bSendPacket, cmd->command_number);
		{
			g_Vars.globals.m_bAimbotShot = false;

			if (g_Vars.misc.autopeek && g_Vars.misc.autopeek_bind.enabled) {
				if ((pLocal->m_fFlags() & FL_ONGROUND)) {
					if (AutoPeekPos.IsZero()) {
						AutoPeekPos = pLocal->GetAbsOrigin();
					}
				}
			}
			else {
				AutoPeekPos = Vector();
			}

			movement->InPrediction();
			movement->PostPrediction();

			g_Vars.globals.m_vecVelocity = pLocal->m_vecVelocity();

			int nShotCmd = -1;

			// the stab's own cooldown: CanShoot reads only the slash's, so a right-click while the slash was ready but the stab
			// wasn't counted as a shot (and spent a double tap charge on nothing)
			const bool knifeStab = weaponInfo->m_iWeaponType == WEAPONTYPE_KNIFE && weapon->m_iItemDefinitionIndex() != WEAPON_ZEUS
				&& (cmd->buttons & IN_ATTACK2)
				&& TICKS_TO_TIME(pLocal->m_nTickBase() - g_DoubleTap.charged) >= weapon->m_flNextSecondaryAttack();
			if ((cmd->buttons & IN_ATTACK || knifeStab)
				&& weapon->m_iItemDefinitionIndex() != WEAPON_C4
				&& weaponInfo->m_iWeaponType >= WEAPONTYPE_KNIFE
				&& weaponInfo->m_iWeaponType <= WEAPONTYPE_MACHINEGUN
				&& pLocal->CanShoot())
			{
				nShotCmd = cmd->command_number;
				g_Vars.globals.m_iShotTick = cmd->tick_count;
				lockedAngles = cmd->viewangles;
				LastShotTime = Interfaces::m_pGlobalVars->tickcount;

				if (weaponInfo->m_iWeaponType != WEAPONTYPE_KNIFE && weaponInfo->m_iWeaponType != WEAPONTYPE_GRENADE) {
					g_Vars.globals.m_flLastShotTime = Interfaces::m_pGlobalVars->realtime;
					//if( g_Vars.globals.bInRagebot ) {
					//	g_Vars.globals.m_flLastShotTimeInRage = g_Vars.globals.m_flLastShotTime;
					//}
				}

				g_Vars.globals.WasShootingInChokeCycle = !(*bSendPacket);
				g_Vars.globals.WasShooting = true;

				// double tap: spend the whole charge right behind this shot
				if (g_DoubleTap.traceUntilCommand >= cmd->command_number)
					DoubleTapLog("SECOND SHOT: cmd %d, %d commands after the charged shot, tickbase %d", cmd->command_number,
						cmd->command_number - g_DoubleTap.traceShotCommand, pLocal->m_nTickBase());
				g_DoubleTap.followUp = false; // one follow-up per charged shot
				// only with double tap on: a Fast nades charge kept with the key off is not a double tap or teleport
				if (g_DoubleTap.charged > 0 && doubleTap) {
					DoubleTapLog("SHOT with %d charged: cmd %d, tickbase %d (%.3f s), next primary attack %.3f s, choked %d, ragebot %d",
						g_DoubleTap.charged, cmd->command_number, pLocal->m_nTickBase(), TICKS_TO_TIME(pLocal->m_nTickBase()),
						weapon->m_flNextPrimaryAttack(), Interfaces::m_pClientState->m_nChokedCommands(),
						int(g_Vars.globals.m_bAimbotShot));
					// ideal tick: the charge goes right behind the shot, its extra commands walking us back toward the peek
					// spot. Holding it until auto peek had us running back left us 13 ticks in the open after the shot (logs)
					ReleaseCharge(pLocal, cmd->command_number,
						g_DoubleTap.teleport && weaponInfo->m_iWeaponType != WEAPONTYPE_KNIFE
						&& g_Vars.misc.autopeek && g_Vars.misc.autopeek_bind.enabled && !AutoPeekPos.IsZero());
					// a fast gun's second shot is due now; a teleporting gun, the knife or the Zeus has none to hurry
					g_DoubleTap.followUp = g_DoubleTap.weaponOk && !g_DoubleTap.teleport;
				}

				if (weaponInfo->m_iWeaponType != WEAPONTYPE_KNIFE)
					g_Vars.globals.WasShootingInPeek = true;

				//g_Vars.globals.m_ShotAngle = Interfaces::m_pInput->m_pCommands[ nShotCmd % 150 ].viewangles;

			}
			else {
				g_Vars.globals.WasShooting = false;
			}

			g_Vars.globals.iWeaponIndex = weapon->m_iItemDefinitionIndex();

			g_Vars.globals.m_flPreviousDuckAmount = pLocal->m_flDuckAmount();
			g_Vars.globals.m_iGroundTicks = (pLocal->m_fFlags() & FL_ONGROUND) ? g_Vars.globals.m_iGroundTicks + 1 : 0;
			if (pLocal->m_MoveType() != MOVETYPE_WALK)
				g_Vars.globals.m_iAirTicks = 0; // a ladder or noclip is no jump
			else if (!(pLocal->m_fFlags() & FL_ONGROUND)) {
				++g_Vars.globals.m_iAirTicks;
				g_Vars.globals.m_flFallSpeed = -pLocal->m_vecVelocity().z; // the last air tick's, the speed we land at
			}
			else if (g_Vars.globals.m_iAirTicks) {
				g_Vars.globals.m_iLandAirTicks = g_Vars.globals.m_iAirTicks;
				g_Vars.globals.m_flLandFallSpeed = g_Vars.globals.m_flFallSpeed;
				g_Vars.globals.m_iAirTicks = 0;
			}

			Engine::C_ShotInformation::Get()->CorrectSnapshots(*bSendPacket);

			bool bInAttack = cmd->buttons & IN_ATTACK;
			bool bCanShoot = TICKS_TO_TIME(pLocal->m_nTickBase()) >= weapon->m_flNextPrimaryAttack();

			if (!(TICKS_TO_TIME(pLocal->m_nTickBase()) >= pLocal->m_flNextAttack())) {
				bCanShoot = false;
			}

			if (weapon->m_iItemDefinitionIndex() == WEAPON_REVOLVER)
				bCanShoot = false;

			// a semi-auto gun only fires on a fresh press: attack held since the last command, with the gun ready, isn't
			// a shot, and choking it choked every command until the key was let go
			const bool freshPress = weaponInfo->m_bFullAuto || !(s_lastButtons & IN_ATTACK);
			s_lastButtons = cmd->buttons;
			if (bCanShoot && bInAttack && freshPress && weaponInfo->m_iWeaponType != WEAPONTYPE_GRENADE && weaponInfo->m_iWeaponType != WEAPONTYPE_C4) {
				if (!g_Vars.globals.Fakewalking && Interfaces::m_pClientState->m_nChokedCommands() < Engine::MaxChoke())
					*bSendPacket = false;
			}

			// retro-fire: an aimbot shot while choking, standing still, outside double tap (it times its own
			// commands). The history is written for every command, from its state before any shot
			const Vector retroEye = pLocal->GetEyePosition();
			const float retroCone = weapon->GetSpread() + weapon->GetInaccuracy();
			// not with Remove spread: its correction is for this command's random seed, and the moved shot has the older one
			const QAngle retroPunch = pLocal->m_aimPunchAngle();
			if (g_Vars.rage.retro_fire && !g_Vars.rage.remove_spread && g_Vars.globals.m_bAimbotShot && bInAttack && freshPress && weaponInfo->m_iWeaponType > WEAPONTYPE_KNIFE
				&& weaponInfo->m_iWeaponType <= WEAPONTYPE_MACHINEGUN && g_DoubleTap.charged == 0
				&& g_DoubleTap.shiftAmount == 0 && pLocal->m_vecVelocity().Length2D() < 0.1f) {
				const int earlier = RetroFire(cmd.Xor(), retroEye, retroCone, retroPunch, weaponInfo->m_flCycleTime);
				if (auto& shots = Engine::C_ShotInformation::Get()->m_Shapshots; earlier > 0 && !shots.empty() && shots.back().command == cmd->command_number)
					shots.back().retroMoved = true;
				if (earlier > 0 && g_Vars.misc.resolver_debug && g_Vars.misc.debug_aimbot && (g_Vars.misc.debug_output & 1))
					Interfaces::m_pCvar->ConsoleColorPrintf(Color(160, 200, 255), "[retro-fire] shot moved %d ticks earlier (cmd %d -> %d)\n",
						earlier, cmd->command_number, cmd->command_number - earlier);
			}
			s_retroFire[cmd->command_number % MULTIPLAYER_BACKUP] = { cmd->command_number, retroEye, bCanShoot, retroCone, pLocal->m_nTickBase(), retroPunch };

			// hide shots: every shot is choked, the aimbot's and a manual click, even fake-walking or with the revolver,
			// which the rule above lets through; the next command is sent (Movement) with the anti-aim's angle, the one
			// the server networks. Not a double tap shot: the send rule after this lets it go on purpose
			// (WasShooting, the shot check above: bCanShoot here reads the gun after prediction fired it, so it was never
			// true on a manual shot's own command)
			hidingShot = g_Vars.rage.hide_shots && (g_Vars.globals.m_bAimbotShot || (g_Vars.globals.WasShooting && freshPress));
			if (hidingShot || holdClickHere)
				*bSendPacket = false;

			// retrack peek (after FamilyHook's): after an auto peek shot, choke while auto peek walks us back. Not the command after
			// the shot, which carries it: holding that one too brought our shot to the server up to 14 commands late, and we are
			// never back in cover within one packet anyway (logs: hit before our shot arrived in 27% of the held ones, 10% of
			// the others). 14 choked + the send stays inside the server's 16.
			// Not with double tap: it times its own packets, and after its shift a choke moves us (JustReleased), for as long as
			// the server still has the charge's credit (a walk back over 16 commands overshot the spot)
			const bool retracking = g_Vars.misc.retrack_peek && g_Vars.misc.autopeek && g_Vars.misc.autopeek_bind.enabled
				&& g_Vars.globals.WasShootingInPeek && !AutoPeekPos.IsZero() && g_DoubleTap.charged == 0
				&& cmd->command_number != g_chokedShotCommand + 1
				&& g_DoubleTap.shiftAmount == 0 && !g_DoubleTap.JustReleased(cmd->command_number)
				&& g_DoubleTap.server.RoomToChoke(Engine::g_serverCommandLimit)
				&& Interfaces::m_pClientState->m_nChokedCommands() < Engine::MaxChoke();
			if (retracking)
				*bSendPacket = false;

			// a shot left choked: Movement sends the next command (g_chokedShotCommand)
			// (hide shots' test: bCanShoot is read after prediction fired the gun, so it missed every manual shot)
			const bool fired = g_Vars.globals.m_bAimbotShot || (g_Vars.globals.WasShooting && freshPress);
			g_chokedShotCommand = fired && !*bSendPacket ? cmd->command_number : 0;

			// a charged shot goes out now: choked commands ahead of it would eat into the shift
			if (g_DoubleTap.shiftAmount > 0)
				*bSendPacket = true;

			// every command right after a charged shot: is the gun ready again, does the second shot go
			if (g_DoubleTap.traceUntilCommand >= cmd->command_number && cmd->command_number > g_DoubleTap.traceShotCommand)
				DoubleTapLog("  +%d: cmd %d, tickbase %d (%.3f s), next attack %.3f s, can shoot %d, attack %d, send %d, charge %d",
					cmd->command_number - g_DoubleTap.traceShotCommand, cmd->command_number, pLocal->m_nTickBase(),
					TICKS_TO_TIME(pLocal->m_nTickBase()), weapon->m_flNextPrimaryAttack(), int(bCanShoot), int(bInAttack),
					int(*bSendPacket), g_DoubleTap.charged);

			ServerPose::OnCommand(pLocal, fired);
			UpdateInformation(cmd.Xor());

			g_Vars.globals.m_bOldShot = g_Vars.globals.m_bAimbotShot;

			//	g_TickbaseController.PostMovement( bSendPacket, cmd.Xor( ) );
		}
		prediction.End();

		// dropping a weapon (SendNetMsg held the "drop" back): our real view angles, sent, so the server throws it
		// where we look; after two such ticks the "drop" goes again, and one more tick follows it out
		// Waits, without counting the tick:
		// - standing, an LBY update close or just done: the server animates these packets, and with our real yaw on them
		//   it sets the LBY to the real. Until the update has happened and its timer runs again (it stays at or below 0
		//   until the server shows the flick: waiting only while above 0 dropped right on the flick's tick)
		// - a shot this command (the aimbot, a double tap, a click that fires): real angles would send the bullet at the
		//   crosshair. A shot, not attack held: a spray, an empty clip or the revolver's cocking held it every tick, and the
		//   drop timed out and was lost
		// - hide shots holding a click back: that command must stay choked, and the shot after it hidden
		const float untilLbyUpdate = g_Vars.globals.m_flNextLbyUpdate - TICKS_TO_TIME(pLocal->m_nTickBase());
		const bool standing = (pLocal->m_fFlags() & FL_ONGROUND) && pLocal->m_vecVelocity().Length2D() < 0.1f;
		// (half a second past it is a timer nobody runs, LBY breaker off: no wait, or the drop timed out and was lost)
		const bool lbyUpdateDue = g_Vars.globals.BombDropState == 1 && standing && untilLbyUpdate < 0.12f && untilLbyUpdate > -0.5f;
		const bool shooting = g_Vars.globals.WasShooting || g_Vars.globals.m_bAimbotShot || g_DoubleTap.shiftAmount > 0
			|| holdClickHere;
		if (g_Vars.globals.BombDropState != 0 && !lbyUpdateDue && !shooting) {
			QAngle real;
			Interfaces::m_pEngine->GetViewAngles(real);
			const QAngle movementFrame = cmd->viewangles;
			cmd->viewangles = real;
			RotateMovement(cmd, movementFrame, cmd->viewangles);
			*bSendPacket = true;
			int& state = g_Vars.globals.BombDropState;
			const int ticks = ++g_Vars.globals.BombDropTicks;
			if (state == 1 && ticks >= 2) {
				// still the same weapon in hand: switched away in between, the "drop" would throw the new one
				if (weapon->EntIndex() == g_Vars.globals.BombDropWeapon) {
					state = 2;
					g_Vars.globals.BombDropTicks = 0;
					if (g_Vars.misc.resolver_debug)
						ILogSystem::Get()->Log(XorStr(".resolver"), "[drop] real angles sent (yaw %.0f pitch %.0f), sending the drop", real.y, real.x);
					Interfaces::m_pEngine->ServerCmd(XorStr("drop"), true); // straight to the server, as the key's own does
				}
				else
					state = 0;
			}
			else if ((state == 2 && ticks > 64) || (state == 3 && ticks >= 1))
				state = 0; // went out (or never came back: don't hold our angles)
		}

		nade::Sent(cmd.Xor()); // before the keys are rewritten: a recorded run-up goes through here again when it is played

		// The direction keys the server sees. Movement itself runs on forwardmove/sidemove; the keys only feed the server's
		// leg animation (server.dll 1.36.2.9, strafe check at 0x10435190: at 73% of walk top speed or more, a held key that
		// points against the velocity sets m_bStrafing, which swaps the run cycle for the strafe-change pose).
		// Off: no keys, so that never triggers. Slide walk: the keys opposite to where we move, so it always does and the
		// legs slide. The toggle used to leave the real keys in instead (its inverting code was commented out): no slide
		if (pLocal->m_MoveType() != MOVETYPE_LADDER && pLocal->m_MoveType() != MOVETYPE_NOCLIP && pLocal->m_MoveType() != MOVETYPE_FLY) {
			cmd->buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVERIGHT | IN_MOVELEFT);
			cmd->buttons |= ServerPose::DirectionKeys(pLocal, *cmd.Xor());
		}

		if (g_Vars.antiaim.enabled && g_Vars.antiaim.manual && g_Vars.antiaim.mouse_override.enabled) {
			pLocal->pl().v_angle = globals->PreviousViewangles;
		}

		const int carried = Interfaces::m_pClientState->m_nChokedCommands() + 1;
		g_DoubleTap.server.Tick(*bSendPacket ? carried : 0, Engine::g_serverCommandLimit);

		if (*bSendPacket) {
			g_Vars.globals.WasShootingInChokeCycle = false;
			const float now = Interfaces::m_pGlobalVars->realtime;
			g_sentPackets[g_sentPacketNext++ % 64] = { cmd->command_number, now, carried, now - g_lastSendTime, g_DoubleTap.server,
				pLocal->m_vecOrigin(), pLocal->m_vecVelocity(), ServerPose::Current(), pLocal->m_nTickBase() };
			g_lastSendTime = now;
			g_DoubleTap.server.repeats = 0;
			g_DoubleTap.server.forward = cmd->forwardmove;
			g_DoubleTap.server.side = cmd->sidemove;

			g_Vars.globals.LastChokedCommands = Interfaces::m_pClientState->m_nChokedCommands();

			if (g_Vars.globals.FixCycle) {
				g_Vars.globals.FixCycle = false;
				g_Vars.globals.UnknownCycleFix = true;
			}

			OutgoingTickcount = Interfaces::m_pGlobalVars->tickcount;

			// tick limit probe (CommandLimit.hpp): one packet at a time, a big one, and not near double tap's charge or
			// shift, which move our tickbase on purpose
			const int sentCommands = Interfaces::m_pClientState->m_nChokedCommands() + 1;
			if (!Engine::g_commandProbe.pending && sentCommands >= 10 && g_DoubleTap.charged == 0 && g_DoubleTap.shiftAmount == 0
				&& cmd->command_number - g_DoubleTap.lastChargeCommand > 64)
				Engine::g_commandProbe = { cmd->command_number, pLocal->m_nTickBase(), sentCommands, true };

			// TODO: make this lag compensated
			g_Vars.globals.m_iNetworkedTick = pLocal->m_nTickBase();
			g_Vars.globals.m_vecNetworkedOrigin = pLocal->m_vecOrigin();
		}

		if (!*bSendPacket || !*bFinalTick) {
			g_Vars.globals.RegularAngles = cmd->viewangles;
		}

		if (*bSendPacket) {
			Vector cur = pLocal->m_vecOrigin();
			Vector prev = m_net_pos.empty() ? cur : m_net_pos.front().m_pos;

			g_Vars.globals.bBrokeLC = (cur - prev).LengthSquared() > 4096.f;
			g_Vars.globals.delta = std::clamp((cur - prev).LengthSquared(), 0.f, 4096.f);

			// only the last sent position is ever read; the list grew by one per packet for the whole session
			m_net_pos.emplace_front(Interfaces::m_pGlobalVars->curtime, cur);
			if (m_net_pos.size() > 1)
				m_net_pos.pop_back();
		}

		g_Vars.globals.bFinalPacket = *bSendPacket;

		// hide shots, checked: the shot command choked, and the command that carries it out sent with the anti-aim's
		// angle (the one the server networks). A shot that went out on its own tick showed its aim, and says why
		{
			static int hiddenCommand = 0;
			static QAngle hiddenAngles;
			if (hidingShot) {
				if (*bSendPacket) {
					HideShotsLog("SHOWN: shot cmd %d went out on its own tick, aim yaw %.0f (%s)", cmd->command_number, cmd->viewangles.y,
						g_DoubleTap.shiftAmount > 0 ? "double tap shot" : "the send was forced");
					hiddenCommand = 0;
				}
				else {
					hiddenCommand = cmd->command_number;
					hiddenAngles = cmd->viewangles;
				}
			}
			else if (hiddenCommand && *bSendPacket) {
				HideShotsLog("OK: shot cmd %d choked, cmd %d sent with yaw %.0f pitch %.0f (aimed yaw %.0f pitch %.0f, %.0f apart)",
					hiddenCommand, cmd->command_number, cmd->viewangles.y, cmd->viewangles.x, hiddenAngles.y, hiddenAngles.x,
					std::abs(Math::AngleNormalize(cmd->viewangles.y - hiddenAngles.y)));
				hiddenCommand = 0;
			}
		}

		if (g_Vars.misc.anti_untrusted) {
			cmd->viewangles.Normalize();
			cmd->viewangles.Clamp();
		}

		// the pitch the server animates our head with: the packet's first command's, the one UpdateInformation animated
		if (Interfaces::m_pClientState->m_nChokedCommands() == 0)
			g_Vars.globals.m_flLastCmdPitch = cmd->viewangles.x;

		g_Vars.globals.m_bInCreateMove = false;

		return false;
	}

	bool __stdcall CreateMove(float ft, CUserCmd* _cmd) {
		g_Vars.globals.szLastHookCalled = XorStr("2");
		if (!_cmd || !_cmd->command_number)
			return oCreateMove(ft, _cmd);

		if (g_Vars.cl_csm_shadows->GetInt() != 0)
			g_Vars.cl_csm_shadows->SetValue(0);

		if (g_Vars.engine_no_focus_sleep->GetInt() != 0)
			g_Vars.engine_no_focus_sleep->SetValue(0);

		PreserveKillfeed();

		Encrypted_t<uintptr_t> pAddrOfRetAddr((uintptr_t*)_AddressOfReturnAddress());
		bool* bFinalTick = reinterpret_cast<bool*>(uintptr_t(pAddrOfRetAddr.Xor()) + 0x15);
		bool* bSendPacket = reinterpret_cast<bool*>(uintptr_t(pAddrOfRetAddr.Xor()) + 0x14);

		if (!(*bSendPacket))
			*bSendPacket = true;

		if (!*bFinalTick)
			*bSendPacket = false;

		int iLagLimit = 16;
		g_Vars.fakelag.iLagLimit = std::clamp(iLagLimit, 0, 16);

		auto result = CreateMoveHandler(ft, _cmd, bSendPacket, bFinalTick);

		Engine::Prediction::Instance()->KeepCommunication(bSendPacket, _cmd->command_number);

		auto pLocal = C_CSPlayer::GetLocalPlayer();
		if (!g_Vars.globals.HackIsReady || !pLocal || !Interfaces::m_pEngine->IsInGame()) {
			Engine::Prediction::Instance().Invalidate();
			return oCreateMove(ft, _cmd);
		}

		return result;
	}

	bool __cdecl ReportHit(Hit_t* hit) {
		if ((g_Vars.esp.visualize_hitmarker_world || g_Vars.esp.visualize_damage) && hit) {
			Hitmarkers::AddWorldHitmarker(hit->x, hit->y, hit->z);
		}

		return oReportHit(hit);
	}

	bool __cdecl IsUsingStaticPropDebugMode()
	{
		if (Interfaces::m_pEngine.IsValid() && !Interfaces::m_pEngine->IsInGame())
			return oIsUsingStaticPropDebugMode();

		return g_Vars.esp.night_mode;
	}

	void __fastcall RunSimulation(void* this_, void*, int iCommandNumber, CUserCmd* pCmd, size_t local) {
		g_TickbaseController.OnRunSimulation(this_, iCommandNumber, pCmd, local);
	}

	void __fastcall PredictionUpdate(void* prediction, void*, int startframe, bool validframe, int incoming_acknowledged, int outgoing_command) {
		g_TickbaseController.OnPredictionUpdate(prediction, nullptr, startframe, validframe, incoming_acknowledged, outgoing_command);
	}
}
