#pragma once
#include "../../source.hpp"

namespace Autowall
{
	class C_FireBulletData {
	public:
		Vector m_vecStart = Vector(0, 0, 0);
		Vector m_vecDirection = Vector(0, 0, 0);
		Vector m_vecPos = Vector(0, 0, 0);

		CGameTrace m_EnterTrace;

		int m_iPenetrationCount = 4;
		int m_iHitgroup = -1;

		float m_flTraceLength;
		float m_flCurrentDamage;

		// input data

		// distance to point
		float m_flMaxLength = 0.0f;
		float m_flPenetrationDistance = 0.0f;

		// should penetrate walls? 
		bool m_bPenetration = false;

		bool m_bShouldDrawImpacts = false;
		FloatColor m_colImpacts;

		bool m_bShouldIgnoreDistance = false;

		CTraceFilter* m_bTraceFilter = nullptr;
		ITraceFilter* m_Filter = nullptr; // TODO: implement
		C_CSPlayer* m_Player = nullptr; // attacker
		C_CSPlayer* m_TargetPlayer = nullptr;  // autowall target ( could be nullptr if just trace attack )
		C_WeaponCSBaseGun* m_Weapon = nullptr; // attacker weapon
		CCSWeaponInfo* m_WeaponData = nullptr;

		surfacedata_t* m_EnterSurfaceData;

		// every wall the bullet met, for the shot log: where it entered (units from the eye), how thick we
		// measured it (-1: no exit found), the damage it cost and the damage carried in, and the entry material
		struct Wall { float at, thickness, lost, carried; int material; };
		Wall m_Walls[4];
		int m_iWalls = 0;
		Vector m_vecEye; // where the bullet left: wall entries are logged as straight distances from it
	};

	bool IsBreakable(C_BaseEntity* entity);
	bool IsArmored(C_CSPlayer* player, int hitgroup);
	float ScaleDamage(C_CSPlayer* player, float damage, float armor_ratio, int hitgroup, C_WeaponCSBaseGun* weapon = nullptr);
	void TraceLine(const Vector& start, const Vector& end, uint32_t mask, ITraceFilter* ignore, CGameTrace* ptr);
	void ClipTraceToPlayers(const Vector& vecAbsStart, const Vector& vecAbsEnd, uint32_t mask, ITraceFilter* filter, CGameTrace* tr, float flMaxRange = 60.0f, float flMinRange = 0.0f);
	void ClipTraceToPlayer(const Vector vecAbsStart, const Vector& vecAbsEnd, uint32_t mask, ITraceFilter* filter, CGameTrace* tr, Encrypted_t<Autowall::C_FireBulletData> data);
	bool TraceToExit(CGameTrace* enter_trace, Vector start, Vector direction, CGameTrace* exit_trace);
	bool HandleBulletPenetration(Encrypted_t<C_FireBulletData> data);
	float FireBullets(Encrypted_t<C_FireBulletData> data);

	// Damage `shooter`'s bullet still carries on reaching `end`, penetrating cover on the way; 0 when the cover stops it.
	// `stoppers`: what else is in the way (none: players never stop it, for scoring hypothetical points as freestanding does).
	float DamageToPoint(C_CSPlayer* shooter, C_WeaponCSBaseGun* weapon, const Vector& start, const Vector& end, ITraceFilter* stoppers = nullptr);
}
