#include "ShownPose.hpp"
#include "ShownModel.hpp"
#include "LooksMath.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../SDK/CVariables.hpp"
#include <cstring>
#include <vector>

namespace {
	// client.dll 1.36.2.9
	constexpr int POSE_STRAFE_YAW = 0, POSE_JUMP_FALL = 6, POSE_BODY_PITCH = 12, POSE_COUNT = 24;
	constexpr int ATTACHMENTS = 0x2920, ATTACHMENT_SIZE = 0x50; // read by PutAttachment, 0x1019abf0
	// the two leg snapshots a weapon change blends from: both bone functions update them (0x10373e80, 0x10375060)
	constexpr int SNAPSHOTS = 0x39F0, SNAPSHOTS_SIZE = 2 * 0x3450;
	constexpr int STATE_SNAPSHOT_WEAPON = 0x5C; // the anim state's weapon they were last taken for (0x103b4600)

	// puts a piece of memory back as it was at the end of the scope
	class Kept {
	public:
		Kept(void* at, size_t size) : m_at(at), m_saved(static_cast<uint8_t*>(at), static_cast<uint8_t*>(at) + size) {}
		~Kept() { std::memcpy(m_at, m_saved.data(), m_saved.size()); }
		Kept(const Kept&) = delete;
		Kept& operator=(const Kept&) = delete;

	private:
		void* m_at;
		std::vector<uint8_t> m_saved;
	};

	// the pose to show, and whose it is
	alignas(16) Vector s_positions[MAXSTUDIOBONES];
	alignas(16) Quaternion s_rotations[MAXSTUDIOBONES];
	bool s_built = false;
	C_CSPlayer* s_player = nullptr;
	float s_spawnTime = 0.f;
	const studiohdr_t* s_model = nullptr;
	int s_boneCount = 0;

	// the real ones, while the shown ones stand in
	bool s_shown = false;
	matrix3x4_t s_realBones[MAXSTUDIOBONES];
	const matrix3x4_t* s_cache = nullptr;
	std::vector<uint8_t> s_realAttachments; // empty: the real ones are in place
	C_CSPlayer* s_attachmentsOf = nullptr;

	uint8_t* At(void* object, int offset) { return static_cast<uint8_t*>(object) + offset; }

	CUtlVector<uint8_t[ATTACHMENT_SIZE]>& Attachments(C_CSPlayer* player) {
		return *reinterpret_cast<CUtlVector<uint8_t[ATTACHMENT_SIZE]>*>(At(player, ATTACHMENTS));
	}

	LooksMath::Options Wanted() {
		const auto& esp = g_Vars.esp;
		return { esp.look_leg_slide, esp.look_static_slow_walk, esp.look_static_air, esp.look_lean_air, esp.look_flat_landing };
	}

	bool CanPose(C_CSPlayer* local) {
		if (!s_built || !Wanted().Any())
			return false;
		CStudioHdr* hdr = local->m_pStudioHdr();
		auto& cache = local->m_CachedBoneData();
		return local == s_player && local->m_flSpawnTime() == s_spawnTime && hdr && hdr->_m_pStudioHdr == s_model
			&& cache.Count() == s_boneCount && local->m_BoneAccessor().m_pBones == cache.Base();
	}

	void Pose(C_CSPlayer* local, const matrix3x4_t& world) {
		CStudioHdr* hdr = local->m_pStudioHdr();
		auto& accessor = local->m_BoneAccessor();
		s_cache = local->m_CachedBoneData().Base();
		std::memcpy(s_realBones, s_cache, s_boneCount * sizeof(matrix3x4_t));
		s_shown = true;

		const Kept keptSnapshots(At(local, SNAPSHOTS), SNAPSHOTS_SIZE);
		const Kept keptAccessor(&accessor, sizeof(accessor));
		uint8_t computed[0x100] = {};
		local->BuildTransformations(hdr, s_positions, s_rotations, world, BONE_USED_BY_ANYTHING, computed);
		// the weapon and gloves merge onto the bones by themselves, the attachment points are kept apart
		reinterpret_cast<void(__thiscall*)(C_CSPlayer*, CStudioHdr*)>(Engine::Displacement.Function.m_AttachmentHelper)(local, hdr);
	}
}

void ShownPose::Build(C_CSPlayer* local) {
	s_built = false;
	const LooksMath::Options options = Wanted();
	if (!options.Any())
		return;

	CStudioHdr* hdr = local->m_pStudioHdr();
	auto& layers = local->m_AnimOverlay();
	const int boneCount = local->m_CachedBoneData().Count();
	if (!hdr || !hdr->_m_pStudioHdr || layers.Count() < ANIMATION_LAYER_COUNT || boneCount <= 0 || boneCount > MAXSTUDIOBONES)
		return;

	auto& run = layers.Element(ANIMATION_LAYER_MOVEMENT_MOVE);
	auto& slide = layers.Element(ANIMATION_LAYER_MOVEMENT_STRAFECHANGE);
	auto& lean = layers.Element(ANIMATION_LAYER_LEAN);

	static LooksMath::LandingTimer landing;
	LooksMath::State state;
	state.onGround = (local->m_fFlags() & FL_ONGROUND) != 0;
	state.inAir = !state.onGround && local->m_MoveType() == MOVETYPE_WALK;
	state.slowWalk = g_Vars.globals.Fakewalking;
	state.justLanded = landing.Step(local->m_flSpawnTime(), g_Vars.globals.m_iGroundTicks, TIME_TO_TICKS(1.f));
	state.runWeight = run.m_flWeight;
	state.duck = local->m_PlayerAnimState()->m_fDuckAmount;
	const LooksMath::Look look = LooksMath::Choose(options, state);
	if (!look.Changes())
		return;

	float* poses = local->m_flPoseParameter();
	const Kept keptPoses(poses, POSE_COUNT * sizeof(float));
	const Kept keptLayers(&layers.Element(0), layers.Count() * sizeof(C_AnimationLayer));
	const Kept keptSnapshots(At(local, SNAPSHOTS), SNAPSHOTS_SIZE);
	const Kept keptSnapshotWeapon(At(local->m_PlayerAnimState(), STATE_SNAPSHOT_WEAPON), sizeof(void*));
	const Kept keptFlags(&local->m_iEFlags(), sizeof(int));

	const auto set = [](float& value, float wanted) {
		if (wanted != LooksMath::KEEP)
			value = wanted;
	};
	set(poses[POSE_STRAFE_YAW], look.slideYaw);
	set(poses[POSE_JUMP_FALL], look.jumpFall);
	set(poses[POSE_BODY_PITCH], look.bodyPitch);
	set(run.m_flWeight, look.runWeight);
	set(slide.m_flWeight, look.slideWeight);
	set(lean.m_flWeight, look.leanWeight);
	if (look.slideYaw != LooksMath::KEEP) {
		// without Slide walk the game never puts the slide on its layer
		slide.m_nSequence = local->LookupSequence(XorStr("strafe"));
		slide.m_flCycle = 0.f;
	}

	// only the pose: the matrices are built per frame, where we are drawn (Show). The bones the real build used
	local->m_iEFlags() |= EFL_SETTING_UP_BONES;
	local->StandardBlendingRules(hdr, s_positions, s_rotations, Interfaces::m_pGlobalVars->curtime,
		BONE_USED_BY_ANYTHING | 0x80000 | local->m_iPrevBoneMask());

	s_player = local;
	s_spawnTime = local->m_flSpawnTime();
	s_model = hdr->_m_pStudioHdr;
	s_boneCount = boneCount;
	s_built = true;
}

void ShownPose::Show(C_CSPlayer* local, const matrix3x4_t& world) {
	if (g_Vars.globals.hackUnload || local->IsDead())
		return;
	const bool posed = CanPose(local), otherModel = ShownModel::Shown();
	if (!posed && !otherModel)
		return;

	auto& attachments = Attachments(local);
	uint8_t* const slots = reinterpret_cast<uint8_t*>(attachments.Base());
	s_realAttachments.assign(slots, slots + attachments.Count() * ATTACHMENT_SIZE);
	s_attachmentsOf = local;

	if (posed)
		Pose(local, world);
	if (otherModel) {
		ShownModel::PlaceAttachments(local, slots, attachments.Count(), ATTACHMENT_SIZE);
		constexpr int ANIMATION_CHANGED = 8;
		local->InvalidatePhysicsRecursive(ANIMATION_CHANGED); // what hangs there works out its place again
	}
}

void ShownPose::Hide() {
	C_CSPlayer* const local = C_CSPlayer::GetLocalPlayer();
	if (s_shown && local == s_player) {
		auto& cache = s_player->m_CachedBoneData();
		if (cache.Base() == s_cache && cache.Count() == s_boneCount) // else the game made new bones meanwhile, real ones
			std::memcpy(cache.Base(), s_realBones, s_boneCount * sizeof(matrix3x4_t));
	}
	s_shown = false;

	if (!s_realAttachments.empty() && local == s_attachmentsOf) {
		auto& attachments = Attachments(local);
		if (attachments.Count() * ATTACHMENT_SIZE == int(s_realAttachments.size()))
			std::memcpy(attachments.Base(), s_realAttachments.data(), s_realAttachments.size());
	}
	s_realAttachments.clear();
}

const matrix3x4_t* ShownPose::RealBones(const void* entity) {
	return s_shown && entity == s_player ? s_realBones : nullptr;
}
