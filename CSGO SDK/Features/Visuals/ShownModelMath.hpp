#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// The agent changer's arithmetic (ShownModel.cpp), on the bytes of two studio models (.mdl version 49, the same in memory
// as on disk), apart from the game so it can be tested alone.
//
// Every player model the game ships has the same 80 bones the animations and merges use, in one bind pose, but at other
// places in its list, and up to 17 more of its own (pouches, finger tips). So a pose carries over bone by bone, by name
namespace ShownModelMath {
	constexpr int MAX_BONES = 128;
	constexpr int NONE = -1;

	// the picks: a place in MODELS (0 the server's own model), in the order of the menu's AGENT_OPTIONS
	constexpr const char* MODELS[] = { "",
		"ctm_fbi", "ctm_fbi_varianta", "ctm_fbi_variantb", "ctm_fbi_variantc", "ctm_fbi_variantd",
		"ctm_gign", "ctm_gign_varianta", "ctm_gign_variantb", "ctm_gign_variantc", "ctm_gign_variantd",
		"ctm_gsg9", "ctm_gsg9_varianta", "ctm_gsg9_variantb", "ctm_gsg9_variantc", "ctm_gsg9_variantd",
		"ctm_idf", "ctm_idf_variantb", "ctm_idf_variantc", "ctm_idf_variantd", "ctm_idf_variante", "ctm_idf_variantf",
		"ctm_sas", "ctm_sas_varianta", "ctm_sas_variantb", "ctm_sas_variantc", "ctm_sas_variantd", "ctm_sas_variante",
		"ctm_st6", "ctm_st6_varianta", "ctm_st6_variantb", "ctm_st6_variantc", "ctm_st6_variantd",
		"ctm_swat", "ctm_swat_varianta", "ctm_swat_variantb", "ctm_swat_variantc", "ctm_swat_variantd",
		"ctm_heavy",
		"tm_anarchist", "tm_anarchist_varianta", "tm_anarchist_variantb", "tm_anarchist_variantc", "tm_anarchist_variantd",
		"tm_balkan_varianta", "tm_balkan_variantb", "tm_balkan_variantc", "tm_balkan_variantd", "tm_balkan_variante",
		"tm_leet_varianta", "tm_leet_variantb", "tm_leet_variantc", "tm_leet_variantd", "tm_leet_variante",
		"tm_phoenix", "tm_phoenix_varianta", "tm_phoenix_variantb", "tm_phoenix_variantc", "tm_phoenix_variantd", "tm_phoenix_heavy",
		"tm_pirate", "tm_pirate_varianta", "tm_pirate_variantb", "tm_pirate_variantc", "tm_pirate_variantd",
		"tm_professional", "tm_professional_var1", "tm_professional_var2", "tm_professional_var3", "tm_professional_var4",
		"tm_separatist", "tm_separatist_varianta", "tm_separatist_variantb", "tm_separatist_variantc", "tm_separatist_variantd",
	};
	constexpr int MODEL_COUNT = int(sizeof(MODELS) / sizeof(MODELS[0]));
	constexpr char MODEL_FOLDER[] = "models/player/custom_player/legacy/";

	// the pick for a team, 0 for none: spectators, or a value from a longer list
	inline int Choose(int team, int terrorist, int counterTerrorist) {
		constexpr int TEAM_TERRORIST = 2, TEAM_COUNTER_TERRORIST = 3;
		const int pick = team == TEAM_TERRORIST ? terrorist : team == TEAM_COUNTER_TERRORIST ? counterTerrorist : 0;
		return pick > 0 && pick < MODEL_COUNT ? pick : 0;
	}

	struct Matrix { float m[3][4]; };

	inline Matrix Multiply(const Matrix& a, const Matrix& b) {
		Matrix out;
		for (int row = 0; row < 3; ++row)
			for (int column = 0; column < 4; ++column)
				out.m[row][column] = a.m[row][0] * b.m[0][column] + a.m[row][1] * b.m[1][column] + a.m[row][2] * b.m[2][column]
					+ (column == 3 ? a.m[row][3] : 0.f);
		return out;
	}

	// of a rotation and a move, which is all a bind pose holds
	inline Matrix Inverse(const Matrix& a) {
		Matrix out;
		for (int row = 0; row < 3; ++row) {
			for (int column = 0; column < 3; ++column)
				out.m[row][column] = a.m[column][row];
			out.m[row][3] = -(a.m[0][row] * a.m[0][3] + a.m[1][row] * a.m[1][3] + a.m[2][row] * a.m[2][3]);
		}
		return out;
	}

	struct Bone { // mstudiobone_t
		int name, parent;
		uint8_t pad0[88];
		Matrix poseToBone;
		uint8_t pad1[16];
		int flags;
		uint8_t pad2[52];
		const char* Name() const { return reinterpret_cast<const char*>(this) + name; }
	};
	static_assert(sizeof(Bone) == 216);

	struct Attachment { // mstudioattachment_t
		int name, flags, bone;
		Matrix local;
		int unused[8];
		const char* Name() const { return reinterpret_cast<const char*>(this) + name; }
	};
	static_assert(sizeof(Attachment) == 92);

	inline int Int(const uint8_t* model, int offset) { return *reinterpret_cast<const int*>(model + offset); }
	inline int BoneCount(const uint8_t* model) { return Int(model, 156); }
	inline const Bone* Bones(const uint8_t* model) { return reinterpret_cast<const Bone*>(model + Int(model, 160)); }
	inline int AttachmentCount(const uint8_t* model) { return Int(model, 240); }
	inline const Attachment* Attachments(const uint8_t* model) { return reinterpret_cast<const Attachment*>(model + Int(model, 244)); }

	inline bool SameBind(const Matrix& a, const Matrix& b) {
		constexpr float TOLERANCE = 0.01f; // units, and parts of a unit vector
		for (int i = 0; i < 12; ++i)
			if (!(std::fabs(a.m[i / 4][i % 4] - b.m[i / 4][i % 4]) <= TOLERANCE))
				return false;
		return true;
	}

	struct BoneMap {
		int count = 0;
		int from[MAX_BONES];     // the real model's bone; NONE: it has none like it, so the bone hangs stiff on its parent
		int parent[MAX_BONES];
		Matrix local[MAX_BONES]; // for those: where it sits on the parent, from the bind pose
	};

	// false when the two aren't built on the same skeleton (a server's own model): the pose would deform the shown one
	inline bool MapBones(const uint8_t* real, const uint8_t* shown, BoneMap& map) {
		constexpr int USED_BY_BONE_MERGE = 0x40000; // on every bone all the player models share, and on none of the others
		const int realCount = BoneCount(real), count = BoneCount(shown);
		if (realCount <= 0 || realCount > MAX_BONES || count <= 0 || count > MAX_BONES)
			return false;
		const Bone* const realBones = Bones(real);
		const Bone* const bones = Bones(shown);
		bool shared = false;
		for (int i = 0; i < count; ++i) {
			const Bone& bone = bones[i];
			const Bone* const same = std::find_if(realBones, realBones + realCount, [&](const Bone& other) {
				return _stricmp(other.Name(), bone.Name()) == 0 && SameBind(other.poseToBone, bone.poseToBone);
			});
			map.from[i] = same != realBones + realCount ? int(same - realBones) : NONE;
			map.parent[i] = bone.parent;
			if (map.from[i] != NONE) {
				shared = shared || bone.flags & USED_BY_BONE_MERGE;
				continue;
			}
			if (bone.flags & USED_BY_BONE_MERGE || bone.parent < 0 || bone.parent >= i)
				return false;
			map.local[i] = Multiply(bones[bone.parent].poseToBone, Inverse(bone.poseToBone));
		}
		map.count = count;
		return shared; // the engine's error model has none of them
	}

	inline void Pose(const BoneMap& map, const Matrix* real, Matrix* shown) {
		for (int i = 0; i < map.count; ++i) // parents come first
			shown[i] = map.from[i] != NONE ? real[map.from[i]] : Multiply(shown[map.parent[i]], map.local[i]);
	}

	// where the shown model wears what the real one holds at its attachment `index`; false: it has no such place
	inline bool PlaceAttachment(const uint8_t* real, const uint8_t* shown, int index, const Matrix* shownBones, Matrix& place) {
		const char* const name = Attachments(real)[index].Name();
		const Attachment* const all = Attachments(shown);
		for (int i = 0; i < AttachmentCount(shown); ++i)
			if (_stricmp(all[i].Name(), name) == 0 && all[i].bone >= 0 && all[i].bone < BoneCount(shown)) {
				place = Multiply(shownBones[all[i].bone], all[i].local);
				return true;
			}
		return false;
	}
}
