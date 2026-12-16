#include "GrenadePrediction.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../SDK/Classes/entity.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Renderer/Render.hpp"
#include "../Rage/Autowall.h"
#include "../../SDK/Displacement.hpp"
#include <array>
#include <cstring>
#include <map>

// HE field: rays out from the blast; walls stop the damage where they stop the ray
constexpr int HE_RAYS = 48;
using HeReach = std::array<float, HE_RAYS>;

class CGrenadePrediction : public IGrenadePrediction {
public:
	void View() override;
	void Paint() override;
private:
	void Setup(C_BasePlayer* pl, Vector& vecSrc, Vector& vecThrow, const QAngle& angEyeAngles);
	void Simulate(QAngle& Angles, C_BasePlayer* pLocal);
	// flies a grenade of type wpn_index from vecSrc; fills vecPath / vecBounces; returns the detonation tick, -1 if none
	int RunSimulation(Vector vecSrc, Vector vecThrow, int startTick);
	void UpdateWarnings(C_CSPlayer* pLocal);
	void PaintWarnings(C_CSPlayer* pLocal);
	int Step(Vector& vecSrc, Vector& vecThrow, int tick, float interval);
	bool CheckDetonate(const Vector& vecThrow, const CGameTrace& tr, int tick, float interval);
	void TraceHull(Vector& src, Vector& end, CGameTrace& tr);
	void AddGravityMove(Vector& move, Vector& vel, float frametime, bool onground);
	void PushEntity(Vector& src, const Vector& move, CGameTrace& tr);
	void ResolveFlyCollisionCustom(CGameTrace& tr, Vector& vecVelocity, float interval);
	int PhysicsClipVelocity(const Vector& in, const Vector& normal, Vector& out, float overbounce);

	int wpn_index = 0;
	float flThrowVelocity = 0.f;
	float flThrowStrength = 0.f;
	std::vector<Vector> vecPath;
	std::vector<std::pair<Vector, Color>> vecBounces;
	std::vector< C_BaseEntity* > vecIgnoredEntities;

	// grenades already in flight that can hurt the local player
	struct Warning {
		C_BaseEntity* entity = nullptr;
		float firstSeen = 0.f;       // no spawn time is networked: the fuse is counted from first sight
		Vector lastOrigin;           // last networked position and its time, for measuring velocity
		float lastSimTime = 0.f;
		Vector velocity;
		int type = 0;                // WEAPON_HEGRENADE or WEAPON_MOLOTOV
		std::vector<Vector> path;
		float timeLeft = 0.f;
		int damage = 0;              // HE only, to the local player, after armor
		HeReach reach{ };            // HE only: how far the blast gets along each ray
		bool threat = false;         // can hurt us at all
	};
	std::map<int, Warning> warnings;  // threats to draw, by entity index
	std::map<int, Warning> tracked;   // every damaging grenade in flight, threat or not
	int lastWarningTick = -1;
};

class CPredTraceFilter : public ITraceFilter {
public:
	CPredTraceFilter() = default;

	bool ShouldHitEntity(IHandleEntity* pEntityHandle, int /*contentsMask*/) {
		if (!pEntityHandle)
			return false;

		auto it = std::find(entities.begin(), entities.end(), pEntityHandle);
		if (it != entities.end())
			return false;

		ClientClass* pEntCC = ((IClientEntity*)pEntityHandle)->GetClientClass();
		if (pEntCC && strcmp(ccIgnore, "")) {
			if (pEntCC->m_pNetworkName && !strcmp(pEntCC->m_pNetworkName, ccIgnore))
				return false;
		}

		return true;
	}

	virtual TraceType GetTraceType() const { return TraceType::TRACE_EVERYTHING; }

	inline void SetIgnoreClass(const char* Class) { ccIgnore = Class; }

	std::vector< C_BaseEntity* > entities;
	const char* ccIgnore = "";
};

IGrenadePrediction* IGrenadePrediction::Get() {
	static CGrenadePrediction instance;
	return &instance;
}

void CGrenadePrediction::View() {
	C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();

	if (!pLocal || pLocal->IsDead()) {
		warnings.clear();
		tracked.clear();
		return;
	}

	// before the local throw: both share vecPath and wpn_index
	if (g_Vars.esp.nade_warning)
		UpdateWarnings(pLocal);
	else
		warnings.clear();

	if (!g_Vars.esp.NadePred)
		return;

	auto pWeapon = (C_WeaponCSBaseGun*)pLocal->m_hActiveWeapon().Get();
	if (!pWeapon)
		return;

	auto pWeaponData = pWeapon->GetCSWeaponData().Xor();

	if (!pWeaponData)
		return;
	flThrowStrength = 0.f;
	flThrowVelocity = 0.f;

	if (pWeaponData->m_iWeaponType == WEAPONTYPE_GRENADE && pWeapon->m_fThrowTime() <= 0) {
		QAngle angThrow;
		Interfaces::m_pEngine->GetViewAngles(angThrow);

		flThrowStrength = pWeapon->m_flThrowStrength();
		flThrowVelocity = pWeaponData->m_flThrowVelocity;

		wpn_index = pWeapon->m_iItemDefinitionIndex();
		Simulate(angThrow, pLocal);
	}
	else {
		wpn_index = -1;
	}
}



static HeReach TraceHeReach(const Vector& blast) {
	HeReach reach;
	CTraceFilterWorldOnly filter;
	const float radius = HeRadiusFor(1.f);
	const Vector start = blast + Vector(0.f, 0.f, 12.f);
	for (int i = 0; i < HE_RAYS; ++i) {
		const float angle = DirectX::XM_2PI * i / HE_RAYS;
		CGameTrace trace;
		Interfaces::m_pEngineTrace->TraceRay(Ray_t(start, start + Vector(std::cos(angle), std::sin(angle), 0.f) * radius),
			MASK_SOLID_BRUSHONLY, &filter, &trace);
		reach[i] = trace.fraction * radius;
	}
	return reach;
}

std::string GetWeaponIcon(const int id);

// points right by the camera project far off the screen and streak across it
static bool ProjectAway(const Vector& world, Vector2D& screen) {
	auto local = C_CSPlayer::GetLocalPlayer();
	return (!local || (world - local->GetEyePosition()).Length() > 48.f) && WorldToScreen(world, screen);
}

// a soft filled disc on the ground with a glowing edge: where fire spreads or smoke blooms
static void DrawArea(const Vector& centre, float radius, Color tint) {
	constexpr int SEGMENTS = 48;
	const Color fill(tint.r(), tint.g(), tint.b(), 28), edge(tint.r(), tint.g(), tint.b(), 220), glow(tint.r(), tint.g(), tint.b(), 60);
	Vector2D middle, previous;
	const bool middleOk = ProjectAway(centre, middle);
	bool previousOk = false;
	for (int k = 0; k <= SEGMENTS; ++k) {
		const float angle = DirectX::XM_2PI * k / SEGMENTS;
		Vector2D current;
		const bool ok = ProjectAway(centre + Vector(std::cos(angle) * radius, std::sin(angle) * radius, 1.f), current);
		if (ok && previousOk) {
			if (middleOk)
				Render::Engine::FilledTriangle(middle, previous, current, fill);
			Render::Engine::Line(previous - Vector2D(0, 1), current - Vector2D(0, 1), glow);
			Render::Engine::Line(previous + Vector2D(0, 1), current + Vector2D(0, 1), glow);
			Render::Engine::Line(previous, current, edge);
		}
		previous = current;
		previousOk = ok;
	}
}

// the HE field as damage bands (1+, 20+, 50+ before armor), each cut off where a wall stops the blast
static void DrawHeField(const Vector& blast, const HeReach& reach) {
	Vector2D middle;
	if (!ProjectAway(blast, middle))
		return;

	struct Band { float damage; Color fill; };
	const Band bands[] = { { 1.f, Color(255, 210, 70, 35) }, { 20.f, Color(255, 140, 40, 45) }, { 50.f, Color(255, 60, 40, 60) } };
	for (const auto& band : bands) {
		const float radius = HeRadiusFor(band.damage);
		Vector2D points[HE_RAYS];
		bool valid[HE_RAYS];
		for (int i = 0; i < HE_RAYS; ++i) {
			const float angle = DirectX::XM_2PI * i / HE_RAYS;
			const float r = std::min(reach[i], radius);
			valid[i] = ProjectAway(blast + Vector(std::cos(angle) * r, std::sin(angle) * r, 0.f), points[i]);
		}
		for (int i = 0; i < HE_RAYS; ++i) {
			const int j = (i + 1) % HE_RAYS;
			if (!valid[i] || !valid[j])
				continue;
			Render::Engine::FilledTriangle(middle, points[i], points[j], band.fill);
			if (band.damage == 1.f)
				Render::Engine::Line(points[i], points[j], Color(255, 150, 60, 200));
		}
	}
}

void CGrenadePrediction::Paint() {
	C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();

	if (!pLocal || pLocal->IsDead())
		return;

	if (g_Vars.esp.nade_warning)
		PaintWarnings(pLocal);

	if (!g_Vars.esp.NadePred)
		return;

	auto pWeapon = (C_WeaponCSBaseGun*)pLocal->m_hActiveWeapon().Get();
	if (!pWeapon)
		return;

	auto pWeaponData = pWeapon->GetCSWeaponData().Xor();

	if (!pWeaponData)
		return;

	static CTraceFilter filter{ };
	CGameTrace	                   trace;
	std::pair< float, C_CSPlayer* >    target{ 0.f, nullptr };

	// setup trace filter for later.
	filter.pSkip = (pLocal);

	if ((wpn_index) && vecPath.size() > 1 && pWeaponData->m_iWeaponType == WEAPONTYPE_GRENADE && pWeapon->m_fThrowTime() <= 0) {
		Vector2D ab, cd;
		Vector prev = vecPath[0];

		// iterate all players.
		for (int i{ 1 }; i <= Interfaces::m_pGlobalVars->maxClients; ++i) {
			C_CSPlayer* player = (C_CSPlayer*)Interfaces::m_pEntList->GetClientEntity(i);
			if (!player)
				continue;

			if (player->IsDead() || player->m_bGunGameImmunity() || player->IsTeammate(pLocal))
				continue;

			// get center of mass for player.
			Vector center = player->WorldSpaceCenter();

			// get delta between center of mass and final nade pos.
			Vector delta = center - vecPath.back();

			if (wpn_index == WEAPON_HEGRENADE) {
				// is within damage radius?
				if (delta.Length() > 475.f)
					continue;

				// check if our path was obstructed by anything using a trace.
				Interfaces::m_pEngineTrace->TraceRay(Ray_t(vecPath.back(), center), MASK_SHOT, (ITraceFilter*)&filter, &trace);

				// something went wrong here.
				if (!trace.hit_entity || trace.hit_entity != player)
					continue;

				static float a = 105.0f;
				static float b = 25.0f;
				static float c = 140.0f;

				float d = ((((player->m_vecOrigin()) - vecPath.back()).Length() - b) / c);
				float flDamage = a * exp(-d * d);

				auto damage = std::max(static_cast<int>(ceilf(CSGO_Armor(flDamage, player->m_ArmorValue()))), 0);

				// better target?
				if (damage > target.first) {
					target.first = damage;
					target.second = player;
				}
			}
			else if (wpn_index == WEAPON_MOLOTOV || wpn_index == WEAPON_FIREBOMB) {
				// is within damage radius?
				if (delta.Length() > 131.f)
					continue;

				// hardcoded bullshit /shrug
				target.first = 0.f;
				target.second = player;
			}
		}

		const Vector landing = vecPath.back();
		const bool lethal = target.second && target.first >= target.second->m_iHealth();
		if (target.second)
			g_Vars.globals.bReleaseGrenade = lethal;

		// what it covers where it lands
		if (wpn_index == WEAPON_HEGRENADE)
			DrawHeField(landing, TraceHeReach(landing));
		else if (wpn_index == WEAPON_MOLOTOV || wpn_index == WEAPON_FIREBOMB)
			DrawArea(landing, 131.f, Color(255, 140, 50));
		else if (wpn_index == WEAPON_SMOKE)
			DrawArea(landing, 144.f, Color(200, 205, 220));

		// the path: a shadow under a two-pixel line in the chosen colour
		const Color pathColor = g_Vars.esp.nade_pred_color.ToRegularColor();
		for (const auto& point : vecPath) {
			if (ProjectAway(prev, ab) && ProjectAway(point, cd)) {
				Render::Engine::Line(ab + Vector2D(1, 2), cd + Vector2D(1, 2), Color(0, 0, 0, 110));
				Render::Engine::Line(ab, cd, pathColor);
				Render::Engine::Line(ab + Vector2D(0, 1), cd + Vector2D(0, 1), pathColor);
			}
			prev = point;
		}

		// every bounce on the way
		for (size_t i = 0; i + 1 < vecBounces.size(); ++i) {
			Vector2D at;
			if (ProjectAway(vecBounces[i].first, at)) {
				Render::Engine::CircleFilled(at.x, at.y, 4.f, 12, Color(0, 0, 0, 150));
				Render::Engine::CircleFilled(at.x, at.y, 2.5f, 12, pathColor);
			}
		}

		// where it lands: the nade's badge, with the damage or reach under it
		Vector2D at;
		if (ProjectAway(landing + Vector(0.f, 0.f, 20.f), at)) {
			const std::string icon = GetWeaponIcon(wpn_index);
			const auto size = Render::Engine::cs.size(icon);
			const float radius = std::max(size.m_width, size.m_height) * 0.5f + 6.f;
			Render::Engine::CircleFilled(at.x, at.y, radius + 2.f, 28, lethal ? Color(137, 255, 145) : pathColor);
			Render::Engine::CircleFilled(at.x, at.y, radius, 28, Color(22, 22, 28, 225));
			Render::Engine::cs.string(at.x, at.y - size.m_height * 0.5f, Color(255, 255, 255, 235), icon, Render::Engine::ALIGN_CENTER);

			std::string label;
			if (target.second)
				label = wpn_index == WEAPON_HEGRENADE ? "-" + std::to_string(int(target.first)) : "Reaches enemy";
			if (!label.empty())
				Render::Engine::segoe.string(at.x, at.y + radius + 4.f, lethal ? Color(137, 255, 145, 230) : Color(255, 255, 255, 220),
					label, Render::Engine::ALIGN_CENTER);
		}
	}
}

// Returns A + (B-A)*flPercent.
	// float Lerp( float flPercent, float A, float B );
template <class T>
__forceinline T Lerp(float flPercent, T const& A, T const& B)
{
	return A + (B - A) * flPercent;
}

void CGrenadePrediction::Setup(C_BasePlayer* pl, Vector& vecSrc, Vector& vecThrow, const QAngle& angEyeAngles) {
	if (!pl)
		return;

	QAngle angThrow = angEyeAngles;
	float pitch = angThrow.pitch;

	if (pitch <= 90.0f) {
		if (pitch < -90.0f) {
			pitch += 360.0f;
		}
	}
	else {
		pitch -= 360.0f;
	}
	float a = pitch - (90.0f - fabs(pitch)) * 10.0f / 90.0f;
	angThrow.pitch = a;

	// get ThrowVelocity from weapon files.
	float flVel = flThrowVelocity * 0.9f;

	// clipped to [ 15, 750 ]
	flVel = Math::Clamp(flVel, 15.f, 750.f); // returns the value; it was discarded

	//clamp the throw strength ranges just to be sure
	float flClampedThrowStrength = flThrowStrength;
	flClampedThrowStrength = std::clamp(flClampedThrowStrength, 0.0f, 1.0f);

	flVel *= Lerp(flClampedThrowStrength, 0.3f, 1.0f);

	Vector vForward, vRight, vUp;
	vForward = angThrow.ToVectors(&vRight, &vUp);

	// danke DucaRii, ich liebe dich
	// dieses code snippet hat mir so sehr geholfen https://cdn.discordapp.com/attachments/755873329151475845/762297342623088640/unknown.png
	// thanks DucaRii, you are the greatest
	// loveeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee
	// kochamy DucaRii
	vecSrc = pl->GetAbsOrigin() + pl->m_vecViewOffset();
	float off = Lerp(flClampedThrowStrength, -12.f, 0.0f);
	vecSrc.z += off;

	// Game calls UTIL_TraceHull here with hull and assigns vecSrc tr.endpos
	CGameTrace tr;
	Vector vecDest = vecSrc;
	vecDest = (vecDest + vForward * 22.0f);
	TraceHull(vecSrc, vecDest, tr);

	// After the hull trace it moves 6 units back along vForward
	// vecSrc = tr.endpos - vForward * 6
	Vector vecBack = vForward; vecBack *= 6.0f;
	vecSrc = tr.endpos;
	vecSrc -= vecBack;

	// kurwa fix for anti-aim micromovements (c) NICO
	auto velocity = pl->m_vecVelocity();
	if (velocity.Length2D() > 3.4) {
		vecThrow = velocity;
	}
	else {
		vecThrow.Init();
	}

	vecThrow *= 1.25f;
	vecThrow += (vForward * flVel);
}

void CGrenadePrediction::Simulate(QAngle& Angles, C_BasePlayer* pLocal) {
	if (!pLocal)
		return;

	Vector vecSrc, vecThrow;
	Setup(pLocal, vecSrc, vecThrow, Angles);

	vecIgnoredEntities.clear();
	vecIgnoredEntities.push_back(pLocal);
	RunSimulation(vecSrc, vecThrow, 0);
}

int CGrenadePrediction::RunSimulation(Vector vecSrc, Vector vecThrow, int startTick) {
	float interval = Interfaces::m_pGlobalVars->interval_per_tick;

	// Log positions 20 times per sec
	int logstep = TIME_TO_TICKS(0.05f);

	int logtimer = 0;
	int detonateTick = -1;

	vecPath.clear();
	vecBounces.clear();

	// the tick counter runs from the throw, so the fuse checks line up for grenades already in flight
	for (int i = startTick; i < startTick + 2048; ++i) {
		if (!logtimer)
			vecPath.push_back(vecSrc);

		int s = Step(vecSrc, vecThrow, i, interval);
		if (s & 1) {
			detonateTick = i;
			break;
		}

		// at rest it still goes off on its fuse: keep ticking (stopping here dropped the warning for an HE
		// that rolled to a stop at your feet)

		// Reset the log timer every logstep OR we bounced
		if ((s & 2) || logtimer >= logstep) logtimer = 0;
		else ++logtimer;
	}

	vecPath.push_back(vecSrc);
	return detonateTick;
}

void CGrenadePrediction::UpdateWarnings(C_CSPlayer* pLocal) {
	// once per tick is enough; the projectiles only move on network updates anyway
	if (Interfaces::m_pGlobalVars->tickcount == lastWarningTick)
		return;
	lastWarningTick = Interfaces::m_pGlobalVars->tickcount;

	const float curtime = Interfaces::m_pGlobalVars->curtime;
	const bool friendlyFire = g_Vars.mp_friendlyfire && g_Vars.mp_friendlyfire->GetInt() != 0;
	const int localWeapon = wpn_index;
	std::map<int, Warning> current;

	for (int i = 1; i <= Interfaces::m_pEntList->GetHighestEntityIndex(); ++i) {
		auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(i);
		if (!entity || entity->IsDormant() || !entity->GetClientClass())
			continue;

		int type = 0;
		const int classId = entity->GetClientClass()->m_ClassID;
		if (classId == ClassId_t::CMolotovProjectile) {
			type = WEAPON_MOLOTOV;  // molotov and incendiary burn the same
		}
		else if (classId == ClassId_t::CBaseCSGrenadeProjectile) {
			// flashbangs share this class but do no damage
			const model_t* model = entity->GetModel();
			studiohdr_t* hdr = model ? Interfaces::m_pModelInfo->GetStudiomodel(model) : nullptr;
			if (!hdr || strstr(hdr->szName, "flash"))
				continue;
			type = WEAPON_HEGRENADE;
		}
		else {
			continue;
		}

		// teammates' grenades only hurt with friendly fire; our own always can
		auto thrower = (C_CSPlayer*)entity->m_hOwnerEntity().Get();
		if (thrower && thrower != pLocal && thrower->IsTeammate(pLocal) && !friendlyFire)
			continue;

		Warning warning;
		auto previous = tracked.find(i);
		const bool known = previous != tracked.end() && previous->second.entity == entity;
		warning.firstSeen = known ? previous->second.firstSeen : curtime;
		warning.entity = entity;
		warning.type = type;
		warning.lastOrigin = entity->m_vecOrigin();
		warning.lastSimTime = entity->m_flSimulationTime();
		warning.velocity = known ? previous->second.velocity : Vector();

		// shortcut: uses the interpolated origin, so the path starts ~lerp behind; switch to the network origin if paths look late
		// velocity measured from the grenade's own networked moves; the netvar is only a fallback
		// for the first sighting, and only if it reads like a velocity
		const float dt = known ? warning.lastSimTime - previous->second.lastSimTime : 0.f;
		if (known && dt > 0.f) {
			warning.velocity = (warning.lastOrigin - previous->second.lastOrigin) * (1.f / dt);
		}
		else if (!known && Engine::Displacement.DT_BaseGrenade.m_vecVelocity) {
			const Vector networked = *(Vector*)(uintptr_t(entity) + Engine::Displacement.DT_BaseGrenade.m_vecVelocity);
			if (networked.Length() < 3000.f)
				warning.velocity = networked;
		}

		// keep tracking it even while it is no threat, so the next update can measure velocity
		tracked[i] = warning;
		if (warning.velocity.IsZero() && !known)
			continue;

		const Vector velocity = warning.velocity;
		const int elapsedTicks = TIME_TO_TICKS(curtime - warning.firstSeen);

		wpn_index = type;
		vecIgnoredEntities.clear();
		vecIgnoredEntities.push_back(entity);
		if (thrower)
			vecIgnoredEntities.push_back(thrower);

		const int detonateTick = RunSimulation(entity->m_vecOrigin(), velocity, elapsedTicks);
		if (detonateTick < 0 || vecPath.empty())
			continue;

		warning.path = vecPath;
		warning.timeLeft = TICKS_TO_TIME(detonateTick - elapsedTicks);

		const Vector landing = vecPath.back();
		const Vector center = pLocal->WorldSpaceCenter();
		if (type == WEAPON_HEGRENADE) {
			// same fitted falloff as the throw prediction above, aimed at ourselves
			if ((center - landing).Length() <= 475.f) {
				CTraceFilter filter{ };
				filter.pSkip = entity;
				CGameTrace trace;
				Interfaces::m_pEngineTrace->TraceRay(Ray_t(landing, center), MASK_SHOT, (ITraceFilter*)&filter, &trace);
				if (trace.hit_entity == pLocal) {
					const float d = ((center - landing).Length() - 25.f) / 140.f;
					warning.damage = std::max(int(ceilf(CSGO_Armor(105.f * exp(-d * d), pLocal->m_ArmorValue()))), 0);
				}
			}
			warning.threat = warning.damage > 0;
			warning.reach = TraceHeReach(landing);
		}
		else {
			// fire spreads past the impact point; anything landing this close can reach us
			warning.threat = (center - landing).Length2D() <= 250.f;
		}

		// every damaging grenade is drawn; threats to us stand out in colour
		current[i] = std::move(warning);
	}

	for (auto it = tracked.begin(); it != tracked.end();) {
		auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(it->first);
		if (entity != it->second.entity || !entity || entity->IsDormant())
			it = tracked.erase(it);
		else
			++it;
	}

	warnings = std::move(current);
	wpn_index = localWeapon;
}

// one segment drawn with a soft glow: the line, then fainter copies a pixel and two either side
static void GlowLine(const Vector2D& a, const Vector2D& b, int r, int g, int bl, int alpha) {
	const Vector2D along = b - a;
	const float length = std::max(along.Length(), 0.001f);
	const Vector2D side(-along.y / length, along.x / length);
	for (const auto& [offset, share] : { std::pair{ 2.f, 0.12f }, { 1.f, 0.35f } }) {
		Render::Engine::Line(a + side * offset, b + side * offset, Color(r, g, bl, int(alpha * share)));
		Render::Engine::Line(a - side * offset, b - side * offset, Color(r, g, bl, int(alpha * share)));
	}
	Render::Engine::Line(a, b, Color(r, g, bl, alpha));
}

static void Ring(const Vector2D& at, float radius, float share, const Color& color, int segments = 32) {
	const int count = std::max(1, int(segments * share));
	for (int k = 0; k < count; ++k) {
		const float a0 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * k / count;
		const float a1 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * (k + 1) / count;
		Render::Engine::Line(Vector2D(at.x + std::cos(a0) * radius, at.y + std::sin(a0) * radius),
			Vector2D(at.x + std::cos(a1) * radius, at.y + std::sin(a1) * radius), color);
	}
}

void CGrenadePrediction::PaintWarnings(C_CSPlayer* pLocal) {
	const Vector2D screenSize = Render::GetScreenSize();
	QAngle view;
	Interfaces::m_pEngine->GetViewAngles(view);
	const Vector eye = pLocal->GetEyePosition();

	for (const auto& [index, warning] : warnings) {
		const bool lethal = warning.type == WEAPON_HEGRENADE && warning.damage >= pLocal->m_iHealth();
		// white: can't reach us; orange: can; red: would kill us
		const int red = 255, green = !warning.threat ? 255 : lethal ? 60 : 110, blue = !warning.threat ? 255 : lethal ? 60 : 40;
		const Vector landing = warning.path.back();
		// share of the fuse still left: drives the badge ring and the path fade
		const float fuse = warning.type == WEAPON_HEGRENADE ? 1.5f
			: g_Vars.molotov_throw_detonate_time ? g_Vars.molotov_throw_detonate_time->GetFloat() : 2.f;
		const float share = std::clamp(warning.timeLeft / fuse, 0.f, 1.f);

		// path: a glowing line, faint where the nade is now and full at the landing, fading out as it goes off
		const float fadeOut = std::clamp(warning.timeLeft / 0.4f, 0.25f, 1.f);
		Vector2D a, b;
		for (size_t i = 1; i < warning.path.size(); ++i) {
			const float along = float(i) / float(warning.path.size() - 1);
			if (WorldToScreen(warning.path[i - 1], a) && WorldToScreen(warning.path[i], b))
				GlowLine(a, b, red, green, blue, int(230.f * fadeOut * (0.4f + 0.6f * along)));
		}

		// where it lands: the area it will cover (HE damage bands when it reaches us, the fire's spread for a molotov)
		if (warning.type == WEAPON_HEGRENADE) {
			if (warning.threat)
				DrawHeField(landing, warning.reach);
			else
				Render::Engine::WorldCircle(landing, 14.f, Color(red, green, blue, 200));
		}
		else
			Render::Engine::WorldCircle(landing, 131.f, Color(red, green, blue, 170), Color(red, green, blue, 30));

		// the badge stands over the landing: icon, seconds left, a ring draining with the fuse, red when it can hurt
		// us; off screen it sits on a ring round the crosshair with a pointer toward the landing
		Vector2D at;
		const Vector badgeSpot = landing + Vector(0.f, 0.f, 24.f);
		const bool onScreen = WorldToScreen(badgeSpot, at) && at.x >= 0.f && at.y >= 0.f && at.x <= screenSize.x && at.y <= screenSize.y;
		if (!onScreen && !warning.threat)
			continue;
		const float radius = 15.f;
		float pointerYaw = 0.f;
		if (!onScreen) {
			pointerYaw = DEG2RAD(Math::AngleNormalize(Math::CalcAngle(eye, landing).y - view.y));
			const float ring = screenSize.y * 0.28f; // wide: clear of the crosshair, about 300 px at 1080p
			at = Vector2D(screenSize.x * 0.5f - std::sin(pointerYaw) * ring, screenSize.y * 0.5f - std::cos(pointerYaw) * ring);
		}
		const float pulse = onScreen ? 1.f : 0.65f + 0.35f * std::sin(Interfaces::m_pGlobalVars->realtime * 8.f);
		const Color disc = warning.threat ? Color(190, 35, 35, int(215 * pulse)) : Color(22, 22, 28, int(215 * pulse));
		Render::Engine::CircleFilled(at.x, at.y, radius + 1.f, 28, Color(0, 0, 0, int(120 * pulse)));
		Render::Engine::CircleFilled(at.x, at.y, radius, 28, disc);
		Ring(at, radius + 2.f, onScreen ? share : 1.f, Color(255, 255, 255, int(220 * pulse)));
		if (!onScreen) {
			// a small triangle on the outside of the disc, pointing where it lands
			const Vector2D toward(-std::sin(pointerYaw), -std::cos(pointerYaw));
			const Vector2D side(-toward.y, toward.x);
			const Vector2D tip = at + toward * (radius + 9.f), base = at + toward * (radius + 3.f);
			Render::Engine::FilledTriangle(tip, base + side * 4.f, base - side * 4.f, Color(255, 255, 255, int(230 * pulse)));
		}
		const std::string icon = GetWeaponIcon(warning.type);
		const auto iconSize = Render::Engine::cs.size(icon);
		Render::Engine::cs.string(at.x, at.y - iconSize.m_height * 0.5f - 3.f, Color(255, 255, 255, int(235 * pulse)), icon, Render::Engine::ALIGN_CENTER);
		char seconds[16];
		snprintf(seconds, sizeof(seconds), "%.1fs", warning.timeLeft);
		Render::Engine::pixel_reg.string(at.x, at.y + 3.f, Color(255, 255, 255, int(220 * pulse)), seconds, Render::Engine::ALIGN_CENTER);
		if (warning.type == WEAPON_HEGRENADE && warning.threat) {
			char damage[24];
			snprintf(damage, sizeof(damage), lethal ? "-%d LETHAL" : "-%d", warning.damage);
			Render::Engine::pixel_reg.string(at.x, at.y + radius + 5.f, Color(red, green, blue, int(230 * pulse)), damage, Render::Engine::ALIGN_CENTER);
		}
	}
}

int CGrenadePrediction::Step(Vector& vecSrc, Vector& vecThrow, int tick, float interval) {
	// the game's smoke/decoy rest check sees the velocity the last collision left; checking it after this tick's
	// gravity read 5 u/s forever, so a resting smoke never went off and ran all 2048 ticks of traces every frame
	const Vector vecRestVelocity = vecThrow;

	// Apply gravity
	Vector move;
	AddGravityMove(move, vecThrow, interval, false);

	// Push entity
	CGameTrace tr;
	PushEntity(vecSrc, move, tr);

	int result = 0;
	// Check ending conditions
	if (CheckDetonate(vecRestVelocity, tr, tick, interval)) {
		result |= 1;
	}

	// Resolve collisions
	if (tr.fraction != 1.0f && !tr.plane.normal.IsZero()) {
		result |= 2; // Collision!
		ResolveFlyCollisionCustom(tr, vecThrow, interval);
	}

	if ((result & 1) || vecThrow == Vector(0, 0, 0) || tr.fraction != 1.0f) {
		QAngle angles;
		Math::AngleVectors(angles, (tr.endpos - tr.startpos).Normalized());
		vecBounces.push_back(std::make_pair(tr.endpos, Color(255, 0, 0)));
	}

	// Set new position
	vecSrc = tr.endpos;

	return result;
}

bool CGrenadePrediction::CheckDetonate(const Vector& vecThrow, const CGameTrace& tr, int tick, float interval) {
	// convert current simulation tick to time.
	float time = TICKS_TO_TIME(tick);

	switch (wpn_index) {
	case WEAPON_SMOKE:
		return vecThrow.Length() <= 0.1f && !(tick % TIME_TO_TICKS(0.2f));
	case WEAPON_DECOY:
		return vecThrow.Length() <= 0.2f && !(tick % TIME_TO_TICKS(0.2f));
	case WEAPON_MOLOTOV:
	case WEAPON_FIREBOMB:
		// Detonate when hitting the floor
		if (tr.fraction != 1.0f && (std::cos(DEG2RAD(g_Vars.weapon_molotov_maxdetonateslope->GetFloat())) <= tr.plane.normal.z))
			return true;

		// detonate if we have traveled for too long.
		// checked every 0.1s
		return time >= g_Vars.molotov_throw_detonate_time->GetFloat() && !(tick % TIME_TO_TICKS(0.1f));

	case WEAPON_FLASHBANG:
	case WEAPON_HEGRENADE:
	{
		return time >= 1.5f && !(tick % TIME_TO_TICKS(0.2f));
	}
	default:
		return false;
	}

	return false;
}

void CGrenadePrediction::TraceHull(Vector& src, Vector& end, CGameTrace& tr) {
	// Setup grenade hull
	static const Vector hull[2] = { Vector(-2.0f, -2.0f, -2.0f), Vector(2.0f, 2.0f, 2.0f) };

	CPredTraceFilter filter;
	filter.SetIgnoreClass(XorStr("CBaseCSGrenadeProjectile"));
	filter.entities = vecIgnoredEntities;

	Ray_t ray;
	ray.Init(src, end, hull[0], hull[1]);

	const unsigned int mask = 0x200400B;
	Interfaces::m_pEngineTrace->TraceRay(ray, mask, &filter, &tr);
}

void CGrenadePrediction::AddGravityMove(Vector& move, Vector& vel, float frametime, bool onground) {
	// gravity for grenades.
	float gravity = g_Vars.sv_gravity->GetFloat() * 0.4f;

	// move one tick using current velocity.
	move.x = vel.x * Interfaces::m_pGlobalVars->interval_per_tick;
	move.y = vel.y * Interfaces::m_pGlobalVars->interval_per_tick;

	// apply linear acceleration due to gravity.
	// calculate new z velocity.
	float z = vel.z - (gravity * Interfaces::m_pGlobalVars->interval_per_tick);

	// apply velocity to move, the average of the new and the old.
	move.z = ((vel.z + z) / 2.f) * Interfaces::m_pGlobalVars->interval_per_tick;

	// write back new gravity corrected z-velocity.
	vel.z = z;
}

void CGrenadePrediction::PushEntity(Vector& src, const Vector& move, CGameTrace& tr) {
	Vector vecAbsEnd = src;
	vecAbsEnd += move;

	// Trace through world
	TraceHull(src, vecAbsEnd, tr);
}

void CGrenadePrediction::ResolveFlyCollisionCustom(CGameTrace& tr, Vector& vecVelocity, float interval) {
	// Calculate elasticity
	float flSurfaceElasticity = 1.0;  // Assume all surfaces have the same elasticity

	//Don't bounce off of players with perfect elasticity
	if (tr.hit_entity && ((C_BaseEntity*)tr.hit_entity)->IsPlayer()) {
		flSurfaceElasticity = 0.3f;
	}

	// if its breakable glass and we kill it, don't bounce.
	// give some damage to the glass, and if it breaks, pass
	// through it.
	if (Autowall::IsBreakable((C_BaseEntity*)tr.hit_entity)) {
		auto player = (C_CSPlayer*)tr.hit_entity;

		if (player && player->m_iHealth() <= 10) { // todo: need scale damage and other stuff
			vecIgnoredEntities.push_back((C_BaseEntity*)tr.hit_entity);

			// slow our flight a little bit
			vecVelocity *= 0.4f;
			return;
		}
	}

	float flGrenadeElasticity = 0.45f;
	float flTotalElasticity = flGrenadeElasticity * flSurfaceElasticity;
	if (flTotalElasticity > 0.9f)
		flTotalElasticity = 0.9f;

	if (flTotalElasticity < 0.0f)
		flTotalElasticity = 0.0f;

	// Calculate bounce
	Vector vecAbsVelocity;
	PhysicsClipVelocity(vecVelocity, tr.plane.normal, vecAbsVelocity, 2.0f);
	vecAbsVelocity *= flTotalElasticity;

	// Stop completely once we move too slow
	float flSpeedSqr = vecAbsVelocity.Length2DSquared();
	static const float flMinSpeedSqr = 20.0f * 20.0f; // 30.0f * 30.0f in CSS
	if (flSpeedSqr < flMinSpeedSqr) {
		vecAbsVelocity.x = vecAbsVelocity.y = vecAbsVelocity.z = 0;
	}

	// Stop if on ground
	if (tr.plane.normal.z > 0.7f) {
		vecVelocity = vecAbsVelocity;
		vecAbsVelocity.Mul((1.0f - tr.fraction) * interval);
		PushEntity(tr.endpos, vecAbsVelocity, tr);
	}
	else {
		vecVelocity = vecAbsVelocity;
	}
}

int CGrenadePrediction::PhysicsClipVelocity(const Vector& in, const Vector& normal, Vector& out, float overbounce) {
	static const float STOP_EPSILON = 0.1f;

	float    backoff;
	float    change;
	float    angle;
	int        i, blocked;

	blocked = 0;

	angle = normal[2];

	if (angle > 0) {
		blocked |= 1;        // floor
	}
	if (!angle) {
		blocked |= 2;        // step
	}

	backoff = in.Dot(normal) * overbounce;

	for (i = 0; i < 3; i++) {
		change = normal[i] * backoff;
		out[i] = in[i] - change;
		if (out[i] > -STOP_EPSILON && out[i] < STOP_EPSILON) {
			out[i] = 0;
		}
	}

	return blocked;
}