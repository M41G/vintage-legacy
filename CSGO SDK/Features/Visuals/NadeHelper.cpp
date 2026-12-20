#include "NadeHelper.hpp"
#include "NadeLineup.hpp"
#include "../../source.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Utils/Math.h"
#include "../Miscellaneous/StrafeMath.hpp"
#include <fstream>
#include <sstream>
#include <vector>
#include <windows.h>

std::string GetWeaponIcon(const int id);

namespace nade {
	namespace {
		constexpr float SPOT_MERGE = 8.f;      // lineups this close share one stand spot
		constexpr float SELECT_RANGE = 80.f;   // how near a spot counts as standing on it
		constexpr float DRAW_RANGE = 1500.f;
		constexpr int AIM_STEP = 30;           // degrees the assist turns us per tick
		constexpr float BRAKE = 1400.f;        // walk-on braking curve: speed^2 = 2 * BRAKE * distance (friction + one tick's push back can do ~1700)

		std::string mapName;   // the map being played: its own file is where lineups are saved
		std::string levelName; // the map we are on
		std::vector<Lineup> lineups;
		int selected = -1; // the lineup we stand on, nearest our aim

		Editor editor, synced;
		int syncedIndex = -1;

		enum class Action { None, Rename, Delete, MoveHere, Import };
		volatile Action pending = Action::None;

		enum class Stage { Idle, Approach, Throw, Done };
		Stage stage = Stage::Idle;
		int target = -1;
		int throwTick = 0;
		int approachTicks = 0;
		Vector throwStart, throwJump; // where the auto throw really began and left the ground
		bool throwJumped = false;
		SpotWalker walker; // walks us onto the spot, minding how old the game's readings are
		int blockedTicks = 0; // pushing hard yet standing still near the spot: a wall is in the way

		// where lining up spends its ticks, printed at the release
		struct {
			int walk = 0, settle = 0, aim = 0, crouch = 0, pin = 0;
			float offBy = 0.f, speedLeft = 0.f;
			float jumpOff = -1.f; // how far our jump and release were from the recorded ones (-1: nothing to compare)
		} timing;

		struct {
			Vector stand;
			bool hasStand = false;
			int moveTicks = 0;
			float forward = 0.f, side = 0.f;
			int jumpTick = -1;
			Vector jumpPos;
			bool held = false;
		} rec;

		struct {
			bool active = false; // a thrown nade we're following to where it lands
			bool hasExpected = false;
			int releaseTick = 0;
			Vector expected;     // auto throws: the lineup's saved landing, to say how far off it came down
			int index = -1;      // the recorded lineup waiting for its landing point, if it was recorded
			int entityIndex = 0;
			C_BaseEntity* entity = nullptr;
			Vector last;
			int still = 0, ticks = 0;
		} flight;

		Vector ToVector(const float (&v)[3]) { return Vector(v[0], v[1], v[2]); }

		void Print(const std::string& text) {
			Interfaces::m_pCvar->ConsoleColorPrintf(Color(77, 145, 255), "[Vintage] ");
			Interfaces::m_pCvar->ConsoleColorPrintf(Color(230, 230, 230), "%s\n", text.c_str());
		}

		std::wstring Folder() {
			wchar_t path[MAX_PATH];
			const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
			std::wstring dir(path, length);
			return dir.substr(0, dir.find_last_of(L"\\/") + 1);
		}

		std::wstring MapFile(const std::string& map) {
			return Folder() + L"vintage\\nades\\" + std::wstring(map.begin(), map.end()) + L".json";
		}

		void Save() {
			CreateDirectoryW((Folder() + L"vintage").c_str(), nullptr);
			CreateDirectoryW((Folder() + L"vintage\\nades").c_str(), nullptr);
			nlohmann::json all = nlohmann::json::array();
			for (const auto& l : lineups)
				all.push_back(ToJson(l));
			// write a temp file and swap it in, so a crash mid-write can't leave a half file that loads empty
			const std::wstring file = MapFile(mapName), temp = file + L".tmp";
			std::string text;
			try {
				text = all.dump(1, '\t');
			}
			catch (...) {
				return; // a name that isn't valid UTF-8: dump throws, and uncaught here it took the game down
			}
			{
				std::ofstream out(temp);
				out << text;
				out.close(); // a full disk only shows when the data is flushed: checked after, not before
				if (out.fail())
					return;
			}
			MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
		}

		bool SameLineup(const Lineup& a, const Lineup& b) {
			return a.kind == b.kind && (ToVector(a.pos) - ToVector(b.pos)).Length() < 1.f
				&& std::fabs(a.pitch - b.pitch) < 0.05f && std::fabs(Math::AngleNormalize(a.yaw - b.yaw)) < 0.05f;
		}

		// v1pix's nade helper file (v3_helper.data), for this map; -1 when the file isn't there
		int ImportHelperFile() {
			std::ifstream in(Folder() + L"v3_helper.data");
			if (!in)
				return -1;
			int added = 0;
			std::string line;
			while (std::getline(in, line)) {
				std::optional<std::pair<std::string, Lineup>> parsed;
				try { parsed = ParseHelperLine(line); }
				catch (...) { continue; } // a malformed line is skipped, not a crash in CreateMove
				if (!parsed || parsed->first != mapName)
					continue;
				bool known = false;
				for (const auto& l : lineups)
					known |= SameLineup(l, parsed->second);
				if (!known) {
					lineups.push_back(parsed->second);
					++added;
				}
			}
			return added;
		}

		// `map`'s lineups, read from `from`'s file: another map's when this one has none (LineupMap). Saves always go
		// to `map`'s own file, so recording on a renamed copy never writes into the original's
		void Load(const std::string& map, const std::string& from) {
			mapName = map;
			lineups.clear();
			selected = syncedIndex = target = flight.index = -1;
			flight.active = false;
			stage = Stage::Idle;

			std::ifstream in(MapFile(from));
			if (in) {
				std::stringstream text;
				text << in.rdbuf();
				const auto all = nlohmann::json::parse(text.str(), nullptr, false);
				if (!all.is_array()) {
					// unreadable: set it aside so the next save can't overwrite the lineups in it
					in.close();
					MoveFileExW(MapFile(from).c_str(), (MapFile(from) + L".broken").c_str(), MOVEFILE_REPLACE_EXISTING);
					Print("couldn't read " + from + ".json; kept it as " + from + ".json.broken");
				}
				else
					for (const auto& entry : all) {
						try {
							if (auto l = FromJson(entry))
								lineups.push_back(*l);
						}
						catch (...) {} // one bad entry (wrong type) is skipped, not a crash
					}
			}
			else if (ImportHelperFile() > 0) {
				Save();
				Print("imported " + std::to_string(lineups.size()) + " lineups for " + map + " from v3_helper.data");
			}
		}

		// The lineups file for a map, or for the map it is a copy of: servers rename and re-upload maps
		// (de_dust2_old2, de_cbble_xmas26y), and a copy has the original's walls. Tries the map's own name, then drops
		// from the end: a number on the last part ("old2" -> "old"), then the last part, down to two parts, so
		// de_dust2 never turns into de_dust. The map's own name when nothing is found (recording starts a file for it)
		std::string LineupMap(const std::string& map) {
			const auto exists = [](const std::string& name) {
				return GetFileAttributesW((Folder() + L"vintage\\nades\\" + std::wstring(name.begin(), name.end()) + L".json").c_str()) != INVALID_FILE_ATTRIBUTES;
			};
			std::string name = map;
			while (!exists(name))
				if ((name = ShorterMapName(name)).empty())
					return map;
			if (name != map)
				Print(map + " has no lineups of its own: using " + name + "'s");
			return name;
		}

		Kind HeldKind(C_WeaponCSBaseGun* weapon) {
			switch (weapon ? weapon->m_iItemDefinitionIndex() : 0) {
			case WEAPON_HEGRENADE: return Kind::HE;
			case WEAPON_SMOKE: return Kind::Smoke;
			case WEAPON_MOLOTOV: case WEAPON_FIREBOMB: return Kind::Fire;
			case WEAPON_FLASHBANG: return Kind::Flash;
			case WEAPON_DECOY: return Kind::Decoy;
			default: return Kind::None;
			}
		}

		int IconWeapon(Kind kind) {
			switch (kind) {
			case Kind::HE: return WEAPON_HEGRENADE;
			case Kind::Smoke: return WEAPON_SMOKE;
			case Kind::Fire: return WEAPON_MOLOTOV;
			case Kind::Flash: return WEAPON_FLASHBANG;
			default: return WEAPON_DECOY;
			}
		}

		Color KindColor(Kind kind, int alpha = 255) {
			switch (kind) {
			case Kind::HE: return Color(255, 110, 70, alpha);
			case Kind::Smoke: return Color(200, 205, 220, alpha);
			case Kind::Fire: return Color(255, 155, 40, alpha);
			case Kind::Flash: return Color(255, 240, 130, alpha);
			default: return Color(180, 180, 180, alpha);
			}
		}

		float AimDistance(const QAngle& view, const Lineup& l) {
			return std::hypot(view.x - l.pitch, Math::AngleNormalize(view.y - l.yaw));
		}

		std::string PlaceName(C_CSPlayer* local) {
			static const auto offset = Engine::PropManager::Instance()->GetOffset(XorStr("DT_CSPlayer"), XorStr("m_szLastPlaceName"));
			std::string place(reinterpret_cast<const char*>(uintptr_t(local) + offset), 0, 17);
			place = place.c_str();
			return place.empty() ? "here" : SpacePlaceName(place);
		}

		void Select(C_CSPlayer* local, Kind kind) {
			if (stage != Stage::Idle)
				return;
			selected = -1;
			QAngle view;
			Interfaces::m_pEngine->GetViewAngles(view);
			const Vector origin = local->m_vecOrigin();
			float best = FLT_MAX;
			for (int i = 0; i < int(lineups.size()); ++i) {
				const Lineup& l = lineups[i];
				const Vector delta = ToVector(l.pos) - origin;
				if (l.kind != kind || delta.Length2D() > SELECT_RANGE || std::fabs(delta.z) > 40.f)
					continue;
				const float score = AimDistance(view, l) + delta.Length2D() * 0.5f;
				if (score < best) {
					best = score;
					selected = i;
				}
			}
		}

		std::string copiedName; // what CopyName last put in the text box
		// the name into the editor, cut back to a whole UTF-8 character: snprintf could stop inside one
		void CopyName(const std::string& name) {
			snprintf(editor.name, sizeof(editor.name), "%s", name.c_str());
			size_t length = strlen(editor.name);
			if (length + 1 >= sizeof(editor.name)) {
				size_t start = length;
				while (start > 0 && (static_cast<unsigned char>(editor.name[start - 1]) & 0xC0) == 0x80)
					--start;
				if (start > 0) {
					const unsigned char lead = static_cast<unsigned char>(editor.name[start - 1]);
					const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
					if (length - (start - 1) < need)
						editor.name[start - 1] = '\0';
				}
			}
			copiedName = editor.name; // as cut to the box's size, so the stale-name test can match it
		}
		int namePending = -1; // a lineup whose name waits for the menu to close (its text box writes the same buffer)

		void SyncEditor() {
			if (namePending >= 0 && !g_Vars.globals.menuOpen) {
				if (namePending == selected && selected < int(lineups.size()))
					CopyName(lineups[selected].name);
				namePending = -1;
			}
			if (selected != syncedIndex) {
				if (selected >= 0) {
					const Lineup& l = lineups[selected];
					// not while the menu is open: this runs on the game thread, and the menu's text box edits the same
					// buffer from the render thread
					if (g_Vars.globals.menuOpen)
						namePending = selected;
					else
						CopyName(l.name);
					editor.pitch = l.pitch;
					editor.yaw = l.yaw;
					editor.click = l.strength > 0.75f ? 0 : l.strength > 0.25f ? 1 : 2;
					editor.runTicks = l.runTicks;
					editor.runDir = l.runDir;
					editor.jump = l.jump;
					editor.jumpTicks = l.jumpTicks;
					editor.duck = l.duck;
				}
				synced = editor;
				syncedIndex = selected;
				return;
			}
			if (selected < 0 || !g_Vars.globals.menuOpen)
				return;

			const bool changed = editor.pitch != synced.pitch || editor.yaw != synced.yaw || editor.click != synced.click
				|| editor.runTicks != synced.runTicks || editor.runDir != synced.runDir || editor.jump != synced.jump
				|| editor.jumpTicks != synced.jumpTicks || editor.duck != synced.duck;
			if (!changed)
				return;
			Lineup& l = lineups[selected];
			l.pitch = editor.pitch;
			l.yaw = editor.yaw;
			l.strength = editor.click == 0 ? 1.f : editor.click == 1 ? 0.5f : 0.f;
			l.runTicks = editor.runTicks;
			l.runDir = editor.runDir & 3;
			l.jump = editor.jump;
			l.jumpTicks = editor.jumpTicks;
			l.duck = editor.duck;
			Save();
			synced = editor;
		}

		void RunPending(C_CSPlayer* local) {
			const Action action = pending;
			pending = Action::None;
			if (action == Action::Import) {
				const int added = ImportHelperFile();
				if (added > 0)
					Save();
				Print(added < 0 ? "no v3_helper.data in the game folder" : "imported " + std::to_string(added) + " new lineups for " + mapName);
				return;
			}
			if (action == Action::None || selected < 0 || selected >= int(lineups.size()))
				return;
			Lineup& l = lineups[selected];
			// the box still shows the lineup selected before (its name waits for the menu to close) and wasn't retyped:
			// renaming would copy that one's name onto this one
			const bool staleName = namePending >= 0 && copiedName == editor.name;
			if (action == Action::Rename && editor.name[0] && !staleName) {
				l.name = editor.name;
			}
			else if (action == Action::Delete) {
				Print("deleted " + l.name);
				lineups.erase(lineups.begin() + selected);
				// indexes into the list are stale now: an auto throw or a recorded flight would carry on with another lineup
				selected = syncedIndex = target = flight.index = -1;
				stage = Stage::Idle; // or Assist reads lineups[-1] this tick
			}
			else if (action == Action::MoveHere) {
				QAngle view;
				Interfaces::m_pEngine->GetViewAngles(view);
				const Vector origin = local->m_vecOrigin();
				l.pos[0] = origin.x; l.pos[1] = origin.y; l.pos[2] = origin.z;
				l.pitch = view.x;
				l.yaw = view.y;
				syncedIndex = -1; // reload the editor from it
			}
			Save();
		}

		// on ground, vertical speed and stamina (a jump soon after another one is lower): what makes jump-throws differ
		std::string BodyState(C_CSPlayer* local) {
			static const auto stamina = Engine::PropManager::Instance()->GetOffset(XorStr("DT_CSPlayer"), XorStr("m_flStamina"));
			char text[96];
			snprintf(text, sizeof(text), "on ground %d, vertical %.1f u/s, stamina %.1f", int((local->m_fFlags() & FL_ONGROUND) != 0),
				local->m_vecVelocity().z, *(float*)(uintptr_t(local) + stamina));
			return text;
		}

		void AppendLog(const std::string& line) {
			std::ofstream(Folder() + L"log.nades", std::ios::app) << line << "\n";
		}

		// every throw made by hand, in full, to the console and log.nades: where we stood, jumped and released, the
		// exact aim, the timing, and the lineup as JSON, so a lineup can be corrected from one good throw
		void LogThrow(const Lineup& l, C_CSPlayer* local) {
			char text[256];
			snprintf(text, sizeof(text), "throw on %s, %s: stood at (%.3f, %.3f, %.3f)", mapName.c_str(), KindName(l.kind),
				l.pos[0], l.pos[1], l.pos[2]);
			std::string report = text;
			if (l.hasJumpPos) {
				snprintf(text, sizeof(text), " | jumped at (%.3f, %.3f, %.3f), %d ticks before the release",
					l.jumpPos[0], l.jumpPos[1], l.jumpPos[2], l.jumpTicks);
				report += text;
			}
			snprintf(text, sizeof(text), " | released at (%.3f, %.3f, %.3f) moving %.1f u/s, aim pitch %.4f yaw %.4f | ",
				l.releasePos[0], l.releasePos[1], l.releasePos[2], local->m_vecVelocity().Length2D(), l.pitch, l.yaw);
			report += text + Describe(l);
			Print(report);
			AppendLog(report);
			AppendLog("  lineup: " + ToJson(l).dump());
		}

		void Record(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon, Kind kind) {
			const bool onGround = local->m_fFlags() & FL_ONGROUND;
			const bool moving = cmd->forwardmove != 0.f || cmd->sidemove != 0.f;
			const bool attack = cmd->buttons & (IN_ATTACK | IN_ATTACK2);
			const int tick = Interfaces::m_pGlobalVars->tickcount;

			// where we last stood still is where the lineup starts; running and jumping count from there
			if (onGround && !moving && local->m_vecVelocity().Length2D() < 5.f) {
				rec.stand = local->m_vecOrigin();
				rec.hasStand = true;
				rec.moveTicks = 0;
				rec.forward = rec.side = 0.f;
				rec.jumpTick = -1;
			}
			else if (moving && rec.hasStand) {
				++rec.moveTicks;
				rec.forward += cmd->forwardmove;
				rec.side += cmd->sidemove;
			}
			if ((cmd->buttons & IN_JUMP) && onGround && rec.jumpTick < 0) {
				rec.jumpTick = tick;
				rec.jumpPos = local->m_vecOrigin();
			}

			const bool release = rec.held && !attack && weapon->m_bPinPulled();
			rec.held = attack && weapon->m_bPinPulled();
			if (!release || !rec.hasStand)
				return;

			Lineup l;
			l.kind = kind;
			l.pos[0] = rec.stand.x; l.pos[1] = rec.stand.y; l.pos[2] = rec.stand.z;
			l.pitch = cmd->viewangles.x;
			l.yaw = cmd->viewangles.y;
			l.strength = std::round(weapon->m_flThrowStrength() * 2.f) / 2.f;
			l.runTicks = rec.moveTicks;
			l.runDir = RunDirFromInput(rec.forward, rec.side);
			l.jump = rec.jumpTick >= 0 && tick - rec.jumpTick <= 40;
			l.jumpTicks = l.jump ? tick - rec.jumpTick : 0;
			l.duck = cmd->buttons & IN_DUCK;
			const Vector releasePos = local->m_vecOrigin();
			l.hasReleasePos = true;
			l.releasePos[0] = releasePos.x; l.releasePos[1] = releasePos.y; l.releasePos[2] = releasePos.z;
			if (l.jump) {
				l.hasJumpPos = true;
				l.jumpPos[0] = rec.jumpPos.x; l.jumpPos[1] = rec.jumpPos.y; l.jumpPos[2] = rec.jumpPos.z;
			}

			const std::string base = std::string(KindName(kind)) + " from " + PlaceName(local);
			l.name = base;
			for (int n = 2; std::any_of(lineups.begin(), lineups.end(), [&](const Lineup& o) { return o.name == l.name; }); ++n)
				l.name = base + " " + std::to_string(n);

			LogThrow(l, local);
			AppendLog("  at the release: " + BodyState(local));
			flight = {};
			flight.active = true;
			flight.releaseTick = tick;
			if (g_Vars.misc.nade_record) {
				lineups.push_back(l);
				Save();
				flight.index = int(lineups.size()) - 1;
				Print("recorded " + l.name + " (" + Describe(l) + ")");
			}
			rec.hasStand = false;
		}

		// follow the nade just thrown until it lands: for the report, and the landing marker if it was recorded
		void TrackFlight(C_CSPlayer* local) {
			if (!flight.active)
				return;
			const auto finish = [&](bool landed) {
				if (landed) {
					char text[160];
					int length = snprintf(text, sizeof(text), "  landed at (%.3f, %.3f, %.3f)", flight.last.x, flight.last.y, flight.last.z);
					if (flight.hasExpected)
						snprintf(text + length, sizeof(text) - length, ", %.1f units from the saved landing", (flight.last - flight.expected).Length());
					Print(text + 2);
					AppendLog(text);
				}
				if (landed && flight.index >= 0 && flight.index < int(lineups.size())) {
					Lineup& l = lineups[flight.index];
					l.hasLanding = true;
					l.landing[0] = flight.last.x; l.landing[1] = flight.last.y; l.landing[2] = flight.last.z;
					Save();
				}
				flight.active = false;
				flight.index = -1;
			};
			if (++flight.ticks > 64 * 20)
				return finish(false);

			if (!flight.entity) {
				for (int i = 1; i <= Interfaces::m_pEntList->GetHighestEntityIndex(); ++i) {
					auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(i);
					if (!entity || entity->IsDormant() || !entity->GetClientClass())
						continue;
					const int id = entity->GetClientClass()->m_ClassID;
					if (id != ClassId_t::CBaseCSGrenadeProjectile && id != ClassId_t::CSmokeGrenadeProjectile
						&& id != ClassId_t::CMolotovProjectile && id != ClassId_t::CDecoyProjectile)
						continue;
					if (entity->m_hOwnerEntity().Get() != local || (entity->m_vecOrigin() - local->GetEyePosition()).Length() > 200.f)
						continue;
					flight.entity = entity;
					flight.entityIndex = i;
					flight.last = entity->m_vecOrigin();
					const Vector speed = *(Vector*)(uintptr_t(entity) + Engine::Displacement.DT_BaseGrenade.m_vecVelocity);
					char text[192];
					snprintf(text, sizeof(text), "  nade appeared %d ticks after the release at (%.3f, %.3f, %.3f) moving (%.1f, %.1f, %.1f) = %.1f u/s",
						Interfaces::m_pGlobalVars->tickcount - flight.releaseTick, flight.last.x, flight.last.y, flight.last.z,
						speed.x, speed.y, speed.z, speed.Length());
					AppendLog(text);
					break;
				}
				return;
			}

			auto entity = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(flight.entityIndex);
			if (entity != flight.entity || entity->IsDormant())
				return finish(true); // gone: it went off (HE, flash) or burst into fire
			const Vector origin = entity->m_vecOrigin();
			flight.still = (origin - flight.last).Length() < 0.5f ? flight.still + 1 : 0;
			flight.last = origin;
			if (flight.still > 16)
				finish(true); // came to rest (smoke, decoy)
		}

		void MoveToward(CUserCmd* cmd, const Vector& world, float yaw) {
			const float rad = DEG2RAD(yaw);
			const Vector forward(std::cos(rad), std::sin(rad), 0.f), right(std::sin(rad), -std::cos(rad), 0.f);
			cmd->forwardmove = world.Dot(forward);
			cmd->sidemove = world.Dot(right);
		}

		void SetAim(CUserCmd* cmd, QAngle angles) {
			angles.z = 0.f;
			cmd->viewangles = angles;
			Interfaces::m_pEngine->SetViewAngles(angles);
		}

		void Assist(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon, Kind kind) {
			if (!g_Vars.misc.nade_assist || kind == Kind::None) {
				stage = Stage::Idle;
				target = -1;
				return;
			}
			if (stage == Stage::Done)
				return; // until the key is let go
			if (stage == Stage::Idle) {
				if (selected < 0)
					return;
				target = selected;
				stage = Stage::Approach;
				approachTicks = 0;
				timing = {};
				walker = {};
				blockedTicks = 0;
			}
			if (target >= int(lineups.size()) || lineups[target].kind != kind) {
				stage = Stage::Done;
				return;
			}

			const Lineup& l = lineups[target];
			const QAngle aim(l.pitch, l.yaw, 0.f);
			const int click = l.strength > 0.75f ? IN_ATTACK : l.strength < 0.25f ? IN_ATTACK2 : (IN_ATTACK | IN_ATTACK2);
			cmd->buttons &= ~(IN_ATTACK | IN_ATTACK2 | IN_JUMP | IN_DUCK);

			if (stage == Stage::Approach) {
				cmd->buttons |= click; // the pin comes out on the way
				if (approachTicks == 0) {
					char text[320];
					const Vector start = local->m_vecOrigin();
					snprintf(text, sizeof(text), "auto throw %s on %s, %s: lineup stand (%.3f, %.3f, %.3f), aim pitch %.4f yaw %.4f, %s | starting %.2f units away at (%.3f, %.3f, %.3f)",
						l.name.c_str(), mapName.c_str(), KindName(l.kind), l.pos[0], l.pos[1], l.pos[2], l.pitch, l.yaw, Describe(l).c_str(),
						(ToVector(l.pos) - start).Length2D(), start.x, start.y, start.z);
					AppendLog(text);
				}

				QAngle view;
				Interfaces::m_pEngine->GetViewAngles(view);
				view.x += std::clamp(aim.x - view.x, float(-AIM_STEP), float(AIM_STEP));
				view.y += std::clamp(Math::AngleNormalize(aim.y - view.y), float(-AIM_STEP), float(AIM_STEP));
				SetAim(cmd, view);

				// onto the spot: each tick the exact input, under the game's own friction and acceleration, for the
				// velocity we want next (braking curve, then landing on the spot), from our reading stepped past its lag
				static ConVar* sv_friction = Interfaces::m_pCvar->FindVar(XorStr("sv_friction"));
				static ConVar* sv_stopspeed = Interfaces::m_pCvar->FindVar(XorStr("sv_stopspeed"));
				static int surfaceFrictionOffset = SDK::Memory::FindInDataMap(local->GetPredDescMap(), XorStr("m_surfaceFriction"));
				walker.friction = sv_friction->GetFloat();
				walker.stopSpeed = sv_stopspeed->GetFloat();
				walker.accelerate = g_Vars.sv_accelerate->GetFloat();
				walker.surfaceFriction = *(float*)(uintptr_t(local) + surfaceFrictionOffset);
				walker.interval = Interfaces::m_pGlobalVars->interval_per_tick;
				walker.maxSpeed = local->GetMaxSpeed();
				walker.brake = BRAKE;
				walker.arrive = 0.3f; // inside the 0.4 on-spot bar
				const Vector delta = ToVector(l.pos) - local->m_vecOrigin();
				const Vector velocity = local->m_vecVelocity();
				float wishX, wishY, distance, speed;
				walker.Next(delta.x, delta.y, velocity.x, velocity.y, wishX, wishY, distance, speed);
				MoveToward(cmd, Vector(wishX, wishY, 0.f), view.y);

				// a saved spot a hair inside a wall or prop can't be reached: 4 ticks pushing hard without moving,
				// within 3 units, counts as there (logs: 165 ticks pushing 245 u/s at 0.81 units off)
				// the raw reading's speed: the walker's lag-stepped one adds back the push a wall swallowed
				blockedTicks = distance < 3.f && velocity.Length2D() < 1.f && std::hypot(wishX, wishY) > 50.f ? blockedTicks + 1 : 0;

				// crouch lineups crouch once on the spot, so the walk in isn't slowed; the throw waits for a full crouch
				const bool onSpot = (distance < 0.4f && speed < 3.f) || blockedTicks >= 4;
				if (l.duck && onSpot)
					cmd->buttons |= IN_DUCK;
				const bool crouched = !l.duck || local->m_flDuckAmount() >= 1.f;

				// on the spot and aimed; after 3 s something is in the way: throw if close, else give up
				const bool stuck = ++approachTicks > 192;
				const bool aimed = AimDistance(view, l) < 0.01f;
				if ((onSpot || (stuck && distance < 3.f)) && crouched && aimed && weapon->m_bPinPulled()) {
					stage = Stage::Throw;
					throwTick = 0;
					timing.offBy = distance;
					timing.speedLeft = speed;
				}
				else if (stuck) {
					Print("couldn't reach " + l.name + ": " + std::to_string(int(distance)) + " units off, something is in the way");
					stage = Stage::Done;
				}
				// what this tick waited on, first reason only
				else if (!onSpot)
					++(distance >= 1.f ? timing.walk : timing.settle);
				else if (!crouched)
					++timing.crouch;
				else if (!aimed)
					++timing.aim;
				else
					++timing.pin;

				// every lining-up tick to log.nades: the reading, our lag-corrected estimate, what we asked for
				char trace[224];
				snprintf(trace, sizeof(trace), "  tick %3d: read %.2f units off at %.1f u/s, now %.2f at %.1f (lag %d), wish %.0f u/s, aim off %.3f, pin %d%s%s",
					approachTicks, delta.Length2D(), velocity.Length2D(), distance, speed, walker.lag, std::hypot(wishX, wishY), AimDistance(view, l),
					int(weapon->m_bPinPulled()), l.duck ? (crouched ? ", crouched" : ", crouching") : "", stage == Stage::Throw ? " -> throw" : "");
				AppendLog(trace);
				if (stage == Stage::Throw) {
					throwStart = local->m_vecOrigin();
					throwJumped = false;
				}
				return;
			}

			// the throw: run, jump and release on the lineup's ticks with the aim held still; the run keeps going
			// past the release, as the nade leaves 0.1 s later with whatever speed we have then
			SetAim(cmd, aim);
			if (l.duck)
				cmd->buttons |= IN_DUCK;
			const int release = std::max(l.runTicks, l.jump ? l.jumpTicks : 0);
			const int jumpAt = l.jump ? release - l.jumpTicks : -1;
			const int t = throwTick++;
			if (l.runTicks > 0) {
				cmd->forwardmove = l.runDir == RunForward ? 450.f : l.runDir == RunBack ? -450.f : 0.f;
				cmd->sidemove = l.runDir == RunRight ? 450.f : l.runDir == RunLeft ? -450.f : 0.f;
			}
			else {
				cmd->forwardmove = cmd->sidemove = 0.f;
			}
			if (t == jumpAt) {
				cmd->buttons |= IN_JUMP;
				throwJump = local->m_vecOrigin();
				throwJumped = true;
				if (l.hasJumpPos)
					timing.jumpOff = (throwJump - ToVector(l.jumpPos)).Length2D();
				char text[128];
				snprintf(text, sizeof(text), "  jump on tick %d at (%.3f, %.3f, %.3f), ", t, throwJump.x, throwJump.y, throwJump.z);
				AppendLog(text + BodyState(local));
			}
			if (t < release)
				cmd->buttons |= click;
			if (t == release) {
				const auto ms = [](int ticks) { return std::to_string(int(ticks * Interfaces::m_pGlobalVars->interval_per_tick * 1000.f + 0.5f)) + " ms"; };
				char spot[64];
				snprintf(spot, sizeof(spot), " | on the spot %.2f units off at %.1f u/s, readings %d ticks old", timing.offBy, timing.speedLeft, walker.lag);
				// the recorded route: how close this throw's jump and release came to it
				char route[96] = "";
				if (l.hasReleasePos) {
					const float releaseOff = (local->m_vecOrigin() - ToVector(l.releasePos)).Length2D();
					if (timing.jumpOff >= 0.f)
						snprintf(route, sizeof(route), " | jumped %.2f, released %.2f units from the recording", timing.jumpOff, releaseOff);
					else
						snprintf(route, sizeof(route), " | released %.2f units from the recording", releaseOff);
				}
				const std::string summary = l.name + ": " + ms(approachTicks + release) + " from key to release = walk " + ms(timing.walk) + ", settle "
					+ ms(timing.settle) + ", aim " + ms(timing.aim) + ", crouch " + ms(timing.crouch) + ", pin " + ms(timing.pin) + ", throw " + ms(release) + spot + route;
				Print(summary);
				AppendLog("  " + summary);

				// the release as it really happened, and the throw as a lineup: to replace this one if it lands right
				const Vector at = local->m_vecOrigin();
				char text[256];
				snprintf(text, sizeof(text), "  released on tick %d at (%.3f, %.3f, %.3f) moving %.1f u/s, aim pitch %.4f yaw %.4f (lineup %.4f, %.4f), ",
					t, at.x, at.y, at.z, local->m_vecVelocity().Length2D(), cmd->viewangles.x, cmd->viewangles.y, l.pitch, l.yaw);
				AppendLog(text + BodyState(local));
				Lineup thrown = l;
				thrown.pos[0] = throwStart.x; thrown.pos[1] = throwStart.y; thrown.pos[2] = throwStart.z;
				thrown.pitch = cmd->viewangles.x;
				thrown.yaw = cmd->viewangles.y;
				thrown.hasReleasePos = true;
				thrown.releasePos[0] = at.x; thrown.releasePos[1] = at.y; thrown.releasePos[2] = at.z;
				thrown.hasJumpPos = throwJumped;
				thrown.jumpPos[0] = throwJump.x; thrown.jumpPos[1] = throwJump.y; thrown.jumpPos[2] = throwJump.z;
				thrown.hasLanding = false;
				AppendLog("  as thrown: " + ToJson(thrown).dump());

				// follow it down, against the lineup's saved landing
				flight = {};
				flight.active = true;
				flight.hasExpected = l.hasLanding;
				flight.expected = ToVector(l.landing);
				flight.releaseTick = Interfaces::m_pGlobalVars->tickcount;
			}
			if (t > release + 10)
				stage = Stage::Done;
		}

		Vector drawEye; // the camera, for this frame's drawing

		// points this near the camera project far off the screen and streak across it
		bool ProjectAway(const Vector& world, Vector2D& screen) {
			return (world - drawEye).Length() > 48.f && WorldToScreen(world, screen);
		}

		void GroundRing(const Vector& centre, float radius, Color color, int segments = 32) {
			Vector2D previous;
			bool previousOk = false;
			for (int k = 0; k <= segments; ++k) {
				const float angle = DirectX::XM_2PI * k / segments;
				Vector2D current;
				const bool ok = ProjectAway(centre + Vector(std::cos(angle) * radius, std::sin(angle) * radius, 1.f), current);
				if (ok && previousOk)
					Render::Engine::Line(previous, current, color);
				previous = current;
				previousOk = ok;
			}
		}

		// the dark disc with a coloured ring and an icon, as the other nade badges draw
		void Badge(const Vector2D& at, const std::string& icon, Color ring, int alpha) {
			const auto size = Render::Engine::cs.size(icon);
			const float radius = std::max(size.m_width, size.m_height) * 0.5f + 6.f;
			Render::Engine::SmoothCircle(at.x, at.y, radius + 2.f, ring);
			Render::Engine::SmoothCircle(at.x, at.y, radius, Color(22, 22, 28, std::min(alpha, 225)));
			Render::Engine::cs.string(at.x, at.y - size.m_height * 0.5f, Color(255, 255, 255, alpha), icon, Render::Engine::ALIGN_CENTER);
		}

		// a stand spot's tag: a box in the menu's colours with the nade's icon, a rule, and every lineup thrown from there
		void SpotTag(const Vector2D& at, const std::string& icon, const std::vector<std::string>& names, int alpha) {
			auto& font = Render::Engine::esp_small;
			auto& icons = Render::Engine::cs_small;
			Color theme = Render::Engine::Theme();
			const auto tinted = [&](int share) { return Color(theme.r(), theme.g(), theme.b(), alpha * share / 255); };
			const auto iconSize = icons.size(icon);
			const float line = float(font.m_size.m_height);
			float widest = 0.f;
			for (const auto& name : names)
				widest = std::max(widest, float(font.size(name).m_width));
			const float pad = 4.f, gap = 4.f;
			const float height = std::max(float(iconSize.m_height), line * names.size()) + pad * 2.f;
			const float width = pad + iconSize.m_width + gap + 1.f + gap + widest + pad;
			const Vector2D corner(std::floor(at.x - width * 0.5f), std::floor(at.y - height));
			Render::Engine::RectFilled(corner, Vector2D(width, height), Color(13, 16, 23, alpha * 215 / 255)); // the menu's card
			Render::Engine::Rect(int(corner.x), int(corner.y), int(width), int(height), tinted(95));
			icons.string(corner.x + pad + iconSize.m_width * 0.5f, corner.y + (height - iconSize.m_height) * 0.5f,
				tinted(255), icon, Render::Engine::ALIGN_CENTER);
			const float rule = corner.x + pad + iconSize.m_width + gap;
			Render::Engine::Line(Vector2D(rule, corner.y + pad), Vector2D(rule, corner.y + height - pad), tinted(110));
			float y = corner.y + (height - line * names.size()) * 0.5f;
			for (const auto& name : names) {
				font.string(rule + 1.f + gap, y, Color(226, 230, 238, alpha), name);
				y += line;
			}
		}

		void Label(float x, float y, const std::string& text, Color color) {
			Render::Engine::indi_desc.string(int(x) + 1, int(y) + 1, Color(0, 0, 0, color.a() * 3 / 4), text, Render::Engine::ALIGN_CENTER);
			Render::Engine::indi_desc.string(int(x), int(y), color, text, Render::Engine::ALIGN_CENTER);
		}
	}

	Editor& GetEditor() { return editor; }
	bool Busy() { return stage == Stage::Approach || stage == Stage::Throw; }
	void RenameSelected() { pending = Action::Rename; }
	void DeleteSelected() { pending = Action::Delete; }
	void MoveSelectedHere() { pending = Action::MoveHere; }
	void ImportHelper() { pending = Action::Import; }

	void CreateMove(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon) {
		const char* map = Interfaces::m_pEngine->GetLevelNameShort();
		if (map && levelName != map) {
			levelName = map;
			Load(map, LineupMap(map));
		}

		const Kind kind = HeldKind(weapon);
		TrackFlight(local);
		if (kind == Kind::None) {
			selected = -1;
			stage = Stage::Idle;
			rec = {};
			return;
		}
		Select(local, kind);
		RunPending(local);
		SyncEditor();
		if ((g_Vars.misc.nade_helper || g_Vars.misc.nade_record) && !Busy())
			Record(cmd, local, weapon, kind);
		Assist(cmd, local, weapon, kind);
	}

	void Paint() {
		if (!g_Vars.misc.nade_helper || !Interfaces::m_pEngine->IsInGame())
			return;
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return;
		const Kind kind = HeldKind((C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get());
		if (kind == Kind::None)
			return;

		const Vector origin = local->m_vecOrigin();
		drawEye = local->GetEyePosition();
		const std::string icon = GetWeaponIcon(IconWeapon(kind));
		QAngle view;
		Interfaces::m_pEngine->GetViewAngles(view);

		// stand spots: lineups of the held nade, merged where they share one
		std::vector<std::pair<int, std::vector<std::string>>> spots; // first lineup, every name thrown from there
		for (int i = 0; i < int(lineups.size()); ++i) {
			if (lineups[i].kind != kind)
				continue;
			auto spot = std::find_if(spots.begin(), spots.end(), [&](const auto& s) {
				return (ToVector(lineups[s.first].pos) - ToVector(lineups[i].pos)).Length() < SPOT_MERGE;
			});
			if (spot == spots.end())
				spots.emplace_back(i, std::vector<std::string>{ lineups[i].name });
			else if (spot->second.size() < 8)
				spot->second.push_back(lineups[i].name);
		}

		const Lineup* standing = selected >= 0 && selected < int(lineups.size()) ? &lineups[selected] : nullptr;
		for (const auto& [first, names] : spots) {
			const Lineup& l = lineups[first];
			const Vector pos = ToVector(l.pos);
			const float distance = (pos - origin).Length();
			if (distance > DRAW_RANGE)
				continue;
			const int alpha = int(255 * std::clamp((DRAW_RANGE - distance) / 300.f, 0.f, 1.f));
			const bool here = standing && (ToVector(standing->pos) - pos).Length() < SPOT_MERGE;

			// where to stand: green once we're on it
			const float off = (pos - origin).Length2D();
			GroundRing(pos, 12.f, here && off < 1.f ? Color(137, 255, 145, alpha) : Render::Engine::Theme(alpha));
			GroundRing(pos, 3.f, Render::Engine::Theme(alpha), 12);
			if (here)
				continue;

			Vector2D at;
			if (!WorldToScreen(pos + Vector(0.f, 0.f, 40.f), at))
				continue;
			SpotTag(at, icon, names, alpha);
		}

		if (!standing)
			return;

		// on a spot: every lineup there gets its aim point; the selected one is joined to the crosshair
		const Vector2D centre = Render::GetScreenSize() * 0.5f;
		for (int i = 0; i < int(lineups.size()); ++i) {
			const Lineup& l = lineups[i];
			if (l.kind != kind || (ToVector(l.pos) - ToVector(standing->pos)).Length() >= SPOT_MERGE)
				continue;
			Vector forward;
			Math::AngleVectors(QAngle(l.pitch, l.yaw, 0.f), forward);
			const Vector eye = ToVector(l.pos) + Vector(0.f, 0.f, l.duck ? 46.f : 64.f);
			Vector2D point;
			if (!WorldToScreen(eye + forward * 256.f, point))
				continue;

			const bool chosen = &l == standing;
			const bool lined = chosen && (ToVector(l.pos) - origin).Length2D() < 1.f && AimDistance(view, l) < 0.15f;
			Color color = lined ? Color(137, 255, 145) : chosen ? Color(255, 255, 255) : Color(170, 170, 170, 170);
			if (chosen && !lined)
				Render::Engine::Line(centre, point, Color(255, 255, 255, 90));
			Render::Engine::SmoothCircle(point.x, point.y, chosen ? 7.f : 5.f, Color(0, 0, 0, 140));
			Render::Engine::SmoothCircle(point.x, point.y, chosen ? 5.f : 3.f, color);
			Label(point.x, point.y + 10.f, l.name, color);
			if (chosen)
				Label(point.x, point.y + 10.f + Render::Engine::indi_desc.m_size.m_height, Describe(l), Color(color.r(), color.g(), color.b(), 170));
		}

		// the recorded route: stand spot, where the jump left the ground, where it was thrown
		if (standing->hasReleasePos) {
			std::vector<std::pair<Vector, const char*>> route = { { ToVector(standing->pos), nullptr } };
			if (standing->hasJumpPos)
				route.emplace_back(ToVector(standing->jumpPos), "jump");
			route.emplace_back(ToVector(standing->releasePos), "throw");
			const Color line = KindColor(kind, 200);
			for (size_t i = 1; i < route.size(); ++i) {
				Vector2D a, b;
				if (ProjectAway(route[i - 1].first + Vector(0.f, 0.f, 2.f), a) && ProjectAway(route[i].first + Vector(0.f, 0.f, 2.f), b)) {
					Render::Engine::Line(a + Vector2D(1, 1), b + Vector2D(1, 1), Color(0, 0, 0, 120));
					Render::Engine::Line(a, b, line);
				}
				GroundRing(route[i].first, 5.f, line, 16);
				Vector2D at;
				if (ProjectAway(route[i].first + Vector(0.f, 0.f, 8.f), at))
					Label(at.x, at.y - 18.f, route[i].second, Color(235, 235, 235, 210));
			}
		}

		if (standing->hasLanding) {
			const Vector landing = ToVector(standing->landing);
			GroundRing(landing, 24.f, KindColor(kind, 220));
			Vector2D at;
			if (WorldToScreen(landing + Vector(0.f, 0.f, 24.f), at)) {
				Badge(at, icon, KindColor(kind, 220), 220);
				Label(at.x, at.y + 18.f, "lands here", Color(235, 235, 235, 200));
			}
		}
	}
}
