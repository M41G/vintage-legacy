#include "ServerPose.hpp"
#include "EyePullMath.hpp"
#include "../../source.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/PlayerAnimState.hpp"
#include "../../Utils/Kept.hpp"
#include "../../Utils/LogSystem.hpp"
#include "../../Utils/Math.h"
#include "../Game/Prediction.hpp"
#include "../Game/SetupBones.hpp"
#include "../Rage/TickbaseShift.hpp"
#include "../Visuals/EventLogger.hpp"

using ServerPoseMath::Legs;

namespace {
	constexpr int JUMP = ANIMATION_LAYER_MOVEMENT_JUMP_OR_FALL, LAND = ANIMATION_LAYER_MOVEMENT_LAND_OR_CLIMB,
		RUN = ANIMATION_LAYER_MOVEMENT_MOVE, STRAFE = ANIMATION_LAYER_MOVEMENT_STRAFECHANGE, LEAN = ANIMATION_LAYER_LEAN;
	constexpr int LEG_LAYERS[] = { JUMP, LAND, RUN, STRAFE, LEAN };
	constexpr int POSE_BODY_PITCH = 12, POSE_COUNT = 24;

	// the part of a C_AnimationLayer that plays; its studio header and owner are never copied
	struct Layer {
		uint32_t sequence;
		float previousCycle, weight, weightRate, rate, cycle;
	};
	constexpr int LAYER_FIELDS = sizeof(Layer) / sizeof(uint32_t);
	static_assert(offsetof(C_AnimationLayer, m_flWeight) - offsetof(C_AnimationLayer, m_nSequence) == offsetof(Layer, weight)
		&& offsetof(C_AnimationLayer, m_flPlaybackRate) - offsetof(C_AnimationLayer, m_nSequence) == offsetof(Layer, rate)
		&& offsetof(C_AnimationLayer, m_flCycle) - offsetof(C_AnimationLayer, m_nSequence) == offsetof(Layer, cycle));
	static_assert(sizeof(CCSGOPlayerAnimState) == 0x344); // what client.dll allocates for it

	Layer& Playing(C_AnimationLayer& layer) { return *reinterpret_cast<Layer*>(&layer.m_nSequence); }

	struct Run {
		alignas(CCSGOPlayerAnimState) uint8_t state[sizeof(CCSGOPlayerAnimState)] = {};
		float poses[POSE_COUNT] = {};
		Layer layers[ANIMATION_LAYER_COUNT] = {}; // the leg layers only
		float spawnTime = -1.f; // the life it belongs to
		int landCommand = 0;    // where it last landed
		float airTime = 0.f;    // seconds in the air before that
		int keys = 0;           // the direction keys sent with the last command it animated
		bool crouched = false, moving = false; // the server's tests for which landing, as of its last jump or shot (0x10438e10)
	};
	Run s_run;
	const CUserCmd* s_command = nullptr; // set while Update runs
	int s_agreed = 0, s_agreedCommand = 0; // landing answers in a row that matched, and the last one's command

	// what the server last sent of the leg layers. Snapshots carry only what changed, and we write over the layers
	Layer s_received[ANIMATION_LAYER_COUNT] = {};
	Layer s_ours[ANIMATION_LAYER_COUNT] = {}; // the layers as they stood when the snapshot came in
	C_CSPlayer* s_receivedBy = nullptr;

	const CCSGOPlayerAnimState& State() { return *reinterpret_cast<const CCSGOPlayerAnimState*>(s_run.state); }

	bool SameLife(C_CSPlayer* local) { return State().m_Player == local && s_run.spawnTime == local->m_flSpawnTime(); }

	bool HasLegs(C_CSPlayer* local) { return local && local->m_AnimOverlay().Count() >= ANIMATION_LAYER_COUNT; }

	Legs LegsOf(const Layer (&layers)[ANIMATION_LAYER_COUNT]) {
		return { layers[LAND].rate, layers[LAND].cycle, layers[LAND].weight, layers[RUN].weight, layers[STRAFE].weight };
	}

	void LogMismatch(const SentPacket& packet, const Legs& server) {
		static float s_loggedAt = 0.f;
		const float now = Interfaces::m_pGlobalVars->realtime;
		if (!g_Vars.misc.resolver_debug || !g_Vars.misc.debug_shots || std::fabs(now - s_loggedAt) < 1.f)
			return;
		s_loggedAt = now;
		const Legs& ours = packet.legs;
		C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
		char line[512];
		snprintf(line, sizeof(line), "[legs] cmd %d: ours land rate %.3f cycle %.2f weight %.2f run %.2f strafe %.2f"
			" | server land rate %.3f cycle %.2f weight %.2f run %.2f strafe %.2f | %d agreed before"
			" | packet %d cmds, our clock %+d ticks off, walk share %.2f, duck %.2f, keys %s%s%s%s, landed on cmd %d after %.2f s", packet.command,
			ours.landRate, ours.landCycle, ours.landWeight, ours.runWeight, ours.strafeWeight,
			server.landRate, server.landCycle, server.landWeight, server.runWeight, server.strafeWeight, s_agreed,
			packet.commands, local ? packet.tickbase + 1 - local->m_nTickBase() : 0, ours.share, ours.duck, ours.keys & IN_FORWARD ? "W" : "",
			ours.keys & IN_MOVELEFT ? "A" : "", ours.keys & IN_BACK ? "S" : "", ours.keys & IN_MOVERIGHT ? "D" : "", ours.landCommand, ours.airTime);
		PrintDebugLine(line, Color(160, 200, 255));
		ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
	}
}

void ServerPose::OnCommand(C_CSPlayer* local, bool fired) {
	const bool jumped = (Engine::Prediction::Instance().GetFlags() & FL_ONGROUND) && !(local->m_fFlags() & FL_ONGROUND)
		&& local->m_vecVelocity().z > 0.f;
	// shortcut: reloading and drawing a weapon renew these tests too, left out: the server's answer corrects a wrong
	// landing. Walking off an edge plays the fall, not the jump: at most 1.4 units on the first tick down
	if (jumped || fired) {
		s_run.crouched = State().m_fDuckAmount > .55f;
		s_run.moving = State().m_flDuckingSpeed > .25f;
	}
	if (jumped && HasLegs(local)) {
		C_AnimationLayer jump = local->m_AnimOverlay().Element(JUMP);
		local->TryInitiateAnimation(&jump, local->LookupSequence(s_run.crouched ? "jump_crouch" : "jump"));
		s_run.layers[JUMP] = Playing(jump);
	}
}

void ServerPose::Update(C_CSPlayer* local, const CUserCmd& cmd) {
	CCSGOPlayerAnimState* state = local->m_PlayerAnimState();
	if (!state || !HasLegs(local))
		return;

	auto& layers = local->m_AnimOverlay();
	float* poses = local->m_flPoseParameter();
	const Kept keptState(state, sizeof(*state));
	const Kept keptLayers(&layers.Element(0), ANIMATION_LAYER_COUNT * sizeof(C_AnimationLayer));
	const Kept keptPoses(poses, sizeof(s_run.poses));
	const Kept keptStrafing(&local->m_bStrafing(), sizeof(bool));
	const Kept keptMoveState(&local->m_iMoveState(), sizeof(int));
	const Kept keptFlags(&local->m_iEFlags(), sizeof(int));

	if (SameLife(local)) {
		std::memcpy(state, s_run.state, sizeof(s_run.state));
		for (int i : LEG_LAYERS)
			Playing(layers.Element(i)) = s_run.layers[i];
	}
	else { // a new life starts from the client's own
		s_run.spawnTime = local->m_flSpawnTime();
		s_run.landCommand = 0;
		s_run.crouched = s_run.moving = false;
		if (cmd.command_number < s_agreedCommand) // another server: the last one's answers say nothing about it
			s_agreed = s_agreedCommand = 0;
	}
	if (state->m_nLastFrame == Interfaces::m_pGlobalVars->framecount) // the game animates once a frame, two commands can share one
		--state->m_nLastFrame;

	s_command = &cmd;
	local->UpdateClientSideAnimationEx();
	s_command = nullptr;

	std::memcpy(s_run.state, state, sizeof(s_run.state));
	std::memcpy(s_run.poses, poses, sizeof(s_run.poses));
	for (int i : LEG_LAYERS)
		s_run.layers[i] = Playing(layers.Element(i));
}

void ServerPose::OnSetUpMovement(CCSGOPlayerAnimState* state) {
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!s_command || state->m_Player != local)
		return; // another player's, or the pose we draw

	const int keys = s_run.keys = DirectionKeys(local, *s_command);
	Vector forward, right, up;
	Math::AngleVectors(QAngle(0.f, state->m_flAbsRotation, 0.f), forward, right, up);
	const Vector& moving = state->m_vecNormalizedMovingVelocity;
	local->m_bStrafing() = ServerPoseMath::Strafes(state->m_flDuckingSpeed, moving.Dot(right), moving.Dot(forward),
		keys & IN_MOVERIGHT, keys & IN_MOVELEFT, keys & IN_FORWARD, keys & IN_BACK);
	// a change of it speeds up the run cycle's fade (0x103aa565 sets it from the keys sent, not from our movement)
	local->m_iMoveState() = !keys ? 0 : s_command->buttons & IN_SPEED ? 1 : 2;

	// touchdown: the state still holds the update before (0x10435d39)
	if ((local->m_fFlags() & FL_ONGROUND) && !state->m_bOnGround && !state->m_bLand) {
		local->TryInitiateAnimation(&local->m_AnimOverlay().Element(LAND),
			local->LookupSequence(ServerPoseMath::LandName(state->m_flAirTime, s_run.crouched, s_run.moving)));
		s_run.landCommand = s_command->command_number;
		s_run.airTime = state->m_flAirTime;
	}
}

void ServerPose::OnSnapshotStart() {
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!HasLegs(local)) {
		s_receivedBy = nullptr;
		return;
	}
	for (int i : LEG_LAYERS) {
		Layer& layer = Playing(local->m_AnimOverlay().Element(i));
		s_ours[i] = layer;
		if (local == s_receivedBy)
			layer = s_received[i];
		else
			s_received[i] = layer;
	}
	s_receivedBy = local;
}

void ServerPose::OnSnapshotRead() {
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!HasLegs(local))
		return;
	const bool samePlayer = local == s_receivedBy;
	for (int i : LEG_LAYERS) {
		auto* now = reinterpret_cast<uint32_t*>(&Playing(local->m_AnimOverlay().Element(i)));
		auto* received = reinterpret_cast<uint32_t*>(&s_received[i]);
		const auto* ours = reinterpret_cast<const uint32_t*>(&s_ours[i]);
		for (int field = 0; field < LAYER_FIELDS; ++field) {
			const bool carried = !samePlayer || now[field] != received[field];
			received[field] = now[field];
			if (!carried) // left as the pose we draw had it
				now[field] = ours[field];
		}
	}
	s_receivedBy = local;
}

void ServerPose::OnAnswer(const SentPacket& packet) {
	const Legs server = LegsOf(s_received);
	if (packet.legs.landWeight >= ServerPoseMath::LANDING_WEIGHT || server.landWeight >= ServerPoseMath::LANDING_WEIGHT) {
		const bool agree = ServerPoseMath::Agree(packet.legs, server);
		if (!agree)
			LogMismatch(packet, server);
		s_agreed = agree ? s_agreed + 1 : 0;
		s_agreedCommand = packet.command;
	}

	// it has run the landing: its choice of animation wins, our time in it stays
	const Layer& sent = s_received[LAND];
	Layer& own = s_run.layers[LAND];
	if (s_run.landCommand && packet.command >= s_run.landCommand && sent.sequence != own.sequence && sent.rate > 0.f) {
		if (own.rate > 0.f)
			own.cycle *= sent.rate / own.rate;
		own.sequence = sent.sequence;
		own.rate = sent.rate;
	}
}

Legs ServerPose::Current() {
	Legs legs = LegsOf(s_run.layers);
	legs.share = State().m_flDuckingSpeed;
	legs.duck = State().m_fDuckAmount;
	legs.keys = s_run.keys;
	legs.landCommand = s_run.landCommand;
	legs.airTime = s_run.airTime;
	return legs;
}

int ServerPose::Agreed() { return s_agreed; }

bool ServerPose::Trusted() {
	constexpr int ENOUGH = 4; // a light landing answers 3 to 4 packets with fake lag at 14: from about the second landing on
	// a double tap charge or shift leaves our clock up to 12 ticks ahead of the server's until it answers, and the pose with
	// it (logs 2026-12-23, half of the breaks). A landing needs a match since; un-ducking or crouched the answer to
	// it will do, and an un-duck's length after, as one begun before it was run too far
	constexpr int UNDUCK_TICKS = 11;
	const int moved = (std::max)(g_DoubleTap.lastChargeCommand, g_DoubleTap.shotCommand);
	return s_agreed >= ENOUGH
		&& (State().m_bLand ? s_agreedCommand : Interfaces::m_pClientState->m_nLastCommandAck() - UNDUCK_TICKS) > moved;
}

float ServerPose::EyeHeight(C_CSPlayer* local, int headBone, float unpulled) {
	const CCSGOPlayerAnimState& own = State();
	if (headBone < 0 || !HasLegs(local) || !SameLife(local) || (!own.m_bLand && own.m_fDuckAmount == 0.f))
		return unpulled;

	auto& layers = local->m_AnimOverlay();
	float* poses = local->m_flPoseParameter();
	const Kept keptLayers(&layers.Element(0), ANIMATION_LAYER_COUNT * sizeof(C_AnimationLayer));
	const Kept keptPoses(poses, sizeof(s_run.poses));
	for (int i : LEG_LAYERS)
		Playing(layers.Element(i)) = s_run.layers[i];
	std::memcpy(poses, s_run.poses, sizeof(s_run.poses));
	// FinishMove (0x102f7890) poses each command with its own pitch before the gun fires: the shot's, not the anti-aim's
	// shortcut: a level shot; 0.05 units per degree, so 20 degrees up or down is a unit. Pass the aim's pitch if that shows
	poses[POSE_BODY_PITCH] = .5f;

	local->SetAbsAngles(QAngle(0.f, own.m_flAbsRotation, 0.f));
	local->InvalidateBoneCache();
	g_BoneSetup.BuildBones(local, BONE_USED_BY_ANYTHING, BoneSetupFlags::None);
	const float head = local->GetBonePos(headBone).z + 1.7f - local->m_vecOrigin().z;
	return PulledEyeHeight(unpulled, head);
}

int ServerPose::DirectionKeys(C_CSPlayer* local, const CUserCmd& cmd) {
	if (!g_Vars.misc.slide_walk || !(local->m_fFlags() & FL_ONGROUND))
		return 0;
	int keys = 0;
	if (cmd.forwardmove != 0.f)
		keys |= cmd.forwardmove > 0.f ? IN_BACK : IN_FORWARD;
	if (cmd.sidemove != 0.f)
		keys |= cmd.sidemove > 0.f ? IN_MOVELEFT : IN_MOVERIGHT;
	return keys;
}
