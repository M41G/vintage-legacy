#include "WeatherController.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Hooking/Hooked.hpp"
#include "../Visuals/EventLogger.hpp"
#include <xmmintrin.h>

// The particle weather (Aztec's rain, the winter maps' snow) falls inside its entity's collision shape: client.dll
// (1.36.2.9, 0x1059d29c) takes the entity's model index, asks IVModelInfoClient::GetVCollide (slot 4) for it, and turns
// the first solid into triangles with IPhysicsCollision::CreateDebugMesh (slot 41). Our entity has no model (index 0), so
// GetVCollide is hooked to answer index 0 with a box over the whole map while that weather is on. The box comes from
// IPhysicsCollision::BBoxToCollide, slot 29 in this vphysics.dll (one more than the public interface: its slot 29 opens
// with the "mins == maxs: no box" check; CreateDebugMesh at 41 and DestroyDebugMesh at 42 line up the same way)
namespace {
	struct WeatherVCollide {            // vcollide_t
		unsigned short solidCount : 15; // the rain code reads this word & 0x7fff
		unsigned short isPacked : 1;
		unsigned short descSize;
		void** solids;                  // CPhysCollide*[solidCount]
		char* keyValues;
		void* userData;
	};
	// what each step really did, for the [weather] diagnostic line
	int s_hookCalls = 0, s_hookAnswered = 0, s_hookLastIndex = -999, s_weatherWakes = 0;
	int s_peakParticles[8] = {};        // most live particles seen in a rain entity's near effect between two prints
	int s_boxVerts = -1;                // CreateDebugMesh on our own box: 36 expected (12 triangles)
	int s_precacheIndex[2] = { -999, -999 };
	bool s_precacheFound = false;
	void* s_weatherBox = nullptr;       // shortcut: made once, kept until the game closes (one small box)
	WeatherVCollide s_weatherCollide{};
	bool s_weatherBoxActive = false;    // only while particle weather is on: index 0 answers normally otherwise

	// The box, sized like a mapper's rain brush around where we stand: de_aztec's own is 10048 x 6080 wide and its top
	// sits about 1200 units over the ground (-4992 -3040 -960 to 5056 3040 1216, from its .bsp), and its entity reads the
	// same as ours in every diagnostic value. The first box reached 16384 units every way and nothing fell: the rain's
	// particles are tested against this volume as they spawn (rain_fx.pcf, "Cull relative to Ray Trace Environment"),
	// so its top is kept at a mapper's distance. Rebuilt for each new entity (a new map, or us climbing out of it)
	Vector s_boxMins, s_boxMaxs;
	void* WeatherPhysics() {
		static void* physics = Interfaces::CreateInterface(XorStr("vphysics.dll"), XorStr("VPhysicsCollision007"));
		return physics;
	}
	// safe at any time: the game copies the box's triangles into its own rain volumes when it builds them
	void FreeWeatherBox() {
		using DestroyCollideFn = void(__thiscall*)(void*, void*);
		if (void* physics = WeatherPhysics(); physics && s_weatherBox)
			(*reinterpret_cast<DestroyCollideFn**>(physics))[16](physics, s_weatherBox); // slot 16: DestroyCollide (public 15, +1)
		s_weatherBox = nullptr;
	}
	void* WeatherBox(const Vector& around) {
		void* physics = WeatherPhysics();
		if (!physics)
			return nullptr;
		using BBoxToCollideFn = void*(__thiscall*)(void*, const Vector&, const Vector&);
		FreeWeatherBox();
		const Vector mins(around.x - 6000.f, around.y - 6000.f, around.z - 1024.f), maxs(around.x + 6000.f, around.y + 6000.f, around.z + 1280.f);
		s_boxMins = mins;
		s_boxMaxs = maxs;
		s_weatherBox = (*reinterpret_cast<BBoxToCollideFn**>(physics))[29](physics, mins, maxs);
		if (s_weatherBox) {
			s_weatherCollide.solidCount = 1;
			s_weatherCollide.solids = &s_weatherBox;
			// the same call the rain code makes on it (slot 41), and its cleanup (slot 42)
			using CreateDebugMeshFn = int(__thiscall*)(void*, const void*, Vector**);
			using DestroyDebugMeshFn = void(__thiscall*)(void*, int, Vector*);
			Vector* verts = nullptr;
			s_boxVerts = (*reinterpret_cast<CreateDebugMeshFn**>(physics))[41](physics, s_weatherBox, &verts);
			(*reinterpret_cast<DestroyDebugMeshFn**>(physics))[42](physics, s_boxVerts, verts);
		}
		return s_weatherBox;
	}
}

// The second thing particle weather needs: a particle system only draws once it is PRECACHED (the public Source SDK's
// CParticleSystemDefinition::GetMaterial returns NULL until then, and the effect counts as invalid). The server precaches
// "rain" and the rest only on maps with their own func_precipitation, so elsewhere ParticleProp()->Create made nothing:
// no rain, no error. This is the client's own PrecacheParticleSystem (client.dll 1.36.2.9, 0x1021f4e0: the name in ecx,
// added to the ParticleEffectNames table client-side, then precached by the particle manager), the function the game
// itself calls for "weapon_tracers" and its other client-only effects
static void PrecacheWeatherParticles(std::initializer_list<const char*> names) {
	static const auto precache = reinterpret_cast<int(__fastcall*)(const char*)>(Memory::Scan(XorStr("client.dll"),
		XorStr("56 57 8B F9 8B 0D ? ? ? ? 6A 00 6A FF 57 8B 01 6A 00 FF 50 20 8B F0 57 56 E8")));
	s_precacheFound = precache != nullptr;
	if (!precache)
		return;
	int slot = 0;
	for (const char* name : names) {
		const int index = precache(name);
		if (slot < 2)
			s_precacheIndex[slot++] = index;
	}
}

// Debug > Weather. Every 2 seconds while a weather option is on: the real state of every step, read from the game's own
// objects (offsets from client.dll 1.36.2.9's rain code, see the notes above), one line per rain entity the game knows
// (the map's own included: on de_aztec that is the reference to compare ours with), and the game's volume ray test
static void WeatherDiagnostics(C_BaseEntity* ours) {
	const uintptr_t client = reinterpret_cast<uintptr_t>(GetModuleHandleA("client.dll"));
	if (!client)
		return;
	const auto global = [&](uintptr_t address) { return client + (address - 0x10000000); }; // the DLL's own base is 0x10000000
	const int precipCount = *reinterpret_cast<int*>(global(0x14f04104));
	void** precips = *reinterpret_cast<void***>(global(0x14f040f8));
	// every frame: the most particles any near effect held (a print every 2 seconds would miss short-lived ones)
	for (int i = 0; i < precipCount && i < 8 && precips; ++i) {
		if (!precips[i])
			continue;
		void* nearNow = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(precips[i]) + 0xA7C);
		if (nearNow)
			s_peakParticles[i] = (std::max)(s_peakParticles[i], *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(nearNow) + 0x40));
	}
	static float nextPrint = 0.f;
	const float now = Interfaces::m_pGlobalVars->realtime;
	if (now < nextPrint && now > nextPrint - 3.f)
		return;
	nextPrint = now + 2.f;
	const int envCount = *reinterpret_cast<int*>(global(0x14f04118));
	void** envs = *reinterpret_cast<void***>(global(0x14f0410c));
	const auto triangles = [&](int index) {
		return envCount > index && envs && envs[index] ? *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(envs[index]) + 0x70) : -1;
	};
	static ConVar* densityVar = Interfaces::m_pCvar->FindVar(XorStr("r_RainParticleDensity"));
	static ConVar* drawVar = Interfaces::m_pCvar->FindVar(XorStr("r_drawparticles"));
	char line[640];
	snprintf(line, sizeof(line),
		"[weather] precache fn %d -> %d, %d | box %p, %d verts, z %.0f to %.0f | hook asked %d (last index %d), answered %d | woken %d times | "
		"rain entities %d, volumes %d: %d and %d triangles | r_RainParticleDensity %.2f, r_drawparticles %d",
		int(s_precacheFound), s_precacheIndex[0], s_precacheIndex[1], s_weatherBox, s_boxVerts, s_boxMins.z, s_boxMaxs.z, s_hookCalls, s_hookLastIndex,
		s_hookAnswered, s_weatherWakes, precipCount, envCount, triangles(0), triangles(1),
		densityVar ? densityVar->GetFloat() : -1.f, drawVar ? drawVar->GetInt() : -1);
	PrintDebugLine(line, Color(120, 200, 255));

	// The game's own volume test, run from here: four rays against rain volume 0 through the particle system's query
	// (client.dll global 0x14f054c8, slot 21 = TraceAgainstRayTraceEnv; the same call the rain's "Cull relative to Ray
	// Trace Environment" makes at 0x106a3251, which kills a drop whose ray straight up misses). Rays: up from our eye, up
	// from where drops spawn (eye + 180), down from there, and level along +x. For each: the triangle hit (-1 none), how
	// far, and the hit surface's normal z
	if (C_CSPlayer* local = C_CSPlayer::GetLocalPlayer()) {
		struct alignas(16) Rays { __m128 ox, oy, oz, dx, dy, dz; };
		struct alignas(16) Result { __m128 nx, ny, nz; int ids[4]; __m128 distance; };
		void* query = *reinterpret_cast<void**>(global(0x14f054c8));
		if (query && envCount > 0) {
			const Vector eye = local->C_BasePlayer::GetEyePosition();
			Rays rays;
			rays.ox = _mm_set1_ps(eye.x);
			rays.oy = _mm_set1_ps(eye.y);
			rays.oz = _mm_setr_ps(eye.z, eye.z + 180.f, eye.z + 180.f, eye.z);
			rays.dx = _mm_setr_ps(0.f, 0.f, 0.f, 1.f);
			rays.dy = _mm_setzero_ps();
			rays.dz = _mm_setr_ps(1.f, 1.f, -1.f, 0.f);
			Result result;
			result.ids[0] = result.ids[1] = result.ids[2] = result.ids[3] = -2; // -2: the call never wrote it
			result.nx = result.ny = result.nz = result.distance = _mm_setzero_ps();
			using TraceFn = void(__thiscall*)(void*, int, const Rays&, __m128, __m128, Result*, int);
			(*reinterpret_cast<TraceFn**>(query))[21](query, 0, rays, _mm_setzero_ps(), _mm_set1_ps(3.4e38f), &result, -1);
			alignas(16) float distance[4], normalZ[4];
			_mm_store_ps(distance, result.distance);
			_mm_store_ps(normalZ, result.nz);
			snprintf(line, sizeof(line),
				"[weather]   volume test from eye %.0f %.0f %.0f: up from eye: hit %d at %.0f (normal z %+.1f) | up from spawn height: hit %d at %.0f "
				"(normal z %+.1f) | down: hit %d at %.0f (normal z %+.1f) | level +x: hit %d at %.0f",
				eye.x, eye.y, eye.z, result.ids[0], distance[0], normalZ[0], result.ids[1], distance[1], normalZ[1],
				result.ids[2], distance[2], normalZ[2], result.ids[3], distance[3]);
			PrintDebugLine(line, Color(120, 200, 255));
		}
	}

	static void* lastNear[8] = {};
	static int changes[8] = {};
	for (int i = 0; i < precipCount && i < 8 && precips; ++i) {
		const uintptr_t e = reinterpret_cast<uintptr_t>(precips[i]);
		if (!e)
			continue;
		C_BaseEntity* entity = reinterpret_cast<C_BaseEntity*>(e);
		IClientNetworkable* networkable = entity->GetClientNetworkable();
		const bool initialised = *reinterpret_cast<bool*>(e + 0xAA1);
		const char* inner = *reinterpret_cast<const char**>(e + 0xA68);
		const char* outer = *reinterpret_cast<const char**>(e + 0xA70);
		void* nearEffect = *reinterpret_cast<void**>(e + 0xA7C);
		if (nearEffect != lastNear[i])
			++changes[i];
		lastNear[i] = nearEffect;
		void* alphaProperty = *reinterpret_cast<void**>(e + 0x394);
		const Vector origin = entity->m_vecOrigin();
		// inside an effect: its particle collection starts at +0x10; live particles at collection +0x30 and its own
		// dormant flag at +0x54 (client.dll 0x106924c5, the "is it finished" test). Sampled now and the peak since last print
		void* farEffect = *reinterpret_cast<void**>(e + 0xA88);
		const auto particles = [](void* effect) { return effect ? *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(effect) + 0x40) : -1; };
		const auto effectDormant = [](void* effect) { return effect ? int(*reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(effect) + 0x64)) : -1; };
		snprintf(line, sizeof(line),
			"[weather]   #%d %s: entity index %d, type %d, model index %d, dormant %d, density %.2f, alpha %d, origin %.0f %.0f %.0f | "
			"init %d, emitter %d | effects: near %p far %p outer %p (near changed %d times) | particles now: near %d far %d (peak %d), "
			"effect dormant %d | names %s / %s",
			i, entity == ours ? "OURS" : "the map's", networkable ? networkable->entindex() : -1, *reinterpret_cast<int*>(e + 0xA00),
			*reinterpret_cast<short*>(e + 0x254), networkable ? int(networkable->IsDormant()) : -1, *reinterpret_cast<float*>(e + 0xA08),
			alphaProperty ? int(*(reinterpret_cast<unsigned char*>(alphaProperty) + 0xE)) : -1, origin.x, origin.y, origin.z,
			int(initialised), int(*reinterpret_cast<bool*>(e + 0xAA0)),
			nearEffect, farEffect, *reinterpret_cast<void**>(e + 0xA94), changes[i],
			particles(nearEffect), particles(farEffect), s_peakParticles[i], effectDormant(nearEffect),
			initialised && inner ? inner : "-", initialised && outer ? outer : "-");
		s_peakParticles[i] = 0;
		PrintDebugLine(line, Color(120, 200, 255));
	}
}

// Keeping it awake. The engine tells entities it isn't being sent to sleep through IClientNetworkable::
// NotifyShouldTransmit(END) (slot 3; client.dll 0x101b0240: START calls SetDormant(false), END SetDormant(true)), and
// it kept doing that to ours. Waking it again every frame "worked" but each sleep/wake pair restarts the effects the
// rain code had stopped, so they piled up (the diagnostic's effect addresses only climbed) and the frame rate fell.
// So OUR entity gets its own copy of that interface's function table with the END notice dropped; nothing else in the
// game is touched. The copy includes the slot before the table (the type info pointer)
static void* s_weatherNetworkTable[24] = {};
static void(__thiscall* s_originalNotifyShouldTransmit)(void*, int) = nullptr;
static void __fastcall WeatherNotifyShouldTransmit(void* networkable, void*, int state) {
	if (state == 0) // SHOULDTRANSMIT_START
		s_originalNotifyShouldTransmit(networkable, state);
}

static void WakeWeatherEntity(C_BaseEntity* entity) {
	void*** tablePointer = reinterpret_cast<void***>(reinterpret_cast<uintptr_t>(entity) + 8); // the IClientNetworkable part
	if (*tablePointer != &s_weatherNetworkTable[1]) {
		void** original = *tablePointer;
		memcpy(s_weatherNetworkTable, original - 1, sizeof(s_weatherNetworkTable));
		s_originalNotifyShouldTransmit = reinterpret_cast<void(__thiscall*)(void*, int)>(original[3]);
		s_weatherNetworkTable[1 + 3] = reinterpret_cast<void*>(&WeatherNotifyShouldTransmit);
		*tablePointer = &s_weatherNetworkTable[1];
	}
	using SetDormantFn = void(__thiscall*)(void*, bool);
	(*reinterpret_cast<SetDormantFn**>(entity))[55](entity, false);
	++s_weatherWakes;
}

void* __fastcall Hooked::hkGetVCollide(void* ECX, uint32_t, int modelIndex) {
	if (s_weatherBoxActive) {
		++s_hookCalls;
		s_hookLastIndex = modelIndex;
	}
	if (modelIndex == 0 && s_weatherBoxActive && s_weatherBox) {
		++s_hookAnswered;
		return &s_weatherCollide;
	}
	return Hooked::oGetVCollide(ECX, modelIndex);
}

namespace Engine
{
	class C_WeatherController : public WeatherController {
	public:
		C_WeatherController() { }
		virtual ~C_WeatherController() { }

		virtual void ResetWeather();
		virtual void UpdateWeather(); // call on overrideview
	};

	// by network name, checked in the 1.36.2.9 client.dll ("CPrecipitation", "DT_Precipitation", "m_nPrecipType"): the
	// ClassId enum's position for it was never verified against this build
	static bool IsPrecipitation(const ClientClass* clientClass) {
		return clientClass && clientClass->m_pNetworkName && !strcmp(clientClass->m_pNetworkName, "CPrecipitation");
	}

	WeatherController* WeatherController::Get() {
		static C_WeatherController instance;
		return &instance;
	}

	void C_WeatherController::ResetWeather() {
		s_weatherBoxActive = false;
		FreeWeatherBox();
		if (!g_Vars.globals.bCreatedRain) {
			return;
		}


		// only ours: it is created at SLOT_WEATHER (UpdateWeather; below our gloves, CVariables.hpp). Releasing every CPrecipitation removed the map's own rain
		C_BaseEntity* pEntity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(SLOT_WEATHER);
		if (pEntity) {
			const ClientClass* pClientClass = pEntity->GetClientClass();
			if (IsPrecipitation(pClientClass) && pEntity->GetClientNetworkable())
				pEntity->GetClientNetworkable()->Release();
		}
	}

	void C_WeatherController::UpdateWeather() {
		if (!g_Vars.esp.weather) {
			return;
		}
		// a config saved while the list had four entries: the two it lost were 2 (line rain) and 3 (Office snow), and
		// winter snow was 4. Anything past the list reads as snow
		if (g_Vars.esp.weather > 2)
			g_Vars.esp.weather = 2;

		// made, and still there: a map change frees every client entity, ours too, without telling us
		if (g_Vars.globals.bCreatedRain) {
			C_BaseEntity* ours = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(SLOT_WEATHER);
			if (ours && IsPrecipitation(ours->GetClientClass())) {
				if (s_weatherBoxActive) {
					// should never be needed now the sleep notice is dropped; the diagnostic counts it if it is
					IClientNetworkable* networkable = ours->GetClientNetworkable();
					if (networkable && networkable->IsDormant())
						WakeWeatherEntity(ours);
					// walked or climbed to the edge of the box: start over, and the next frame builds one around us
					if (C_CSPlayer* local = C_CSPlayer::GetLocalPlayer()) {
						const Vector at = local->m_vecOrigin();
						if (at.z > s_boxMaxs.z - 300.f || at.z < s_boxMins.z + 64.f || std::fabs(at.x - (s_boxMins.x + s_boxMaxs.x) * 0.5f) > 5000.f
							|| std::fabs(at.y - (s_boxMins.y + s_boxMaxs.y) * 0.5f) > 5000.f) {
							ResetWeather();
							g_Vars.globals.bCreatedRain = false;
							return;
						}
					}
				}
				// Rain's cost. The game keeps three effects per rain entity (near, far, outer) and rebuilds all of them
				// whenever one is missing. Rain's outer effect, "rain_outer", is EMPTY in this game's rain_fx.pcf: it
				// finishes at once and is removed, so the near and far effects were torn down and made again 8 times a
				// second (de_aztec's own rain does the same; the diagnostic's "near changed N times" counts it). Giving the
				// outer slot the "rain" effect too (the game's own string, from the near slot) leaves three that stay, and
				// the game then only moves them with us. Snow's outer effect is real and never had this
				const uintptr_t entityAddress = reinterpret_cast<uintptr_t>(ours);
				if (*reinterpret_cast<bool*>(entityAddress + 0xAA1) && *reinterpret_cast<int*>(entityAddress + 0xA00) == PRECIPITATION_TYPE_PARTICLERAIN) {
					const char* inner = *reinterpret_cast<const char**>(entityAddress + 0xA68);
					const char*& outer = *reinterpret_cast<const char**>(entityAddress + 0xA70);
					if (inner && outer != inner)
						outer = inner;
				}
				if (g_Vars.misc.debug_weather)
					WeatherDiagnostics(ours);
				return;
			}
			g_Vars.globals.bCreatedRain = false;
		}

		static ClientClass* pPrecipitation = nullptr;
		if (!pPrecipitation) {
			for (auto pClientClass = Interfaces::m_pClient->GetAllClasses(); pClientClass && !pPrecipitation; pClientClass = pClientClass->m_pNext) {
				if (IsPrecipitation(pClientClass)) {
					pPrecipitation = pClientClass;
				}
			}
		}

		// ours is gone by now (released or freed with the map), so anything here is a server entity: never create over it
		if (Interfaces::m_pEntList->GetClientEntity(SLOT_WEATHER))
			return;

		if (pPrecipitation && pPrecipitation->m_pCreateFn) {
			IClientNetworkable* pRainNetworkable = ((IClientNetworkable * (*)(int, int))pPrecipitation->m_pCreateFn)(SLOT_WEATHER, 0);
			if (!pRainNetworkable) {
				return;
			}

			IClientUnknown* pRainUnknown = ((IClientRenderable*)pRainNetworkable)->GetIClientUnknown();
			if (!pRainUnknown) {
				return;
			}

			C_BaseEntity* pRainEnt = pRainUnknown->GetBaseEntity();
			if (!pRainEnt) {
				return;
			}

			if (!pRainEnt->GetClientNetworkable()) {
				return;
			}

			pRainNetworkable->PreDataUpdate(0);
			pRainNetworkable->OnPreDataChanged(0);

			// null da callbacks
			if (g_Vars.r_RainRadius->fnChangeCallback.m_Size != 0)
				g_Vars.r_RainRadius->fnChangeCallback.m_Size = 0;

			// limit the render distance of da rain
			if (g_Vars.r_RainRadius->GetFloat() != 1000.f)
				g_Vars.r_RainRadius->SetValueFloat(1000.f);

			// menu: 1 rain, 2 snow. Each the particle type the game's own maps use (read from their func_precipitation):
			// de_aztec "4" particle rain, the winter maps (mirage_winter, inferno_winter, de_dust2_xmas...) "7" particle
			// snow. The old line rain (type 0) and Office's snowfall (3) were offered once and taken out at the user's ask
			const PrecipitationType_t type = g_Vars.esp.weather == 2 ? PRECIPITATION_TYPE_PARTICLESNOW : PRECIPITATION_TYPE_PARTICLERAIN;
			pRainEnt->m_nPrecipType() = type;
			// the particle types get their volume from the GetVCollide hook above (the world model as the volume gave no
			// rain: its collision is the walls, not the open air)
			const bool particle = type == PRECIPITATION_TYPE_PARTICLERAIN || type == PRECIPITATION_TYPE_PARTICLESNOW;
			const C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
			s_weatherBoxActive = particle && local && WeatherBox(const_cast<C_CSPlayer*>(local)->m_vecOrigin());
			// the effect names client.dll picks for these two types (0x1059d16b snow, 0x1059d1c4 rain); every map load
			// forgets what was precached, and this runs again whenever the entity is made
			if (type == PRECIPITATION_TYPE_PARTICLERAIN)
				PrecacheWeatherParticles({ "rain", "rain_outer" });
			else if (type == PRECIPITATION_TYPE_PARTICLESNOW)
				PrecacheWeatherParticles({ "snow", "snow_outer" });
			// how heavy it falls: OnDataChanged reads density as the entity's alpha / 100 (client.dll 0x1059a8d3: the byte
			// at +0xe of the alpha property the entity points to at +0x394). Ours starts at 255, 2.5 times Aztec's
			// "renderamt" "100"
			// (rain: 67, since it runs three "rain" effects where Aztec keeps two alive, see the outer slot note above)
			if (particle)
				if (void* alphaProperty = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(pRainEnt) + 0x394))
					*(reinterpret_cast<unsigned char*>(alphaProperty) + 0xE) = type == PRECIPITATION_TYPE_PARTICLERAIN ? 67 : 100;
			pRainEnt->OBBMins() = Vector(-32768.0f, -32768.0f, -32768.0f);
			pRainEnt->OBBMaxs() = Vector(32768.0f, 32768.0f, 32768.0f);

			pRainEnt->GetClientNetworkable()->OnDataChanged(0);
			pRainEnt->GetClientNetworkable()->PostDataUpdate(0);

			// the third thing particle weather needs: an entity the server never sent stays DORMANT, and a particle effect
			// does not draw while its owner is (CNewParticleEffect::DrawModel, client.dll 0x102cf503: owner handle ->
			// IsDormant -> return). The diagnostic line showed it: near and far effects made, "dormant 1", nothing on
			// screen. SetDormant(false) is what the game's own NotifyShouldTransmit(START) calls (0x101b0297: entity
			// vtable +0xdc, slot 55); only that, not its partition update, so our map-sized box joins no collision list
			if (particle)
				WakeWeatherEntity(pRainEnt);

			g_Vars.globals.bCreatedRain = true;
		}
	}
}