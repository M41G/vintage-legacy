#include "GrenadePrediction.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Valve/CBaseHandle.hpp"
#include "../../SDK/Classes/entity.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Renderer/Render.hpp"
#include "../Rage/Autowall.h"
#include "../../SDK/Displacement.hpp"
#include <array>
#include <tuple>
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
	int ownDetonateTick = -1; // our own throw preview's detonation tick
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
		bool own = false;            // our own throw: drawn as its real flight while the aim preview waits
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
	// warnings, and our own nades in flight for the throw preview
	if (g_Vars.esp.nade_warning || g_Vars.esp.NadePred)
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

// points this near the camera are skipped (they would stretch across the screen); small cells need less room
static Vector LocalEye() {
	auto local = C_CSPlayer::GetLocalPlayer();
	return local ? local->GetEyePosition() : Vector(FLT_MAX, FLT_MAX, FLT_MAX);
}
static bool ProjectNear(const Vector& world, Vector2D& screen, const Vector& eye) {
	return (world - eye).Length() > 12.f && WorldToScreen(world, screen);
}
static bool ProjectNear(const Vector& world, Vector2D& screen) {
	return ProjectNear(world, screen, LocalEye());
}

// a ground disc filled as rings of small cells (each ray's radius from `radiusOf`, each ring's alpha from `alphaOf`,
// ring 1 innermost). Drawn as wedges from the middle, a wedge with a point under or behind the camera dropped out
// whole and cut a slice to the edge; now only the cells there do
template <typename Radius, typename Alpha>
static void FillGroundDisc(const Vector& centre, int rays, int rings, Radius radiusOf, Alpha alphaOf, Color tint) {
	std::vector<Vector2D> inner(rays), outer(rays);
	std::vector<char> innerOk(rays), outerOk(rays);
	Vector2D middle;
	const Vector eye = LocalEye();
	const bool middleOk = ProjectNear(centre, middle, eye);
	for (int ring = 1; ring <= rings; ++ring) {
		for (int i = 0; i < rays; ++i) {
			const float angle = DirectX::XM_2PI * i / rays;
			const float r = radiusOf(i) * ring / rings;
			outerOk[i] = ProjectNear(centre + Vector(std::cos(angle) * r, std::sin(angle) * r, 1.f), outer[i], eye);
		}
		const Color fill(tint.r(), tint.g(), tint.b(), alphaOf(ring));
		for (int i = 0; i < rays; ++i) {
			const int j = (i + 1) % rays;
			if (!outerOk[i] || !outerOk[j])
				continue;
			if (ring == 1) {
				if (middleOk)
					Render::Engine::FilledTriangle(middle, outer[i], outer[j], fill);
			}
			else if (innerOk[i] && innerOk[j]) {
				Render::Engine::FilledTriangle(inner[i], outer[i], outer[j], fill);
				Render::Engine::FilledTriangle(inner[i], outer[j], inner[j], fill);
			}
		}
		std::swap(inner, outer);
		std::swap(innerOk, outerOk);
	}
}

// a soft filled disc on the ground with a glowing edge: where fire spreads or smoke blooms
static void DrawArea(const Vector& centre, float radius, Color tint) {
	constexpr int SEGMENTS = 48;
	FillGroundDisc(centre, SEGMENTS, 2, [&](int) { return radius; }, [](int) { return 45; }, tint);

	const Color edge(tint.r(), tint.g(), tint.b(), 220), glow(tint.r(), tint.g(), tint.b(), 60);
	Vector2D previous;
	bool previousOk = false;
	for (int k = 0; k <= SEGMENTS; ++k) {
		const float angle = DirectX::XM_2PI * k / SEGMENTS;
		Vector2D current;
		const bool ok = ProjectNear(centre + Vector(std::cos(angle) * radius, std::sin(angle) * radius, 1.f), current);
		if (ok && previousOk) {
			Render::Engine::Line(previous - Vector2D(0, 1), current - Vector2D(0, 1), glow);
			Render::Engine::Line(previous + Vector2D(0, 1), current + Vector2D(0, 1), glow);
			Render::Engine::Line(previous, current, edge);
		}
		previous = current;
		previousOk = ok;
	}
}

// the HE field as damage bands (1+, 20+, 50+ before armor), each cut off where a wall stops the blast
// the HE field: a soft fill that is strongest at the blast and fades to nothing at its reach, a glowing outer
// edge, and one thin ring where it deals 50+ (before armor); every ray stops where a wall stops the blast.
// Three solid stacked bands read heavy and blocky
static void DrawHeField(const Vector& blast, const HeReach& reach, Color tint) {
	const auto ringAt = [&](float radius, Vector2D (&points)[HE_RAYS], bool (&valid)[HE_RAYS]) {
		for (int i = 0; i < HE_RAYS; ++i) {
			const float angle = DirectX::XM_2PI * i / HE_RAYS;
			const float r = std::min(reach[i], radius);
			valid[i] = ProjectNear(blast + Vector(std::cos(angle) * r, std::sin(angle) * r, 1.f), points[i]);
		}
	};

	// fill: eight rings, most opaque at the blast and fading to nothing at its reach
	const float outer = HeRadiusFor(1.f);
	constexpr int RINGS = 4;
	FillGroundDisc(blast, HE_RAYS, RINGS, [&](int i) { return std::min(reach[i], outer); },
		[](int ring) { return 18 * (RINGS - ring + 1); }, tint);

	// the outer edge, glowing, and the 50+ ring, thin
	for (const auto& [radius, alpha, glow] : { std::tuple{ outer, 210, true }, { HeRadiusFor(50.f), 120, false } }) {
		Vector2D points[HE_RAYS];
		bool valid[HE_RAYS];
		ringAt(radius, points, valid);
		for (int i = 0; i < HE_RAYS; ++i) {
			const int j = (i + 1) % HE_RAYS;
			if (!valid[i] || !valid[j])
				continue;
			if (glow) {
				Render::Engine::Line(points[i] - Vector2D(0, 1), points[j] - Vector2D(0, 1), Color(tint.r(), tint.g(), tint.b(), alpha / 4));
				Render::Engine::Line(points[i] + Vector2D(0, 1), points[j] + Vector2D(0, 1), Color(tint.r(), tint.g(), tint.b(), alpha / 4));
			}
			Render::Engine::Line(points[i], points[j], Color(tint.r(), tint.g(), tint.b(), alpha));
		}
	}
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

// an arc from 12 o'clock, clockwise over `share` of the circle, `thickness` px wide outward from `radius`: lines
// a pixel apart, with a faint one just past each edge so it reads smooth
static void Arc(const Vector2D& at, float radius, float share, Color color, float thickness) {
	constexpr int SEGMENTS = 48;
	share = std::clamp(share, 0.f, 1.f);
	const int count = std::max(1, int(SEGMENTS * share));
	const int lines = std::max(1, int(std::lround(thickness)));
	const Color soft(color.r(), color.g(), color.b(), color.a() / 3);
	for (int k = 0; k < count; ++k) {
		const float a0 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * k / count;
		const float a1 = -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share * (k + 1) / count;
		const Vector2D p0(std::cos(a0), std::sin(a0)), p1(std::cos(a1), std::sin(a1));
		Render::Engine::Line(at + p0 * (radius - 0.7f), at + p1 * (radius - 0.7f), soft);
		Render::Engine::Line(at + p0 * (radius + lines - 0.3f), at + p1 * (radius + lines - 0.3f), soft);
		for (int line = 0; line < lines; ++line)
			Render::Engine::Line(at + p0 * (radius + line), at + p1 * (radius + line), color);
	}
	// rounded ends on a part ring
	if (share > 0.f && share < 1.f) {
		const float middle = radius + (lines - 1) * 0.5f, cap = lines * 0.5f + 0.2f;
		for (const float a : { -DirectX::XM_PIDIV2, -DirectX::XM_PIDIV2 + DirectX::XM_2PI * share })
			Render::Engine::SmoothCircle(at.x + std::cos(a) * middle, at.y + std::sin(a) * middle, cap, color);
	}
}

// where a nade lands: its icon (full size, drop shadow) in a ring that drains as the fuse runs down, then its name,
// the seconds until it goes off, and an optional line under that. `danger` (0..1, the share of our health it takes)
// fills the dark disc with a red glow from the centre out: wider and brighter the more it would hurt
static void LandingMark(const Vector2D& at, int type, Color iconColor, float share, float seconds, const std::string& below, Color belowColor,
	float danger = 0.f) {
	const float k = Render::Engine::UiScale();
	const std::string icon = GetWeaponIcon(type);
	const auto size = Render::Engine::cs.size(icon);
	const float radius = std::max(size.m_width, size.m_height) * 0.5f + 7.f * k;
	// a dark disc behind it (feathered edge) so it reads on bright walls and sky
	Render::Engine::SmoothCircle(at.x, at.y, radius - 0.5f, Color(14, 14, 18, iconColor.a() * 200 / 255));
	if (danger > 0.f) {
		// stacked discs, largest first, each a little more red: the centre gets them all, the edge one
		constexpr int STEPS = 10;
		danger = std::clamp(danger, 0.f, 1.f);
		const float fill = (radius - 0.5f) * (0.45f + 0.55f * danger);
		const int stepAlpha = int((40.f + 120.f * danger) / STEPS * iconColor.a() / 255.f);
		for (int i = 0; i < STEPS; ++i)
			Render::Engine::SmoothCircle(at.x, at.y, fill * (1.f - float(i) / STEPS), Color(230, 30, 40, stepAlpha));
	}
	const float thickness = 3.f * k; // was a single line: the time left was hard to read at a glance
	Arc(at, radius, 1.f, Color(255, 255, 255, iconColor.a() / 4), thickness);
	Arc(at, radius, share, Color(iconColor.r(), iconColor.g(), iconColor.b(), iconColor.a()), thickness);
	// the icon always white: the ring carries the state colour
	Render::Engine::cs.string(at.x, at.y - size.m_height * 0.5f, Color(255, 255, 255, iconColor.a()), icon, Render::Engine::ALIGN_CENTER);

	const char* name = type == WEAPON_HEGRENADE ? "NADE" : (type == WEAPON_MOLOTOV || type == WEAPON_FIREBOMB) ? "MOLLY"
		: type == WEAPON_SMOKE ? "SMOKE" : type == WEAPON_FLASHBANG ? "FLASH" : "DECOY";
	char time[16];
	snprintf(time, sizeof(time), "%.1fs", std::max(seconds, 0.f));
	float y = at.y + radius + thickness + 3.f * k;
	Render::Engine::pixel_reg.string(at.x, y, Color(235, 235, 235, iconColor.a()), name, Render::Engine::ALIGN_CENTER);
	y += Render::Engine::pixelLine;
	Render::Engine::pixel_reg.string(at.x, y, Color(200, 200, 200, iconColor.a()), time, Render::Engine::ALIGN_CENTER);
	if (!below.empty())
		Render::Engine::pixel_reg.string(at.x, y + Render::Engine::pixelLine, belowColor, below, Render::Engine::ALIGN_CENTER);
}

// predictions are redone every tick from a noisy velocity, so the drawn path eases toward each new one instead
// of jumping: resampled to fixed points along its length, each point slides a share of the way every frame
constexpr int EASED_POINTS = 48;
struct EasedPath {
	std::array<Vector, EASED_POINTS> points{};
	bool valid = false;
	float last = 0.f;
};

static void Resample(const std::vector<Vector>& path, std::array<Vector, EASED_POINTS>& out) {
	if (path.size() < 2) {
		out.fill(path.empty() ? Vector() : path.front());
		return;
	}
	std::vector<float> along(path.size(), 0.f);
	for (size_t i = 1; i < path.size(); ++i)
		along[i] = along[i - 1] + (path[i] - path[i - 1]).Length();
	size_t segment = 1;
	for (int k = 0; k < EASED_POINTS; ++k) {
		const float want = along.back() * k / (EASED_POINTS - 1);
		while (segment + 1 < path.size() && along[segment] < want)
			++segment;
		const float span = along[segment] - along[segment - 1];
		const float t = span > 0.f ? std::clamp((want - along[segment - 1]) / span, 0.f, 1.f) : 1.f;
		out[k] = path[segment - 1] + (path[segment] - path[segment - 1]) * t;
	}
}

static const std::array<Vector, EASED_POINTS>& Ease(EasedPath& eased, const std::vector<Vector>& path) {
	std::array<Vector, EASED_POINTS> target;
	Resample(path, target);
	const float now = Interfaces::m_pGlobalVars->realtime;
	const float dt = now - eased.last;
	eased.last = now;
	// a fresh path, a long pause, or a landing that moved a room away: show the new one at once
	if (!eased.valid || dt > 0.25f || dt < 0.f || (target.back() - eased.points.back()).Length() > 300.f) {
		eased.points = target;
		eased.valid = true;
		return eased.points;
	}
	const float blend = 1.f - std::exp(-dt * 14.f); // ease-out, frame rate independent
	for (int k = 0; k < EASED_POINTS; ++k)
		eased.points[k] += (target[k] - eased.points[k]) * blend;
	return eased.points;
}

void CGrenadePrediction::Paint() {
	C_CSPlayer* pLocal = C_CSPlayer::GetLocalPlayer();

	if (!pLocal || pLocal->IsDead())
		return;

	// our own nade in the air is drawn from its real flight; the aim preview waits until it lands
	const bool ownInFlight = std::any_of(warnings.begin(), warnings.end(), [](const auto& w) { return w.second.own; });
	if (g_Vars.esp.nade_warning || ownInFlight)
		PaintWarnings(pLocal);

	if (!g_Vars.esp.NadePred || ownInFlight)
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

		static EasedPath ownPath;
		const auto& eased = Ease(ownPath, vecPath);
		// the path logs a point every few ticks, not every tick: the time comes from the simulation itself
		const float flight = TICKS_TO_TIME(std::max(ownDetonateTick, 0));
		const Vector landing = eased.back();
		const bool lethal = target.second && target.first >= target.second->m_iHealth();
		if (target.second)
			g_Vars.globals.bReleaseGrenade = lethal;

		// what it covers where it lands
		// the same look as the warnings for enemy nades, in the menu's theme colour
		Color theme = Render::Engine::Theme();
		if (wpn_index == WEAPON_HEGRENADE)
			DrawHeField(landing, TraceHeReach(landing), theme);
		else if (wpn_index == WEAPON_MOLOTOV || wpn_index == WEAPON_FIREBOMB)
			DrawArea(landing, 131.f, theme);
		else if (wpn_index == WEAPON_SMOKE)
			DrawArea(landing, 144.f, Color(200, 205, 220));

		// the path: a glowing line, faint at the hand and full at the landing
		for (int i = 1; i < EASED_POINTS; ++i) {
			const float along = float(i) / float(EASED_POINTS - 1);
			if (ProjectAway(eased[i - 1], ab) && ProjectAway(eased[i], cd))
				GlowLine(ab, cd, theme.r(), theme.g(), theme.b(), int(230.f * (0.4f + 0.6f * along)));
		}

		// every bounce on the way
		for (size_t i = 0; i + 1 < vecBounces.size(); ++i) {
			Vector2D at;
			if (ProjectAway(vecBounces[i].first, at)) {
				Render::Engine::SmoothCircle(at.x, at.y, 4.f, Color(0, 0, 0, 150));
				Render::Engine::SmoothCircle(at.x, at.y, 2.5f, theme);
			}
		}

		// where it lands: the icon and name, and the damage or reach on the best target under them
		Vector2D at;
		if (ProjectAway(landing + Vector(0.f, 0.f, 24.f), at)) {
			std::string label;
			if (target.second)
				label = wpn_index == WEAPON_HEGRENADE ? "-" + std::to_string(int(target.first)) : "REACHES ENEMY";
			LandingMark(at, wpn_index, lethal ? Color(137, 255, 145, 240) : Color(255, 255, 255, 240), 1.f, flight, label,
				lethal ? Color(137, 255, 145, 230) : wpn_index == WEAPON_HEGRENADE ? Color(255, 70, 70, 230) : Color(255, 255, 255, 220));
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
	flVel = std::clamp(flVel, 15.f, 750.f);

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
	ownDetonateTick = RunSimulation(vecSrc, vecThrow, 0);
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
			// flashbangs share this class; smokes, flashes and decoys are never tracked, ours included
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
		const bool own = thrower == pLocal;
		if (thrower && thrower != pLocal && thrower->IsTeammate(pLocal) && !friendlyFire)
			continue;
		if (own ? !g_Vars.esp.NadePred : !g_Vars.esp.nade_warning)
			continue; // nothing will draw it

		Warning warning;
		auto previous = tracked.find(i);
		const bool known = previous != tracked.end() && previous->second.entity == entity;
		warning.firstSeen = known ? previous->second.firstSeen : curtime;
		warning.entity = entity;
		warning.type = type;
		warning.own = own;
		warning.lastOrigin = entity->m_vecOrigin();
		warning.lastSimTime = entity->m_flSimulationTime();
		warning.velocity = known ? previous->second.velocity : Vector();

		// shortcut: uses the interpolated origin, so the path starts ~lerp behind; switch to the network origin if paths look late
		// velocity measured from the grenade's own networked moves; the netvar is only a fallback
		// for the first sighting, and only if it reads like a velocity
		const float dt = known ? warning.lastSimTime - previous->second.lastSimTime : 0.f;
		if (known && dt > 0.f) {
			warning.velocity = (warning.lastOrigin - previous->second.lastOrigin) * (1.f / dt);
			// that is the average over the gap; gravity (sv_gravity * 0.4 for grenades) took a further g * dt / 2
			// off the climb by the newest position, which is where the simulation starts
			warning.velocity.z -= g_Vars.sv_gravity->GetFloat() * 0.4f * dt * 0.5f;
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

void CGrenadePrediction::PaintWarnings(C_CSPlayer* pLocal) {
	const Vector2D screenSize = Render::GetScreenSize();
	QAngle view;
	Interfaces::m_pEngine->GetViewAngles(view);
	const Vector eye = pLocal->GetEyePosition();

	// one eased path per grenade; drop the ones that are gone
	static std::map<int, EasedPath> easedPaths;
	for (auto it = easedPaths.begin(); it != easedPaths.end();)
		it = warnings.count(it->first) ? std::next(it) : easedPaths.erase(it);
	// and the off-screen pointers' eased angle: entity -> (angle, realtime last drawn)
	static std::map<int, std::pair<float, float>> easedPointers;
	for (auto it = easedPointers.begin(); it != easedPointers.end();)
		it = warnings.count(it->first) ? std::next(it) : easedPointers.erase(it);

	for (const auto& [index, warning] : warnings) {
		if (warning.own ? !g_Vars.esp.NadePred : !g_Vars.esp.nade_warning)
			continue;
		const auto& path = Ease(easedPaths[index], warning.path);
		const bool lethal = warning.type == WEAPON_HEGRENADE && warning.damage >= pLocal->m_iHealth();
		// the menu's theme colour, dimmer when it can't reach us; red only when it would kill us
		Color tint = lethal ? Color(255, 60, 60) : Render::Engine::Theme();
		const int red = tint.r(), green = tint.g(), blue = tint.b();
		const Vector landing = path.back();
		const float fuse = warning.type == WEAPON_HEGRENADE ? 1.5f
			: g_Vars.molotov_throw_detonate_time ? g_Vars.molotov_throw_detonate_time->GetFloat() : 2.f;
		// path: a glowing line, faint where the nade is now and full at the landing, fading out as it goes off
		const float fadeOut = std::clamp(warning.timeLeft / 0.4f, 0.25f, 1.f);
		Vector2D a, b;
		for (int i = 1; i < EASED_POINTS; ++i) {
			const float along = float(i) / float(EASED_POINTS - 1);
			if (WorldToScreen(path[i - 1], a) && WorldToScreen(path[i], b))
				GlowLine(a, b, red, green, blue, int(230.f * fadeOut * (0.4f + 0.6f * along)));
		}

		// where it lands: the area it will cover (HE damage bands when it reaches us, the fire's spread for a molotov)
		if (warning.type == WEAPON_HEGRENADE) {
			if (warning.threat)
				DrawHeField(landing, warning.reach, tint);
			else
				Render::Engine::WorldCircle(landing, 14.f, Color(red, green, blue, 200));
		}
		else
			DrawArea(landing, 131.f, tint);

		// the mark stands over the landing; off screen it sits on a ring round the crosshair, pointing at the landing
		Vector2D at;
		const Vector badgeSpot = landing + Vector(0.f, 0.f, 24.f);
		const bool onScreen = WorldToScreen(badgeSpot, at) && at.x >= 0.f && at.y >= 0.f && at.x <= screenSize.x && at.y <= screenSize.y;
		if (!onScreen && !warning.threat)
			continue;
		const float k = Render::Engine::UiScale(); // sizes are for 1080 lines, like the fonts drawn in them
		float pointerYaw = 0.f;
		if (!onScreen) {
			// the landing's direction across the screen: how far right of us and how far up it is, seen from our view.
			// (Yaw alone pointed up for a molotov at our feet while we looked at the sky; Math::CalcAngle measures from its
			// second point to its first, which once put the pointer 180 degrees off.) Straight behind: the bottom
			Vector forward, right, up;
			Math::AngleVectors(view, forward, right, up);
			const Vector toLanding = landing - eye;
			float across = toLanding.Dot(right), down = -toLanding.Dot(up);
			if (std::fabs(across) + std::fabs(down) < 1.f)
				down = 1.f;
			// the angle the ring uses: at = centre - (sin, cos) * ring
			const float target = RAD2DEG(std::atan2(-across, -down));
			// eased toward the newest prediction along the shortest way round: each tick's prediction moves a little,
			// and the pointer jittered with it. A fresh nade starts where it points
			const float now = Interfaces::m_pGlobalVars->realtime;
			auto [it, fresh] = easedPointers.try_emplace(index, target, now);
			if (!fresh && now - it->second.second > 0.5f)
				it->second.first = target; // not drawn for a while (it was on screen): start over
			const float frameTime = std::clamp(now - it->second.second, 0.f, 0.1f);
			it->second.first = Math::AngleNormalize(it->second.first
				+ Math::AngleNormalize(target - it->second.first) * (1.f - std::exp(-frameTime * 10.f)));
			it->second.second = now;
			pointerYaw = DEG2RAD(it->second.first);
			const float ring = screenSize.y * 0.28f; // wide: clear of the crosshair, about 300 px at 1080p
			at = Vector2D(screenSize.x * 0.5f - std::sin(pointerYaw) * ring, screenSize.y * 0.5f - std::cos(pointerYaw) * ring);
		}
		const float pulse = 1.f; // the off-screen pointer used to pulse; read as blinking
		// the icon in white, the theme colour when it can reach us, red when it would kill us
		const Color iconColor = lethal ? Color(255, 60, 60, int(240 * pulse))
			: warning.threat ? Color(red, green, blue, int(240 * pulse)) : Color(255, 255, 255, int(235 * pulse));
		if (!onScreen) {
			// off screen: a small triangle beside the icon, pointing where it lands
			const Vector2D toward(-std::sin(pointerYaw), -std::cos(pointerYaw));
			const Vector2D side(-toward.y, toward.x);
			const Vector2D tip = at + toward * (18.f * k), base = at + toward * (12.f * k);
			Render::Engine::FilledTriangle(tip, base + side * 4.f * k, base - side * 4.f * k, Color(255, 255, 255, int(230 * pulse)));
		}
		std::string below;
		if (warning.type == WEAPON_HEGRENADE && warning.threat)
			below = lethal ? "-" + std::to_string(warning.damage) + " LETHAL" : "-" + std::to_string(warning.damage);
		// the red fill: an HE's damage as a share of our health, a molotov that reaches us at half
		const float danger = !warning.threat ? 0.f : warning.type == WEAPON_HEGRENADE
			? float(warning.damage) / std::max(pLocal->m_iHealth(), 1) : 0.5f;
		LandingMark(at, warning.type, iconColor, warning.timeLeft / fuse, warning.timeLeft, below, Color(255, 70, 70, int(230 * pulse)), danger); // damage reads red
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
		if (vecBounces.empty() || (vecBounces.back().first - tr.endpos).Length() > 1.f)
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

	// as the 1.36.2.9 server runs it (server.dll 0x103a3e5f..0x103a412f): speed on all three axes; a floor is a
	// normal steeper than 0.7, or than 0.1 while slower than 20 u/s; only a floor stops it (under 20 u/s), a wall
	// never does; and a fast floor bounce (over ~310 u/s) heading steeply off the floor loses speed (x 1.5 - dot).
	// We checked horizontal speed on every surface, so a nade dropping onto a floor died on its first bounce
	const float flSpeedSqr = vecAbsVelocity.LengthSquared();
	const bool floor = tr.plane.normal.z > 0.7f || (tr.plane.normal.z > 0.1f && flSpeedSqr < 400.f);
	if (!floor) {
		vecVelocity = vecAbsVelocity;
		return;
	}

	if (flSpeedSqr > 96000.f) {
		const float dot = vecAbsVelocity.Normalized().Dot(tr.plane.normal);
		if (dot > 0.5f)
			vecAbsVelocity *= 1.5f - dot;
	}

	if (flSpeedSqr < 400.f) {
		vecVelocity.Init();
		return;
	}

	// the rest of this tick, at the bounced velocity
	vecVelocity = vecAbsVelocity;
	vecAbsVelocity.Mul((1.0f - tr.fraction) * interval);
	PushEntity(tr.endpos, vecAbsVelocity, tr);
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