#include "NadeHelper.hpp"
#include "NadeLineup.hpp"
#include "NadeBounds.hpp"
#include "FastThrowMath.hpp"
#include "../../source.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../SDK/Classes/PropManager.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Renderer/Render.hpp"
#include "../../Utils/Math.h"
#include "../Miscellaneous/StrafeMath.hpp"
#include "../Rage/TickbaseShift.hpp"
#include "../../Vintage/host.hpp"
#include "../../Vintage/menu/indicators.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>
#include <windows.h>

std::string GetWeaponIcon(const int id);

namespace nade {
	namespace {
		constexpr float SPOT_MERGE = 8.f;      // lineups this close share one stand spot
		constexpr float SELECT_RANGE = 80.f;   // how near a spot counts as standing on it
		constexpr float PROMPT_SECONDS = 6.f;  // how long a recorded throw's keep prompt stays up
		constexpr float STEP_HEIGHT = 18.f;    // further above or below a spot than this is another floor
		constexpr float BRAKE = 1400.f;        // walk-on braking curve: speed^2 = 2 * BRAKE * distance (friction + one tick's push back can do ~1700)

		std::string mapName;   // the map being played: its own file is where lineups are saved
		std::string levelName; // the map we are on, as the engine names it (a workshop map's has folders)
		float worldBounds[6] = {}; // its world box, kept in its file so a renamed copy finds it (NadeBounds.hpp)
		bool hasWorldBounds = false;
		constexpr size_t CLIPBOARD_LIMIT = 1 << 20; // bytes of pasted text; more is not a list of lineups
		std::vector<Lineup> lineups;
		int selected = -1; // the lineup we stand on, nearest our aim
		int menuPick = -1; // the lineup clicked in the menu's list (or NEW_LINEUP); the editor's until another pick
		int generation = 0;

		Editor editor, synced;
		int syncedIndex = -1;

		enum class Action { None, Rename, Delete, Import, Duplicate, Walk, Test, Teleport, UseSpot, UseAim, SaveNew, Copy, CopyAll, Paste };
		std::atomic<Action> pending{ Action::None }; // set on the menu thread, taken on the game thread

		// between the game thread and the menu's: the list it shows, and what its buttons and text boxes hand over
		std::mutex listLock;
		struct {
			List list;
			int editorSerial = 0;  // bumped when the editor shows another lineup: the menu copies its name into the box
			std::string spotFrom;  // a new lineup's From, from Use my spot
			int spotSerial = 0;
			int pick = -1, pickGeneration = 0;
			Editor rename;         // the name boxes as they were when Save names (or Save) was pressed
			int renameSerial = -1; // and which lineup the box showed then
		} shared;
		bool listDirty = true;
		int editorSerial = 0;

		struct {
			bool spot = false, aim = false;
			Vector pos;
		} marked; // a new lineup's spot (its aim goes into the editor's pitch and yaw)

		enum class Stage { Idle, Approach, Throw, Cancel, Done }; // Cancel: putting a grenade with its pin out away
		Stage stage = Stage::Idle;
		int target = -1;
		Lineup throwLineup; // Stage::Throw's own copy of the target: an edit in the menu must not bend a throw under way
		int testTarget = -1; // a lineup the menu asked to throw (or only walk to), held nade or key aside
		bool teleportCrouch = false; // Teleport there put us on a crouch lineup: crouch held for us until we move
		bool walkOnly = false;
		C_WeaponCSBaseGun* cancelled = nullptr; // Cancel's grenade
		int throwTick = 0;
		int approachTicks = 0;
		Vector throwStart, throwJump; // where the auto throw really began and left the ground
		bool throwJumped = false;
		SpotWalker walker; // walks us onto the spot, minding how old the game's readings are
		int blockedTicks = 0; // pushing hard yet standing still near the spot: a wall is in the way

		// fast throw: one shift per auto throw, asked on `command`; the server's answer to it is logged once acked
		struct {
			int request = 0; // extras asked for on this command, for CreateMove to take
			int pinTicks = 0; // commands the pin has been out (our prediction)
			bool used = false, pending = false;
			int command = 0;
			float expected = 0.f;
		} fast;

		// where lining up spends its ticks, printed at the release
		struct {
			int walk = 0, settle = 0, aim = 0, crouch = 0, pin = 0, strength = 0;
			float offBy = 0.f, speedLeft = 0.f;
			float jumpOff = -1.f; // how far our jump and release were from the recorded ones (-1: nothing to compare)
		} timing;

		struct {
			Vector stand;
			bool hasStand = false;
			int runTick = -1; // the first tick moving, -1 not yet
			float forward = 0.f, side = 0.f;
			int jumpTick = -1; // the last jump
			Vector jumpPos;
			bool jumpHeld = false, airborne = false;
			bool held = false;
		} rec;

		struct {
			bool active = false; // a thrown nade we're following to where it lands
			bool hasExpected = false;
			int releaseTick = 0;
			Vector expected;     // auto throws: the lineup's saved landing, to say how far off it came down
			bool recorded = false;
			Lineup lineup;       // a recorded throw waiting for its landing point, then for the keep prompt
			int entityIndex = 0;
			C_BaseEntity* entity = nullptr;
			Vector last;
			int still = 0, ticks = 0;
		} flight;

		struct {
			bool active = false;
			bool useHeld = true; // E already down when it came up doesn't count
			bool answered = false; // the E press that kept a lineup, until it is let go
			float until = 0.f;   // realtime
			Lineup lineup;
		} prompt; // "keep this lineup?" after a recorded throw lands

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
			listDirty = true;
			CreateDirectoryW((Folder() + L"vintage").c_str(), nullptr);
			CreateDirectoryW((Folder() + L"vintage\\nades").c_str(), nullptr);
			nlohmann::json all = nlohmann::json::array();
			if (hasWorldBounds) // an entry of its own: older builds skip it as not a lineup
				all.push_back({ { "bounds", std::vector<float>(worldBounds, worldBounds + 6) } });
			for (const auto& l : lineups)
				all.push_back(ToJson(l));
			// write a temp file and swap it in, so a crash mid-write can't leave a half file that loads empty
			const std::wstring file = MapFile(mapName), temp = file + L".tmp";
			const std::string failed = "couldn't write vintage\\nades\\" + mapName + ".json: this change is lost on the next map";
			std::string text;
			try {
				text = all.dump(1, '\t');
			}
			catch (...) {
				// a name that isn't valid UTF-8: dump throws, and uncaught here it took the game down
				return Print("couldn't save " + mapName + ".json: a name isn't valid text");
			}
			{
				std::ofstream out(temp);
				out << text;
				out.close(); // a full disk only shows when the data is flushed: checked after, not before
				if (out.fail())
					return Print(failed);
			}
			if (!MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
				Print(failed);
		}

		// the world box a map file keeps, if it has one
		bool FileBounds(const nlohmann::json& all, float (&out)[6]) {
			if (!all.is_array())
				return false;
			for (const auto& entry : all) {
				const auto bounds = entry.is_object() ? entry.find("bounds") : entry.end();
				if (!entry.is_object() || bounds == entry.end() || !bounds->is_array() || bounds->size() != 6)
					continue;
				for (int i = 0; i < 6; ++i) {
					if (!(*bounds)[i].is_number())
						return false;
					out[i] = (*bounds)[i].get<float>();
				}
				return true;
			}
			return false;
		}

		// CWorld's m_WorldMins and m_WorldMaxs (table DT_World, both in the 1.36.2.9 client.dll), rounded to units
		bool ReadWorldBounds(float (&out)[6]) {
			auto world = (C_BaseEntity*)Interfaces::m_pEntList->GetClientEntity(0);
			if (!world)
				return false;
			static const int mins = Engine::PropManager::Instance()->GetOffset(XorStr("DT_World"), XorStr("m_WorldMins"));
			static const int maxs = Engine::PropManager::Instance()->GetOffset(XorStr("DT_World"), XorStr("m_WorldMaxs"));
			const Vector low = *(Vector*)(uintptr_t(world) + mins), high = *(Vector*)(uintptr_t(world) + maxs);
			for (int i = 0; i < 3; ++i) {
				out[i] = std::round(low[i]);
				out[i + 3] = std::round(high[i]);
			}
			return SameWorld(out, out); // a real box: maxs above mins, no NaN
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
			selected = target = testTarget = menuPick = -1;
			syncedIndex = -3; // never an editing index (-1 is "new"): the editor resyncs, not keeping the last map's lineup
			marked = {};
			flight.active = prompt.active = false;
			pending = Action::None; // clicked on the last map
			++generation;
			listDirty = true;
			stage = Stage::Idle;

			std::ifstream in(MapFile(from));
			if (in) {
				std::stringstream text;
				text << in.rdbuf();
				const auto all = ParseJson(text.str());
				if (!all.is_array()) {
					// unreadable: set it aside so the next save can't overwrite the lineups in it
					in.close();
					MoveFileExW(MapFile(from).c_str(), (MapFile(from) + L".broken").c_str(), MOVEFILE_REPLACE_EXISTING);
					Print("couldn't read " + from + ".json; kept it as " + from + ".json.broken");
				}
				else {
					for (const auto& entry : all) {
						try {
							if (auto l = FromJson(entry))
								lineups.push_back(*l);
						}
						catch (...) {} // one bad entry (wrong type) is skipped, not a crash
					}
					// a file from before bounds were kept gets this map's, so its renamed copies can find it
					float saved[6];
					if (from == map && hasWorldBounds && !FileBounds(all, saved))
						Save();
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
			// a copy under any name has the original's world box
			if (!exists(map) && hasWorldBounds) {
				try {
					for (const auto& file : std::filesystem::directory_iterator(Folder() + L"vintage\\nades")) {
						if (file.path().extension() != L".json")
							continue;
						std::ifstream in(file.path());
						std::stringstream text;
						text << in.rdbuf();
						float bounds[6];
						if (FileBounds(ParseJson(text.str()), bounds) && SameWorld(worldBounds, bounds)) {
							const std::string name = file.path().stem().string();
							Print(map + " has no lineups of its own: using " + name + "'s (the same world bounds)");
							return name;
						}
					}
				}
				catch (...) {} // no folder yet, or a file name that isn't ASCII: the name match below still runs
			}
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

		// a name into a menu text box, cut back to a whole UTF-8 character: snprintf could stop inside one. Menu thread
		// only: the box is edited there
		template <size_t N>
		void CopyName(char (&box)[N], const std::string& name) {
			snprintf(box, sizeof(box), "%s", name.c_str());
			size_t length = strlen(box);
			if (length + 1 >= sizeof(box)) {
				size_t start = length;
				while (start > 0 && (static_cast<unsigned char>(box[start - 1]) & 0xC0) == 0x80)
					--start;
				if (start > 0) {
					const unsigned char lead = static_cast<unsigned char>(box[start - 1]);
					const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
					if (length - (start - 1) < need)
						box[start - 1] = '\0';
				}
			}
		}
		int nameBoxSerial = -1, spotBoxSerial = 0; // menu thread: the serials the name boxes were last filled for
		ULONGLONG deleteArmedUntil = 0;            // menu thread: Delete's first click, waiting for the second

		// the lineup the editor works on; -1 is a new one
		int Editing() { return menuPick >= 0 ? menuPick : menuPick == NEW_LINEUP ? -1 : selected; }

		bool CheatsOn() {
			static ConVar* sv_cheats = Interfaces::m_pCvar->FindVar(XorStr("sv_cheats"));
			return sv_cheats && sv_cheats->GetInt(); // not GetBool: source.cpp hooks it to say yes for thirdperson
		}

		float Strength(int click) { return click == 0 ? 1.f : click == 1 ? 0.5f : 0.f; }

		void SyncEditor() {
			const int index = Editing();
			if (index != syncedIndex) {
				if (index >= 0) {
					const Lineup& l = lineups[index];
					editor.pitch = l.pitch;
					editor.yaw = l.yaw;
					editor.click = l.strength > 0.75f ? 0 : l.strength > 0.25f ? 1 : 2;
					editor.run = l.runTicks > 0;
					editor.jump = l.jump;
					editor.style = (editor.jump ? 1 : 0) | (editor.run ? 2 : 0);
					editor.runTicks = l.runTicks;
					editor.runDir = l.runDir;
					editor.jumpTicks = l.jumpTicks;
					editor.duck = l.duck;
				}
				else { // a new lineup starts plain; the name boxes are emptied with the serial below
					editor.pitch = editor.yaw = 0.f;
					editor.click = editor.style = editor.runDir = editor.jumpTicks = 0;
					editor.runTicks = 8;
					editor.run = editor.jump = editor.duck = false;
					marked = {};
				}
				editor.existing = index >= 0;
				synced = editor;
				syncedIndex = index;
				// its name goes into the box on the menu's thread (GetList), which edits that buffer
				++editorSerial;
				listDirty = true;
				return;
			}
			if (!g_Vars.globals.menuOpen)
				return;

			// the Throw dropdown switched: the rows the new style needs, with their defaults
			if (editor.style != synced.style) {
				editor.run = editor.style & 2;
				editor.jump = editor.style & 1;
				if (editor.run && !synced.run) {
					editor.runTicks = 8;
					editor.runDir = RunForward;
				}
				if (editor.jump && !synced.jump)
					editor.jumpTicks = 0;
			}
			const bool changed = editor.pitch != synced.pitch || editor.yaw != synced.yaw || editor.click != synced.click
				|| editor.style != synced.style || editor.runTicks != synced.runTicks || editor.runDir != synced.runDir
				|| editor.jumpTicks != synced.jumpTicks || editor.duck != synced.duck;
			if (!changed)
				return;
			synced = editor;
			if (index < 0)
				return; // a new lineup: read when it's saved
			Lineup& l = lineups[index];
			l.pitch = editor.pitch;
			l.yaw = editor.yaw;
			l.strength = Strength(editor.click);
			l.runTicks = editor.run ? std::max(editor.runTicks, 1) : 0;
			l.runDir = editor.runDir & 3;
			l.jump = editor.jump;
			l.jumpTicks = editor.jump ? editor.jumpTicks : 0;
			l.duck = editor.duck;
			Save();
		}

		// the list as the menu shows it, copied when something in it changed
		void Publish() {
			if (!listDirty)
				return;
			listDirty = false;
			List list;
			list.generation = generation;
			list.editing = Editing();
			for (const auto& l : lineups)
				list.rows.push_back({ Title(l), l.from, l.to, l.description, Describe(l), l.kind });
			std::lock_guard<std::mutex> lock(listLock);
			shared.list = std::move(list);
			shared.editorSerial = editorSerial;
		}

		void Refuse(const std::string& why) {
			Print(why);
			vintage::host::PushLog(why.c_str());
		}

		bool WriteClipboard(const std::string& utf8) {
			const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
			if (length <= 0 || !OpenClipboard(nullptr))
				return false;
			EmptyClipboard();
			bool done = false;
			if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, length * sizeof(wchar_t))) {
				if (auto wide = static_cast<wchar_t*>(GlobalLock(memory))) {
					MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, wide, length);
					GlobalUnlock(memory);
					done = SetClipboardData(CF_UNICODETEXT, memory) != nullptr; // the clipboard owns it from here
				}
				if (!done)
					GlobalFree(memory);
			}
			CloseClipboard();
			return done;
		}

		// the clipboard's text as UTF-8; false when there is none or it's over CLIPBOARD_LIMIT
		bool ReadClipboard(std::string& text) {
			if (!OpenClipboard(nullptr))
				return false;
			bool done = false;
			if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
				const size_t chars = GlobalSize(data) / sizeof(wchar_t);
				if (chars * sizeof(wchar_t) <= CLIPBOARD_LIMIT)
					if (auto wide = static_cast<const wchar_t*>(GlobalLock(data))) {
						const int length = int(wcsnlen(wide, chars));
						text.resize(WideCharToMultiByte(CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr));
						WideCharToMultiByte(CP_UTF8, 0, wide, length, text.data(), int(text.size()), nullptr, nullptr);
						GlobalUnlock(data);
						done = true;
					}
			}
			CloseClipboard();
			return done;
		}

		void Copy(const nlohmann::json& j, const std::string& what) {
			std::string text;
			try {
				text = j.dump();
			}
			catch (...) {
				return Refuse("couldn't copy " + what + ": a name isn't valid text");
			}
			if (WriteClipboard(text))
				Print("copied " + what + " to the clipboard");
			else
				Refuse("couldn't open the clipboard");
		}

		// one lineup or an array, ours or the gamesense helper's; each entry checked as a file's is, a bad one skipped
		void Paste() {
			std::string text;
			if (!ReadClipboard(text))
				return Refuse("nothing pasted: no text on the clipboard, or over 1 MB of it");
			const auto pasted = ParseJson(text);
			if (!pasted.is_array() && !pasted.is_object())
				return Refuse("nothing pasted: the clipboard holds no lineup JSON");
			nlohmann::json all = nlohmann::json::array();
			if (pasted.is_array())
				all = pasted;
			else
				all.push_back(pasted);
			int added = 0;
			for (size_t i = 0; i < all.size(); ++i) {
				const std::string entry = "pasted entry " + std::to_string(i + 1);
				std::string ignored;
				std::optional<Lineup> l;
				try {
					const bool helper = all[i].is_object() && all[i].find("weapon") != all[i].end();
					l = helper ? FromHelperJson(all[i], ignored) : FromJson(all[i]);
				}
				catch (...) {} // a field of the wrong type
				if (!l) {
					Print(entry + " skipped: not a lineup we can read");
					continue;
				}
				if (!ignored.empty())
					Print(entry + ": no setting here for " + ignored + ", left out");
				lineups.push_back(*l);
				++added;
			}
			if (added > 0)
				Save();
			Print("pasted " + std::to_string(added) + " of " + std::to_string(all.size()) + " lineups into " + mapName);
		}

		// ends the auto throw. Its attack button can't just drop once the pin may be out: the server throws the moment
		// it does, wherever the camera points
		void StopThrow(C_WeaponCSBaseGun* weapon) {
			if (stage == Stage::Approach && !walkOnly) {
				stage = Stage::Cancel;
				cancelled = weapon;
			}
			else if (stage != Stage::Cancel)
				stage = Stage::Done;
		}

		// the best gun with a round in it, else the knife; null when there is neither
		C_WeaponCSBaseGun* WeaponToDraw(C_CSPlayer* local) {
			C_WeaponCSBaseGun* best = nullptr;
			int bestType = -1;
			for (int i = 0; i < 48; ++i) {
				auto weapon = (C_WeaponCSBaseGun*)Interfaces::m_pEntList->GetClientEntityFromHandle(local->m_hMyWeapons()[i]);
				if (!weapon)
					continue;
				auto data = weapon->GetCSWeaponData();
				const int type = data.IsValid() ? data->m_iWeaponType : -1;
				if (type > bestType && type <= WEAPONTYPE_MACHINEGUN && (type == WEAPONTYPE_KNIFE || weapon->m_iClip1() > 0)) {
					best = weapon;
					bestType = type;
				}
			}
			return best;
		}

		// attack stays held until another weapon is out: holstering puts the pin back in (server.dll, CBaseCSGrenade's
		// Holster clears m_bPinPulled). The player's own attack press takes the grenade over, his own switch goes first;
		// with nothing to switch to, the grenade is held until he does either
		void PutAway(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon) {
			const bool ownAttack = !g_Vars.globals.menuOpen && (cmd->buttons & (IN_ATTACK | IN_ATTACK2));
			if (weapon != cancelled || ownAttack) {
				rec = {}; // it didn't see the walk: no lineup from this throw
				stage = Stage::Done;
				return;
			}
			cmd->buttons |= IN_ATTACK;
			if (cmd->weaponselect == 0)
				if (auto other = WeaponToDraw(local))
					cmd->weaponselect = other->EntIndex();
		}

		void RunPending(C_CSPlayer* local, C_WeaponCSBaseGun* weapon, Kind kind) {
			const Action action = pending.exchange(Action::None); // one step: a click landing between read and clear was lost
			{
				std::lock_guard<std::mutex> lock(listLock);
				// a pick from a list drawn before a delete or a map change would land on another lineup
				if (shared.pick != -1 && shared.pickGeneration == generation && shared.pick < int(lineups.size()))
					menuPick = shared.pick == menuPick && menuPick >= 0 ? -1 : shared.pick; // the picked row again: let go of it
				shared.pick = -1;
			}
			if (action == Action::Import) {
				const int added = ImportHelperFile();
				if (added > 0)
					Save();
				Print(added < 0 ? "no v3_helper.data in the game folder" : "imported " + std::to_string(added) + " new lineups for " + mapName);
				return;
			}
			if (action == Action::CopyAll) {
				nlohmann::json all = nlohmann::json::array();
				for (const auto& l : lineups)
					all.push_back(ToJson(l));
				return Copy(all, std::to_string(lineups.size()) + " lineups");
			}
			if (action == Action::Paste)
				return Paste();
			const int index = Editing();
			if (index >= int(lineups.size()))
				return;
			QAngle view;
			Interfaces::m_pEngine->GetViewAngles(view);
			const Vector origin = local->m_vecOrigin();
			const bool crouched = local->m_flDuckAmount() > 0.5f;

			// a new lineup: its spot is marked here, its aim and throw are the editor's
			if (index < 0) {
				if (action == Action::UseSpot || action == Action::UseAim)
					menuPick = NEW_LINEUP; // or walking near a saved lineup would drop the draft for that one
				if (action == Action::UseSpot) {
					marked.spot = true;
					marked.pos = origin;
					editor.duck = crouched;
					const std::string place = PlaceName(local);
					{
						std::lock_guard<std::mutex> lock(listLock);
						shared.spotFrom = place;
						++shared.spotSerial;
					}
					Print(std::string("marked your spot") + (crouched ? ", crouched" : "") + " at " + place);
				}
				else if (action == Action::UseAim) {
					marked.aim = true;
					editor.pitch = view.x;
					editor.yaw = view.y;
					Print("marked your aim");
				}
				else if (action == Action::SaveNew) {
					if (kind == Kind::None)
						return Refuse("lineup not saved: hold the grenade it is for");
					if (!marked.spot || !marked.aim)
						return Refuse("lineup not saved: use your spot and your aim first");
					Lineup l;
					l.kind = kind;
					{
						std::lock_guard<std::mutex> lock(listLock);
						l.from = shared.rename.from;
						l.to = shared.rename.to;
						l.description = shared.rename.description;
					}
					if (l.from.empty() && l.to.empty())
						l.to = std::string(KindName(kind)) + " lineup";
					l.pos[0] = marked.pos.x; l.pos[1] = marked.pos.y; l.pos[2] = marked.pos.z;
					l.pitch = editor.pitch;
					l.yaw = editor.yaw;
					l.duck = editor.duck;
					l.strength = Strength(editor.click);
					l.runTicks = editor.run ? std::max(editor.runTicks, 1) : 0;
					l.runDir = editor.runDir & 3;
					l.jump = editor.jump;
					l.jumpTicks = editor.jump ? editor.jumpTicks : 0;
					lineups.push_back(l);
					Save();
					menuPick = int(lineups.size()) - 1; // picked: the editor and Test throw act on it next
					Print("saved " + Title(l) + " (" + Describe(l) + ")");
				}
				return;
			}
			if (action == Action::None)
				return;
			// the grenade leaves a few ticks after the release, with that throw's aim: these would swap it
			if (stage == Stage::Throw && (action == Action::Delete || action == Action::Walk || action == Action::Test))
				return Refuse("a throw is under way: try again once it is out");
			Lineup& l = lineups[index];
			if (action == Action::Rename) {
				std::lock_guard<std::mutex> lock(listLock);
				// the box showed another lineup when Rename was pressed: renaming would copy that one's name onto this one
				if (shared.renameSerial == editorSerial) {
					l.from = shared.rename.from;
					l.to = shared.rename.to;
					l.description = shared.rename.description;
				}
			}
			else if (action == Action::Delete) {
				Print("deleted " + Title(l));
				lineups.erase(lineups.begin() + index);
				// indexes into the list are stale now: an auto throw would carry on with another lineup
				selected = target = testTarget = menuPick = -1;
				syncedIndex = -3; // as in Load: the editor drops the deleted lineup
				StopThrow(weapon); // or Assist reads lineups[-1] this tick
				++generation;
			}
			else if (action == Action::UseSpot) {
				l.pos[0] = origin.x; l.pos[1] = origin.y; l.pos[2] = origin.z;
				l.duck = crouched;
				syncedIndex = -1; // reload the editor from it
			}
			else if (action == Action::UseAim) {
				l.pitch = view.x;
				l.yaw = view.y;
				syncedIndex = -1;
			}
			else if (action == Action::Teleport) {
				if (!CheatsOn())
					return Refuse("Teleport there needs sv_cheats 1 (local server)");
				// the game's own cheat commands. The crouch is ours (CreateMove): a console +duck stayed held forever
				char command[192];
				snprintf(command, sizeof(command), "setpos_exact %.3f %.3f %.3f; setang_exact %.4f %.4f 0", l.pos[0], l.pos[1], l.pos[2],
					l.pitch, l.yaw);
				Interfaces::m_pEngine->ClientCmd_Unrestricted(command);
				teleportCrouch = l.duck;
				return;
			}
			else if (action == Action::SaveNew)
				return;
			else if (action == Action::Copy)
				return Copy(ToJson(l), Title(l));
			else if (action == Action::Duplicate) {
				Lineup copy = l; // l dangles once the vector grows
				copy.to += copy.to.empty() ? "copy" : " copy";
				lineups.push_back(copy);
				menuPick = int(lineups.size()) - 1;
				Print("duplicated " + Title(copy));
			}
			else if (action == Action::Walk || action == Action::Test) {
				if (l.kind != kind)
					return Refuse(std::string("hold a ") + KindName(l.kind) + " to " + (action == Action::Walk ? "walk to " : "throw ") + Title(l));
				if (stage == Stage::Cancel || (action == Action::Walk && stage == Stage::Approach && !walkOnly)) {
					StopThrow(weapon);
					return Refuse("the pin is out: putting the grenade away first");
				}
				// Assist takes it from here this tick, the same way the key starts it
				testTarget = index;
				walkOnly = action == Action::Walk;
				stage = Stage::Idle;
				return;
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
				rec.runTick = -1;
				rec.forward = rec.side = 0.f;
				if (tick - rec.jumpTick > SpotWalker::MAX_LAG) // a reading from before the jump still has us standing
					rec.jumpTick = -1;
			}
			else if (moving && rec.hasStand) {
				if (rec.runTick < 0)
					rec.runTick = tick;
				rec.forward += cmd->forwardmove;
				rec.side += cmd->sidemove;
			}
			// every jump, so an earlier hop doesn't stand in for the throw's: a new press, or a landing with auto jump held
			const bool jumpKey = cmd->buttons & IN_JUMP;
			if (jumpKey && onGround && (!rec.jumpHeld || (g_Vars.misc.autojump && rec.airborne))) {
				rec.jumpTick = tick;
				rec.jumpPos = local->m_vecOrigin();
			}
			rec.jumpHeld = jumpKey;
			rec.airborne = !onGround;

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
			l.runTicks = RecordedRunTicks(rec.runTick, tick);
			l.runDir = RunDirFromInput(rec.forward, rec.side);
			l.jump = rec.jumpTick >= 0;
			l.jumpTicks = l.jump ? tick - rec.jumpTick : 0;
			l.duck = cmd->buttons & IN_DUCK;
			const Vector releasePos = local->m_vecOrigin();
			l.hasReleasePos = true;
			l.releasePos[0] = releasePos.x; l.releasePos[1] = releasePos.y; l.releasePos[2] = releasePos.z;
			if (l.jump) {
				l.hasJumpPos = true;
				l.jumpPos[0] = rec.jumpPos.x; l.jumpPos[1] = rec.jumpPos.y; l.jumpPos[2] = rec.jumpPos.z;
			}

			l.from = PlaceName(local);

			LogThrow(l, local);
			AppendLog("  at the release: " + BodyState(local));
			flight = {};
			flight.active = true;
			flight.releaseTick = tick;
			if (g_Vars.misc.nade_record && (l.runTicks > MAX_RUN_TICKS || l.jumpTicks > MAX_JUMP_TICKS))
				Refuse("throw not recorded: " + std::to_string(l.runTicks) + " ticks of run (at most " + std::to_string(MAX_RUN_TICKS) + "), "
					+ std::to_string(l.jumpTicks) + " after the jump (at most " + std::to_string(MAX_JUMP_TICKS) + ")");
			else if (g_Vars.misc.nade_record) {
				// saved only if kept on the prompt once it lands
				flight.recorded = true;
				flight.lineup = l;
				Print("recorded " + std::string(KindName(kind)) + " from " + l.from + " (" + Describe(l) + "): press E when it lands to keep it");
			}
			rec.hasStand = false;
		}

		// a recorded throw that landed: E keeps it, else it's dropped when the prompt runs out
		void RunPrompt(CUserCmd* cmd) {
			const bool use = cmd->buttons & IN_USE;
			prompt.answered &= use;
			if (prompt.active && use && !prompt.useHeld) {
				lineups.push_back(prompt.lineup);
				Save();
				Print("kept " + Title(prompt.lineup));
				prompt.active = false;
				prompt.answered = true;
			}
			else if (prompt.active && Interfaces::m_pGlobalVars->realtime > prompt.until) {
				Print("dropped " + Title(prompt.lineup));
				prompt.active = false;
			}
			prompt.useHeld = use;
			if (prompt.answered)
				cmd->buttons &= ~IN_USE; // the press that answered: no door or bomb takes it too. A hold from before (a defuse) goes on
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
				if (flight.recorded) {
					Lineup& l = flight.lineup;
					l.hasLanding = landed;
					l.landing[0] = flight.last.x; l.landing[1] = flight.last.y; l.landing[2] = flight.last.z;
					prompt.lineup = l;
					prompt.active = true;
					prompt.useHeld = true;
					prompt.until = Interfaces::m_pGlobalVars->realtime + PROMPT_SECONDS;
				}
				flight.active = flight.recorded = false;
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

		// silent: only the command carries the lineup's aim, the camera stays where the player looks. The movement fix
		// reads the command's angles after this, so the walk-in moves stay right
		void SetAim(CUserCmd* cmd, QAngle angles) {
			angles.z = 0.f;
			cmd->viewangles = angles;
		}

		void Assist(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon, Kind kind) {
			const bool testing = testTarget >= 0; // the menu's Walk there or Test throw
			// once it throws, letting go of the key changes nothing: the nade leaves after the release, with the command's aim
			const bool wanted = g_Vars.misc.nade_assist || testing || stage == Stage::Throw;
			if (!wanted)
				StopThrow(weapon);
			if (stage == Stage::Cancel)
				return PutAway(cmd, local, weapon);
			if (!wanted) {
				stage = Stage::Idle;
				target = -1;
				return;
			}
			if (stage == Stage::Done) {
				testTarget = -1;
				return; // until the key is let go
			}
			if (stage == Stage::Idle) {
				const int start = testing ? testTarget : selected;
				if (start < 0)
					return;
				target = start;
				walkOnly &= testing;
				stage = Stage::Approach;
				approachTicks = 0;
				timing = {};
				walker = {};
				blockedTicks = 0;
				fast = {};
			}
			if (fast.pending && Interfaces::m_pClientState->m_nLastCommandAck() >= fast.command) {
				fast.pending = false;
				char text[160];
				snprintf(text, sizeof(text), "  fast throw answered: strength %.2f (expected %.2f)", weapon->m_flThrowStrength(), fast.expected);
				AppendLog(text);
			}
			if (target >= int(lineups.size()) || lineups[target].kind != kind) {
				stage = Stage::Done;
				return;
			}

			const Lineup& l = stage == Stage::Throw ? throwLineup : lineups[target];
			const QAngle aim(l.pitch, l.yaw, 0.f);
			const int click = l.strength > 0.75f ? IN_ATTACK : l.strength < 0.25f ? IN_ATTACK2 : (IN_ATTACK | IN_ATTACK2);
			cmd->buttons &= ~(IN_ATTACK | IN_ATTACK2 | IN_JUMP | IN_DUCK);

			if (stage == Stage::Approach) {
				if (!walkOnly)
					cmd->buttons |= click; // the pin comes out on the way
				if (approachTicks == 0) {
					char text[320];
					const Vector start = local->m_vecOrigin();
					snprintf(text, sizeof(text), "auto throw %s on %s, %s: lineup stand (%.3f, %.3f, %.3f), aim pitch %.4f yaw %.4f, %s | starting %.2f units away at (%.3f, %.3f, %.3f)",
						Title(l).c_str(), mapName.c_str(), KindName(l.kind), l.pos[0], l.pos[1], l.pos[2], l.pitch, l.yaw, Describe(l).c_str(),
						(ToVector(l.pos) - start).Length2D(), start.x, start.y, start.z);
					AppendLog(text);
				}

				const QAngle view = aim; // silent, so no turning: the command aims at once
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
				const bool level = std::fabs(delta.z) <= STEP_HEIGHT; // the walker only knows x and y
				blockedTicks = distance < 3.f && velocity.Length2D() < 1.f && std::hypot(wishX, wishY) > 50.f ? blockedTicks + 1 : 0;

				// crouch lineups crouch once on the spot, so the walk in isn't slowed; the throw waits for a full crouch
				const bool onSpot = level && ((distance < 0.4f && speed < 3.f) || blockedTicks >= 4);
				if (l.duck && onSpot)
					cmd->buttons |= IN_DUCK;
				const bool crouched = !l.duck || local->m_flDuckAmount() >= 1.f;

				// on the spot and aimed; after 3 s something is in the way: throw if close, else give up
				const bool stuck = ++approachTicks > 192;
				const bool inReach = onSpot || (stuck && level && distance < 3.f);
				const bool aimed = AimDistance(view, l) < 0.01f;

				// fast throw's extras run in the server's past (it sets our tickbase back by the whole packet), and slide only
				// where the pin was already out there: wait until it has been out as many ticks as they reach back (logs: 4
				// extras with the pin 1 tick out slid nothing, 14 with it 4 ticks out slid 3)
				fast.pinTicks = weapon->m_bPinPulled() ? fast.pinTicks + 1 : 0;
				const float step = Interfaces::m_pGlobalVars->interval_per_tick * 1.3f; // server: frametime * 1.3 per command
				const float strength = weapon->m_flThrowStrength();
				const int fastTicks = Engine::FastThrowTicks(g_DoubleTap.charged,
					Engine::g_serverCommandLimit - (Interfaces::m_pClientState->m_nChokedCommands() + 1), strength, l.strength, step);
				const bool fastReady = g_Vars.misc.nade_fast && !fast.used && onSpot && crouched && aimed && weapon->m_bPinPulled()
					&& !(g_Vars.misc.slow_walk && g_Vars.misc.slow_walk_bind.enabled) // fake walk hands any charge back this command
					&& g_DoubleTap.shiftAmount == 0
					&& Engine::FastThrowReady(fastTicks, fast.pinTicks, 2); // 2: the server's 30 ms clock correction at 64 tick
				if (inReach && crouched && aimed && walkOnly) {
					Print("on " + Title(l) + "'s spot");
					stage = Stage::Done;
				}
				// the game eases the throw strength toward the held buttons over a few ticks: throwing before it gets there
				// threw a half-throw molly at full strength (logs: same lineup, 531 u/s after a long walk-in, 679 u/s when
				// started on the spot, landing ~1100 units further)
				else if (inReach && crouched && aimed && weapon->m_bPinPulled()
					&& std::fabs(weapon->m_flThrowStrength() - l.strength) < 0.01f) {
					stage = Stage::Throw;
					throwLineup = l;
					throwTick = 0;
					timing.offBy = distance;
					timing.speedLeft = speed;
				}
				// fast throw: on the spot and only the strength slide left: the charge (double tap's, or Fast nades' own,
				// CreateMove.cpp) runs it in one packet, buttons held. Never on the release: the stage stays Approach this
				// command (strength not there yet), and this command's packet carries the shift
				else if (fastReady) {
					fast.used = true;
					fast.request = fastTicks;
					fast.pending = true;
					fast.command = cmd->command_number;
					fast.expected = strength + std::clamp(l.strength - strength, -step * (fastTicks + 1), step * (fastTicks + 1)); // this command's step too
					++timing.strength;
					char text[200];
					snprintf(text, sizeof(text), "  fast throw: %d extra ticks of %d charged on cmd %d, pin out %d ticks: strength %.2f -> %.2f expected",
						fastTicks, g_DoubleTap.charged, cmd->command_number, fast.pinTicks, strength, fast.expected);
					AppendLog(text);
				}
				else if (stuck) {
					Print("couldn't reach " + Title(l) + ": " + std::to_string(int(std::hypot(distance, delta.z))) + " units off, "
						+ (level ? "something is in the way" : "it is on another level"));
					StopThrow(weapon);
				}
				// what this tick waited on, first reason only
				else if (!onSpot)
					++(distance >= 1.f ? timing.walk : timing.settle);
				else if (!crouched)
					++timing.crouch;
				else if (!aimed)
					++timing.aim;
				else
					++(weapon->m_bPinPulled() ? timing.strength : timing.pin);

				// every lining-up tick to log.nades: the reading, our lag-corrected estimate, what we asked for
				char trace[256];
				snprintf(trace, sizeof(trace), "  tick %3d: read %.2f units off at %.1f u/s, now %.2f at %.1f (lag %d), wish %.0f u/s, aim off %.3f, pin %d, strength %.2f%s%s",
					approachTicks, delta.Length2D(), velocity.Length2D(), distance, speed, walker.lag, std::hypot(wishX, wishY), AimDistance(view, l),
					int(weapon->m_bPinPulled()), weapon->m_flThrowStrength(), l.duck ? (crouched ? ", crouched" : ", crouching") : "", stage == Stage::Throw ? " -> throw" : "");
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
				const std::string summary = Title(l) + ": " + ms(approachTicks + release) + " from key to release = walk " + ms(timing.walk) + ", settle "
					+ ms(timing.settle) + ", aim " + ms(timing.aim) + ", crouch " + ms(timing.crouch) + ", pin " + ms(timing.pin) + ", strength " + ms(timing.strength) + ", throw " + ms(release) + spot + route;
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

		// where to stand: a soft disc on the ground, brightest in the middle and fading out to its edge
		void GroundDisc(const Vector& centre, float radius, Color color) {
			constexpr int segments = 32, bands = 6;
			for (int b = 0; b < bands; ++b) {
				const float inner = radius * b / bands, outer = radius * (b + 1) / bands;
				const Color band(color.r(), color.g(), color.b(), int(color.a() * 0.55f * (1.f - (b + 0.5f) / bands)));
				for (int k = 0; k < segments; ++k) {
					const float a0 = DirectX::XM_2PI * k / segments, a1 = DirectX::XM_2PI * (k + 1) / segments;
					const auto at = [&](float r, float a, Vector2D& out) {
						return ProjectAway(centre + Vector(std::cos(a) * r, std::sin(a) * r, 1.f), out);
					};
					Vector2D o0, o1, i0, i1;
					if (!at(outer, a0, o0) || !at(outer, a1, o1) || !at(inner, a0, i0) || !at(inner, a1, i1))
						continue;
					Render::Engine::FilledTriangle(i0, o0, o1, band);
					if (b > 0)
						Render::Engine::FilledTriangle(i0, o1, i1, band);
				}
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

		std::vector<menu::NadeTag> tags; // this frame's tags, handed to the menu's HUD, which draws them (hud.cpp NadeTags)

		void PushTag(const Vector2D& at, const std::string& glyph, Color color, const std::vector<std::string>& lines,
			const std::string& sub, int alpha) {
			menu::NadeTag& tag = tags.emplace_back();
			tag.x = at.x;
			tag.y = at.y;
			snprintf(tag.glyph, sizeof(tag.glyph), "%s", glyph.c_str());
			const auto pack = [](Color c) { return unsigned(c.r()) | unsigned(c.g()) << 8 | unsigned(c.b()) << 16 | 255u << 24; };
			tag.color = pack(color);
			if (g_Vars.misc.nade_tag_custom)
				tag.accent = pack(g_Vars.misc.nade_tag_color.ToRegularColor());
			for (const auto& text : lines)
				if (tag.lineCount < 8)
					snprintf(tag.lines[tag.lineCount++], sizeof(tag.lines[0]), "%s", text.c_str());
			snprintf(tag.sub, sizeof(tag.sub), "%s", sub.c_str());
			tag.alpha = alpha / 255.f;
		}

		// a stand spot's tag: the nade's icon in its colour, a divider, and every lineup thrown from there
		void SpotTag(const Vector2D& at, Kind kind, const std::vector<std::string>& names, int alpha) {
			const Color icon = g_Vars.misc.nade_tag_custom ? g_Vars.misc.nade_tag_color.ToRegularColor() : KindColor(kind);
			PushTag(at, GetWeaponIcon(IconWeapon(kind)), icon, names, "", alpha);
		}

		// an aim point's tag: a dot on the point, a divider, the name and the throw under it
		void AimTag(const Vector2D& point, Color dot, const std::string& title, const std::string& sub, int alpha) {
			PushTag(point, "", dot, { title }, sub, alpha);
		}

		void Label(float x, float y, const std::string& text, Color color) {
			Render::Engine::indi_desc.string(int(x) + 1, int(y) + 1, Color(0, 0, 0, color.a() * 3 / 4), text, Render::Engine::ALIGN_CENTER);
			Render::Engine::indi_desc.string(int(x), int(y), color, text, Render::Engine::ALIGN_CENTER);
		}
	}

	Editor& GetEditor() { return editor; }
	bool Busy() { return stage == Stage::Approach || stage == Stage::Throw || stage == Stage::Cancel; }
	int TakeFastThrow() { return std::exchange(fast.request, 0); }


	// the draw is the view model's first sequence once it shows the new grenade; from its next sequence (pin pull, idle)
	// it is left alone. Set before every render, so the game's own frame advance never pulls it back
	void SkipDraw() {
		static C_BaseCombatWeapon* last = nullptr;
		static int drawSequence = -1;
		static bool armed = false;
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!g_Vars.misc.nade_fast || !local || local->IsDead()) {
			last = nullptr;
			return;
		}
		auto weapon = (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get();
		auto viewModel = local->m_hViewModel().Get();
		if (!weapon || !viewModel)
			return;
		if (weapon != last) {
			last = weapon;
			armed = HeldKind(weapon) != Kind::None;
			drawSequence = -1;
		}
		if (!armed || viewModel->m_hWeapon().Get() != weapon)
			return;
		const int sequence = *(int*)(uintptr_t(viewModel) + Engine::Displacement.DT_BaseViewModel.m_nSequence);
		if (drawSequence < 0)
			drawSequence = sequence;
		if (sequence != drawSequence) {
			armed = false;
			return;
		}
		float& cycle = *(float*)(uintptr_t(viewModel) + Engine::Displacement.DT_BaseAnimating.m_flCycle);
		cycle = std::max(cycle, 0.999f); // its last frame: the grenade in hand, ready
	}

	List GetList() {
		std::lock_guard<std::mutex> lock(listLock);
		if (nameBoxSerial != shared.editorSerial) {
			nameBoxSerial = shared.editorSerial;
			const List& list = shared.list;
			const bool shown = list.editing >= 0 && list.editing < int(list.rows.size());
			CopyName(editor.from, shown ? list.rows[list.editing].from : "");
			CopyName(editor.to, shown ? list.rows[list.editing].to : "");
			CopyName(editor.description, shown ? list.rows[list.editing].description : "");
		}
		if (spotBoxSerial != shared.spotSerial) {
			spotBoxSerial = shared.spotSerial;
			CopyName(editor.from, shared.spotFrom);
		}
		return shared.list;
	}

	void Pick(int index, int listGeneration) {
		std::lock_guard<std::mutex> lock(listLock);
		shared.pick = index;
		shared.pickGeneration = listGeneration;
	}
	void RenameSelected() {
		{
			std::lock_guard<std::mutex> lock(listLock);
			shared.rename = editor;
			shared.renameSerial = nameBoxSerial;
		}
		pending = Action::Rename;
	}
	void SaveNew() {
		{
			std::lock_guard<std::mutex> lock(listLock);
			shared.rename = editor;
		}
		pending = Action::SaveNew;
	}
	// a second click within 3 s deletes
	void DeleteSelected() {
		const ULONGLONG now = GetTickCount64();
		if (now < deleteArmedUntil) {
			deleteArmedUntil = 0;
			pending = Action::Delete;
		}
		else
			deleteArmedUntil = now + 3000;
	}
	bool DeleteArmed() { return GetTickCount64() < deleteArmedUntil; }
	void UseSpot() { pending = Action::UseSpot; }
	void UseAim() { pending = Action::UseAim; }
	void TeleportToSelected() { pending = Action::Teleport; }
	void DuplicateSelected() { pending = Action::Duplicate; }
	void WalkToSelected() { pending = Action::Walk; }
	void TestSelected() { pending = Action::Test; }
	void ImportHelper() { pending = Action::Import; }
	void CopySelected() { pending = Action::Copy; }
	void CopyAll() { pending = Action::CopyAll; }
	void PasteLineups() { pending = Action::Paste; }

	void CreateMove(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon) {
		const char* map = Interfaces::m_pEngine->GetLevelNameShort();
		if (map && levelName != map) {
			levelName = map;
			hasWorldBounds = ReadWorldBounds(worldBounds);
			const std::string name = FileMapName(map);
			Load(name, LineupMap(name));
		}

		// we weren't run for a while (dead, or no weapon out): a button clicked meanwhile meant that moment, not this one,
		// and a throw left half done isn't picked up again
		static float lastRun = 0.f;
		const float now = Interfaces::m_pGlobalVars->realtime;
		if (now - lastRun > 1.f) {
			// the ones that don't depend on where we were still run
			const Action queued = pending;
			if (queued != Action::Import && queued != Action::Copy && queued != Action::CopyAll && queued != Action::Paste && queued != Action::Rename)
				pending = Action::None;
			testTarget = -1;
			teleportCrouch = false;
			if (Busy()) {
				stage = Stage::Cancel;
				cancelled = weapon;
			}
		}
		lastRun = now;

		const Kind kind = HeldKind(weapon);
		TrackFlight(local);
		RunPrompt(cmd);
		editor.cheats = CheatsOn();
		if (kind == Kind::None) {
			selected = testTarget = -1;
			stage = Stage::Idle;
			rec = {};
		}
		else
			Select(local, kind);
		// the menu's buttons and editor work with any weapon in hand
		RunPending(local, weapon, kind);
		// crouched on a lineup we teleported to, until we move, jump or press crouch, or a throw takes over
		if (teleportCrouch && !Busy() && !(cmd->buttons & (IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK)))
			cmd->buttons |= IN_DUCK;
		else
			teleportCrouch = false;
		SyncEditor();
		Publish();
		if (kind == Kind::None)
			return;
		if ((g_Vars.misc.nade_helper || g_Vars.misc.nade_record) && !Busy())
			Record(cmd, local, weapon, kind);
		Assist(cmd, local, weapon, kind);
	}

	void PaintHelper() {
		if (!Interfaces::m_pEngine->IsInGame())
			return;
		if (prompt.active) {
			const Vector2D screen = Render::GetScreenSize();
			const int alpha = int(255 * std::clamp((prompt.until - Interfaces::m_pGlobalVars->realtime) / 0.5f, 0.f, 1.f)); // fades out its last half second
			SpotTag(Vector2D(screen.x * 0.5f, screen.y * 0.75f), prompt.lineup.kind,
				{ std::string("Keep this ") + KindName(prompt.lineup.kind) + " lineup?   [E] keep", Title(prompt.lineup) }, alpha);
		}
		if (!g_Vars.misc.nade_helper)
			return;
		auto local = C_CSPlayer::GetLocalPlayer();
		if (!local || local->IsDead())
			return;
		const Kind kind = HeldKind((C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get());
		const bool everyKind = !g_Vars.misc.nade_only_held;
		if (kind == Kind::None && !everyKind)
			return;
		const float range = float(g_Vars.misc.nade_draw_distance);

		const Vector origin = local->m_vecOrigin();
		drawEye = local->GetEyePosition();
		const std::string icon = GetWeaponIcon(IconWeapon(kind));
		QAngle view;
		Interfaces::m_pEngine->GetViewAngles(view);

		// stand spots: lineups of the held nade (or of every kind), merged where they share one
		std::vector<std::pair<int, std::vector<std::string>>> spots; // first lineup, every name thrown from there
		for (int i = 0; i < int(lineups.size()); ++i) {
			if (lineups[i].kind != kind && !everyKind)
				continue;
			auto spot = std::find_if(spots.begin(), spots.end(), [&](const auto& s) {
				return lineups[s.first].kind == lineups[i].kind && (ToVector(lineups[s.first].pos) - ToVector(lineups[i].pos)).Length() < SPOT_MERGE;
			});
			if (spot == spots.end())
				spots.emplace_back(i, std::vector<std::string>{ Title(lineups[i]) });
			else if (spot->second.size() < 8)
				spot->second.push_back(Title(lineups[i]));
		}

		const Lineup* standing = selected >= 0 && selected < int(lineups.size()) ? &lineups[selected] : nullptr;
		for (const auto& [first, names] : spots) {
			const Lineup& l = lineups[first];
			const Vector pos = ToVector(l.pos);
			const float distance = (pos - origin).Length();
			if (distance > range)
				continue;
			const int alpha = int(255 * std::clamp((range - distance) / 300.f, 0.f, 1.f));
			const bool here = standing && standing->kind == l.kind && (ToVector(standing->pos) - pos).Length() < SPOT_MERGE;

			// where to stand: green once we're on it
			const float off = (pos - origin).Length2D();
			GroundDisc(pos, 14.f, here && off < 1.f ? Color(137, 255, 145, alpha) : Render::Engine::Theme(alpha));
			if (here)
				continue;

			Vector2D at;
			if (!WorldToScreen(pos + Vector(0.f, 0.f, 40.f), at))
				continue;
			SpotTag(at, l.kind, names, alpha);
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
			const bool onSpot = (ToVector(l.pos) - origin).Length2D() < 1.f;
			// green while lined up by hand, or while the auto throw (or Test throw) is throwing this one from its spot
			const bool throwing = target == i && (stage == Stage::Throw || (stage == Stage::Approach && onSpot));
			const bool lined = (chosen && onSpot && AimDistance(view, l) < 0.15f) || throwing;
			// the dot: grey for the other lineups here, white for the chosen one, green once on the spot and aimed
			const Color dot = lined ? Color(137, 255, 145) : chosen ? Color(255, 255, 255) : Color(150, 150, 150);
			if (chosen && !lined)
				Render::Engine::Line(centre, point, Color(255, 255, 255, 90));
			const std::string sub = !l.description.empty() ? l.description : chosen ? Describe(l) : std::string();
			AimTag(point, dot, Title(l), sub, chosen ? 255 : 170);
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

	// the ground and lines are drawn here; the tags go to the menu's HUD for its glass, every frame (empty clears them)
	void Paint() {
		tags.clear();
		PaintHelper();
		const Vector2D screen = Render::GetScreenSize();
		menu::SetNadeTags(tags.data(), int(tags.size()), screen.x, screen.y);
	}
}
