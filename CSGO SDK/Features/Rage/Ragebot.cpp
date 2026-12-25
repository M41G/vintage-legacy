#include "../../source.hpp"

#include "Ragebot.hpp"
#include "LagCompensation.hpp"
#include "LagCompMath.hpp"
#include "../Miscellaneous/Movement.hpp"
#include "../Game/Prediction.hpp"
#include "Autowall.h"
#include "Fakelag.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Utils/Threading/threading.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include "../../SDK/RayTracer.h"
#include "../../SDK/Displacement.hpp"

// ShotInformation.cpp's ray-versus-hitbox test
namespace Engine { bool CanHitPlayer(C_LagRecord* pRecord, int iSide, const Vector& vecEyePos, const Vector& vecEnd, int iHitboxIndex); }
#include "../Miscellaneous/StrafeMath.hpp"
#include "../Miscellaneous/ServerPose.hpp"
#include "../../Utils/LogSystem.hpp"
#include "ShotInformation.hpp"
#include "../Visuals/EventLogger.hpp"
#include "ShotInformation.hpp"
#include "TickbaseShift.hpp"
#include "SafePointMath.hpp"
#include "ConeRound.hpp"
#include "BodyWait.hpp"
#include "../Game/SimulationContext.hpp"
#include "../Visuals/ESP.hpp"
#include "Resolver.hpp"
#include "../Visuals/CChams.hpp"

#include <sstream>

extern int LastShotTime;

// TODO: 
// Refactoring
// Rework exploits

enum OverrideConditions {
	OnShot,
	Running,
	Walking,
	InAir,
	Standing,
	Backward,
	Sideways,
	InDuck,
	DoubleTap,
};

typedef __declspec(align(16)) union {
	float f[4];
	__m128 v;
} m128;

auto round_to_multiple = [&](int in, int multiple) {
	const auto ratio = static_cast<double>(in) / multiple;
	const auto iratio = std::lround(ratio);
	return static_cast<int>(iratio * multiple);
};


__forceinline __m128 sqrt_ps(const __m128 squared) {
	return _mm_sqrt_ps(squared);
}

struct BoundingBox {
	Vector min, max;
	int idx;

	BoundingBox(void) { };
	BoundingBox(const Vector& min, const Vector& max, int idx) :
		min(min), max(max), idx(idx) {
	};
};

struct CapsuleHitbox {
	CapsuleHitbox() = default;
	CapsuleHitbox(const Vector& mins, const Vector& maxs, const float radius, int idx)
		: m_mins(mins), m_maxs(maxs), m_radius(radius), m_idx(idx) {
	}

	Vector m_mins;
	Vector m_maxs;
	float m_radius;
	int m_idx;
};

#define SMALL_NUM   0.00000001 // anything that avoids division overflow
#define dot(u,v)   ((u).x * (v).x + (u).y * (v).y + (u).z * (v).z)
#define norm(v)    sqrt(dot(v,v))  // norm = length of  vector

int convert_hitbox_to_hitgroup(int hitbox) {
	switch (hitbox) {
	case HITBOX_HEAD:
	case HITBOX_NECK:
	case HITBOX_LOWER_NECK:
		return Hitgroup_Head;
	case HITBOX_UPPER_CHEST:
	case HITBOX_CHEST:
	case HITBOX_LOWER_CHEST:
	case HITBOX_LEFT_UPPER_ARM:
	case HITBOX_RIGHT_UPPER_ARM:
		return Hitgroup_Chest;
	case HITBOX_PELVIS:
	case HITBOX_LEFT_THIGH:
	case HITBOX_RIGHT_THIGH:
	case HITBOX_STOMACH:
		return Hitgroup_Stomach;
	case HITBOX_LEFT_CALF:
	case HITBOX_LEFT_FOOT:
		return Hitgroup_LeftLeg;
	case HITBOX_RIGHT_CALF:
	case HITBOX_RIGHT_FOOT:
		return Hitgroup_RightLeg;
	case HITBOX_LEFT_FOREARM:
	case HITBOX_LEFT_HAND:
		return Hitgroup_LeftArm;
	case HITBOX_RIGHT_FOREARM:
	case HITBOX_RIGHT_HAND:
		return Hitgroup_RightArm;
	default:
		return Hitgroup_Stomach;
	}
}

void get_edge(Vector& end, const Vector& start, float range, C_CSPlayer* player) {
	Ray_t ray;
	if (range > 0.0f)
		ray.Init(start, end, Vector(-range, -range, -range), Vector(range, range, range));
	else
		ray.Init(start, end);

	CTraceFilter filter;
	filter.pSkip = player;

	CGameTrace trace;
	Interfaces::m_pEngineTrace->TraceRay(ray, 0x46004003u, &filter, &trace);
	if (trace.fraction <= 0.99f) {
		end = start + ((end - start) * trace.fraction);
	}
};

namespace Interfaces
{
	bool EyeCompare(const Vector& a, const Vector& b) {
		auto round_eye = [](const Vector& vec) {
			return Vector(
				std::roundf(vec.x * 1000.0f) / 1000.0f,
				std::roundf(vec.y * 1000.0f) / 1000.0f,
				std::roundf(vec.z * 1000.0f) / 1000.0f
			);
		};

		return round_eye(a) == round_eye(b);
	};

	struct C_AimTarget;
	struct C_AimPoint;

	struct C_AimPoint {
		Vector position;

		float damage = 0.0f;
		float hitchance = 0.0f;
		float pointscale = 0.0f;

		int healthRatio = 0;
		int index = 0; // its place among its target's points
		int hitboxIndex = 0;
		int hitgroup = 0;

		bool center = false;
		bool penetrated = false; // the scan's shot went through a wall
		bool isLethal = false;
		bool isHead = false;
		bool isBody = false;
		bool is_should_baim = false;
		bool is_should_headaim = false;
		bool safe = false; // still hits on the models at their LBY and sent yaw too (where real, LBY and fake overlap)
		bool coneBlocked = false; // the hit chance would do, but walls or a teammate beside the line stop too much of the cone
		float wallNeed = 0.0f; // through a wall: the damage a ray of the cone must still do to count as a hit (0: any)

		C_AimTarget* target = nullptr;
		Engine::C_LagRecord* record = nullptr;
		Engine::C_AnimationRecord* animrecord = nullptr;
	};

	struct C_AimTarget {
		std::vector<C_AimPoint> points;
		std::vector<BoundingBox> obb;
		std::vector<CapsuleHitbox> capsules;
		Engine::C_BaseLagRecord backup;
		Engine::C_LagRecord* record = nullptr;
		Engine::C_AnimationRecord* animrecord = nullptr;
		C_CSPlayer* player = nullptr;
		players::Settings own; // the player list's settings for them
		bool overrideHitscan = false;
		bool preferHead = false;
		bool preferBody = false;
		bool airBody = false;   // a jumper whose body needs less damage (AirBodyNeed)
		bool bodyFirst = false; // body before head even when only the head kills: the force key, or a "body aim when" rule
		bool hasLethal = false;
		bool bodySoon = false; // only the head shows on a guessed yaw, and a body point that kills is about to (BodyWait.hpp)
		bool onlyHead = true;
		bool hasCenter = false;
	};

	struct C_PointsArray {
		C_AimPoint* points = nullptr;
		int pointsCount = 0;
	};

	struct C_HitchanceData {
		Vector direction;
		Vector end;
		bool hit = false;
		bool damageIsAccurate = false;
	};

	struct C_HitchanceArray {
		C_AimPoint* point;
		C_HitchanceData* data;
		int dataCount;
	};

	// hitchance

#ifdef DEBUG_HITCHANCE
	static int g_ClipTrace = 0;
	static int g_Intersection = 0;
	static bool g_PerfectAccuracy = false;
#endif

	struct RagebotData {
		// spread cone
		float m_flSpread;
		float m_flInaccuracy;

		Encrypted_t<CUserCmd> m_pCmd = nullptr;
		C_CSPlayer* m_pLocal = nullptr;
		C_WeaponCSBaseGun* m_pWeapon = nullptr;
		Encrypted_t<CCSWeaponInfo>  m_pWeaponInfo = nullptr;
		bool* m_pSendPacket = nullptr;
		int m_iLastTarget = 0; // entity index of the last player shot at; an index, since a player can leave between ticks

		std::vector<C_AimTarget> m_targets;
		std::vector<C_AimPoint> m_aim_points;
		std::vector<C_AimTarget> m_aim_data;

		C_AimTarget* m_pBestTarget;


		Vector m_vecEyePos;

		// last entity iterated in list
		int m_nIterativeTarget = 0;

		// failed hitchance this tick
		bool m_bFailedHitchance = false;

		// no need to autoscope
		bool m_bNoNeededScope = false;

		bool m_bResetCmd = false;
		bool m_bRePredict = false;
		int m_RestoreZoomLevel = INT_MAX;

		bool m_bPredictedScope = false;

		int m_iChokedCommands = -1;
		int m_iDelay = 0;

		bool m_bDelayedHeadAim = false;

		CVariables::RAGE* rbot = nullptr;

		// delay shot
		Vector m_PeekingPosition;
		float m_flLastPeekTime;

		bool m_bDebugGetDamage = false;

		bool m_bEarlyStop = false;

		// shot timing for the [shot] log
		std::chrono::steady_clock::time_point m_scanStart;
		int m_iScannedPoints = 0;
		int m_iReadyCommand = 0;   // first command a target point passed minimum damage, 0 = none yet
		int m_iWaitGun = 0, m_iWaitSpeed = 0, m_iWaitHitchance = 0, m_iWaitEye = 0;
		int m_iWaitBody = 0; // ... and head shots held for the body
		bool m_bHeldForBetter = false; // No spread fix waits for a better shot: not a failed one
		bool m_bHeldForEye = false; // IsPointAccurate held the shot for our eye height (landing pull), not for spread
		// the auto stop in progress, for the log: the command it began, the last command it braked, the command we
		// first got under accurate speed (0 = not yet), the speed it started from, and whether early stop began it
		int m_iStopStart = 0, m_iStopLast = 0, m_iStopAccurate = 0, m_iStopCreep = 0;
		int m_iEarlyLast = 0; // last command the look-ahead saw a target: braking holds for a few after it
		int m_iEarlyTarget = 0; float m_flEarlyDamage = 0.f; // who set it off and the damage the look-ahead expected
		Vector m_vecEarlySpot{}, m_vecEarlyReached{}; // the eye spot the look-ahead checked, and where we were once slow
		Vector m_vecEarlyHeading{}; // our velocity when the look-ahead last saw the shot: creeping goes on only this way
		float m_flEarlyQuietUntil = 0.f; // after an early stop with no shot: no new one before this (realtime)
		float m_flSpreadDamage = -1.f; // the best point's damage on the worst spread ray through a wall (-1: no wall)
		float m_flScanDamage = -1.f;   // what the hitscan said for that point before the wall re-check replaced it
		float m_flCentreDamage = -1.f; // the same point on the dead-centre ray
		float m_flStopSpeed = 0.f;
		float m_flStopBestDamage = 0.f; // the most the scan found while a stop ran, for the "no shot" line
		bool m_bStopEarly = false;

		// hitchance
		static std::vector<std::tuple<float, float, float>> precomputed_seeds;
	};

	static RagebotData _rage_data;

	class C_Ragebot : public Ragebot {
	public:
		// only sanity checks, etc.
		virtual bool Run(Encrypted_t<CUserCmd> cmd, C_CSPlayer* local, bool* sendPacket);

		virtual bool GetBoxOption(mstudiobbox_t* hitbox, mstudiohitboxset_t* hitboxSet, float& ps, bool override_hitscan, const players::Settings& own) {
			if (!hitbox)
				return false;

			if (!hitboxSet)
				return false;

			const auto wanted = [&](bool weapons, players::HitboxBit bit) {
				return own.ownHitboxes ? (own.hitboxes & bit) != 0 : weapons;
			};

			if (hitboxSet->pHitbox(HITBOX_PELVIS) == hitbox) {
				ps = m_rage_data->rbot->body_point_scale;
				return wanted(m_rage_data->rbot->hitboxes_pelvis, players::HitPelvis);
			}

			if (hitboxSet->pHitbox(HITBOX_RIGHT_FOOT) == hitbox || hitboxSet->pHitbox(HITBOX_LEFT_FOOT) == hitbox) {
				ps = m_rage_data->rbot->point_scale;
				return wanted(m_rage_data->rbot->hitboxes_feets, players::HitFeet);
			}

			switch (hitbox->group) {
			case Hitgroup_Head:

				if (override_hitscan)
					return false;

				ps = m_rage_data->rbot->point_scale;

				return wanted(m_rage_data->rbot->hitboxes_head, players::HitHead);
				break;
			case Hitgroup_Neck: // just neck

				if (override_hitscan)
					return false;

				ps = m_rage_data->rbot->point_scale;
				return wanted(m_rage_data->rbot->hitboxes_neck, players::HitHead);
				break;
			case Hitgroup_Chest:

				ps = m_rage_data->rbot->point_scale;
				return wanted(m_rage_data->rbot->hitboxes_chest, players::HitChest);
				break;
			case Hitgroup_Stomach:
				ps = m_rage_data->rbot->body_point_scale;
				return wanted(m_rage_data->rbot->hitboxes_stomach, players::HitStomach);
				break;
			case Hitgroup_RightLeg:
			case Hitgroup_LeftLeg:
				if (hitboxSet->pHitbox(HITBOX_RIGHT_FOOT) != hitbox && hitboxSet->pHitbox(HITBOX_LEFT_FOOT) != hitbox) {
					ps = m_rage_data->rbot->point_scale;
					return wanted(m_rage_data->rbot->hitboxes_legs, players::HitLegs);
				}
				break;
			case Hitgroup_RightArm:
			case Hitgroup_LeftArm:
				ps = m_rage_data->rbot->point_scale;
				return wanted(m_rage_data->rbot->hitboxes_arms, players::HitArms);
				break;
			default:
				return false;
				break;
			}
		};

		// should override condition
		virtual bool OverrideHitscan(C_CSPlayer* player, Engine::C_LagRecord* record);

		// return true if rage enabled
		virtual bool SetupRageOptions();

		virtual void Multipoint(C_CSPlayer* player, Engine::C_LagRecord* record, int side, std::vector<std::pair<Vector, bool>>& points, mstudiobbox_t* hitbox, mstudiohitboxset_t* hitboxSet, float& ps, int hitboxIndex);
	public:
		C_Ragebot() : m_rage_data(&_rage_data) { };
		virtual ~C_Ragebot() { };

	private:
		// run aimbot itself
		virtual bool RunInternal();

		// aim at point
		virtual bool AimAtPoint(C_AimPoint* bestPoint);

		// get theoretical hit chance
		virtual bool Hitchance(C_AimPoint* point, const Vector& start, float chance);

		__forceinline bool IsPointAccurate(C_AimPoint* point, const Vector& start);

		virtual void AddPoint(C_CSPlayer* player, Engine::C_LagRecord* record, int side, std::vector<std::pair<Vector, bool>>& points, const Vector& point, mstudiobbox_t* hitbox, mstudiohitboxset_t* hitboxSet, bool isMultipoint);

		virtual std::pair<bool, C_AimPoint> RunHitscan();

		void ScanPoint(C_AimPoint* pPoint);

		// sort records, choose best and calculate damage
		// return true if target is valid
		__forceinline int GeneratePoints(C_CSPlayer* player, const players::Settings& own, std::vector<C_AimTarget>& aim_targets, std::vector<C_AimPoint>& aim_points);
		// damage a shot needs on a target with this much health: the setting (or override), 100+ meaning HP + the
		// rest, never more than it takes to kill. One rule for both the point filter and the final check. The player
		// list's own damage for them stands in for the weapon's; the override key still wins
		float MinDamage(int hp, const players::Settings& own) {
			// a weapon with no override amount set (0, the default) keeps its minimum damage: with the key alone
			// switching it, 0 would have fired at any damage
			const int setting = g_Vars.rage.key_dmg_override.enabled && m_rage_data->rbot->min_damage_override_amount > 0
				? m_rage_data->rbot->min_damage_override_amount : own.ownDamage ? own.minDamage : m_rage_data->rbot->min_damage_visible;
			const float needed = setting > 100 ? float(hp + setting - 100) : float(setting);
			return std::min(needed, float(hp));
		}
		static bool IsBodyBox(int hitbox) {
			return hitbox == HITBOX_CHEST || hitbox == HITBOX_LOWER_CHEST || hitbox == HITBOX_PELVIS || hitbox == HITBOX_STOMACH;
		}
		// the same for one point: a jumper's body needs less
		float MinDamage(int hp, const C_AimPoint& point) {
			const float need = MinDamage(hp, point.target->own);
			return point.target->airBody && IsBodyBox(point.hitboxIndex) ? AirBodyNeed(need) : need;
		}
		// (a damage picked for this player, or by the override key, stands)
		bool TakesAirBody(const Engine::C_LagRecord* record, const players::Settings& own) {
			return m_rage_data->rbot->body_aim_air && !(record->m_iFlags & FL_ONGROUND) && !own.ownDamage
				&& !(g_Vars.rage.key_dmg_override.enabled && m_rage_data->rbot->min_damage_override_amount > 0)
				&& m_rage_data->m_pWeapon->m_iItemDefinitionIndex() == WEAPON_SSG08;
		}
		virtual Engine::C_LagRecord* GetBestLagRecord(C_CSPlayer* player, const players::Settings& own, Engine::C_BaseLagRecord* backup);

		virtual bool IsRecordValid(C_CSPlayer* player, Engine::C_LagRecord* record);

		__forceinline float GetDamage(C_CSPlayer* player, Vector vecPoint, Engine::C_LagRecord* record, int hitboxIdx, bool bCalculatePoint = false);

		__forceinline bool SetupTargets();
		bool BodyShowsSoon(const C_AimTarget& target, const std::vector<C_AimPoint>& points);
		void NoteStop(bool early);
		bool BetterShotComing(float chance, bool scoped, float distance);
		float WallCheckedDamage(C_AimPoint* point, const Vector& eye);

		__forceinline void SelectBestTarget();

		Encrypted_t<RagebotData> m_rage_data;
	};

	float C_Ragebot::GetDamage(C_CSPlayer* player, Vector vecPoint, Engine::C_LagRecord* record, int hitboxIdx, bool bCalculatePoint) {
		auto renderable = player->GetClientRenderable();
		if (!renderable)
			return 1.0f;

		auto model = player->GetModel();
		if (!model)
			return 1.0f;

		auto hdr = Interfaces::m_pModelInfo->GetStudiomodel(model);
		if (!hdr)
			return 1.0f;

		auto hitboxSet = hdr->pHitboxSet(player->m_nHitboxSet());
		if (!hitboxSet)
			return -1.0f;

		auto hitbox = hitboxSet->pHitbox(hitboxIdx);
		if (!hitbox)
			return -1.0f;

		Autowall::C_FireBulletData fireData;
		fireData.m_bPenetration = m_rage_data->rbot->autowall;

		matrix3x4_t* pBoneMatrix = player->m_CachedBoneData().Base();
		Vector vecPointCalc = pBoneMatrix[hitboxSet->pHitbox(hitboxIdx)->bone].at(3);
		Vector dir = bCalculatePoint ? vecPointCalc - m_rage_data->m_vecEyePos : vecPoint - m_rage_data->m_vecEyePos;
		dir.Normalize();

		if (m_rage_data->m_bDebugGetDamage)
			Interfaces::m_pDebugOverlay->AddBoxOverlay(vecPointCalc, Vector(-2, -2, -2), Vector(2, 2, 2), QAngle(), 255, 255, 255, 127, 0.1f);

		fireData.m_vecStart = m_rage_data->m_vecEyePos;
		fireData.m_vecPos = vecPoint;
		fireData.m_vecDirection = dir;
		fireData.m_iHitgroup = hitbox->group;

		fireData.m_Player = m_rage_data->m_pLocal;
		fireData.m_TargetPlayer = player;
		fireData.m_WeaponData = m_rage_data->m_pWeaponInfo.Xor();
		fireData.m_Weapon = m_rage_data->m_pWeapon;

		const float flDamage = Autowall::FireBullets(&fireData);

		return flDamage;
	}

	// the last command the gun wasn't ready on: a bolt sniper's spread is still settling for a few ticks after
	static int s_gunNotReadyCommand = 0;
	// the last command hide shots choked so that the shot isn't a packet's first (AimAtPoint)
	static int s_hideShotChokeCommand = 0;

	// a gun with a scope: the snipers, the AUG and the SG 553
	static bool HasScope(int item) {
		return item == WEAPON_AWP || item == WEAPON_SSG08 || item == WEAPON_SCAR20 || item == WEAPON_G3SG1
			|| item == WEAPON_AUG || item == WEAPON_SG553;
	}
	// No spread fix: what a spot must offer to be worth stopping for. The shot itself takes any chance (IsPointAccurate)
	constexpr float AUTOMATIC_HITCHANCE = 40.f;
	constexpr float AIR_STOP_HITCHANCE = 15.f; // and for giving up our speed in the air
	// the hit chance a shot needs: the player list's own for that target, scoped or not, else the unscoped one on a
	// scoped gun fired without the scope, when it is set
	static float SettingHitchance(const CVariables::RAGE* rbot, C_WeaponCSBaseGun* weapon, bool scoped, const players::Settings& own) {
		if (own.ownHitchance)
			return float(own.hitchance);
		if (g_Vars.rage.no_spread_fix)
			return AUTOMATIC_HITCHANCE;
		return !scoped && rbot->hitchance_noscope > 0.f && weapon && HasScope(weapon->m_iItemDefinitionIndex())
			? rbot->hitchance_noscope : rbot->hitchance;
	}
	// may auto scope scope here: its own conditions per weapon
	static bool AutoScopeHere(const CVariables::RAGE* rbot, C_WeaponCSBaseGun* weapon, bool onGround, bool crouched, bool moving) {
		if (!rbot->autoscope)
			return false;
		if (!onGround) // the scout's shot at the top of a jump needs the scope: 0.5 degrees against 2.2
			return rbot->autoscope_air || (g_Vars.rage.no_spread_fix && weapon->m_iItemDefinitionIndex() == WEAPON_SSG08);
		return crouched ? rbot->autoscope_crouch : moving ? rbot->autoscope_move : rbot->autoscope_stand;
	}
	// RunInternal leaves an auto sniper unscoped within 60 ft: whole feet rounded to 5, so up to 62.x ft (~756 units)
	constexpr float AUTO_SNIPER_NO_SCOPE_RANGE = 756.f;
	// how we stand where auto stop leaves us when the scope matters: still (a failed hit chance is what makes auto
	// scope press, and waiting on it brakes to 0 with or without Full stop), ducked as we are now. Not crouched for the
	// Duck mode: early stop never crouches, and the eye these checks use is the standing one, so crouched spread with a
	// standing eye judged a shot neither stance has (and auto scope presses before the duck, standing)
	static void StopSpotState(const CVariables::RAGE* rbot, float duckAmountNow, bool& moving, float& duckAmount) {
		moving = false;
		duckAmount = duckAmountNow;
	}
	// will auto scope have the gun scoped, at this state and this far from the target. Crouched as RunInternal reads it
	// (duck amount over half), so every guess about the scope agrees with the scope itself
	static bool WillAutoScope(const CVariables::RAGE* rbot, C_WeaponCSBaseGun* weapon, int weaponType, bool onGround,
		float duckAmount, bool moving, float distance) {
		if (!weapon || weaponType != WEAPONTYPE_SNIPER_RIFLE || !AutoScopeHere(rbot, weapon, onGround, duckAmount > 0.5f, moving))
			return false;
		const int item = weapon->m_iItemDefinitionIndex();
		return !((item == WEAPON_SCAR20 || item == WEAPON_G3SG1) && distance <= AUTO_SNIPER_NO_SCOPE_RANGE);
	}

	bool C_Ragebot::Run(Encrypted_t<CUserCmd> cmd, C_CSPlayer* local, bool* sendPacket) {
		// every command, before anything can return: hidden during the bolt (no target, so no scan) and re-peeked after
		// it, the settle window started from before the last shot and never applied
		// (only after a shot: CanShoot is also false reloading, switching weapons and in freeze time, none of which
		// leaves the spread settling)
		if (local && !local->CanShoot())
			if (auto gun = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
				gun && gun->m_fLastShotTime() > 0.f && TICKS_TO_TIME(local->m_nTickBase()) - gun->m_fLastShotTime() < 2.f)
				s_gunNotReadyCommand = cmd->command_number;
		if (!g_Vars.rage.enabled || !g_Vars.rage.key.enabled)
			return false;

		if (!g_Vars.globals.RandomInit) {
			return false;
		}

		auto weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
		if (!weapon) {
			return false;
		}

		auto weaponInfo = weapon->GetCSWeaponData();
		if (!weaponInfo.IsValid()) {
			return false;
		}

		// run aim on zeus
		if (weapon->m_iItemDefinitionIndex() != WEAPON_ZEUS
			&& (weaponInfo->m_iWeaponType == WEAPONTYPE_KNIFE || weaponInfo->m_iWeaponType == WEAPONTYPE_GRENADE || weaponInfo->m_iWeaponType == WEAPONTYPE_C4))
			return false;

		if (!SetupRageOptions())
			return false;

		if (!local || local->IsDead()) {
			m_rage_data->m_iLastTarget = 0;
			m_rage_data->m_bFailedHitchance = false;
			return false;
		}

		m_rage_data->m_pLocal = local;
		m_rage_data->m_pWeapon = weapon;
		m_rage_data->m_pWeaponInfo = weaponInfo;
		m_rage_data->m_pSendPacket = sendPacket;
		m_rage_data->m_pCmd = cmd;
		m_rage_data->m_bEarlyStop = false;

		// a stop that ends without a shot (they never came out, or we moved on): logged so early stop can be tuned
		// (or command numbers started over on a new connection)
		if (m_rage_data->m_iStopStart && (cmd->command_number - m_rage_data->m_iStopLast > 4 || cmd->command_number < m_rage_data->m_iStopLast)) {
			const float accurate = 0.34f * (local->m_bIsScoped() ? weaponInfo->m_flMaxSpeed2 : weaponInfo->m_flMaxSpeed);
			// early stops always: one begun already slow (walking scoped) was silent while still holding us back
			if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_aimbot && (m_rage_data->m_bStopEarly || m_rage_data->m_flStopSpeed > accurate)) {
				char line[256];
				player_info_t info{};
				const bool named = m_rage_data->m_bStopEarly && Interfaces::m_pEngine->GetPlayerInfo(m_rage_data->m_iEarlyTarget, &info);
				char cause[160] = "";
				if (named)
					snprintf(cause, sizeof(cause), " (look-ahead expected %.0f on %s; slowed %.0f units from the spot it checked)",
						m_rage_data->m_flEarlyDamage, info.szName,
						m_rage_data->m_iStopAccurate ? (m_rage_data->m_vecEarlyReached - m_rage_data->m_vecEarlySpot).Length2D() : -1.f);
				snprintf(line, sizeof(line), "[autostop] %s stop for %d ticks (%d creeping) from %.0f u/s, no shot%s; best damage while stopped %.0f",
					m_rage_data->m_bStopEarly ? "early" : "normal", m_rage_data->m_iStopLast - m_rage_data->m_iStopStart + 1, m_rage_data->m_iStopCreep,
					m_rage_data->m_flStopSpeed, cause, m_rage_data->m_flStopBestDamage);
				PrintDebugLine(line, Color(160, 200, 255));
				ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
			}
			// braked for a shot that never came: no new early stop for a moment, or brake, let go, speed up, brake again
			// stutters us forward (logs: three 7-tick early stops in a row before the shot)
			if (m_rage_data->m_bStopEarly)
				m_rage_data->m_flEarlyQuietUntil = Interfaces::m_pGlobalVars->realtime + 0.5f;
			m_rage_data->m_iStopStart = 0;
		}
		// the key alone: it also needed a per-weapon "Minimum damage override" switch, which nobody found
		g_Vars.globals.OverridingMinDmg = g_Vars.rage.key_dmg_override.enabled && m_rage_data->rbot->min_damage_override_amount > 0;
		g_Vars.globals.OverrideMinDmgAmount = m_rage_data->rbot->min_damage_override_amount;


		if (weapon->m_iItemDefinitionIndex() == WEAPON_REVOLVER) {
			if (!(m_rage_data->m_pCmd->buttons & IN_RELOAD) && weapon->m_iClip1()) {
				static float cockTime = 0.f;
				float curtime = local->m_nTickBase() * Interfaces::m_pGlobalVars->interval_per_tick;
				m_rage_data->m_pCmd->buttons &= ~IN_ATTACK2;
				if (m_rage_data->m_pLocal->CanShoot(true)) {
					if (cockTime <= curtime) {
						if (weapon->m_flNextSecondaryAttack() <= curtime)
							cockTime = curtime + 0.234375f;
						else
							m_rage_data->m_pCmd->buttons |= IN_ATTACK2;
					}
					else
						m_rage_data->m_pCmd->buttons |= IN_ATTACK;
				}
				else {
					cockTime = curtime + 0.234375f;
					m_rage_data->m_pCmd->buttons &= ~IN_ATTACK;
				}
			}
		}
		else if (!this->m_rage_data->m_pLocal->CanShoot()) {
			if (!m_rage_data->m_pWeaponInfo->m_bFullAuto)
				m_rage_data->m_pCmd->buttons &= ~IN_ATTACK;

			if (Interfaces::m_pGlobalVars->curtime < m_rage_data->m_pLocal->m_flNextAttack()
				|| m_rage_data->m_pWeapon->m_iClip1() < 1)
				return false;
		}

		if (m_rage_data->m_iLastTarget) {
			C_CSPlayer* last = C_CSPlayer::GetPlayerByIndex(m_rage_data->m_iLastTarget);
			if (!last || last->IsDead())
				m_rage_data->m_iLastTarget = 0;
		}

		bool ret = RunInternal();

		return ret;
	}

	bool C_Ragebot::SetupRageOptions() {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return false;

		auto weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
		if (!weapon)
			return false;

		auto weaponInfo = weapon->GetCSWeaponData();
		if (!weaponInfo.IsValid())
			return false;

		m_rage_data->m_pWeapon = weapon;
		m_rage_data->m_pWeaponInfo = weaponInfo;

		auto id = weapon->m_iItemDefinitionIndex();
		if (id == WEAPON_ZEUS)
			return false;

		switch (weaponInfo->m_iWeaponType) {
		case WEAPONTYPE_PISTOL:
			if (id == WEAPON_DEAGLE || id == WEAPON_REVOLVER)
				m_rage_data->rbot = &g_Vars.rage_heavypistols;
			else
				m_rage_data->rbot = &g_Vars.rage_pistols;
			break;
		case WEAPONTYPE_SUBMACHINEGUN:
			m_rage_data->rbot = &g_Vars.rage_smgs;
			break;
		case WEAPONTYPE_RIFLE:
			m_rage_data->rbot = &g_Vars.rage_rifles;
			break;
		case WEAPONTYPE_SHOTGUN:
			m_rage_data->rbot = &g_Vars.rage_shotguns;
			break;
		case WEAPONTYPE_SNIPER_RIFLE:
			if (id == WEAPON_G3SG1 || id == WEAPON_SCAR20)
				m_rage_data->rbot = &g_Vars.rage_autosnipers;
			else
				m_rage_data->rbot = (id == WEAPON_AWP) ? &g_Vars.rage_awp : &g_Vars.rage_scout;
			break;
		case WEAPONTYPE_MACHINEGUN:
			m_rage_data->rbot = &g_Vars.rage_heavys;
			break;
		default:
			m_rage_data->rbot = &g_Vars.rage_default;
			break;
		}

		if (!m_rage_data->rbot)
			return false;

		// a type without its own settings uses Default's; Default itself is always on (it has no override switch)
		if (!m_rage_data->rbot->active)
			m_rage_data->rbot = &g_Vars.rage_default;
		return true;
	}

	bool C_Ragebot::RunInternal() {
		auto cmd_backup = *m_rage_data->m_pCmd.Xor();

		//m_rage_data->m_bResetCmd = true;
		m_rage_data->m_bRePredict = false;
		m_rage_data->m_bPredictedScope = false;
		m_rage_data->m_bNoNeededScope = true;

		m_rage_data->m_flSpread = Engine::Prediction::Instance()->GetSpread();
		m_rage_data->m_flInaccuracy = Engine::Prediction::Instance()->GetInaccuracy();

		//ILoggerEvent::Get( )->PushEvent( std::to_string( m_rage_data->m_flInaccuracy ), FloatColor::White, true, "debug" );

		auto success = RunHitscan();
		//if( success.first ) {
		//	m_rage_data->m_bResetCmd = false;
		//}

		const bool bOnLand = !(Engine::Prediction::Instance().GetFlags() & FL_ONGROUND) && m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND;

		// if failed at hitchancing or aimbot good
		float feet = 0.f;
		if ((m_rage_data->m_pWeapon->m_iItemDefinitionIndex() == WEAPON_SCAR20 || m_rage_data->m_pWeapon->m_iItemDefinitionIndex() == WEAPON_G3SG1) && success.second.target && success.second.target->player) {
			auto dist = (m_rage_data->m_pLocal->m_vecOrigin().Distance(success.second.target->player->m_vecOrigin()));
			auto meters = dist * 0.0254f;
			feet = round_to_multiple(meters * 3.281f, 5);
		}

		bool htcFailed = m_rage_data->m_bFailedHitchance;
		if (m_rage_data->m_bFailedHitchance) {



			m_rage_data->m_bFailedHitchance = false;

			m_rage_data->m_bNoNeededScope = false;
		}


		if (feet > 0.f) {
			if (feet <= 60.f) {
				m_rage_data->m_bNoNeededScope = true;
			}
			else {
				m_rage_data->m_bNoNeededScope = false;
			}
		}

		if (m_rage_data->rbot->autoscope &&
			m_rage_data->m_pWeaponInfo->m_iWeaponType == WEAPONTYPE_SNIPER_RIFLE &&
			m_rage_data->m_pWeapon->m_zoomLevel() <= 0 &&
			// after a shot the scout unscopes and rescopes by itself once it can fire again; pressing
			// scope then toggles it back off on the server while we still predict a scoped shot
			// (logged: scoped, cone 0.19 deg, bullets 0.8-1.26 deg off, the unscoped cone)
			!m_rage_data->m_pLocal->m_bResumeZoom() &&
			AutoScopeHere(m_rage_data->rbot, m_rage_data->m_pWeapon, m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND, m_rage_data->m_pLocal->m_flDuckAmount() > 0.5f,
				m_rage_data->m_pLocal->m_vecVelocity().Length2D() > 5.f) &&
			!m_rage_data->m_bNoNeededScope &&
			// not on a tick the hitscan already fired: clearing the attack then left a logged shot with no bullet (a
			// "never fired" line, a wrong sticky target, and a phantom the next real shot's weapon_fire could claim)
			!success.first) {
			m_rage_data->m_pCmd->buttons |= IN_ATTACK2;
			m_rage_data->m_pCmd->buttons &= ~IN_ATTACK;
			//m_rage_data->m_pWeapon->m_zoomLevel( ) = 1;
			m_rage_data->m_bPredictedScope = true;
			m_rage_data->m_bRePredict = true;
			//m_rage_data->m_bResetCmd = false;
		}

		auto correction = m_rage_data->m_pLocal->m_aimPunchAngle() * g_Vars.weapon_recoil_scale->GetFloat();

		m_rage_data->m_pCmd->viewangles -= correction;
		m_rage_data->m_pCmd->viewangles.Normalize();

		if (g_Vars.rage.remove_spread && m_rage_data->m_pLocal->CanShoot() && m_rage_data->m_pCmd->buttons & IN_ATTACK) {
			m_rage_data->m_bResetCmd = false;

			auto weapon_inaccuracy = Engine::Prediction::Instance()->GetInaccuracy();
			auto weapon_spread = Engine::Prediction::Instance()->GetSpread();

			auto random_seed = m_rage_data->m_pCmd->random_seed & 255; // the table is indexed by the game's seed

			auto rand1 = g_Vars.globals.SpreadRandom[random_seed].flRand1;
			auto rand_pi1 = g_Vars.globals.SpreadRandom[random_seed].flRandPi1;
			auto rand2 = g_Vars.globals.SpreadRandom[random_seed].flRand2;
			auto rand_pi2 = g_Vars.globals.SpreadRandom[random_seed].flRandPi2;

			int id = m_rage_data->m_pWeapon->m_iItemDefinitionIndex();
			auto recoil_index = m_rage_data->m_pWeapon->m_flRecoilIndex();

			if (id == 64) {
				if (m_rage_data->m_pCmd->buttons & IN_ATTACK2) {
					rand1 = 1.0f - rand1 * rand1;
					rand2 = 1.0f - rand2 * rand2;
				}
			}
			else if (id == 28 && recoil_index < 3.0f) {
				for (int i = 3; i > recoil_index; i--) {
					rand1 *= rand1;
					rand2 *= rand2;
				}

				rand1 = 1.0f - rand1;
				rand2 = 1.0f - rand2;
			}

			auto rand_inaccuracy = rand1 * weapon_inaccuracy;
			auto rand_spread = rand2 * weapon_spread;

			Vector2D spread =
			{
				std::cos(rand_pi1) * rand_inaccuracy + std::cos(rand_pi2) * rand_spread,
				std::sin(rand_pi1) * rand_inaccuracy + std::sin(rand_pi2) * rand_spread,
			};

			// 
			// pitch/yaw/roll
			// 

			Vector side, up;
			Vector forward = QAngle::Zero.ToVectors(&side, &up);

			Vector direction = (forward + (side * spread.x) + (up * spread.y));

			QAngle angles_spread = direction.ToEulerAngles();

			angles_spread.x -= m_rage_data->m_pCmd->viewangles.x;
			angles_spread.Normalize();

			forward = angles_spread.ToVectorsTranspose(&side, &up);

			angles_spread = (forward.ToEulerAngles(&up));

			angles_spread.y += m_rage_data->m_pCmd->viewangles.y;
			angles_spread.Normalize();

			m_rage_data->m_pCmd->viewangles = angles_spread;
		}


		if (m_rage_data->m_bResetCmd) {
			*m_rage_data->m_pCmd.Xor() = cmd_backup;
		}
		else {
			if (m_rage_data->m_bRePredict)
				Engine::Prediction::Instance()->Repredict();
		}

		return success.first;
	}

	void C_Ragebot::AddPoint(C_CSPlayer* player, Engine::C_LagRecord* record, int side, std::vector<std::pair<Vector, bool>>& points, const Vector& point, mstudiobbox_t* hitbox, mstudiohitboxset_t* hitboxSet, bool isMultipoint) {
		auto pointTransformed = point;
		if (!hitbox)
			return;

		if (!hitboxSet)
			return;

		points.push_back(std::make_pair(pointTransformed, isMultipoint));
	}

	static int ClipRayToHitbox(const Ray_t& ray, mstudiobbox_t* hitbox, matrix3x4_t& matrix, CGameTrace& trace)
	{
		static auto fn = Memory::Scan(XorStr("client.dll"), XorStr("55 8B EC 83 E4 F8 F3 0F 10 42"));

		if (!fn || !hitbox)
			return -1;

		trace.fraction = 1.0f;
		trace.startsolid = false;

		return reinterpret_cast <int(__fastcall*)(const Ray_t&, mstudiobbox_t*, matrix3x4_t&, CGameTrace&)> (fn)(ray, hitbox, matrix, trace);
	}

	// Safe point, as HvH means it: the ray through this point still clips its hitbox with the model turned to
	// their LBY and to the yaw they sent, so it lands whether our guess, their LBY or their fake is the real.
	// (Was a fixed 45 either way of our guess.)
	// shortcut: turns the resolved bones rigidly instead of re-animating each yaw (pose and feet differ a little); re-animate if logs show safe points missing
	static bool IsSafePoint(Engine::C_LagRecord* record, mstudiobbox_t* hitbox, const Vector& eye, const Vector& point, float range) {
		switch (record->m_iResolverMode) {
		case Engine::RESOLVE_NONE:       // no fake: the sent angles are real
		case Engine::RESOLVE_WALK:       // moving: LBY is the real yaw
		case Engine::RESOLVE_SHOT:
		case Engine::RESOLVE_LBY_UPDATE: // their LBY changed on this record: it is the real yaw
			return true;
		default:
			break;
		}

		matrix3x4_t* bones = record->GetBoneMatrix();
		if (!bones || !hitbox)
			return false;

		const Vector origin = record->m_vecOrigin;
		const Vector end = eye + (point - eye).Normalized() * range;
		float turns[2];
		const int count = Engine::SafePointTurns(record->m_flEyeYaw, record->m_flLowerBodyYaw, record->m_flNetworkedEyeYaw, turns);
		for (int i = 0; i < count; ++i) {
			const float turn = turns[i];
			Vector start = eye, stop = end;
			Engine::RotateAboutYaw(start.x, start.y, origin.x, origin.y, -turn);
			Engine::RotateAboutYaw(stop.x, stop.y, origin.x, origin.y, -turn);
			Ray_t ray;
			ray.Init(start, stop);
			CGameTrace trace;
			if (ClipRayToHitbox(ray, hitbox, bones[hitbox->bone], trace) < 0)
				return false;
		}
		return true;
	}

	bool C_Ragebot::Hitchance(C_AimPoint* pPoint, const Vector& vecStart, float flChance) {
		if (flChance <= 0.0f)
			return true;

		if (!pPoint)
			return false;

		// performance optimization.
		if ((g_Vars.globals.m_vecFixedEyePosition - pPoint->position).Length() > m_rage_data->m_pWeaponInfo->m_flWeaponRange + 256)
			return false;

		// the aim comes from our eye (the angle we send); the bullet leaves from vecStart, wherever the server has the eye.
		// Aimed from vecStart too, the landing band's rays were re-aimed through the point and tested nothing
		Vector forward = pPoint->position - m_rage_data->m_vecEyePos;
		forward.Normalize();

		Vector right, up;
		forward.GetVectors(right, up);

		auto pRenderable = pPoint->target->player->GetClientRenderable();
		if (!pRenderable)
			return false;

		auto pModel = pRenderable->GetModel();
		if (!pModel)
			return false;

		auto pHdr = Interfaces::m_pModelInfo->GetStudiomodel(pModel);
		if (!pHdr)
			return false;

		auto pHitboxSet = pHdr->pHitboxSet(pPoint->target->player->m_nHitboxSet());

		if (!pHitboxSet)
			return false;

		auto pHitbox = pHitboxSet->pHitbox(pPoint->hitboxIndex);

		if (!pHitbox)
			return false;

		matrix3x4_t* pMatrix = pPoint->record->GetBoneMatrix();
		if (!pMatrix)
			return false;

		const auto maxTraces = 256; // the server draws its seed from all 256 entries
		auto hits = 0;
		// every 4th ray that hits, where it reaches the target: enough to judge the walls beside the line (against all 256 the
		// blocked share is 1.6% off on average, 9% at worst)
		constexpr int WALL_TRACE_STRIDE = 4;
		const float distance = (pPoint->position - vecStart).Length();
		constexpr int FEW_HITS = 16; // so few that a sample could miss the one that gets through: all of them are traced
		std::array<Vector, maxTraces> rayEnds;
		for (int i = 0; i < maxTraces; ++i) {
			float flRand1 = g_Vars.globals.SpreadRandom[i].flRand1;
			float flRandPi1 = g_Vars.globals.SpreadRandom[i].flRandPi1;
			float flRand2 = g_Vars.globals.SpreadRandom[i].flRand2;
			float flRandPi2 = g_Vars.globals.SpreadRandom[i].flRandPi2;

			float m_flRecoilIndex = m_rage_data->m_pWeapon->m_flRecoilIndex();
			// the revolver's 1 - r*r pattern belongs to its right-click fan; the ragebot fires with left click
			if (m_rage_data->m_pWeapon->m_iItemDefinitionIndex() == WEAPON_REVOLVER && (m_rage_data->m_pCmd->buttons & IN_ATTACK2)) {
				flRand1 = 1.0f - flRand1 * flRand1;
				flRand2 = 1.0f - flRand2 * flRand2;
			}
			else if (m_rage_data->m_pWeapon->m_iItemDefinitionIndex() == WEAPON_NEGEV && m_flRecoilIndex < 3.f) {
				for (int x = 3; x > m_flRecoilIndex; --x) {
					flRand1 *= flRand1;
					flRand2 *= flRand2;
				}

				flRand1 = 1.f - flRand1;
				flRand2 = 1.f - flRand2;
			}

			float flRandInaccuracy = flRand1 * m_rage_data->m_flInaccuracy;
			float flRandSpread = flRand2 * m_rage_data->m_flSpread;

			float flRandPi1Cos, flRandPi1Sin;
			DirectX::XMScalarSinCos(&flRandPi1Sin, &flRandPi1Cos, flRandPi1);

			float flRandPi2Cos, flRandPi2Sin;
			DirectX::XMScalarSinCos(&flRandPi2Sin, &flRandPi2Cos, flRandPi2);

			float spread_x = flRandPi1Cos * flRandInaccuracy + flRandPi2Cos * flRandSpread;
			float spread_y = flRandPi1Sin * flRandInaccuracy + flRandPi2Sin * flRandSpread;

			Vector direction;
			direction.x = forward.x + (spread_x * right.x) + (spread_y * up.x);
			direction.y = forward.y + (spread_x * right.y) + (spread_y * up.y);
			direction.z = forward.z + (spread_x * right.z) + (spread_y * up.z);

			Vector end = vecStart + direction * m_rage_data->m_pWeaponInfo->m_flWeaponRange;

			CGameTrace trace;
			Ray_t ray;
			ray.Init(vecStart, end);

			auto bHit = ClipRayToHitbox(ray, pHitbox, pMatrix[pHitbox->bone], trace) >= 0;
			if (bHit) {
				rayEnds[hits++] = vecStart + direction * distance;
			}

			// abort if we can no longer reach hitchance.
			if (static_cast<float>(hits + maxTraces - i) / static_cast<float>(maxTraces) < flChance) {
				pPoint->hitchance = 0.f;
				return false;
			}
		}

		float hc{ };
		if (hits) {
			hc = static_cast<float>(hits) / static_cast<float>(maxTraces);
		}
		else {
			hc = 0.f;
		}

		// a wall beside the line stops a ray too, and so does a teammate: by the hitbox alone a shot just past a corner read
		// 100% with half its cone in the corner (logs: bullets 0.1 to 0.5 degrees off a clear line stopped hundreds of units short)
		if (hc >= flChance && hits > 0) {
			CTraceFilterSkipEnemies inTheWay(m_rage_data->m_pLocal);
			const int stride = hits < FEW_HITS ? 1 : WALL_TRACE_STRIDE;
			int stopped = 0, traced = 0;
			const auto isStopped = [&](const Vector& end) {
				const float carried = Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, vecStart, end, &inTheWay);
				return carried <= 0.f || (pPoint->wallNeed > 0.f && Autowall::ScaleDamage(pPoint->target->player, carried,
					m_rage_data->m_pWeaponInfo->m_flArmorRatio, pPoint->hitgroup) < pPoint->wallNeed);
			};
			for (int i = 0; i < hits; i += stride, ++traced)
				stopped += isStopped(rayEnds[i]);
			// all of the sample stopped: one of the others may still get through
			for (int i = 0; i < hits && stopped == traced; ++i)
				if (i % stride)
					stopped += isStopped(rayEnds[i]), ++traced;
			hc *= 1.f - static_cast<float>(stopped) / static_cast<float>(traced);
			pPoint->coneBlocked = hc < flChance;
		}

		pPoint->hitchance = hc * 100.f;

		return hc >= flChance;
	}

	// How far our eye may sit pulled below standing height and still shoot. The pull moves the bullet's whole line by
	// about that much at the target, and the server's pull can differ from ours by up to all of it: 3 units stays
	// inside a head. Held at 1 unit, a landing's slow last half unit of pull held scoped shots 50-58 ticks standing
	// still in the open (logs: "58 hit chance", landing flag 1, eye 63.9 of 64.1). At 3 units a crouched, still bot was
	// missed inside the cone with the eye at 61.5 of 64.1, so 1.5: past the landing's slow last half unit, under a head's
	// margin
	constexpr float EYE_PULL_TOLERANCE = 1.5f;

	bool C_Ragebot::IsPointAccurate(C_AimPoint* point, const Vector& start) {
		m_rage_data->m_bHeldForEye = m_rage_data->m_bHeldForBetter = false;
		if (!m_rage_data->m_pLocal->CanShoot())
			return false; // the settle mark is Run's, every command


		C_WeaponCSBaseGun* Weapon = (C_WeaponCSBaseGun*)m_rage_data->m_pLocal->m_hActiveWeapon().Get();
		auto weaponInfo = Weapon->GetCSWeaponData();
		auto m_weapon_id = Weapon->m_iItemDefinitionIndex();
		bool not_auto = m_weapon_id == WEAPON_REVOLVER || m_weapon_id == WEAPON_AWP || m_weapon_id == WEAPON_SSG08 || m_weapon_id == WEAPON_ZEUS || weaponInfo->m_iWeaponType == WEAPONTYPE_SHOTGUN;



		// hit chance runs all 256 seeds on this command's predicted spread, which already prices in our speed; the
		// hard 34% limit stays only for when hit chance is off. Speed is the predicted one for this command (after
		// any brake): the old check read last tick's and held every stopped shot one tick too long
		// the scoped hit chance while auto scope would scope here: it scopes only after that one fails, so a lower
		// unscoped one let the shot go unscoped and the scope never came
		const auto local = m_rage_data->m_pLocal;
		const float targetDistance = point && point->target && point->target->player
			? local->m_vecOrigin().Distance(point->target->player->m_vecOrigin()) : FLT_MAX;
		const bool scopedOrScoping = local->m_bIsScoped() || WillAutoScope(m_rage_data->rbot, m_rage_data->m_pWeapon,
			weaponInfo->m_iWeaponType, local->m_fFlags() & FL_ONGROUND, local->m_flDuckAmount(), local->m_vecVelocity().Length2D() > 5.f,
			targetDistance);
		const float settingHitchance = SettingHitchance(m_rage_data->rbot, m_rage_data->m_pWeapon, scopedOrScoping, point->target->own);
		const bool hitchanceOn = settingHitchance > 0.0f && m_rage_data->m_flSpread != 0.0f && m_rage_data->m_flInaccuracy != 0.0f;
		const float accurateSpeed = 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? weaponInfo->m_flMaxSpeed2 : weaponInfo->m_flMaxSpeed);
		// (a server with spread off shoots straight at any speed)
		if (!hitchanceOn && m_rage_data->m_flInaccuracy != 0.0f && m_rage_data->m_pLocal->m_vecVelocity().Length2D() >= accurateSpeed)
			return false;

		// mid-crouch (either way) the server's eye height and ours drift apart by up to ~18 units, which
		// sends the bullet into cover our trace cleared (logged: eye 58.8, bullet 1.09 deg off, wall hit)
		if (std::abs(g_Vars.globals.m_flPreviousDuckAmount - m_rage_data->m_pLocal->m_flDuckAmount()) > 0.001f)
			return false;

		// the animated crouch trails the real one (it eases per packet) and the server pulls the eye toward the head of the
		// pose it animated: standing up, our duck is already 0 while the body still shows half a crouch, and the bullet left
		// from below our eye (logs: "anim duck 0.750", eye 64.0, 1.31 deg / 12 units off aim; "anim duck 0.129", 0.97 deg,
		// chest instead of head). Held until the two agree
		// The shot still goes when it also works from the eye that pose gives: held 70 ticks on a standing bot after a
		// landing, eye 64.0 of 64.1, for a head shot that hit (logs: "waited 91 ticks ... eye 70")
		// The same aim angle from an eye `dz` units higher: the bullet leaves where the server's eye is, along the angle we
		// aimed from ours, so it lands that much higher at the target. Traced straight to the point it said "hits" for a
		// shot that went over the head (logs: eye 42.3 of 64.1, 5.1 units off aim, outside the cone)
		const auto hitsFromEyeOffset = [&](float dz) {
			const int health = point->target->player->m_iHealth();
			const float need = (std::min)(MinDamage(health, *point), float(health));
			if (point->damage < need)
				return false;
			const Vector ours = m_rage_data->m_vecEyePos;
			const Vector landsAt = point->position + Vector(0.f, 0.f, dz);
			// still inside the hitbox from there: GetDamage scores the hitbox it's told, wherever the point is, so a head
			// shot shifted over the head still read as a head shot (logs: eye 59.8 of 64.1, passed, "OUTSIDE cone", miss)
			if (std::fabs(dz) > 0.1f) {
				const Vector from = ours + Vector(0.f, 0.f, dz);
				if (!Engine::CanHitPlayer(point->record, 0, from, from + (landsAt - from) * 1.5f, point->hitboxIndex))
					return false;
			}
			m_rage_data->m_vecEyePos.z += dz;
			point->record->Apply(point->target->player);
			const float damage = GetDamage(point->target->player, landsAt, point->record, point->hitboxIndex);
			point->target->backup.Apply(point->target->player);
			m_rage_data->m_vecEyePos = ours;
			return damage >= need;
		};
		constexpr float CROUCH_EYE_DROP = 18.0f; // standing view offset 64 minus crouched 46
		// (Debug > Landing shots: the landing's eye holds are skipped, to measure the server's eye in the shot report)
		const auto* landingState = m_rage_data->m_pLocal->m_PlayerAnimState();
		const bool measuringLanding = g_Vars.misc.debug_landing_shots && landingState && landingState->m_bLand
			&& m_rage_data->m_pLocal->m_flDuckAmount() == 0.f;
		if (const auto* state = m_rage_data->m_pLocal->m_PlayerAnimState();
			state && !measuringLanding && std::abs(state->m_fDuckAmount - m_rage_data->m_pLocal->m_flDuckAmount()) > 0.05f
			// the server's pull only lowers the eye: ducking down (duck ahead of the pose) it fires from ours, so test 0 there
			&& !hitsFromEyeOffset((std::min)(0.f, (m_rage_data->m_pLocal->m_flDuckAmount() - state->m_fDuckAmount) * CROUCH_EYE_DROP))) {
			m_rage_data->m_bHeldForEye = true;
			return false;
		}

		// while the eye is pulled toward the head bone (landing animation, crouch) we know THAT the server pulls,
		// not how far: our copy of our own head bone differs from its (logged standing in a landing: eye 45.9 vs
		// unpulled 64.1, bullet 0.85 deg off; crouched: 42.4 vs 46, 0.34 deg off at 100% hit chance). Hold fire
		// ... unless the shot works from both ends: the server's eye is somewhere between our pulled eye and the unpulled
		// one, and a point both reach for enough damage is hit from either. Holding for the whole landing (up to half a
		// second) left us standing in the open (logs: "holding a kill ... eye 12 | eye 49.2 of 64.1", hit while waiting)
		const auto bothEyesHit = [&]() {
			const float unpulled = m_rage_data->m_pLocal->m_vecOrigin().z + m_rage_data->m_pLocal->m_vecViewOffset().z;
			return hitsFromEyeOffset(unpulled - m_rage_data->m_vecEyePos.z);
		};
		const float eyeHeight = m_rage_data->m_vecEyePos.z - m_rage_data->m_pLocal->m_vecOrigin().z;
		if (!measuringLanding && std::abs(eyeHeight - m_rage_data->m_pLocal->m_vecViewOffset().z) > EYE_PULL_TOLERANCE
			&& !bothEyesHit()) {
			m_rage_data->m_bHeldForEye = true;
			return false;
		}

		auto dist = (m_rage_data->m_pLocal->m_vecOrigin().Distance(point->target->player->m_vecOrigin()));
		auto meters = dist * 0.0254f;
		float flDistanceInFeet = round_to_multiple(meters * 3.281f, 5);

		int iHealth = point->target->player->m_iHealth();
		bool bOnLand = !(Engine::Prediction::Instance().GetFlags() & FL_ONGROUND) && m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND;


		if (bOnLand)
			return false;

		// the server can land a tick off from our prediction, and a crouched landing then fires from
		// the other eye height (logged: eye 46.0, bullet 2.06 deg / 19.4 units off, the 18-unit
		// crouch/stand gap), so hold fire for the first ticks on the ground
		constexpr int LAND_SETTLE_TICKS = 2;
		if ((m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND) && g_Vars.globals.m_iGroundTicks < LAND_SETTLE_TICKS)
			return false;

		// our anim state (its landing flag and bones, which the eye pull reads) only updates on a sent packet:
		// while choking it can miss a touchdown, or still show a landing the server has finished, so the
		// eye could be off by the landing dip. Hold fire until the next send refreshes it.
		// The landing flag outlives the dip by a long way (logs: still set 80 ticks after a 354 u/s landing, eye 64.0
		// of 64.1 unpulled), and holding for all of it cost 76 ticks on a standing target. So only while the eye
		// can differ: the first half second on the ground, or while our own eye is pulled right now.
		if (const auto* state = m_rage_data->m_pLocal->m_PlayerAnimState()) {
			constexpr int LAND_DIP_TICKS = 32; // shortcut: the dip's length is not measured, logs show no pull at 24 ticks; raise if landing shots miss by eye height
			const int choked = Interfaces::m_pClientState->m_nChokedCommands();
			const bool onGround = m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND;
			const float unpulled = m_rage_data->m_pLocal->m_vecOrigin().z + m_rage_data->m_pLocal->m_vecViewOffset().z;
			const bool dipping = state->m_bLand && (g_Vars.globals.m_iGroundTicks < LAND_DIP_TICKS || std::fabs(unpulled - start.z) > EYE_PULL_TOLERANCE);
			// our eye can read unpulled (64.0 of 64.1) while the server's landing pose pulls it down: shot 12.8 units low,
			// chest instead of head (logs: landing flag 1, 16 ticks on ground, anim duck 0). So test that dip too
			constexpr float LAND_DIP_PULL = 12.0f; // shortcut: from one log's 12.8 units, not measured; tune from more landing misses
			// not on the command after hide shots' own choke: our pose was fresh when it chose to choke, and the send forced
			// below made it choke again, so no shot went for the first half second of every landing
			const bool hideShotChoke = choked == 1 && m_rage_data->m_pCmd->command_number == s_hideShotChokeCommand + 1;
			if (!measuringLanding && !hideShotChoke && choked > 0 && onGround && (g_Vars.globals.m_iGroundTicks <= choked || dipping)
				&& !(bothEyesHit() && hitsFromEyeOffset((unpulled - LAND_DIP_PULL) - m_rage_data->m_vecEyePos.z))) {
				m_rage_data->m_bHeldForEye = true;
				// don't sit out the rest of the choke: send now, so the next command starts a packet with our pose fresh
				// and this hold (choked > 0) no longer applies. A head shot can never pass the 12-unit test, so with fake
				// lag every landing cost the full half second (logs, scout on a standing bot: "eye 39", "eye 42")
				// Not where the choke is the feature: fake walk, a held double tap charge
				if (m_rage_data->m_pSendPacket && !g_Vars.globals.Fakewalking && g_DoubleTap.charged == 0) {
					*m_rage_data->m_pSendPacket = true;
					Interfaces::FakeLag::Get()->EndCycle();
				}
				return false;
			}
		}
		auto ShouldHitchance = [&]() {
			// nospread enabled
			if (m_rage_data->m_flSpread == 0.0f || m_rage_data->m_flInaccuracy == 0.0f)
				return false;
			return true;
		};

		float hitchance = settingHitchance;

		// double tap's follow-up: the gun is ready early only for this short window, and the shot's recoil has just opened
		// the spread, so the full hit chance let the window pass (logs: 61% after 3 ticks of waiting, or no follow-up at all
		// before the charge rebuilt). Ask less of it, less still when it kills; never below 40% (or the setting, if lower)
		const int command = m_rage_data->m_pCmd->command_number;
		// (only that one shot: the window also follows teleports, air jumps and hand-backs, and outlasts a spray's 2nd bullet)
		const bool followUp = g_DoubleTap.followUp && command > g_DoubleTap.traceShotCommand && command <= g_DoubleTap.traceUntilCommand;
		if (followUp) {
			const bool lethal = point->damage >= point->target->player->m_iHealth();
			hitchance = (std::max)(hitchance * (lethal ? 0.7f : 0.85f), (std::min)(hitchance, 40.0f));
		}

		// a shot that kills now: ask 25% less of it, never below 60% (or the setting, if lower). Holding out for full hit
		// chance on a 17 hp enemy lost the duel to them; at 40% a scout set to 65 fired at 49-51% and missed half (logs:
		// 5 spread misses of 23 shots, all at ~50%)
		constexpr float LETHAL_HITCHANCE_FLOOR = 60.0f;
		const int targetHealth = point->target->player->m_iHealth();
		if (!followUp && targetHealth > 0 && point->damage >= targetHealth) // the follow-up has its own lethal rule
			hitchance = (std::max)(hitchance * 0.75f, (std::min)(hitchance, LETHAL_HITCHANCE_FLOOR));

		// a scout or AWP fired the tick its bolt is back, standing still, while the last shot's spread was still wearing
		// off: penalty 0.006 to 0.02 against 0.003 settled, 55 to 60% hit chance, and half of those missed (logs: 4 of 9).
		// Standing still the spread settles, so ask for 85% for a while after the bolt; past that the setting applies
		// again, so a shot that can't settle still goes. 10 ticks was too short: the scope coming back adds its own
		// penalty, still 0.0068 well past 10 ticks (logs: fired at 59% after "gun 65, hit chance 8")
		constexpr int SETTLE_TICKS = 24;
		constexpr float SETTLED_HITCHANCE = 85.0f;
		const int weaponId = m_rage_data->m_pWeapon->m_iItemDefinitionIndex();
		const bool boltSniper = weaponId == WEAPON_SSG08 || weaponId == WEAPON_AWP;
		// at or under accurate speed CS:GO adds no movement inaccuracy, so it settles as standing does (autostop holds us there)
		const float settleSpeed = 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
		const bool standing = (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND) && m_rage_data->m_pLocal->m_vecVelocity().Length2D() <= settleSpeed;
		// command numbers start over on a new connection: an older mark must not count as recent. Not with hit chance off
		const bool settling = command >= s_gunNotReadyCommand && command - s_gunNotReadyCommand <= SETTLE_TICKS;
		const bool automatic = g_Vars.rage.no_spread_fix && !point->target->own.ownHitchance;
		if (boltSniper && standing && !followUp && settling && settingHitchance > 0.0f && !automatic)
			hitchance = (std::max)(hitchance, SETTLED_HITCHANCE);
		// No spread fix takes its chances (the user: "it should still try and shoot at 0% hitchance"): only a better shot
		// coming holds it, or a wall that stops all of the cone
		constexpr float ANY_CHANCE = 0.0001f; // not 0, which skips the trace and its wall check
		if (automatic)
			hitchance = ANY_CHANCE;

		// we can hitchance them & check if accry boost is valid.
		if (hitchance > 0.0f && ShouldHitchance()) {
			// we cannot hitchance the player or no valid acrry boost then we failed hitchance.
			// a landing eye is off by +-2.5 units from shot to shot (when in its tick the server animates us; logs 2026-12-20,
			// 40 landings measured from two impacts). Ask the hit chance of the eye a band's edge up and down too, so a point
			// that only hits from the guessed eye waits or goes to the body instead of missing high or low
			constexpr float LANDING_EYE_ERROR = 2.5f;
			const bool landingEye = g_Vars.globals.m_iLandingEyeCommand == command;
			const Vector band(0.f, 0.f, LANDING_EYE_ERROR);
			const bool centre = Hitchance(point, start, hitchance * 0.01f) || (automatic && !point->coneBlocked);
			const float centreChance = point->hitchance; // the band's traces overwrite it; logs and the shot report show this one
			const bool bandHolds = !landingEye || !centre || automatic
				|| (Hitchance(point, start + band, hitchance * 0.01f) && Hitchance(point, start - band, hitchance * 0.01f));
			point->hitchance = centreChance;
			// a click of our own isn't held for a better moment, only until auto scope has the scope open (it opens on a failed
			// hit chance). A scope that shut for the bolt comes back by itself
			const bool scopeBack = local->m_bIsScoped() || local->m_bResumeZoom();
			m_rage_data->m_bHeldForBetter = automatic && !followUp && centre && (g_Vars.rage.auto_fire
				? BetterShotComing((std::max)(centreChance, 1.f), scopedOrScoping || scopeBack, targetDistance) : scopedOrScoping && !scopeBack);
			if (!centre || !bandHolds || m_rage_data->m_bHeldForBetter) {
				m_rage_data->m_bFailedHitchance = true;
				return false;
			}
		}

		m_rage_data->m_bFailedHitchance = false;
		return true;
	}

	// No spread fix: will the spread narrow enough, soon enough, to be worth holding this shot for
	bool C_Ragebot::BetterShotComing(float chance, bool scoped, float distance) {
		// a hold that outlasts every wait it can plan for isn't coming true (auto stop can't run, a scope that won't open)
		constexpr int LONGEST_HOLD = 48;
		static int heldSince = 0, heldLast = 0;
		const int command = m_rage_data->m_pCmd->command_number;
		if (command < heldLast || command - heldLast > 2)
			heldSince = command;
		if (command - heldSince > LONGEST_HOLD) {
			heldLast = command;
			return false;
		}

		C_CSPlayer* local = m_rage_data->m_pLocal;
		if (local->m_MoveType() != MOVETYPE_WALK)
			return false; // a ladder has its own spread, and nothing falls
		static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
		static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
		SpreadForecast forecast;
		forecast.air = GunSpread(local, m_rage_data->m_pWeapon, scoped, false);
		forecast.ground = GunSpread(local, m_rage_data->m_pWeapon, scoped, true);
		forecast.now = { local->m_vecVelocity().Length2D(), local->m_vecVelocity().z, Engine::Prediction::Instance()->GetAccuracyPenalty() };
		forecast.onGround = local->m_fFlags() & FL_ONGROUND;
		if (!forecast.onGround) {
			constexpr float FURTHER_THAN_WE_WAIT = 2048.f; // the longest wait falls about 1000 units
			const Vector feet = local->m_vecOrigin();
			CTraceFilterWorldAndPropsOnly filter;
			CGameTrace trace;
			Ray_t ray;
			ray.Init(feet, feet - Vector(0.f, 0.f, FURTHER_THAN_WE_WAIT), local->GetCollideable()->OBBMins(), local->GetCollideable()->OBBMaxs());
			Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
			forecast.height = trace.fraction * FURTHER_THAN_WE_WAIT;
		}
		forecast.hopping = g_Vars.globals.m_bJumpHeld;
		forecast.stops = m_rage_data->rbot->autostop_check && !g_Vars.globals.Fakewalking;
		forecast.distance = distance;
		forecast.neededHitchance = AIR_STOP_HITCHANCE;
		forecast.friction = sv_friction->GetFloat();
		forecast.stopSpeed = sv_stopspeed->GetFloat();
		forecast.accelerate = g_Vars.sv_accelerate->GetFloat();
		const bool wait = WorthWaiting(chance, m_rage_data->m_flInaccuracy + m_rage_data->m_flSpread,
			m_rage_data->m_pWeaponInfo->m_flCycleTime / forecast.ground.interval, [&] { return forecast.Next(); });
		if (wait)
			heldLast = command;
		return wait;
	}

	void C_Ragebot::Multipoint(C_CSPlayer* player, Engine::C_LagRecord* record, int side, std::vector<std::pair<Vector, bool>>& points, mstudiobbox_t* hitbox, mstudiohitboxset_t* hitboxSet, float& pointScale, int hitboxIndex) {
		auto boneMatrix = record->GetBoneMatrix();

		if (!hitbox || !boneMatrix)
			return;

		if (!hitboxSet)
			return;

		Vector center = (hitbox->bbmax + hitbox->bbmin) * 0.5f;
		Vector centerTrans = center.Transform(boneMatrix[hitbox->bone]);

		// the center of feet ain't optimal, we are adding a better point later.
		AddPoint(player, record, side, points,
			centerTrans,
			hitbox, hitboxSet, false
		);

		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return;

		bool using_dynamic{ false };

		if (hitboxIndex == HITBOX_STOMACH || hitboxIndex == HITBOX_PELVIS)
			using_dynamic = m_rage_data->rbot->body_point_scale <= 0;
		else
			using_dynamic = m_rage_data->rbot->point_scale <= 0;

		if (m_rage_data->m_pWeapon && hitbox->m_flRadius > 0.0f) {
			// the spread cone's radius at the hitbox: a point further out than radius - cone can miss the
			// hitbox on a spread roll inside the cone. Caps the configured scale too (logs: 80% heads missed
			// at 700+ units with the bullet 1.5 units off aim).
			const float spreadCone = Engine::Prediction::Instance()->GetSpread() + Engine::Prediction::Instance()->GetInaccuracy();
			const float coneRadius = centerTrans.Distance(m_rage_data->m_vecEyePos) * std::tan(spreadCone);
			const float safeScale = Math::Clamp((hitbox->m_flRadius - coneRadius) / hitbox->m_flRadius, 0.0f, 0.91f);
			pointScale = using_dynamic ? safeScale : std::fmin(pointScale, safeScale);
		}

		/*
		if( pointScale <= 0.0f )
			return;*/

		if (hitbox->m_flRadius <= 0.0f) {
			if (hitboxIndex == HITBOX_RIGHT_FOOT || hitboxIndex == HITBOX_LEFT_FOOT) {
				float d1 = (hitbox->bbmin.z - center.z) * 0.425f;

				if (hitboxIndex == HITBOX_LEFT_FOOT)
					d1 *= -1.f;

				// optimal point for feet
				AddPoint(player, record, side, points,
					Vector(center.x, center.y, center.z + d1).Transform(boneMatrix[hitbox->bone]),
					hitbox, hitboxSet, true
				);

				if (m_rage_data->rbot->mp_hitboxes_feets) {
					// toe
					AddPoint(player, record, side, points,
						Vector(((hitbox->bbmax.x - center.x) * pointScale) + center.x, center.y, center.z).Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);

					// heel
					AddPoint(player, record, side, points,
						Vector(((hitbox->bbmin.x - center.x) * pointScale) + center.x, center.y, center.z).Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);
				}
			}
		}
		else {
			float r = hitbox->m_flRadius * pointScale;

			// side points across our line of sight, so they sit on the edges we can see (solace)
			const Vector toTarget = centerTrans - m_rage_data->m_vecEyePos;
			const Vector viewRight = toTarget.Cross(Vector(0.f, 0.f, 1.f)).Normalized();
			const auto addSides = [&](const Vector& base, float offset) {
				// a spread cone wider than the box clamps the scale to 0: both sides would be the base point again
				if (offset < 0.5f)
					return;
				AddPoint(player, record, side, points, base + viewRight * offset, hitbox, hitboxSet, true);
				AddPoint(player, record, side, points, base - viewRight * offset, hitbox, hitboxSet, true);
			};

			if (hitboxIndex == HITBOX_HEAD && !m_rage_data->m_bDelayedHeadAim) {
				addSides(hitbox->bbmax.Transform(boneMatrix[hitbox->bone]), r);

				//Interfaces::m_pDebugOverlay->AddTextOverlay( front.Transform( boneMatrix[ hitbox->bone ] ), Interfaces::m_pGlobalVars->interval_per_tick * 2, "front" );

				if (m_rage_data->rbot->mp_hitboxes_head) {
					constexpr float rotation = 0.70710678f;

					// ok, this looks ghetto as shit but we have to clamp these to not have these be off too much
					pointScale = std::clamp<float>(pointScale, 0.1f, 0.95f);
					r = hitbox->m_flRadius * pointScale;

					// top/back 45 deg.
					// this is the best spot to shoot at (when peeking, when RESOLVED XD!)
					AddPoint(player, record, side, points,
						Vector(hitbox->bbmax.x + (rotation * r), hitbox->bbmax.y + (-rotation * r), hitbox->bbmax.z).Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);

					//Interfaces::m_pDebugOverlay->AddTextOverlay( Vector( hitbox->bbmax.x + ( rotation * r ), hitbox->bbmax.y + ( -rotation * r ), hitbox->bbmax.z ).Transform( boneMatrix[ hitbox->bone ] ), Interfaces::m_pGlobalVars->interval_per_tick * 2, "front" );

					// ok, this looks ghetto as shit but we have to clamp these to not have these be off too much
					pointScale = std::clamp<float>(pointScale, 0.1f, 0.95f);
					r = hitbox->m_flRadius * pointScale;

					Vector back{ center.x, hitbox->bbmax.y - r, center.z };
					AddPoint(player, record, side, points,
						back.Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);
				}
			}

			else if (hitboxIndex == HITBOX_STOMACH || hitboxIndex == HITBOX_PELVIS) {
				if (m_rage_data->rbot->mp_hitboxes_stomach) {
					Vector back{ center.x, hitbox->bbmax.y - r, center.z };
					AddPoint(player, record, side, points,
						back.Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);

					addSides(centerTrans, r);
				}
			}

			else if (hitboxIndex == HITBOX_LOWER_CHEST || hitboxIndex == HITBOX_CHEST || hitboxIndex == HITBOX_UPPER_CHEST) {
				if (m_rage_data->rbot->mp_hitboxes_chest) {
					Vector back{ center.x, hitbox->bbmax.y - r, center.z };
					AddPoint(player, record, side, points,
						back.Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);
					addSides(centerTrans, r);
				}
			}
			else if (hitboxIndex == HITBOX_RIGHT_THIGH || hitboxIndex == HITBOX_LEFT_THIGH) {
				if (m_rage_data->rbot->mp_hitboxes_legs) {

					Vector half_bottom{ hitbox->bbmax.x - (hitbox->m_flRadius * 0.5f), hitbox->bbmax.y, hitbox->bbmax.z };
					AddPoint(player, record, side, points,
						half_bottom.Transform(boneMatrix[hitbox->bone]),
						hitbox, hitboxSet, true
					);
				}
			}
		}
	}

	bool IsBadReadPtrAlt(void* p)
	{
		MEMORY_BASIC_INFORMATION mbi = { 0 };
		if (::VirtualQuery(p, &mbi, sizeof(mbi)))
		{
			DWORD mask = (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY);
			bool b = !(mbi.Protect & mask);
			// check the page is not a guard page
			if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) b = true;

			return b;
		}
		return true;
	}

	// a point's damage from `eye` with the shot-time wall check: the hitscan's own number when the line is clear,
	// otherwise traced through the walls and scaled for the body part (the hitscan has said 76 through a wall that
	// left 23, and early stop braked for enemies across the map that way)
	float C_Ragebot::WallCheckedDamage(C_AimPoint* point, const Vector& eye) {
		CGameTrace wallCheck;
		CTraceFilterWorldAndPropsOnly worldOnly;
		Autowall::TraceLine(eye, point->position, MASK_SHOT_HULL, &worldOnly, &wallCheck);
		if (wallCheck.fraction >= 1.f)
			return point->damage;
		if (!m_rage_data->rbot->autowall)
			return 0.f;
		const float carried = Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, eye, point->position);
		return carried > 0.f ? Autowall::ScaleDamage(point->target->player, carried, m_rage_data->m_pWeaponInfo->m_flArmorRatio, point->hitgroup) : 0.f;
	}

	// early stop: how long after the look-ahead last saw a shot we keep creeping toward it at accurate speed (~0.4 s)
	constexpr int EARLY_CREEP_TICKS = 24;

	void C_Ragebot::NoteStop(bool early) {
		const int command = m_rage_data->m_pCmd->command_number;
		const float speed = g_Vars.globals.m_vecUnpredictedVel.Length2D();
		if (!m_rage_data->m_iStopStart) {
			m_rage_data->m_iStopStart = command;
			m_rage_data->m_iStopAccurate = 0;
			m_rage_data->m_flStopSpeed = speed;
			m_rage_data->m_bStopEarly = early;
			m_rage_data->m_flStopBestDamage = 0.f;
			m_rage_data->m_iStopCreep = 0;
		}
		m_rage_data->m_iStopLast = command;
		const float accurate = 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
		if (!m_rage_data->m_iStopAccurate && speed <= accurate) {
			m_rage_data->m_iStopAccurate = command;
			m_rage_data->m_vecEarlyReached = m_rage_data->m_vecEyePos;
		}
	}

	static BodyWait s_bodyWait;

	// Will a body centre that kills be in reach within a wait, the way we both move now? Along the line only (cover, not
	// their pose), so it can look past the pose of the record we aim at. Ours at accurate speed: the auto stop brakes to it
	bool C_Ragebot::BodyShowsSoon(const C_AimTarget& target, const std::vector<C_AimPoint>& points) {
		auto& info = m_rage_data->m_pWeaponInfo;
		const float accurate = 0.33f * (m_rage_data->m_pLocal->m_bIsScoped() ? info->m_flMaxSpeed2 : info->m_flMaxSpeed);
		Vector ours = m_rage_data->m_pLocal->m_vecVelocity();
		ours.z = 0.f;
		const float speed = ours.Length2D();
		if (speed > accurate)
			ours *= accurate / speed;
		const Vector theirs = target.record->m_vecVelocity;
		if (ours.Length() < 5.f && theirs.Length() < 5.f)
			return false; // nobody moves: nothing new comes into view
		// a lag breaker is shootable for a few ticks a packet: the wait would eat them. A copy moved ahead already has the
		// movement we'd add below
		if (target.record->m_bTeleportDistance || target.record->m_bExtrapolated)
			return false;
		// an old record is gone within the wait, and the newer ones already showed no body
		auto history = Engine::LagCompensation::Get()->GetLagData(target.player->EntIndex());
		if (!history.IsValid() || history->m_History.empty()
			|| target.record->m_flSimulationTime != history->m_History.front().m_flSimulationTime)
			return false;
		const int sincePacket = TIME_TO_TICKS(Interfaces::m_pEngine->GetLastTimeStamp()
			- Engine::RanOnServer(target.record->m_flSimulationTime, target.record->m_flRealTime));

		const float health = float(target.player->m_iHealth());
		const auto kills = [&](const Vector& eye, const Vector& spot, int hitbox) {
			if (!m_rage_data->rbot->autowall) {
				CGameTrace trace;
				CTraceFilterWorldAndPropsOnly cover;
				Autowall::TraceLine(eye, spot, MASK_SHOT_HULL, &cover, &trace);
				if (trace.fraction < 1.f)
					return false;
			}
			const float carried = Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, eye, spot);
			return carried > 0.f && Autowall::ScaleDamage(target.player, carried, info->m_flArmorRatio, convert_hitbox_to_hitgroup(hitbox)) >= health;
		};
		for (const int ticks : { BodyWait::MAX_TICKS / 2, BodyWait::MAX_TICKS }) {
			const float ahead = ticks * Interfaces::m_pGlobalVars->interval_per_tick;
			const Vector eye = m_rage_data->m_vecEyePos + ours * ahead;
			const Vector moved = theirs * TICKS_TO_TIME(BodyWait::PacketTicks(ticks, sincePacket, target.record->m_iLaggedTicks));
			for (const C_AimPoint& p : points) {
				const bool body = p.hitboxIndex == HITBOX_PELVIS || p.hitboxIndex == HITBOX_STOMACH
					|| p.hitboxIndex == HITBOX_LOWER_CHEST || p.hitboxIndex == HITBOX_CHEST;
				if (!p.center || !body)
					continue;
				// clear of cover already: a teammate or an arm is what stops the bullet, and moving on won't change that
				if (kills(eye, p.position + moved, p.hitboxIndex) && !kills(m_rage_data->m_vecEyePos, p.position, p.hitboxIndex))
					return true;
			}
		}
		return false;
	}

	bool C_Ragebot::SetupTargets() {
		m_rage_data->m_targets.clear();
		m_rage_data->m_aim_points.clear();
		m_rage_data->m_aim_data.clear();
		m_rage_data->m_pBestTarget = nullptr;

		for (int idx = 1; idx <= Interfaces::m_pGlobalVars->maxClients; ++idx) {
			auto player = C_CSPlayer::GetPlayerByIndex(idx);
			if (!player || player == m_rage_data->m_pLocal || player->IsDead() || player->m_bGunGameImmunity() || player->IsTeammate(m_rage_data->m_pLocal))
				continue;

			const players::Settings own = players::For(idx);
			if (own.friendly)
				continue;

			if (!player->IsDormant())
				GeneratePoints(player, own, m_rage_data->m_targets, m_rage_data->m_aim_points);
		}

		if (m_rage_data->m_targets.empty())
			return false;

		if (m_rage_data->m_aim_points.empty()) {

			for (auto& target : m_rage_data->m_targets)
				target.backup.Apply(target.player);

			return false;
		}

		// early stop: where we'd stand if we braked from this tick on; a target worth shooting from there means braking
		// now, so we are already slow when they show. Exactly there: it used to add three ticks of travel at full speed,
		// a spot braking never reaches, so it braked for targets only visible from past where we stop (logs: 13 and 17
		// ticks of braking, "no shot", twice in a row)
		Vector aheadEye;
		bool lookAhead = false;
		bool stoppedDucked = false; // ducked at the stop spot (the weapon's inaccuracy there, its shot penalty worn off)
		{
			C_CSPlayer* local = m_rage_data->m_pLocal;
			const Vector velocity = local->m_vecVelocity();
			const float speed = velocity.Length2D();
			const float accurate = 0.33f * (local->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
			if (m_rage_data->rbot->autostop_check && (m_rage_data->rbot->autostop_modes & Interfaces::AUTOSTOP_EARLY)
				&& !g_Vars.globals.Fakewalking
				&& (local->m_fFlags() & FL_ONGROUND) && speed > accurate) {
				static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
				static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
				const float interval = Interfaces::m_pGlobalVars->interval_per_tick;
				// shortcut: surface friction taken as 1 (normal ground); ice or mud would brake further or shorter
				const float distance = BrakeDistance(speed, accurate, sv_friction->GetFloat(), sv_stopspeed->GetFloat(),
					g_Vars.sv_accelerate->GetFloat(), 1.f, interval, local->GetMaxSpeed());
				// where the body stops, swept as the body (a thin line from the eye slipped past corners the body hits,
				// and checked from a spot we never reached); lifted a step's height so a stair or kerb doesn't stop it
				const Vector direction(velocity.x / speed, velocity.y / speed, 0.f);
				const Vector step(0.f, 0.f, 18.f);
				auto collidable = local->GetCollideable();
				CTraceFilterWorldOnly filter;
				CGameTrace trace;
				Ray_t ray;
				const Vector from = local->m_vecOrigin() + step;
				ray.Init(from, from + direction * distance, collidable->OBBMins(), collidable->OBBMaxs() - step);
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
				aheadEye = m_rage_data->m_vecEyePos + (trace.endpos - from);
				// braking early only pays if the gun can fire once we're slow: a scout or AWP still cycling its bolt would
				// stop us in the open with nothing to shoot back (logs: early stops then hit, "gun not ready" 79 ticks).
				// Braking takes about the brake distance at the average of start and end speed
				const float curtime = TICKS_TO_TIME(local->m_nTickBase() - g_DoubleTap.charged); // a held charge: the server's clock
				const float gunReady = (std::max)(m_rage_data->m_pWeapon->m_flNextPrimaryAttack(), local->m_flNextAttack());
				const float brakeTime = distance / (std::max)((speed + accurate) * 0.5f, 1.f);
				lookAhead = Interfaces::m_pGlobalVars->realtime >= m_rage_data->m_flEarlyQuietUntil
					&& gunReady - curtime <= brakeTime + interval;

				// the game's crouched inaccuracy follows the ducking flag; the scope at the stop spot is per target (reachable)
				stoppedDucked = local->m_fFlags() & FL_DUCKING;
			}
		}

		// every target's player checked once here: the points below only point at these. Checking each point's player
		// inside the target loop was a system call per point per target (about 3,800 a tick with 8 targets)
		for (auto& target : m_rage_data->m_targets) {
			if (!target.player || target.player == (void*)0xDDDDDDDD || IsBadReadPtrAlt(target.player)) {
				m_rage_data->m_targets.clear();
				m_rage_data->m_aim_points.clear();
				return false;
			}
		}
		// the early stop look-ahead's time budget, for all targets together: started per target, 5 enemies behind cover
		// cost 10 ms and more of a 15.6 ms tick
		// Probe time only: a clock from before the target loop counted every target's main scan too, and with a few
		// enemies on screen it ran out before the first probe
		constexpr double PROBE_BUDGET_MS = 3.0;
		double probeSpentMs = 0.0;

		for (auto& target : m_rage_data->m_targets) {
			std::vector<C_AimPoint> tempPoints;

			for (auto& point : m_rage_data->m_aim_points) {
				if (!point.target || !point.target->player || point.target->player == (void*)0xDDDDDDDD) {
					m_rage_data->m_targets.clear();
					m_rage_data->m_aim_points.clear();
					return false;
				}
				if (point.target->player->EntIndex() == target.player->EntIndex())
					tempPoints.emplace_back(point);
			}

			if (!tempPoints.empty()) {
				target.record->Apply(target.player);

				// safe points only, for this player: with none of those they are no target, and don't hold up the others
				const auto allowed = [&](const C_AimPoint& p) { return !target.own.forceSafe || p.safe; };

				// scan all valid points
				for (size_t i = 0u; i < tempPoints.size(); ++i)
					ScanPoint(&tempPoints.at(i));

				// nothing on this target is worth a shot from here: would its centre points be, from where braking leaves us?
				// every other command: the latch below holds the brake 6 ticks, so this halves the probe cost for nothing
				if (lookAhead && !m_rage_data->m_bEarlyStop && (m_rage_data->m_pCmd->command_number & 1) == 0) {
					const int health = std::clamp(target.player->m_iHealth(), 0, 100);
					const auto worthIt = [&](const C_AimPoint& p) { return allowed(p) && (p.damage >= MinDamage(health, p) || p.damage >= health); };
					// the look-ahead is a prediction: it brakes only for a clear shot, 5% over what is needed. One that just
					// made it (100 on a lethal-only scout) read just under from the real spot and braked us for nothing
					// edge points need more: they sit on the hitbox's rim, and from the spot we really stop at one that just
					// cleared read under the need (logs: look-ahead 107 for a 100 need, no shot, hit while stopped)
					const auto clearAhead = [&](const C_AimPoint& p) {
						const float margin = p.center ? 1.05f : 1.15f;
						return allowed(p) && (p.damage >= MinDamage(health, p) * margin || p.damage >= health * margin);
					};
					// Braking early only pays when the shot it sets up can be taken. If the weapon's hit chance is out of
					// reach from the look-ahead spot even standing still (too far for this gun, a sniper unscoped with
					// auto scope off), we would brake in the open for a shot that never comes: keep moving, and the
					// normal stop takes over once they are shootable.
					const auto reachable = [&](C_AimPoint& p) {
						// a sniper that auto scope will have scoped by then counts as scoped: not an auto sniper close up
						auto& info = m_rage_data->m_pWeaponInfo; // its -> is not const
						const auto self = m_rage_data->m_pLocal;
						bool movingThere = false;
						float duckThere = 0.f;
						StopSpotState(m_rage_data->rbot, self->m_flDuckAmount(), movingThere, duckThere);
						// from the stop spot, not from here (the 60 ft auto sniper rule is a distance)
						const Vector stopSpot = aheadEye - self->m_vecViewOffset();
						const bool scopedThere = m_rage_data->m_pWeapon->m_weaponMode() != 0
							|| WillAutoScope(m_rage_data->rbot, m_rage_data->m_pWeapon, info->m_iWeaponType, true, duckThere,
								movingThere, stopSpot.Distance(target.player->m_vecOrigin()));
						const float stoppedInaccuracy = (stoppedDucked || duckThere > 0.5f)
							? (scopedThere ? info->m_flInaccuracyCrouchAlt : info->m_flInaccuracyCrouch)
							: (scopedThere ? info->m_flInaccuracyStandAlt : info->m_flInaccuracyStand);
						const float chance = SettingHitchance(m_rage_data->rbot, m_rage_data->m_pWeapon, scopedThere, target.own);
						const float moving = m_rage_data->m_flInaccuracy;
						if (chance <= 0.f || m_rage_data->m_flSpread == 0.f || moving == 0.f) // no hit chance set, or no spread
							return true;
						m_rage_data->m_flInaccuracy = (std::min)(moving, stoppedInaccuracy);
						const bool can = Hitchance(&p, aheadEye, chance * 0.01f);
						m_rage_data->m_flInaccuracy = moving;
						return can;
					};
					if (std::none_of(tempPoints.begin(), tempPoints.end(), worthIt)) {
						const Vector eye = m_rage_data->m_vecEyePos;
						m_rage_data->m_vecEyePos = aheadEye;
						// every point from the stop spot, not only the centres (FamilyHook re-runs its whole scan there): a
						// peek that first shows an edge of the head or a shoulder braked only once a centre was clear, a few
						// ticks late. Centres first; the rest within a time budget, since each probe is a wall trace
						std::vector<const C_AimPoint*> order;
						order.reserve(tempPoints.size());
						for (const auto& p : tempPoints)
							if (p.center)
								order.push_back(&p);
						for (const auto& p : tempPoints)
							if (!p.center)
								order.push_back(&p);
						for (const C_AimPoint* candidate : order) {
							// centres get twice the budget: they are the probes that matter most
							if (probeSpentMs > (candidate->center ? 2.0 * PROBE_BUDGET_MS : PROBE_BUDGET_MS))
								break;
							const auto probeBegin = std::chrono::steady_clock::now();
							C_AimPoint probe = *candidate;
							ScanPoint(&probe);
							if (probe.damage > 1.f)
								probe.damage = WallCheckedDamage(&probe, aheadEye);
							const bool worthBraking = clearAhead(probe) && reachable(probe);
							probeSpentMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - probeBegin).count();
							if (worthBraking) {
								m_rage_data->m_bEarlyStop = true;
								m_rage_data->m_iEarlyTarget = target.player->EntIndex();
								m_rage_data->m_flEarlyDamage = probe.damage;
								m_rage_data->m_vecEarlyHeading = m_rage_data->m_pLocal->m_vecVelocity();
								if (!m_rage_data->m_iStopStart)
									m_rage_data->m_vecEarlySpot = aheadEye;
								break;
							}
						}
						m_rage_data->m_vecEyePos = eye;
					}
				}

				target.backup.Apply(target.player);

				std::vector<C_AimPoint> finalPoints;

				if (!finalPoints.empty())
					finalPoints.clear();

				int hp = target.player->m_iHealth();

				for (auto& p : tempPoints) {
					if (p.damage > 1.0f && allowed(p)) {
						if (!p.isHead) {
							if (p.damage >= hp) {
								p.isLethal = true;
								target.hasLethal = true;
							}

							target.onlyHead = false;
						}

						if (p.center) {
							target.hasCenter = true;
						}

						// is this point valid? fuck yeah, let's push back
						finalPoints.push_back(p);
						continue;
					}
				}

				const int yawMode = target.record->m_iResolverMode;
				const bool yawGuessed = !target.record->m_bResolved && yawMode != Engine::RESOLVE_WALK // (a runner's LBY is their real)
					&& (yawMode == Engine::RESOLVE_PATTERN || Engine::CResolver::IsGuess(yawMode));
				// (safe points only: the probe can't tell whether the body point will be safe)
				if (m_rage_data->rbot->body_aim_if_lethal && BodyWait::Hurt(hp) && yawGuessed && !target.hasLethal && !finalPoints.empty()
					&& !target.own.forceSafe && !g_Vars.rage.force_safe_point.enabled
					&& (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND) && m_rage_data->m_pLocal->CanShoot()
					&& s_bodyWait.Left(target.player->EntIndex(), m_rage_data->m_pCmd->command_number))
					target.bodySoon = BodyShowsSoon(target, tempPoints);

				// don't even bother adding an entry if there are no valid aimpoints
				if (!finalPoints.empty()) {
					target.points = finalPoints;

					// add a valid entry
					m_rage_data->m_aim_data.emplace_back(target);
				}
			}
		}

		m_rage_data->m_aim_points.clear();

		// latched: as we slow the look-ahead spot pulls back and can lose them for a tick; letting go then speeds us up
		// again (logs: 9 ticks to accurate speed instead of 5), so the brake holds 6 ticks past the last sighting
		const int command = m_rage_data->m_pCmd->command_number;
		if (m_rage_data->m_bEarlyStop)
			m_rage_data->m_iEarlyLast = command;
		// command numbers start over on a new connection: a latch from the old one must not count as recent
		// and only while still too fast to shoot: once slowed to accurate speed with nothing to shoot, the brake lets go
		// (the normal stop takes over when they show) instead of standing for the rest of the latch
		const float accurateSpeed = 0.33f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2
			: m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
		const bool stillFast = m_rage_data->m_bEarlyStop || m_rage_data->m_pLocal->m_vecVelocity().Length2D() > accurateSpeed;
		const bool earlyStopOn = m_rage_data->rbot->autostop_check && !g_Vars.globals.m_bJumpHeld
			&& !(g_Vars.rage.no_spread_fix && m_rage_data->m_flInaccuracy == 0.0f) // spread off: nothing to slow down for
			&& (m_rage_data->rbot->autostop_modes & Interfaces::AUTOSTOP_EARLY) && (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND);
		const int sinceSighting = m_rage_data->m_iEarlyLast && command >= m_rage_data->m_iEarlyLast ? command - m_rage_data->m_iEarlyLast : INT_MAX;
		if (sinceSighting <= 6 && stillFast && earlyStopOn) {
			// never ducked: the look-ahead judged the shot from the standing eye, with nobody in sight yet
			Interfaces::Movement::Get()->RageStop(m_rage_data->rbot->autostop_modes & ~Interfaces::AUTOSTOP_DUCK);
			NoteStop(true);
		}
		// slowed to accurate speed with them not yet in sight: creep on at that speed instead of letting go. Letting go
		// sped us up again, so the normal stop had to brake a second time when they showed; and the look-ahead stops us
		// a couple of units short of where we would see them (logs: "slowed 2 units from the spot it checked", 9 ticks
		// of braking, no shot). Creeping, we walk out into the peek already accurate and shoot on the tick they show.
		// Never standing or crouched here: that is the stop the shot asks for, not the walk to it
		// Only still moving the way we were when it braked (not toward the spot it checked: we reach it, and creeping
		// stopped there), and not after a shot: backing off or auto peek walking us back stay at full speed
		// (any speed: a hair over accurate let one full-input tick through, and the walk sped up from there)
		else if (sinceSighting <= EARLY_CREEP_TICKS && earlyStopOn && !g_Vars.globals.WasShootingInPeek
			&& m_rage_data->m_pLocal->m_vecVelocity().Dot(m_rage_data->m_vecEarlyHeading) > 0.f) {
			Interfaces::Movement::Get()->RageStop(m_rage_data->rbot->autostop_modes & ~(Interfaces::AUTOSTOP_FULL | Interfaces::AUTOSTOP_DUCK));
			// the creep is part of the early stop (counted in its log); it doesn't open one of its own (audit)
			if (m_rage_data->m_iStopStart) {
				NoteStop(true);
				++m_rage_data->m_iStopCreep;
			}
		}

		if (m_rage_data->m_aim_data.empty()) {
			for (auto& target : m_rage_data->m_targets)
				target.backup.Apply(target.player);

			return false;
		}

		SelectBestTarget();

		if (m_rage_data->m_pBestTarget && !m_rage_data->m_aim_points.empty())
			return true;

		// backup targets
		for (auto& target : m_rage_data->m_targets)
			target.backup.Apply(target.player);

		return false;
	}

	// A best point that failed its shot-time checks (the wall re-trace or the spread rays) sits out for 16 commands, that
	// hitbox only: the same point used to win again every tick with nothing fired, while the target's other points (a
	// clear head) were never tried, and the spread block stopped the whole target
	static int s_failedHitbox[65] = {};
	static int s_failedUntil[65] = {};
	static bool FailedLately(int player, int hitbox, int command) {
		return s_failedHitbox[player] == hitbox && command < s_failedUntil[player]
			&& command > s_failedUntil[player] - 64; // a reconnect resets the command count
	}

	static ConeRound s_coneRound;
	static bool HadItsTurn(int player, const C_AimPoint& point, int command) {
		return s_coneRound.Had(player, point.index, command, s_hideShotChokeCommand);
	}

	// A priority target whose hit chance kept failing for half a second steps back behind the others for a second: it
	// outranks everyone, so out of reach for this gun it kept every other enemy from being shot for as long as it was in view
	struct PriorityWait { int fails = 0, last = 0, steppedBackAt = 0; };
	static PriorityWait s_priorityWait[65];
	static void NotePriorityFail(int player, int command) {
		constexpr int GIVE_UP_FAILS = 32, NEW_WAIT_GAP = 8;
		auto& wait = s_priorityWait[player];
		if (command - wait.last > NEW_WAIT_GAP || command < wait.last)
			wait.fails = 0;
		wait.last = command;
		if (++wait.fails >= GIVE_UP_FAILS) {
			wait.fails = 0;
			wait.steppedBackAt = command;
		}
	}
	static bool SteppedBack(int player, int command) {
		constexpr int STEP_BACK_TICKS = 64;
		const int at = s_priorityWait[player].steppedBackAt;
		return at && command >= at && command - at <= STEP_BACK_TICKS;
	}

	void C_Ragebot::SelectBestTarget()
	{
		if (m_rage_data->m_aim_data.empty())
			return;

		auto CheckTargets = [&](C_AimTarget* a, C_AimTarget* b) -> bool {
			if (!a || !b)
				goto fuck_yeah;

			switch (m_rage_data->rbot->target_selection) {
			case SELECT_HIGHEST_DAMAGE: {
				// the best single shot on each, a kill ahead of any non-kill. Summed over all points (as before) the
				// target with the most visible points won, whatever each shot was worth
				const auto bestShot = [](const C_AimTarget* target) {
					float best = 0.f;
					// (a jumper's body goes before the head: score the shot they'd get)
					const bool body = target->airBody && std::any_of(target->points.begin(), target->points.end(), [](const C_AimPoint& p) { return p.isBody; });
					for (const auto& p : target->points)
						if (!body || !p.isHead)
							best = std::max(best, p.damage);
					return best >= float(target->player->m_iHealth()) ? 1000.f + best : best;
				};
				return bestShot(a) > bestShot(b);
			}
			case SELECT_FOV: {
				float fovToFirstTarget, fovToSecondTarget;

				auto first = a->player->WorldSpaceCenter();
				auto second = b->player->WorldSpaceCenter();

				fovToFirstTarget = Math::GetFov(m_rage_data->m_pCmd->viewangles, m_rage_data->m_vecEyePos, first);
				fovToSecondTarget = Math::GetFov(m_rage_data->m_pCmd->viewangles, m_rage_data->m_vecEyePos, second);

				return fovToFirstTarget < fovToSecondTarget;
				break;
			}
			case SELECT_LOWEST_HP:
				return a->player->m_iHealth() <= b->player->m_iHealth(); break;
			case SELECT_LOWEST_DISTANCE:
				return a->player->m_vecOrigin().Distance(m_rage_data->m_pLocal->m_vecOrigin()) <= b->player->m_vecOrigin().Distance(m_rage_data->m_pLocal->m_vecOrigin()); break;
			case SELECT_LOWEST_PING:
				return (*Interfaces::m_pPlayerResource.Xor())->GetPlayerPing(a->player->EntIndex()) <= (*Interfaces::m_pPlayerResource.Xor())->GetPlayerPing(b->player->EntIndex());
				break;
			}
		fuck_yeah:
			// this might not make sense to you, but it actually does.
			return (a != nullptr || (a != nullptr && b != nullptr && a == b)) ? true : false;
		};

		// RunHitscan would skip every point of some: with anyone else to shoot, those don't hold up the rest
		// (a stepped back priority target too: the last target or the closest, he would hold them up without his priority)
		const auto shootable = [&](const C_AimTarget& data) {
			if (data.own.priority && SteppedBack(data.player->EntIndex(), m_rage_data->m_pCmd->command_number))
				return false;
			return std::any_of(data.points.begin(), data.points.end(), [&](const C_AimPoint& p) {
				const int player = data.player->EntIndex(), command = m_rage_data->m_pCmd->command_number;
				return (p.safe || !g_Vars.rage.force_safe_point.enabled) && !FailedLately(player, p.hitboxIndex, command)
					&& (data.own.priority || !HadItsTurn(player, p, command)); // priority keeps its place (NotePriorityFail)
			});
		};
		const bool anyShootable = std::any_of(m_rage_data->m_aim_data.begin(), m_rage_data->m_aim_data.end(), shootable);

		// a player with priority goes ahead of everyone without it, the last target included
		const bool priorityHere = std::any_of(m_rage_data->m_aim_data.begin(), m_rage_data->m_aim_data.end(),
			[&](const C_AimTarget& data) { return data.own.priority && (shootable(data) || !anyShootable); });
		const auto outranked = [&](const C_AimTarget& data) { return (priorityHere && !data.own.priority) || (anyShootable && !shootable(data)); };

		// we stay on the player we last shot only while he is still among those we can hit. Before, a last target
		// who had gone behind cover made every other enemy get skipped until he died
		int sticky = 0;
		for (const auto& data : m_rage_data->m_aim_data)
			if (!data.points.empty() && !outranked(data) && data.player->EntIndex() == m_rage_data->m_iLastTarget)
				sticky = m_rage_data->m_iLastTarget;

		for (auto& data : m_rage_data->m_aim_data) {
			// this should never happen, just to be extra safe.
			if (data.points.empty() || outranked(data))
				continue;

			const bool isSticky = sticky && data.player->EntIndex() == sticky;
			if (!m_rage_data->m_pBestTarget || isSticky || (!sticky && CheckTargets(&data, m_rage_data->m_pBestTarget))) {
				m_rage_data->m_pBestTarget = &data;
				m_rage_data->m_aim_points = data.points;
				if (isSticky)
					break;
			}
		}

	}

	std::pair<bool, C_AimPoint> C_Ragebot::RunHitscan() {
		m_rage_data->m_vecEyePos = g_Vars.globals.m_vecFixedEyePosition;
		m_rage_data->m_scanStart = std::chrono::steady_clock::now();
		m_rage_data->m_iScannedPoints = 0;


		if (!SetupTargets()) {
			m_rage_data->m_iReadyCommand = 0;
			m_rage_data->m_iWaitGun = m_rage_data->m_iWaitSpeed = m_rage_data->m_iWaitHitchance = m_rage_data->m_iWaitEye = m_rage_data->m_iWaitBody = 0;
			return { false, C_AimPoint() };
		}


		//for( auto& p : m_rage_data->m_aim_points ) {
		//	Interfaces::m_pDebugOverlay->AddBoxOverlay( p.position, Vector( -0.7, -0.7, -0.7 ), Vector( 0.7, 0.7, 0.7 ), QAngle( ), 0, 255, 255, 255, Interfaces::m_pGlobalVars->interval_per_tick * 2 );
		//}




		C_AimPoint* bestPoint = nullptr;
		// the pelvis sits on the origin, so a wrong yaw guess moves it least, then the stomach; the chest swings with the
		// body (logs, guessed yaws without spread and wall misses: stomach and pelvis hit 113 of 123, chest 40 of 48)
		const auto steadiness = [](const C_AimPoint& p) { return p.hitboxIndex == HITBOX_PELVIS ? 2 : p.hitboxIndex == HITBOX_STOMACH ? 1 : 0; };
		const bool forceSafe = g_Vars.rage.force_safe_point.enabled;
		const bool preferSafe = g_Vars.rage.prefer_safe.enabled;
		const int scanCommand = m_rage_data->m_pCmd->command_number;
		auto& listed = m_rage_data->m_aim_points;
		const auto canTry = [&](const C_AimPoint& p) {
			return p.damage >= 1.f && (!forceSafe || p.safe) && !FailedLately(p.target->player->EntIndex(), p.hitboxIndex, scanCommand);
		};
		// worth shooting at all
		const auto usable = [&](const C_AimPoint& point) {
			const int health = point.target->player->m_iHealth();
			return point.damage >= health || point.damage >= MinDamage(health, point);
		};
		// a centre goes before edges, which a resolver a little off misses: an edge takes the shot only when
		// it kills, or can shoot, and the centre can't, when only the centre is behind a wall, or for clearly more damage.
		// (The last point used to win on equal damage, and the edges come last)
		const auto worth = [&](const C_AimPoint& point) { return point.damage >= point.target->player->m_iHealth() ? 2 : usable(point) ? 1 : 0; };
		const auto betterSpot = [&](const C_AimPoint& p, const C_AimPoint& best) {
			if (const int gain = worth(p) - worth(best))
				return gain > 0;
			if (p.penetrated != best.penetrated)
				return !p.penetrated;
			if (p.center == best.center)
				return p.hitboxIndex == best.hitboxIndex ? int(p.damage) >= int(best.damage) : p.damage > best.damage;
			return worth(p) == 2 ? p.center
				: BetterAirBody(p.damage, p.center, best.damage, best.center);
		};
		const auto hadTurn = [&](const C_AimPoint& p) { return HadItsTurn(p.target->player->EntIndex(), p, scanCommand); };
		const bool takingTurns = std::any_of(listed.begin(), listed.end(), hadTurn)
			&& std::any_of(listed.begin(), listed.end(), [&](const C_AimPoint& p) { return canTry(p) && !hadTurn(p); });
		for (auto& p : listed) {
			if (!canTry(p) || (takingTurns && hadTurn(p)))
				continue;

			// if we got no bestPoint yet, we should always take the first point
			if (!bestPoint) {
				bestPoint = &p;
				continue;
			}

			// two points of one hitbox: the better spot, before any rule about head or body, which skipped some of them (a clear
			// head edge that kills behind a centre in a wall that doesn't)
			if (p.hitboxIndex == bestPoint->hitboxIndex) {
				const bool bySafety = p.safe != bestPoint->safe && (preferSafe || (p.isLethal && bestPoint->isLethal));
				if (bySafety ? p.safe : betterSpot(p, *bestPoint))
					bestPoint = &p;
				continue;
			}

			// a body point that kills beats any head, a safe one too
			const auto bodyKills = [](const C_AimPoint& point) { return point.isLethal && (point.isBody || point.hitboxIndex == HITBOX_UPPER_CHEST); };
			if ((bodyKills(p) && bestPoint->isHead) || (bodyKills(*bestPoint) && p.isHead)) {
				if (p.isLethal)
					bestPoint = &p;
				continue;
			}

			// prefer safe: a safe point beats an unsafe one, whatever the head/body logic below would pick
			if (preferSafe && p.safe != bestPoint->safe) {
				if (p.safe)
					bestPoint = &p;
				continue;
			}

			// body first (force key or a "body aim when" rule): a body point worth shooting beats any head point,
			// ahead of the head-kills rule below, which used to send every such shot to the head anyway
			if (p.target->bodyFirst && p.isBody != bestPoint->isBody) {
				const int health = std::clamp(p.target->player->m_iHealth(), 0, 100);
				const C_AimPoint& body = p.isBody ? p : *bestPoint;
				if (body.damage >= MinDamage(health, body)) {
					if (p.isBody)
						bestPoint = &p;
					continue;
				}
			}

			// get vars.
			int iHealth = p.target->player->m_iHealth();
			float flMaxBodyDamage = Autowall::ScaleDamage(p.target->player, m_rage_data->m_pWeaponInfo->m_iWeaponDamage, m_rage_data->m_pWeaponInfo->m_flArmorRatio, Hitgroup_Stomach);
			float flMaxHeadDamage = Autowall::ScaleDamage(p.target->player, m_rage_data->m_pWeaponInfo->m_iWeaponDamage, m_rage_data->m_pWeaponInfo->m_flArmorRatio, Hitgroup_Head);

			// two body points on someone no body shot can kill from full damage (or a jumper): the one that does clearly more. The
			// first listed stayed, a pelvis through a crate over a clear stomach
			const bool bothBody = p.isBody && bestPoint->isBody && !p.isLethal && !bestPoint->isLethal;
			// ... one of them behind a wall: the clear one, whichever is steadier, unless the wall shot does clearly more
			if (bothBody && p.penetrated != bestPoint->penetrated && usable(p) && usable(*bestPoint)) {
				constexpr float WORTH_A_WALL = 1.25f;
				if (p.penetrated ? p.damage > bestPoint->damage * WORTH_A_WALL : p.damage * WORTH_A_WALL >= bestPoint->damage)
					bestPoint = &p;
				continue;
			}
			if (bothBody && (p.target->airBody || int(flMaxBodyDamage) < iHealth)) {
				if (BetterAirBody(p.damage, p.center, bestPoint->damage, bestPoint->center))
					bestPoint = &p;
				continue;
			}

			if (p.isLethal) {
				// don't shoot at head if we can shoot body and kill enemy
				if (p.isHead) {
					continue; // go to next point
				}

				// a leg or arm that kills isn't a better shot than a head that does, unless the head is to be left alone or behind a wall
				if (bestPoint->isHead && worth(*bestPoint) == 2 && !bodyKills(p) && (bestPoint->safe || !p.safe)
					&& !p.target->bodyFirst && !p.target->preferBody && (!bestPoint->penetrated || p.penetrated))
					continue;

				// a lethal shot that hits whichever way the resolver guessed beats a bigger one that might not; then the
				// steadiest
				const bool safer = p.safe && !bestPoint->safe;
				const bool sameSafety = p.safe == bestPoint->safe;
				const int steady = steadiness(p), bestSteady = steadiness(*bestPoint);
				const bool better = steady != bestSteady ? steady > bestSteady : betterSpot(p, *bestPoint);
				if (!bestPoint->isLethal || safer || (sameSafety && better))
					bestPoint = &p;

				continue;
			}

			// a lethal body point is never traded for a non-lethal one
			if (bestPoint->isLethal)
				continue;
			else {
				// if damage to body higher than hp, prioritize body or safe points
				if (int(flMaxBodyDamage) >= iHealth) {
					// don't shoot at head if we can shoot body and kill enemy
					if (!p.isBody) {
						continue; // go to next point
					}

					// any body point beats a head point here: the first point scanned starts as the pick, and when that was
					// the head a body point had to out-damage it to replace it, which one through a wall never does (logs:
					// head at 95 on a 59 hp player). Among body points the steadiest first
					// ... among points that can shoot: a 4-damage pelvis through a wall replaced a head at 95, and the shot
					// that could have gone out was held (audit)
					const int steady = steadiness(p), bestSteady = steadiness(*bestPoint);
					if (!usable(p) && usable(*bestPoint))
						continue;
					if (!bestPoint->isBody || !usable(*bestPoint) || steady > bestSteady || (steady == bestSteady && betterSpot(p, *bestPoint)))
						bestPoint = &p;
				}
				// if damage to the head is higher than hp, prioritize head or safe points
				else if (int(flMaxHeadDamage) >= iHealth) {
					// don't shoot at body if we can shoot head and kill enemy. A head that doesn't kill (through a wall) has to be the
					// better shot of the two
					if (p.isHead != bestPoint->isHead) {
						const C_AimPoint& head = p.isHead ? p : *bestPoint;
						const C_AimPoint& other = p.isHead ? *bestPoint : p;
						const bool torso = other.isBody || other.hitboxIndex == HITBOX_UPPER_CHEST;
						// (prefer head is on for everyone who moves: not enough for a head behind a wall over a clear body)
						const bool wantHead = p.target->preferHead && (!head.penetrated || other.penetrated);
						const bool takeHead = worth(head) == 2 || !torso || (!p.target->preferBody && (wantHead || !betterSpot(other, head)));
						if (takeHead == p.isHead)
							bestPoint = &p;
						continue;
					}
					if (!p.isHead)
						continue;

					// (no stopping here at the first one that kills: a body point the rules above prefer may still come)
					bestPoint = &p;
				}

			}

			auto bestTarget = bestPoint->target;
			if (bestTarget->preferBody) {
				if (bestPoint->isBody != p.isBody) {
					bestPoint = bestPoint->isBody ? bestPoint : &p;
					continue;
				}
			}
			else {
				if (bestTarget->preferHead) {
					if (bestPoint->isHead != p.isHead) {
						bestPoint = bestPoint->isHead ? bestPoint : &p;
						continue;
					}
				}
			}
		}


		// no point left (force safe can skip them all): nothing to shoot this tick
		int hp = bestPoint ? std::clamp(bestPoint->target->player->m_iHealth(), 0, 100) : 0;


		const float mindmg = bestPoint ? MinDamage(hp, *bestPoint) : 0.f;

		// wall shots: the bullet isn't the centre ray. Across the spread cone a wall can be thicker at an edge or a
		// corner can block it outright (logs: 112 predicted, 62 dealt; shots stopped at the wall). The centre ray
		// decides whether the point is worth stopping for; the hit chance then counts only the rays that still do enough
		// (wallNeed). The worst of four rays at 70% of the cone used to decide: one thick edge held a shot most of the
		// cone made (logs: 33 on the worst ray, 42 on the centre and dealt; 600 wall hits dealt 1.0x the centre)
		m_rage_data->m_flSpreadDamage = m_rage_data->m_flScanDamage = -1.f;
		float damage = bestPoint ? bestPoint->damage : 0.f;
		bool throughWall = false;
		float centre = 0.f;
		const auto toBody = [&](float carried) {
			return carried > 0.f ? Autowall::ScaleDamage(bestPoint->target->player, carried, m_rage_data->m_pWeaponInfo->m_flArmorRatio, bestPoint->hitgroup) : 0.f;
		};
		// a hitbox of theirs sits out already: another one lost now takes a turn too, as only the last lost is remembered
		// (two behind a wall swapped for good, and a clear head was never tried)
		const bool oneOut = bestPoint && FailedLately(bestPoint->target->player->EntIndex(),
			s_failedHitbox[bestPoint->target->player->EntIndex()], scanCommand);
		if (bestPoint && m_rage_data->rbot->autowall) {
			const Vector eye = m_rage_data->m_vecEyePos;
			CGameTrace wallCheck;
			CTraceFilterWorldAndPropsOnly worldOnly;
			Autowall::TraceLine(eye, bestPoint->position, MASK_SHOT_HULL, &worldOnly, &wallCheck);
			if (wallCheck.fraction < 1.f) {
				throughWall = true;
				centre = Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, eye, bestPoint->position);
				// absolute, not scaled from the hitscan's number: logs had the scan say 76 for a chest shot whose wall
				// left 23 (dealt 15), so the scan can miss a wall the shot-time trace sees
				m_rage_data->m_flScanDamage = bestPoint->damage;
				m_rage_data->m_flCentreDamage = toBody(centre);
				damage = std::min(damage, m_rage_data->m_flCentreDamage);
				bestPoint->damage = damage;
				bestPoint->wallNeed = WallNeed(damage, mindmg, float(hp));
				// the wall left too little: this hitbox sits out, so the next tick picks another point
				if (damage < mindmg && damage < hp) {
					s_failedHitbox[bestPoint->target->player->EntIndex()] = bestPoint->hitboxIndex;
					s_failedUntil[bestPoint->target->player->EntIndex()] = m_rage_data->m_pCmd->command_number + 16;
				}
			}
		}
		// the worst (or, with `skipWorst`, the second worst) of the centre and four rays at 70% of the cone (the current
		// one by default), from the eye as it is now
		// `centreKnown`: the centre ray's damage when it was just traced from this same eye, to skip tracing it again
		const auto worstRay = [&](float cone = -1.f, float centreKnown = -1.f, bool skipWorst = false) {
			const Vector eye = m_rage_data->m_vecEyePos;
			std::array<float, 5> rays;
			rays.fill(centreKnown >= 0.f ? centreKnown
				: Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, eye, bestPoint->position));
			const Vector toPoint = bestPoint->position - eye;
			const float distance = toPoint.Length();
			if (distance < 1.f)
				return rays[0];
			const Vector forward = toPoint / distance;
			Vector right = forward.Cross(Vector(0.f, 0.f, 1.f));
			right = right.Length() < 0.01f ? Vector(1.f, 0.f, 0.f) : right.Normalized();
			const Vector up = right.Cross(forward);
			const float offset = distance * std::tan(0.7f * (cone >= 0.f ? cone : m_rage_data->m_flInaccuracy + m_rage_data->m_flSpread));
			int ray = 1;
			for (const Vector& side : { right, right * -1.f, up, up * -1.f })
				rays[ray++] = Autowall::DamageToPoint(m_rage_data->m_pLocal, m_rage_data->m_pWeapon, eye, bestPoint->position + side * offset);
			std::sort(rays.begin(), rays.end());
			return rays[skipWorst ? 1 : 0];
		};

		bool result = false;
		// a wall shot whose spread rays stayed under min damage even at accurate speed: standing still won't shrink
		// the cone further, so stop braking for that player for a quarter second instead of freezing on the spot
		const int command = m_rage_data->m_pCmd->command_number;
		const int targetIndex = bestPoint ? bestPoint->target->player->EntIndex() : 0;
		const bool shootable = bestPoint && (damage >= mindmg || damage >= hp);
		// `wallLost`: a wall takes too much of its damage, so its whole hitbox had its turn (it sits out as well: point by
		// point, eight of them kept a blocked head waiting). Not `judged`: the round goes on, the point keeps its turn
		const bool roundOn = s_coneRound.On(command, s_hideShotChokeCommand);
		const auto takeTurn = [&](bool wallLost, bool judged) {
			uint64_t spent = 0;
			for (const auto& p : listed)
				if (judged && (&p == bestPoint || (wallLost && p.hitboxIndex == bestPoint->hitboxIndex)))
					spent |= 1ull << p.index;
			s_coneRound.Take(targetIndex, bestPoint->index, spent, command, s_hideShotChokeCommand);
		};
		if (bestPoint && m_rage_data->m_iStopStart)
			m_rage_data->m_flStopBestDamage = (std::max)(m_rage_data->m_flStopBestDamage, damage);
		if (bestPoint)
			s_bodyWait.See(targetIndex, command);
		if (!shootable) {
			m_rage_data->m_iReadyCommand = 0;
			m_rage_data->m_iWaitGun = m_rage_data->m_iWaitSpeed = m_rage_data->m_iWaitHitchance = m_rage_data->m_iWaitEye = m_rage_data->m_iWaitBody = 0;
			if (bestPoint && (roundOn || oneOut))
				takeTurn(throughWall, true);
			if (bestPoint && bestPoint->target->own.priority && m_rage_data->m_pLocal->CanShoot())
				NotePriorityFail(targetIndex, command);
		}
		if (shootable) {
			bool wallLost = false, lostMoving = false;
			// not while someone else can be killed now, before a double tap's second shot (its window is short), or when the
			// user fires: a held tick leaves their click without our aim
			const bool waitForBody = bestPoint->isHead && bestPoint->target->bodySoon && s_bodyWait.Left(targetIndex, command)
				&& g_Vars.rage.auto_fire && !(g_DoubleTap.followUp && g_DoubleTap.JustReleased(command))
				&& std::none_of(m_rage_data->m_aim_data.begin(), m_rage_data->m_aim_data.end(), [](const auto& other) { return other.hasLethal; });

			const bool spreadOff = g_Vars.rage.no_spread_fix && m_rage_data->m_flInaccuracy == 0.0f; // nothing to slow down for
			if (g_Vars.rage.no_spread_fix && !spreadOff && !(m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND) && m_rage_data->rbot->autostop_check) {
				const float distance = m_rage_data->m_pLocal->m_vecOrigin().Distance(bestPoint->target->player->m_vecOrigin());
				// (a scope that shut for the bolt comes back by itself)
				const bool scoped = m_rage_data->m_pLocal->m_bIsScoped() || m_rage_data->m_pLocal->m_bResumeZoom() || WillAutoScope(m_rage_data->rbot,
					m_rage_data->m_pWeapon, m_rage_data->m_pWeaponInfo->m_iWeaponType, false, m_rage_data->m_pLocal->m_flDuckAmount(), true, distance);
				if (Interfaces::Movement::Get()->AirStop(distance, scoped,
					bestPoint->target->own.ownHitchance ? float(bestPoint->target->own.hitchance) : AIR_STOP_HITCHANCE))
					NoteStop(false);
			}
			if (!spreadOff && (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND)) {
				// held on our eye height (the landing pose) rather than spread: standing still doesn't settle the pose any
				// sooner, so keep moving until it clears and brake then (logs: 70 ticks stood in the open waiting on "eye")
				const bool waitingOnEye = m_rage_data->m_bHeldForEye && m_rage_data->m_iWaitEye >= 2;
				// a wall shot the centre ray gets through but the spread won't, even standing still: the stop would leave us
				// stood behind a wall we can't shoot through (the user: "auto stopping us even though we cant penetrate that
				// wall"). Judged with the cone we'd have stopped, not the running one, so a shot that works once slow still
				// gets its stop. That hitbox only takes a turn: the line changes with every step, and sitting out for a
				// quarter second it missed the moment the wall was cleared
				bool wallBlocksSpread = false;
				if (throughWall && m_rage_data->m_pLocal->m_vecVelocity().Length2D() > 5.0f) {
					auto info = m_rage_data->m_pWeaponInfo;
					// a sniper that auto scope will have scoped by then counts as scoped, as in the look-ahead: unscoped
					// spread is 10-40x, so a scout behind a thin wall read as blocked and never stopped
					// ... except an auto sniper close up, which auto scope leaves unscoped (WillAutoScope)
					bool movingThere = false;
					float duckThere = 0.f;
					StopSpotState(m_rage_data->rbot, m_rage_data->m_pLocal->m_flDuckAmount(), movingThere, duckThere);
					const bool crouched = (m_rage_data->m_pLocal->m_fFlags() & FL_DUCKING) || duckThere > 0.5f;
					const bool scoped = m_rage_data->m_pWeapon->m_weaponMode() != 0
						|| WillAutoScope(m_rage_data->rbot, m_rage_data->m_pWeapon, info->m_iWeaponType, true, duckThere, movingThere,
							m_rage_data->m_pLocal->m_vecOrigin().Distance(bestPoint->target->player->m_vecOrigin()));
					const float settled = crouched ? (scoped ? info->m_flInaccuracyCrouchAlt : info->m_flInaccuracyCrouch)
						: (scoped ? info->m_flInaccuracyStandAlt : info->m_flInaccuracyStand);
					// one bad edge out of four still leaves most of the cone, which is what the hit chance asks for; with hit
					// chance off the worst ray decides below, so it does here too, or we would brake for a shot that is held
					const bool judged = SettingHitchance(m_rage_data->rbot, m_rage_data->m_pWeapon, scoped, bestPoint->target->own) > 0.f;
					wallBlocksSpread = toBody(worstRay(settled + m_rage_data->m_flSpread, centre, judged)) < bestPoint->wallNeed;
					if (wallBlocksSpread)
						wallLost = lostMoving = true;
				}
				// not on a tick we jump from: between bunny hops the stop braked the one ground tick, the landing hold kept the
				// shot back, and we left the ground again slower (logs: 26 normal stops of 1 tick from ~300 u/s, no shot)
				const bool jumping = g_Vars.globals.m_bJumpHeld;
				if (m_rage_data->rbot->autostop_check && !waitingOnEye && !wallBlocksSpread && !jumping) {
					// to accurate speed, never to a standstill unless "Full stop" is picked: HvH players want to keep moving
					// (the user). It used to brake to zero while hit chance was short, which stood us still in the open
					// ... and not while a corner blocks the cone: standing still never clears it, creeping on does
					const int sinceBlocked = command - s_coneRound.last;
					Interfaces::Movement::Get()->RageStop(m_rage_data->rbot->autostop_modes
						& ~(sinceBlocked == 1 || sinceBlocked == 2 || waitForBody ? Interfaces::AUTOSTOP_FULL : 0));
					NoteStop(false);
				}
			}

			// the ragebot runs after this command was predicted with the player's own keys; the brake just changed
			// them, so run the command again: speed, spread and the eye are then the ones the server will fire with
			if (m_rage_data->m_iStopLast == m_rage_data->m_pCmd->command_number) {
				const Vector originBefore = m_rage_data->m_pLocal->m_vecOrigin();
				Engine::Prediction::Instance()->Repredict();
				m_rage_data->m_flSpread = Engine::Prediction::Instance()->GetSpread();
				m_rage_data->m_flInaccuracy = Engine::Prediction::Instance()->GetInaccuracy();
				m_rage_data->m_vecEyePos += m_rage_data->m_pLocal->m_vecOrigin() - originBefore;
			}

			const float accurateSpeed = 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
			const bool tooFast = m_rage_data->m_pLocal->m_vecVelocity().Length2D() > accurateSpeed;
			const bool braking = tooFast && m_rage_data->m_iStopLast == command;

			bool accurate = IsPointAccurate(bestPoint, m_rage_data->m_vecEyePos);
			// wall shot: too little of the cone still does enough damage, so hold fire: the cone keeps shrinking
			if (throughWall) {
				bool wallTakesCone = !accurate && bestPoint->coneBlocked;
				if (accurate || wallTakesCone) // a held shot too: the "holding a kill" line prints it
					m_rage_data->m_flSpreadDamage = toBody(worstRay());
				if (accurate) {
					// hit chance off (it leaves 0 here): nothing judged the cone, so the worst ray does. (No spread fix takes a shot at 0
					// on purpose, and has judged it)
					const bool judged = g_Vars.rage.no_spread_fix && !bestPoint->target->own.ownHitchance && m_rage_data->m_flInaccuracy != 0.f;
					wallTakesCone = !judged && bestPoint->hitchance <= 0.f && m_rage_data->m_flSpreadDamage < bestPoint->wallNeed;
				}
				if (wallTakesCone) {
					accurate = false;
					wallLost |= !braking;
					// (in the air nothing brakes us and no turns are taken: the same point came up every tick)
					if (!tooFast || !(m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND))
						s_failedHitbox[targetIndex] = bestPoint->hitboxIndex, s_failedUntil[targetIndex] = command + 16;
				}
			}

			// first tick a peek makes them shootable, still moving: the line may only just clear the corner we're peeking,
			// and the server's eye can trail ours by part of a tick (logs: "blocked by a wall", bullet stopped 60 and 152
			// units out, our trace clear). Hold this one tick unless the shot also works from a tick back
			// every tick we still move, not only the first shootable one: two shots 3 ticks after they showed hit the
			// corner 58 and 61 units out, 6-14 degrees off the aim (logs: "blocked by a wall", our trace clear)
			if (accurate && m_rage_data->m_pLocal->m_vecVelocity().Length2D() > 5.0f) {
				const Vector eye = m_rage_data->m_vecEyePos;
				m_rage_data->m_vecEyePos -= m_rage_data->m_pLocal->m_vecVelocity() * Interfaces::m_pGlobalVars->interval_per_tick;
				// on the record we aim at: the targets were put back to their live pose after the scan
				bestPoint->record->Apply(bestPoint->target->player);
				const float trailing = GetDamage(bestPoint->target->player, bestPoint->position, bestPoint->record, bestPoint->hitboxIndex);
				bestPoint->target->backup.Apply(bestPoint->target->player);
				m_rage_data->m_vecEyePos = eye;
				if (trailing < mindmg && trailing < hp)
					accurate = false;
			}

			if (!m_rage_data->m_iReadyCommand)
				m_rage_data->m_iReadyCommand = m_rage_data->m_pCmd->command_number;
			// the head shot could go out now: only then the wait begins
			if (accurate && waitForBody && m_rage_data->m_pLocal->CanShoot()) {
				s_bodyWait.Hold(targetIndex, command);
				++m_rage_data->m_iWaitBody;
				accurate = false;
				if (roundOn)
					takeTurn(false, false);
			}
			else if (!accurate) {
				// a corner takes too much of the cone: the next point gets the next command, and this one again once all had
				// their turn, when we or they may have cleared it. A hold that says nothing about the point (still braking,
				// mid-crouch, the gun, a landing hold gone with the send it forced) leaves it its turn
				const bool landingSend = Interfaces::m_pClientState->m_nChokedCommands() > 0 && *m_rage_data->m_pSendPacket;
				const bool judged = wallLost || (m_rage_data->m_bFailedHitchance && !m_rage_data->m_bHeldForBetter && !braking)
					|| (m_rage_data->m_bHeldForEye && !landingSend);
				if (bestPoint->coneBlocked || takingTurns || lostMoving || (wallLost && oneOut) || (roundOn && (wallLost || !judged)))
					takeTurn(wallLost, judged);
				// a plain miss while others take turns: all their points had theirs, so the next enemy gets asked
				else if (roundOn && !hadTurn(*bestPoint))
					s_coneRound.Take(targetIndex, bestPoint->index, ~0ull, command, s_hideShotChokeCommand);

				if (!m_rage_data->m_pLocal->CanShoot())
					++m_rage_data->m_iWaitGun;
				else if (tooFast)
					++m_rage_data->m_iWaitSpeed;
				else if (m_rage_data->m_bHeldForEye)
					++m_rage_data->m_iWaitEye;
				else
					++m_rage_data->m_iWaitHitchance;
				if (bestPoint->target->own.priority && ((m_rage_data->m_bFailedHitchance && !m_rage_data->m_bHeldForBetter) || wallLost) && m_rage_data->m_pLocal->CanShoot())
					NotePriorityFail(targetIndex, command);

				// a kill held for a third of a second: say why, once
				const int waited = m_rage_data->m_iWaitGun + m_rage_data->m_iWaitSpeed + m_rage_data->m_iWaitEye + m_rage_data->m_iWaitHitchance;
				// not when only the gun held it (a bolt or reload cycling is expected, not a missed kill)
				if (g_Vars.misc.resolver_debug && g_Vars.misc.debug_aimbot && bestPoint->damage >= hp && waited == 20 && m_rage_data->m_iWaitGun < waited) {
					player_info_t info{};
					Interfaces::m_pEngine->GetPlayerInfo(bestPoint->target->player->EntIndex(), &info);
					// eye holds: which of IsPointAccurate's two checks (pulled eye, or choking with a landing flag) and by how much
					char eyeNote[128] = "";
					if (m_rage_data->m_iWaitEye) {
						const auto* state = m_rage_data->m_pLocal->m_PlayerAnimState();
						snprintf(eyeNote, sizeof(eyeNote), " | eye %.1f of %.1f unpulled, land flag %d, %d ticks on ground, choked %d",
							m_rage_data->m_vecEyePos.z - m_rage_data->m_pLocal->m_vecOrigin().z, m_rage_data->m_pLocal->m_vecViewOffset().z,
							state ? int(state->m_bLand) : -1, g_Vars.globals.m_iGroundTicks, Interfaces::m_pClientState->m_nChokedCommands());
					}
					char line[384];
					snprintf(line, sizeof(line), "[rage] holding a kill on %s (%d hp, %.0f damage) for 20 ticks: gun %d, slowing %d, eye %d, hit chance %d (%.0f%%%s), wall spread %.0f%s",
						info.szName, hp, bestPoint->damage, m_rage_data->m_iWaitGun, m_rage_data->m_iWaitSpeed, m_rage_data->m_iWaitEye,
						m_rage_data->m_iWaitHitchance, bestPoint->hitchance, bestPoint->coneBlocked ? ", walls beside the line" : "", throughWall ? m_rage_data->m_flSpreadDamage : -1.f, eyeNote);
					PrintDebugLine(line, Color(160, 200, 255));
					ILogSystem::Get()->Log(XorStr(".resolver"), "%s", line);
				}
			}
			g_Vars.globals.m_iRageTarget = bestPoint->target->player->EntIndex();
			g_Vars.globals.m_flRageTargetHitchance = bestPoint->hitchance;
			g_Vars.globals.m_flRageTargetDamage = bestPoint->damage;
			g_Vars.globals.m_flRageTargetTime = Interfaces::m_pGlobalVars->realtime;

			if (accurate) {
				bool bDidDelayHeadShot = m_rage_data->m_bDelayedHeadAim;
				m_rage_data->m_bDelayedHeadAim = false;
				g_Vars.globals.m_bDelayingShot[bestPoint->target->record->player->EntIndex()] = false;

				if (AimAtPoint(bestPoint)) {
					if (m_rage_data->m_pCmd->buttons & IN_ATTACK) {

						Encrypted_t<Engine::C_EntityLagData> m_lag_data = Engine::LagCompensation::Get()->GetLagData(bestPoint->target->player->m_entIndex);
						// the server subtracts TIME_TO_TICKS(lerp) on its own; rounding the sum instead can land a tick off
						auto targedt = TIME_TO_TICKS(bestPoint->target->record->m_flSimulationTime) + TIME_TO_TICKS(g_Vars.globals.m_lerp);

						m_rage_data->m_pCmd->tick_count = targedt;

						//printf( "tickcount %i\n", m_rage_data->m_pCmd->tick_count );

						if (m_lag_data.IsValid()) {
							std::stringstream msg;

							auto FixedStrLength = [](std::string str) -> std::string {
								if ((int)str[0] > 255)
									return XorStr("");

								if (str.size() < 15)
									return str;

								std::string result;
								for (size_t i = 0; i < 15u; i++)
									result.push_back(str.at(i));
								return result;
							};

							auto TranslateHitbox = [](int hitbox) -> std::string {
								std::string result = { };
								switch (hitbox) {
								case HITBOX_HEAD:
									result = XorStr("head"); break;
								case HITBOX_NECK:
								case HITBOX_LOWER_NECK:
									result = XorStr("neck"); break;
								case HITBOX_CHEST:
								case HITBOX_LOWER_CHEST:
								case HITBOX_UPPER_CHEST:
									result = XorStr("chest"); break;
								case HITBOX_RIGHT_FOOT:
								case HITBOX_RIGHT_CALF:
								case HITBOX_RIGHT_THIGH:
								case HITBOX_LEFT_FOOT:
								case HITBOX_LEFT_CALF:
								case HITBOX_LEFT_THIGH:
									result = XorStr("leg"); break;
								case HITBOX_LEFT_FOREARM:
								case HITBOX_LEFT_HAND:
								case HITBOX_LEFT_UPPER_ARM:
								case HITBOX_RIGHT_FOREARM:
								case HITBOX_RIGHT_HAND:
								case HITBOX_RIGHT_UPPER_ARM:
									result = XorStr("arm"); break;
								case HITBOX_STOMACH:
								case HITBOX_PELVIS: // there is no pelvis hitgroup
									result = XorStr("stomach"); break;
								default:
									result = XorStr("-");
								}

								return result;
							};


							player_info_t info;
							if (Interfaces::m_pEngine->GetPlayerInfo(bestPoint->target->player->EntIndex(), &info)) {
								//int ping = 0;

								int backtrackedticks = Interfaces::m_pGlobalVars->tickcount - TIME_TO_TICKS(bestPoint->target->record->m_flSimulationTime);
								
								if (backtrackedticks < 0)
									backtrackedticks = 0;

								/*auto netchannel = Encrypted_t<INetChannel>(Interfaces::m_pEngine->GetNetChannelInfo());
								if (!netchannel.IsValid())
									ping = 0;
								else
									ping = static_cast<int>(netchannel->GetLatency(FLOW_OUTGOING) * 1000.0f);
								*/

								msg << XorStr(LOG_TEXT "Fired at " LOG_NAME);
								msg << LogName(FixedStrLength(info.szName).data());
								msg << XorStr(LOG_TEXT "'s " LOG_BAD) << TranslateHitbox(bestPoint->hitboxIndex).c_str() << XorStr(LOG_MUTED " (") << int(bestPoint->pointscale * 100.f) << XorStr("%)") << XorStr(LOG_TEXT " for " LOG_VALUE);
								msg << int(bestPoint->damage) << XorStr(LOG_TEXT " damage " LOG_MUTED "(" LOG_VALUE) << bestPoint->target->player->m_iHealth() << XorStr(LOG_MUTED " hp)");

								// the details on the second line
								msg << XorStr("\n") << XorStr("flick: ") << int(bestPoint->target->record->m_iResolverMode == 7) << XorStr(" | ");
								msg << XorStr("safe: ") << int(bestPoint->safe) << XorStr(" | ");
								msg << XorStr("bt: ") << backtrackedticks << XorStr(" | ");
								msg << XorStr("hc: ") << int(bestPoint->hitchance);

								// timing: CPU spent on this tick, and how long the shot waited once a target was shootable
								const float scanMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - m_rage_data->m_scanStart).count();
								const int waited = m_rage_data->m_pCmd->command_number - m_rage_data->m_iReadyCommand;
								char timing[160];
								snprintf(timing, sizeof(timing), " | calc %.2f ms, waited %d ticks (%.0f ms): stopping %d, hit chance %d, eye %d, gun %d, body %d",
									scanMs, waited, waited * Interfaces::m_pGlobalVars->interval_per_tick * 1000.f,
									m_rage_data->m_iWaitSpeed, m_rage_data->m_iWaitHitchance, m_rage_data->m_iWaitEye, m_rage_data->m_iWaitGun, m_rage_data->m_iWaitBody);
								msg << timing;


								ILoggerEvent::Get()->PushEvent(msg.str());

							}

						}

						m_rage_data->m_iLastTarget = m_rage_data->m_pBestTarget->player->EntIndex();

						Engine::C_ShotInformation::Get()->CreateSnapshot(bestPoint->target->player, m_rage_data->m_vecEyePos, bestPoint->position, bestPoint->target->record, bestPoint->target->record->m_iResolverMode, bestPoint->hitgroup, bestPoint->hitboxIndex, int(bestPoint->damage));
						{
							auto& shot = Engine::C_ShotInformation::Get()->m_Shapshots.back();
							shot.hitchance = bestPoint->hitchance;
							shot.pointScale = bestPoint->center ? -1.f : bestPoint->pointscale;
							shot.cone = m_rage_data->m_flInaccuracy + m_rage_data->m_flSpread;
							shot.inaccuracy = m_rage_data->m_flInaccuracy;
							shot.spread = m_rage_data->m_flSpread;
							// the seed check's inputs, as they were at the shot. Not for a shotgun (its impacts are different pellets'),
							// the revolver or Negev (they reshape their rolls) or with Remove spread on (the angle isn't the aim)
							const int gunId = m_rage_data->m_pWeapon->m_iItemDefinitionIndex();
							if (m_rage_data->m_pWeaponInfo->m_iBullets == 1 && gunId != WEAPON_REVOLVER && gunId != WEAPON_NEGEV && !g_Vars.rage.remove_spread)
								shot.seed = m_rage_data->m_pCmd->random_seed & 255;
							shot.pellets = m_rage_data->m_pWeaponInfo->m_iBullets > 1;
							shot.speed = m_rage_data->m_pLocal->m_vecVelocity().Length2D();
							shot.accurateSpeed = 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed);
							shot.scoped = m_rage_data->m_pLocal->m_bIsScoped();
							Engine::LagCompensation::Get()->IsRecordInBounds(*bestPoint->target->record);
							shot.lagCompMargin = g_Vars.globals.m_flLastLagCompMargin;
							if (auto netChannel = Interfaces::m_pEngine->GetNetChannelInfo())
								shot.latency = netChannel->GetLatency(FLOW_OUTGOING) + netChannel->GetLatency(FLOW_INCOMING);
							auto history = Engine::LagCompensation::Get()->GetLagData(bestPoint->target->player->m_entIndex);
							if (history.IsValid() && history->m_History.size() > 1)
								shot.updateMove = (history->m_History[0].m_vecOrigin - history->m_History[1].m_vecOrigin).Length2D();
							shot.eyeHeight = m_rage_data->m_vecEyePos.z - m_rage_data->m_pLocal->m_vecOrigin().z;
							shot.packetPoseEyeHeight = g_Vars.globals.m_flPacketPoseEyeHeight;
							shot.legsEyeHeight = g_Vars.globals.m_flLegsEyeHeight;
							shot.legsTrusted = ServerPose::Trusted() && (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND); // as Movement does
							shot.legsAgreed = ServerPose::Agreed();
							shot.legs = ServerPose::Current();
							shot.headNow = g_Vars.globals.m_flHeadHeightNow;
							shot.headPacket = g_Vars.globals.m_flHeadHeightPacket;
							shot.landCycle = m_rage_data->m_pLocal->m_AnimOverlay().Element(5).m_flCycle;
							shot.landWeight = m_rage_data->m_pLocal->m_AnimOverlay().Element(5).m_flWeight;
							// on the touchdown tick CreateMove hasn't folded this jump in yet: read it live
							const bool touchdown = (m_rage_data->m_pLocal->m_fFlags() & FL_ONGROUND) && g_Vars.globals.m_iAirTicks > 0;
							shot.landAirTicks = touchdown ? g_Vars.globals.m_iAirTicks : g_Vars.globals.m_iLandAirTicks;
							shot.landFallSpeed = touchdown ? g_Vars.globals.m_flFallSpeed : g_Vars.globals.m_flLandFallSpeed;
							shot.viewHeight = m_rage_data->m_pLocal->m_vecViewOffset().z;
							shot.chokedAtShot = Interfaces::m_pClientState->m_nChokedCommands();
							shot.command = m_rage_data->m_pCmd->command_number;
							if (const auto* state = m_rage_data->m_pLocal->m_PlayerAnimState()) {
								shot.landFlag = state->m_bLand;
								shot.animDuck = state->m_fDuckAmount;
							}
							shot.tickbase = m_rage_data->m_pLocal->m_nTickBase();
							shot.nextAttack = m_rage_data->m_pWeapon->m_flNextPrimaryAttack();
							shot.dtCharged = g_DoubleTap.charged;
							shot.penalty = Engine::Prediction::Instance()->GetAccuracyPenalty();
							shot.weaponMode = m_rage_data->m_pWeapon->m_weaponMode();
							shot.groundTicks = g_Vars.globals.m_iGroundTicks;
							shot.baseDamage = m_rage_data->m_pWeaponInfo->m_iWeaponDamage;
							shot.distance = m_rage_data->m_vecEyePos.Distance(bestPoint->position);
							shot.targetArmor = bestPoint->target->player->m_ArmorValue();
							shot.targetHelmet = bestPoint->target->player->m_bHasHelmet();
							shot.recoilIndex = m_rage_data->m_pWeapon->m_flRecoilIndex();
							{ const QAngle p = m_rage_data->m_pLocal->m_aimPunchAngle(); shot.punch = sqrtf(p.pitch * p.pitch + p.yaw * p.yaw) * g_Vars.weapon_recoil_scale->GetFloat(); }
							shot.scanMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - m_rage_data->m_scanStart).count();
							g_Vars.globals.m_flRageShotTime[bestPoint->target->player->EntIndex()] = Interfaces::m_pGlobalVars->realtime;
							shot.scanPoints = m_rage_data->m_iScannedPoints;
							shot.scanTargets = int(m_rage_data->m_aim_data.size());
							shot.waitTicks = m_rage_data->m_pCmd->command_number - m_rage_data->m_iReadyCommand;
							shot.waitGun = m_rage_data->m_iWaitGun;
							shot.waitSpeed = m_rage_data->m_iWaitSpeed;
							shot.waitHitchance = m_rage_data->m_iWaitHitchance;
							shot.waitEye = m_rage_data->m_iWaitEye;
							shot.waitBody = m_rage_data->m_iWaitBody;

							const int command = m_rage_data->m_pCmd->command_number;
							if (m_rage_data->m_iStopStart)
								snprintf(shot.stopNote, sizeof(shot.stopNote), "%s, began %d ticks before the shot at %.0f u/s, %s, shot at %.0f u/s",
									m_rage_data->m_bStopEarly ? "early (before they were shootable)" : "normal (once shootable)",
									command - m_rage_data->m_iStopStart, m_rage_data->m_flStopSpeed,
									// the stop is noted from the speed before each command's move: a shot on the first accurate tick never noted one
									m_rage_data->m_iStopAccurate ? (std::to_string(m_rage_data->m_iStopAccurate - m_rage_data->m_iStopStart) + " ticks to accurate speed").c_str()
										: m_rage_data->m_pLocal->m_vecVelocity().Length2D() <= 0.34f * (m_rage_data->m_pLocal->m_bIsScoped() ? m_rage_data->m_pWeaponInfo->m_flMaxSpeed2 : m_rage_data->m_pWeaponInfo->m_flMaxSpeed)
											? "accurate on the shot tick" : "never got under accurate speed",
									m_rage_data->m_pLocal->m_vecVelocity().Length2D());
							else
								snprintf(shot.stopNote, sizeof(shot.stopNote), "none (already slow at %.0f u/s)", m_rage_data->m_pLocal->m_vecVelocity().Length2D());
							m_rage_data->m_iStopStart = 0;

							// the walls our autowall counted for this point: if the server stops the bullet, compare these
							{
								Autowall::C_FireBulletData walls;
								walls.m_bPenetration = m_rage_data->rbot->autowall;
								walls.m_vecStart = m_rage_data->m_vecEyePos;
								walls.m_vecDirection = (bestPoint->position - m_rage_data->m_vecEyePos).Normalized();
								walls.m_iHitgroup = bestPoint->hitgroup;
								walls.m_Player = m_rage_data->m_pLocal;
								walls.m_TargetPlayer = bestPoint->target->player;
								walls.m_WeaponData = m_rage_data->m_pWeaponInfo.Xor();
								walls.m_Weapon = m_rage_data->m_pWeapon;
								Autowall::FireBullets(&walls);
								std::string note;
								for (int w = 0; w < walls.m_iWalls; ++w) {
									auto wall = walls.m_Walls[w];
									if (wall.material < 0x21 || wall.material > 0x7E)
										wall.material = '?'; // a surface with no material letter
									char part[96];
									if (wall.thickness < 0.f)
										snprintf(part, sizeof(part), "%s#%d at %.0f u, material %c, no exit found (stops)", w ? "; " : "", w + 1, wall.at, char(wall.material));
									else
										snprintf(part, sizeof(part), "%s#%d at %.0f u, %.1f u thick, material %c, cost %.0f of %.0f%s", w ? "; " : "", w + 1, wall.at,
											wall.thickness, char(wall.material), wall.lost, wall.carried, wall.lost > wall.carried ? " (stops)" : "");
									note += part;
								}
								if (m_rage_data->m_flSpreadDamage >= 0.f) {
									char worst[96];
									snprintf(worst, sizeof(worst), " | worst ray across the spread: %.0f (centre ray %.0f, hitscan %.0f)", m_rage_data->m_flSpreadDamage, m_rage_data->m_flCentreDamage, m_rage_data->m_flScanDamage);
									note += worst;
								}
								snprintf(shot.wallNote, sizeof(shot.wallNote), "%s", note.empty() ? "none, clear line" : note.c_str());
							}
							if (g_Vars.misc.resolver_debug)
								DescribePeek(bestPoint->target->player, command, shot.peekNote, sizeof(shot.peekNote));
							m_rage_data->m_iReadyCommand = 0;
							m_rage_data->m_iWaitGun = m_rage_data->m_iWaitSpeed = m_rage_data->m_iWaitHitchance = m_rage_data->m_iWaitEye = m_rage_data->m_iWaitBody = 0;
						}


						if (g_Vars.esp.hitmatrix)
							IChams::Get()->AddHitmatrix(bestPoint->target->player, bestPoint->target->record->GetBoneMatrix());
						IEsp::Get()->AddSkeletonMatrix(bestPoint->target->player, bestPoint->target->record->GetBoneMatrix());

						if (g_Vars.esp.draw_hitboxes) {
							auto matrix = bestPoint->target->record->GetBoneMatrix();

							auto hdr = Interfaces::m_pModelInfo->GetStudiomodel(bestPoint->target->player->GetModel());
							if (hdr) {
								auto hitboxSet = hdr->pHitboxSet(bestPoint->target->player->m_nHitboxSet());
								if (hitboxSet) {
									for (int i = 0; i < hitboxSet->numhitboxes; ++i) {
										auto hitbox = hitboxSet->pHitbox(i);
										if (hitbox->m_flRadius <= 0.f)
											continue;

										auto min = hitbox->bbmin.Transform(matrix[hitbox->bone]);
										auto max = hitbox->bbmax.Transform(matrix[hitbox->bone]);

										Interfaces::m_pDebugOverlay->AddCapsuleOverlay(min, max, hitbox->m_flRadius, g_Vars.esp.hitboxes_color.r * 255, g_Vars.esp.hitboxes_color.g * 255, g_Vars.esp.hitboxes_color.b * 255, g_Vars.esp.hitboxes_color.a * 255,
											Interfaces::m_pCvar->FindVar(XorStr("sv_showlagcompensation_duration"))->GetFloat());
									}
								}
							}
						}

						result = true;
					}
				}
				// nothing went out (hide shots at a full choke, automatic fire off): the round goes on, the point keeps its turn
				if (!result && roundOn)
					takeTurn(false, false);
			}
		}

		for (auto& target : m_rage_data->m_targets) {
			target.backup.Apply(target.player);
		}

		return { result, bestPoint ? *bestPoint : C_AimPoint() };
	}

	bool C_Ragebot::OverrideHitscan(C_CSPlayer* player, Engine::C_LagRecord* record) {
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local)
			return false;

		if (m_rage_data->rbot->prefer_body_disable_resolved) {
			if (record->m_bResolved)
				return false;
		}

		return true;
	}

	void C_Ragebot::ScanPoint(C_AimPoint* pPoint) {
		++m_rage_data->m_iScannedPoints;
		if (!pPoint || !pPoint->target || !pPoint->target->player)
			return;

		// no do
		if (pPoint->hitboxIndex == HITBOX_HEAD && m_rage_data->m_bDelayedHeadAim) {
			return;
		}

		Autowall::C_FireBulletData fireData;
		fireData.m_bPenetration = this->m_rage_data->rbot->autowall;

		auto dir = pPoint->position - this->m_rage_data->m_vecEyePos;
		dir.Normalize();


		fireData.m_vecStart = this->m_rage_data->m_vecEyePos;
		fireData.m_vecDirection = dir;
		fireData.m_iHitgroup = convert_hitbox_to_hitgroup(pPoint->hitboxIndex);
		fireData.m_Player = this->m_rage_data->m_pLocal;
		fireData.m_TargetPlayer = pPoint->target->player;
		fireData.m_WeaponData = this->m_rage_data->m_pWeaponInfo.Xor();
		fireData.m_Weapon = this->m_rage_data->m_pWeapon;

		const int wallsLeft = fireData.m_iPenetrationCount;
		pPoint->damage = Autowall::FireBullets(&fireData);
		pPoint->penetrated = fireData.m_iPenetrationCount != wallsLeft;



		int hp = std::clamp(pPoint->target->player->m_iHealth(), 0, 100);


		const float mindmg = MinDamage(hp, *pPoint);


		// we did not hit head
		if ((pPoint->hitboxIndex) == HITBOX_HEAD && fireData.m_iHitgroup != Hitgroup_Head) {
			pPoint->damage = 0.f;
			return;
		}

		bool done{ false };

		// only points the final check would shoot: a "two shots kill" body point under min damage used to get in
		// here (arms and legs counted as body), win the pick and then fail min damage, blocking the shot
		if (pPoint->damage >= mindmg)
			done = true;




		if (done) {
			pPoint->hitgroup = fireData.m_EnterTrace.hitgroup;
			pPoint->healthRatio = int(float(pPoint->target->player->m_iHealth()) / pPoint->damage) + 1;

			auto hitboxSet = (*(studiohdr_t**)pPoint->target->player->m_pStudioHdr())->pHitboxSet(pPoint->target->player->m_nHitboxSet());
			auto hitbox = hitboxSet->pHitbox(pPoint->hitboxIndex);

			pPoint->isHead = pPoint->hitboxIndex == HITBOX_HEAD;
			pPoint->safe = IsSafePoint(pPoint->record, hitbox, m_rage_data->m_vecEyePos, pPoint->position, m_rage_data->m_pWeaponInfo->m_flWeaponRange);
			pPoint->isBody = IsBodyBox(pPoint->hitboxIndex);

		}
		else {
			pPoint->healthRatio = 100;
			pPoint->hitchance = 0.0f;
			pPoint->damage = 0.f;
		}
	}

	int C_Ragebot::GeneratePoints(C_CSPlayer* player, const players::Settings& own, std::vector<C_AimTarget>& aim_targets, std::vector<C_AimPoint>& aim_points) {
		auto lagData = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
		if (!lagData.IsValid() || lagData->m_History.empty() || !lagData->m_History.front().m_bIsValid)
			return 0;

		player_info_t info;
		if (!Interfaces::m_pEngine->GetPlayerInfo(player->m_entIndex, &info))
			return 0;

		auto animState = player->m_PlayerAnimState();

		if (!animState)
			return 0;

		auto renderable = player->GetClientRenderable();
		if (!renderable)
			return 0;

		auto model = renderable->GetModel();
		if (!model)
			return 0;

		auto hdr = Interfaces::m_pModelInfo->GetStudiomodel(model);
		if (!hdr)
			return 0;

		Engine::C_BaseLagRecord backup;
		backup.Setup(player);

		auto record = GetBestLagRecord(player, own, &backup);
		if (!record || !IsRecordValid(player, record)) {
			backup.Apply(player);
			return 0;
		}

		backup.Apply(player);

		auto hitboxSet = hdr->pHitboxSet(player->m_nHitboxSet());

		if (!hitboxSet)
			return 0;

		//auto anim_data = Engine::AnimationSystem::Get()->GetAnimationData(player->m_entIndex);
		//auto animrecord = &anim_data->m_AnimationRecord.front();
		// points keep a pointer to their target: never let the vector reallocate under them
		aim_targets.reserve(65);
		auto& aim_target = aim_targets.emplace_back();
		aim_target.player = player;
		aim_target.record = record;
		aim_target.own = own;
		//aim_target.animrecord = animrecord;
		aim_target.backup = backup;
		aim_target.preferBody = m_rage_data->rbot->prefer_body || g_Vars.rage.prefer_body.enabled; // + Force body aim
		{
			// a head on a guessed yaw is where LBY-era shots miss; the body barely moves with the yaw
			const int mode = record->m_iResolverMode;
			const bool unsure = mode == Engine::RESOLVE_STAND || mode == Engine::RESOLVE_FREESTAND
				|| mode == Engine::RESOLVE_BRUTEFORCE || mode == Engine::RESOLVE_FAKEWALK;
			// not flick misses: those aimed at a yaw we saw, and say nothing about the guess on any other record
			// and only the misses of how they move now: one in the air kept this on for good on the ground. By stance, not mode:
			// a pattern has its own mode in every stance. A runner's aren't in it: their LBY is their real, and only a head hit
			// clears that count
			// (m_iMissedShots is every stance's: a bot's or a pattern's air miss still counts on the ground, until they run or a new round)
			using players::Stance;
			const Stance stance = record->m_Stance;
			const int misses = lagData->m_iMissedShots
				+ (stance == Stance::InAir ? lagData->m_iMissedShotsAir
					: stance == Stance::FakeWalking ? lagData->m_iMissedShotsFakewalk
					: stance == Stance::Moving ? 0
					: lagData->m_iMissedShotsLastmove + lagData->m_iMissedShotsFreestand + lagData->m_iMissedShotsBrute);
			aim_target.airBody = TakesAirBody(record, own);
			aim_target.bodyFirst = g_Vars.rage.prefer_body.enabled
				|| (m_rage_data->rbot->body_aim_air && !(record->m_iFlags & FL_ONGROUND))
				|| (m_rage_data->rbot->body_aim_unsure && unsure)
				|| (m_rage_data->rbot->body_aim_missed && misses > 0);
		}
		// a learned pattern was proven by head hits, so the head is worth it too
		//									last move							 flick	
		aim_target.preferHead = int(record->m_iResolverMode == 4) || int(record->m_iResolverMode == 7) || record->m_vecVelocity.Length() > 0.1f
			|| record->m_iResolverMode == Engine::EResolverModes::RESOLVE_SHOT || record->m_iResolverMode == Engine::EResolverModes::RESOLVE_PATTERN;

		auto addedPoints = 0;
		for (int i = 0; i < HITBOX_MAX; i++) {
			auto hitbox = hitboxSet->pHitbox(i);
			float ps = 0.0f;

			// neck bro this is shit hitbox
			bool neck = i == HITBOX_NECK
				|| i == HITBOX_LOWER_NECK;

			// all limbs
			bool limb = i >= 12 && i <= 19;

			// skip loop if running or neck
			if (neck || (limb && !aim_target.own.ownHitboxes && m_rage_data->rbot->ignorelimbs_ifwalking && record->m_vecVelocity.Length() > 0.1f))
				continue;



			if (!GetBoxOption(hitbox, hitboxSet, ps, aim_target.overrideHitscan, own))
				continue;

			ps *= 0.01f;
			std::vector<std::pair<Vector, bool>> points;

			Multipoint(player, record, 0, points, hitbox, hitboxSet, ps, i);

			if (!points.size())
				continue;

			for (const auto& point : points) {
				C_AimPoint& p = aim_points.emplace_back();

				p.position = point.first;
				p.center = !point.second;
				p.target = &aim_target;
				p.record = record;
				p.index = addedPoints++;
				p.hitboxIndex = i;

				if (point.second)
					p.pointscale = ps;
				else
					p.pointscale = 0.f;
			}
		}

		return addedPoints;
	}

	// Where a player's movement carries a record over `ticks`: straight on along the ground, falling in the air, sliding
	// along walls, and a landing jumps again (a lag breaker in the air is bunny hopping). Moves the record and its bones
	// shortcut: no friction, no strafing, no step-up onto ledges; good for the one packet ahead it is used for
	// turnPerTick: in the air their velocity turns this much each tick, the way their strafe was curving
	static void PredictMovement(Engine::C_LagRecord& record, int ticks, float turnPerTick = 0.f) {
		const float dt = Interfaces::m_pGlobalVars->interval_per_tick;
		const float gravity = g_Vars.sv_gravity->GetFloat();
		const Vector step(0.f, 0.f, 18.f); // ground moves trace this far up, so the floor under them isn't a wall
		Vector origin = record.m_vecOrigin, velocity = record.m_vecVelocity;
		bool onGround = record.m_iFlags & FL_ONGROUND;
		// a takeoff's LBY was seen for that record's own pose: on their next one it is a guess, and gets a guess's checks. Its
		// step stays -1: no guess of the air rotation, so a hit teaches that nothing. A miss counts as the LBY guess's
		if (!onGround && record.m_iResolverMode == Engine::RESOLVE_LBY_UPDATE && Engine::NextPoseByThen(ticks, record.m_iLaggedTicks)) {
			record.m_iResolverMode = Engine::RESOLVE_AIR;
			record.m_bResolved = false;
		}
		if (!onGround) {
			if (!std::isnan(record.m_flEndVz))
				velocity.z = record.m_flEndVz;
			// the record's direction is the choke's average, about its middle: turned on to where the choke ended
			Engine::TurnVelocity(velocity.x, velocity.y, turnPerTick * record.m_iChokeTicks * 0.5f);
		}
		CTraceFilterWorldAndPropsOnly filter;
		CGameTrace trace;
		Ray_t ray;
		for (int i = 0; i < ticks; ++i) {
			Vector next(origin.x + velocity.x * dt, origin.y + velocity.y * dt, origin.z);
			if (onGround) {
				ray.Init(origin + step, next + step, record.m_vecMins, record.m_vecMaxs - step);
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
				origin = trace.endpos - step;
				if (trace.fraction < 1.f) // ran into a wall: only its flat direction counts, they stay on the ground
					Engine::SlideAlong(velocity.x, velocity.y, velocity.z, trace.plane.normal.x, trace.plane.normal.y, 0.f);
				// down slopes and stairs they stay on the ground (a step's height under them); off a real ledge they fall
				// (from a step's height up: on a ramp or stairs up, their feet are already inside the floor)
				ray.Init(origin + step, origin - step, record.m_vecMins, record.m_vecMaxs);
				Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
				if (trace.startsolid)
					break; // boxed in: keep where we got
				if (trace.fraction >= 1.f)
					onGround = false, velocity.z = 0.f;
				else
					origin = trace.endpos;
				continue;
			}
			Engine::TurnVelocity(velocity.x, velocity.y, turnPerTick);
			next = Vector(origin.x + velocity.x * dt, origin.y + velocity.y * dt, origin.z);
			Engine::FallTick(next.z, velocity.z, gravity, dt);
			ray.Init(origin, next, record.m_vecMins, record.m_vecMaxs);
			Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
			if (trace.startsolid)
				break; // started inside the world: nothing sensible to trace on from, keep where we got
			origin = trace.endpos;
			if (trace.fraction < 1.f) {
				if (trace.plane.normal.z > 0.7f)
					velocity.z = Engine::JumpSpeed(record.m_flDuckAmount > 0.f, gravity, dt); // landed: jumps straight again
				else {
					Engine::SlideAlong(velocity.x, velocity.y, velocity.z, trace.plane.normal.x, trace.plane.normal.y, trace.plane.normal.z);
					// the rest of the tick along the wall: a strafe curving into it hits again every tick, and hung in the air
					Vector rest = next - trace.endpos;
					Engine::SlideAlong(rest.x, rest.y, rest.z, trace.plane.normal.x, trace.plane.normal.y, trace.plane.normal.z);
					ray.Init(origin, origin + rest, record.m_vecMins, record.m_vecMaxs);
					Interfaces::m_pEngineTrace->TraceRay(ray, MASK_PLAYERSOLID, &filter, &trace);
					if (!trace.startsolid)
						origin = trace.endpos;
				}
			}
		}
		const Vector delta = origin - record.m_vecOrigin;
		record.m_vecOrigin = origin;
		for (auto& bone : record.m_BoneMatrix) {
			bone.m[0][3] += delta.x;
			bone.m[1][3] += delta.y;
			bone.m[2][3] += delta.z;
		}
	}

	// how their air strafe was curving: the turn per tick from the record before this one to it, both in the air (0
	// otherwise). The record carries the one before it: their history is cut to one record while they break lag comp
	static float StrafeTurn(const Engine::C_LagRecord& newest) {
		const Vector& before = newest.m_vecPrevVelocity;
		const int ticks = TIME_TO_TICKS(newest.m_flSimulationTime - newest.m_flPrevSimulationTime);
		if (newest.m_iFlags & FL_ONGROUND || !newest.m_bPrevInAir || ticks <= 0 || ticks > 32
			|| newest.m_vecVelocity.Length2D() < 50.f || before.Length2D() < 50.f)
			return 0.f;
		return Engine::StrafeTurnPerTick(RAD2DEG(std::atan2(newest.m_vecVelocity.y, newest.m_vecVelocity.x)),
			RAD2DEG(std::atan2(before.y, before.x)), ticks, newest.m_iPrevTicks > 0 && newest.m_iPrevTicks <= 32 ? newest.m_iPrevTicks : ticks);
	}

	Engine::C_LagRecord* C_Ragebot::GetBestLagRecord(C_CSPlayer* player, const players::Settings& own, Engine::C_BaseLagRecord* backup) {
		auto lagData = Engine::LagCompensation::Get()->GetLagData(player->m_entIndex);
		if (!lagData.IsValid() || lagData->m_History.empty() || player->IsDormant())
			return nullptr;

		auto& record = lagData->m_History.front();
		if (!record.m_bIsValid)
			return nullptr;
		// broke lag compensation: the server won't rewind them at all and checks the shot against where they are when it
		// runs (verified in the 1.36.2.9 server.dll: 3D, 64 units). That is this newest record, unless a packet of
		// theirs reaches the server first: then it is where those packets carry them, predicted. Past one full packet
		// (16 ticks) the guess is too loose to shoot
		if (record.m_bTeleportDistance) {
			auto* net = Interfaces::m_pEngine->GetNetChannelInfo();
			// outgoing only: incoming reads ~0 here unless extended backtrack fakes it, and that fake delay doesn't slow our
			// command to the server (it made us aim up to a whole packet too far ahead)
			const float roundTrip = net ? net->GetLatency(FLOW_OUTGOING) : 0.f;
			// plus the commands our own shot waits in before its packet goes: hide shots, one. shortcut: an estimate; fake
			// lag sends right after a shot anyway
			const int ourHold = g_Vars.rage.hide_shots ? 1 : 0;
			// from the server running their newest packet to our shot running there: the newest snapshot's server time plus
			// our command's trip. Counted from their simulation time it came out up to 4 ticks short, twice the margin below
			const float elapsed = Interfaces::m_pEngine->GetLastTimeStamp() + roundTrip + TICKS_TO_TIME(ourHold)
				- Engine::RanOnServer(record.m_flSimulationTime, record.m_flRealTime);
			record.m_flShotElapsed = elapsed;
			// the shot log: their last packet moved on by this one's length, against where this one really put them. Every
			// packet tests the prediction that way, not only the few we shoot at
			if (g_Vars.misc.resolver_debug) {
				static Engine::C_LagRecord before[65];
				auto& last = before[player->EntIndex()];
				if (last.m_flSimulationTime != record.m_flSimulationTime) {
					const int packet = TIME_TO_TICKS(record.m_flSimulationTime - record.m_flPrevSimulationTime);
					if (last.m_flSimulationTime == record.m_flPrevSimulationTime && last.m_bTeleportDistance && !Engine::RanMoreThanItShows(last.m_vecVelocity.Length2D(), last.m_flEndVz)
						&& !Engine::RanMoreThanItShows(record.m_vecVelocity.Length2D(), record.m_flEndVz) && packet > 0 && packet <= 16) {
						PredictMovement(last, packet, StrafeTurn(last));
						record.m_bReplayed = true;
						record.m_vecReplayOff = record.m_vecOrigin - last.m_vecOrigin;
					}
					last = record;
				}
			}
			const int cycle = (std::max)(record.m_iLaggedTicks, 1);
			const float dt = Interfaces::m_pGlobalVars->interval_per_tick;
			// within two ticks of their next packet it's a coin flip which the server runs first: wait the tick out instead
			// of betting (logs: "aimed at their newest packet; the server had them 81 units from there")
			// no speed or packet length to go by: their next packet is a normal one
			if (Engine::RanMoreThanItShows(record.m_vecVelocity.Length2D(), record.m_flEndVz))
				return nullptr;
			const int packets = Engine::PacketsBeforeShotSafe(elapsed, cycle, dt, 2.f * dt);
			if (packets < 0)
				return nullptr;
			const int ticks = packets * cycle;
			if (ticks == 0)
				return &record;
			// a shot fired right after their next packet arrives lands before the one after it: then their newest record
			// is exactly where the server checks, no guess at all. Wait for that window when our ping leaves one; predict
			// only when it never opens (logs: predicted 13 ticks of air strafe, the server had them 34 units off)
			// with the same margin the shot itself needs, or a window that opens only in its last two ticks was waited
			// for and never taken: the breaker went unshot (audit)
			if (Engine::PacketsBeforeShot(roundTrip + TICKS_TO_TIME(ourHold) + 2.f * dt, cycle, dt) == 0)
				return nullptr;
			// nor from the packet they fired on: its yaw was their aim, and their anti-aim poses the next one
			if (ticks > 16 || record.m_bSkipDueToResolver || record.m_iResolverMode == Engine::RESOLVE_SHOT)
				return nullptr;
			static Engine::C_LagRecord predicted[65];
			auto& copy = predicted[player->EntIndex()];
			copy = record;
			PredictMovement(copy, ticks, StrafeTurn(record));
			copy.m_bExtrapolated = true;
			copy.m_iPredictedTicks = ticks;
			return &copy;
		}

		int recordsCount = 0;
		Engine::C_LagRecord* arrRecords[64] = { nullptr };

		for (auto it = lagData->m_History.begin(); it != lagData->m_History.end(); ++it) {
			if (it->m_bSkipDueToResolver) {
				continue;
			}

			if (!it->m_bIsValid || !IsRecordValid(player, &*it)) {
				continue;
			}

			arrRecords[recordsCount] = &*it;
			recordsCount++;

			// the server never backtracks past a teleport: records older than this one are invalid
			if (it->m_bTeleportDistance)
				break;


			if (recordsCount + 1 >= 64)
				break;
		}

		if (recordsCount == 0) {
			// past what the server will rewind to (high ping): it will use a newer moment than any record
			// we have, so move the newest record forward to that moment along its velocity
			if (record.m_bSkipDueToResolver)
				return nullptr;

			Engine::LagCompensation::Get()->IsRecordInBounds(record);
			const float ahead = -g_Vars.globals.m_flLastLagCompMargin;
			if (ahead > 0.1f || (ahead > 0.f && Engine::RanMoreThanItShows(record.m_vecVelocity.Length2D(), record.m_flEndVz)))
				return nullptr; // past 100 ms a straight line is too loose a guess

			// along their movement, in the air too (PredictMovement); good for the 20-50 ms a ~200 ms ping adds. Still
			// inside the limits, only without room for ping jitter (ahead <= 0): the copy goes unmoved, and is marked
			// extrapolated all the same so the jitter-room check after this doesn't throw it out again
			static Engine::C_LagRecord extrapolated[65];
			auto& copy = extrapolated[player->EntIndex()];
			copy = record;
			if (ahead > 0.f)
				PredictMovement(copy, TIME_TO_TICKS(ahead), StrafeTurn(record));
			copy.m_bExtrapolated = true;
			return &copy;
		}

		if (recordsCount == 1) {
			return arrRecords[0];
		}

		Engine::C_LagRecord* pBestRecord = nullptr;

		// iterate all valid records
		for (int i = 0; i < recordsCount; i++) {
			// get current record
			Engine::C_LagRecord* currentRecord = arrRecords[i];

			// if best record null, set best record to current record
			if (!pBestRecord) {
				pBestRecord = currentRecord;
				continue; // go to next record
			}

			if (pBestRecord->m_bResolved != currentRecord->m_bResolved) {
				if (!pBestRecord->m_bResolved) {
					pBestRecord = currentRecord;
					continue;
				}
			}
		}

		if (!pBestRecord) {
			return &record;
		}

		// Prefer backtrack: the record we'd shoot stays first while a quick probe of its head and stomach centres still
		// reaches the minimum damage. Only when it doesn't (they've pulled back) does a record up to 100 ms behind get a
		// look, and the one that takes the most damage wins. Ties used to go to the older record, which shot backtrack
		// even when the newest was just as easy. Not further back than 100 ms: near the 200 ms limit a wobble in our ping
		// makes the server rewind to another moment. A resolved pick is traded for an unresolved one only when it can't
		// reach the minimum damage and the other can (BetterRecord)
		// The probe also runs with the option off when the pick is an older, resolved one: a flick from behind a wall
		// held us off the newest record until it expired, even with the player in the open since.
		// shortcut: without the option only the newest record is tried, two probes at most per enemy and tick
		const bool olderPick = pBestRecord != arrRecords[0];
		// the player list's best backtrack for them, when their yaw is a guess. Counted as the shot's own backtrack is
		// (CreateSnapshot): from their newest record, valid or not
		const auto rangeOf = [&](const Engine::C_LagRecord* candidate) {
			return players::BacktrackRange(TIME_TO_TICKS(record.m_flSimulationTime - candidate->m_flSimulationTime));
		};
		const int pickMode = pBestRecord->m_iResolverMode;
		int bestRange = -1;
		bool has[players::BACKTRACK_RANGES] = {};
		if (own.matchBacktrack && !pBestRecord->m_bResolved
			&& (pickMode == Engine::RESOLVE_PATTERN || Engine::CResolver::IsGuess(pickMode))) {
			for (int i = 0; i < recordsCount; ++i)
				has[rangeOf(arrRecords[i])] = true;
			bestRange = players::BacktrackFor(player->EntIndex(), has);
		}
		if (g_Vars.rage.prefer_backtrack || olderPick || bestRange > 0) {
			constexpr float PREFER_WINDOW = 0.1f;
			auto* hdr = Interfaces::m_pModelInfo->GetStudiomodel(player->GetModel());
			auto* hitboxSet = hdr ? hdr->pHitboxSet(player->m_nHitboxSet()) : nullptr;
			if (hitboxSet) {
				// only what the scan may shoot: a flick whose stomach showed held us there with only the head enabled. Neither
				// enabled: both, as a rough look at the rest of the body
				const auto enabled = [&](int index) {
					float pointScale;
					return GetBoxOption(hitboxSet->pHitbox(index), hitboxSet, pointScale, false, own);
				};
				// (the stomach's centre stands in for the pelvis and chest options too)
				const bool head = enabled(HITBOX_HEAD);
				const bool stomach = enabled(HITBOX_STOMACH) || enabled(HITBOX_PELVIS) || enabled(HITBOX_CHEST);
				const float needed = std::min(MinDamage(player->m_iHealth(), own), float(player->m_iHealth()));
				const auto probe = [&](Engine::C_LagRecord* candidate) {
					candidate->Apply(player);
					const bool airBody = TakesAirBody(candidate, own);
					float damage = 0.0f;
					for (const int index : { int(HITBOX_HEAD), int(HITBOX_STOMACH) }) {
						if ((head || stomach) && !(index == HITBOX_HEAD ? head : stomach))
							continue;
						if (auto* hitbox = hitboxSet->pHitbox(index))
						{
							const float dealt = GetDamage(player, player->m_CachedBoneData().Base()[hitbox->bone].at(3), candidate, index);
							// a jumper's body that is worth a shot counts as enough
							damage = std::max(damage, airBody && index == HITBOX_STOMACH && dealt >= AirBodyNeed(needed) ? std::max(dealt, needed) : dealt);
						}
					}
					return damage;
				};
				float bestDamage = probe(pBestRecord);
				const auto offer = [&](Engine::C_LagRecord* candidate) {
					const float damage = probe(candidate);
					if (Engine::BetterRecord(pBestRecord->m_bResolved, bestDamage, candidate->m_bResolved, damage, needed)) {
						pBestRecord = candidate;
						bestDamage = damage;
					}
				};
				if (olderPick && bestDamage < needed)
					offer(arrRecords[0]);
				// with the newest one shootable, not through a wall it is clear of: that shot was turned down tick after tick
				const float enough = bestDamage >= needed ? std::max(needed, bestDamage * 0.9f) : needed;
				for (bool picked = false; bestRange > 0 && !picked;) {
					for (int i = 1; i < recordsCount && !picked; ++i) {
						if (rangeOf(arrRecords[i]) != bestRange)
							continue;
						const float damage = probe(arrRecords[i]);
						if (damage < enough)
							continue;
						pBestRecord = arrRecords[i];
						bestDamage = damage;
						picked = true;
					}
					has[bestRange] = false; // out of reach: the next best of the others
					if (!picked)
						bestRange = players::BacktrackFor(player->EntIndex(), has);
				}
				const float newest = arrRecords[0]->m_flSimulationTime;
				const bool easy = bestDamage >= needed;
				for (int i = 1; g_Vars.rage.prefer_backtrack && !easy && i < recordsCount; ++i) { // newest first: the window ends at the first one too old
					Engine::C_LagRecord* candidate = arrRecords[i];
					if (newest - candidate->m_flSimulationTime > PREFER_WINDOW)
						break;
					if (candidate != pBestRecord)
						offer(candidate);
				}
				backup->Apply(player);
			}
		}

		return pBestRecord;
	}

	bool C_Ragebot::IsRecordValid(C_CSPlayer* player, Engine::C_LagRecord* record) {
		return record->m_bExtrapolated || Engine::LagCompensation::Get()->IsRecordInBounds(*record, 0.2f);
	}

	// the most commands already choked that still leave room to choke the shot (fake lag's own cap is 14)
	constexpr int HIDE_SHOT_CHOKE_LIMIT = 14;

	bool C_Ragebot::AimAtPoint(C_AimPoint* bestPoint) {
		C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();
		if (!pLocal || pLocal->IsDead())
			return false;

		C_WeaponCSBaseGun* pWeapon = (C_WeaponCSBaseGun*)pLocal->m_hActiveWeapon().Get();
		if (!pWeapon)
			return false;

		m_rage_data->m_pCmd->buttons &= ~IN_USE;

		// Hide shots: the shot command goes out choked, behind the next command's anti-aim angle, so the server never
		// networks the angle we shot with (CreateMove chokes it, Movement sends the next one). A double tap shot is
		// sent on purpose and is left alone. With the choke budget already spent the shot can't be choked: wait the
		// tick it takes the packet to go, without turning to aim (a sent tick shows its angle)
		const bool hideShot = g_Vars.rage.hide_shots && g_Vars.rage.auto_fire && g_DoubleTap.charged <= 0 && g_DoubleTap.shiftAmount <= 0;
		if (hideShot && Interfaces::m_pClientState->m_nChokedCommands() >= (std::min)(HIDE_SHOT_CHOKE_LIMIT, Engine::MaxChoke()))
			return false;
		// ... and never as the first command of a packet: the server animates only that one, so a shot there made our
		// real head the aim for the whole packet (logs: hidden shots with choked 0). Choke one anti-aim tick first and
		// shoot on the next: the packet runs real, shot, fake, and only the anti-aim is ever animated or networked
		if (hideShot && Interfaces::m_pClientState->m_nChokedCommands() == 0) {
			*m_rage_data->m_pSendPacket = false;
			s_hideShotChokeCommand = m_rage_data->m_pCmd->command_number;
			return false;
		}

		// todo: aimstep
		Vector delta = bestPoint->position - m_rage_data->m_vecEyePos;
		delta.Normalize();

		QAngle aimAngles = delta.ToEulerAngles();
		aimAngles.Normalize();

		if (!g_Vars.rage.silent_aim)
			Interfaces::m_pEngine->SetViewAngles(aimAngles);

		m_rage_data->m_pCmd->viewangles = aimAngles;
		m_rage_data->m_pCmd->viewangles.Normalize();

		g_Vars.globals.CorrectShootPosition = true;
		g_Vars.globals.AimPoint = bestPoint->position;
		g_Vars.globals.ShootPosition = m_rage_data->m_vecEyePos;

		m_rage_data->m_iChokedCommands = -1;
		m_rage_data->m_bFailedHitchance = false;

		if (g_Vars.rage.auto_fire) {
			*m_rage_data->m_pSendPacket = !hideShot;

			m_rage_data->m_pCmd->buttons |= IN_ATTACK;

			g_Vars.globals.m_bAimbotShot = true;
		}

		return true;
	}

	static C_Ragebot instance;
	Encrypted_t<Ragebot> Interfaces::Ragebot::Get() {
		return &instance;
	}
}