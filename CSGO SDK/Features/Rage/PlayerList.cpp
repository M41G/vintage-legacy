#include "PlayerList.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../Visuals/NadeLineup.hpp" // ParseJson: refuses a file nested too deep
#include <algorithm>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <windows.h>

namespace players {
	namespace {
		constexpr uint64_t SESSION_ONLY = 1ull << 63; // an id made from a name: no Steam ID has the top bit
		constexpr float REFRESH_SECONDS = 0.5f, SAVE_DELAY_SECONDS = 3.f;
		constexpr float PATTERN_SAVE_SECONDS = 15.f; // writing hundreds of players takes milliseconds: not after every hit. Quitting mid-match loses this much
		constexpr int MAX_DAMAGE = 130;    // the weapon slider's range: 100+ = HP + the rest
		constexpr int MAX_COUNT = 1000000; // a loaded hit or miss count
		constexpr int ALL_HITBOXES = HitHead | HitChest | HitStomach | HitPelvis | HitArms | HitLegs | HitFeet;

		struct Player {
			std::string name;
			Settings settings;
			Pattern pattern;
			long long lastSeen = 0; // unix time
			std::string json;       // as last saved, empty once anything here changed: a save rebuilds only those
		};
		// who is in each entity slot, read on the game thread for the menu's
		struct Slot {
			uint64_t id = 0; // 0: nobody
			bool bot = false, enemy = false, alive = false, playing = false;
		};

		std::mutex lock; // guards everything below
		std::unordered_map<uint64_t, Player> known;
		Slot slots[65];
		bool loaded = false, dirty = false;
		bool keepFile = false; // there is a file we couldn't read or set aside: never written over
		float saveAt = 0.f, nextRefresh = 0.f; // realtime

		void Print(const std::string& text) {
			Interfaces::m_pCvar->ConsoleColorPrintf(Color(77, 145, 255), "[Vintage] ");
			Interfaces::m_pCvar->ConsoleColorPrintf(Color(230, 230, 230), "%s\n", text.c_str());
		}

		std::wstring Folder() {
			wchar_t path[MAX_PATH];
			const std::wstring exe(path, GetModuleFileNameW(nullptr, path, MAX_PATH));
			return exe.substr(0, exe.find_last_of(L"\\/") + 1) + L"vintage";
		}

		std::wstring File() { return Folder() + L"\\players.json"; }

		void Changed(uint64_t id, float delay = SAVE_DELAY_SECONDS) {
			if (id & SESSION_ONLY)
				return;
			known[id].json.clear();
			// a later change never puts the save off: hits in a row kept doing that
			const float at = Interfaces::m_pGlobalVars->realtime + delay;
			saveAt = dirty ? (std::min)(saveAt, at) : at;
			dirty = true;
		}

		uint64_t IdOf(const player_info_t& info, const std::string& name) {
			// bots have no Steam ID, and nor does anyone on a server running without Steam
			if (!info.fakeplayer && info.steamID64 > 0)
				return uint64_t(info.steamID64);
			uint64_t hash = 14695981039346656037ull; // FNV-1a
			for (const char c : name)
				hash = (hash ^ uint8_t(c)) * 1099511628211ull;
			return hash | SESSION_ONLY;
		}

		void Clamp(Settings& settings) {
			settings.minDamage = std::clamp(settings.minDamage, 0, MAX_DAMAGE);
			settings.hitchance = std::clamp(settings.hitchance, 0, 100);
			settings.hitboxes &= ALL_HITBOXES;
		}

		// anything switched on. Not the numbers of overrides that are off: the menu fills those in
		bool IsSetUp(const Settings& s) {
			return s.friendly || s.forceSafe || s.priority || s.ownDamage || s.ownHitchance || s.ownHitboxes || s.matchPattern || s.matchBacktrack;
		}

		bool HasPattern(const Pattern& pattern) {
			for (const StancePattern& stance : pattern.stance)
				if (stance.sampleCount || stance.misses || std::any_of(std::begin(stance.hits), std::end(stance.hits), [](int n) { return n != 0; }))
					return true;
			return std::any_of(std::begin(pattern.backtrack.range), std::end(pattern.backtrack.range), [](const BacktrackShots& range) { return range.shots != 0; });
		}

		// text is checked before it is written, and every value's type before it is read: json throws on either
		bool IsUtf8(const std::string& text) {
			return text.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0) > 0;
		}

		nlohmann::json ToJson(const Player& player) {
			const Settings& s = player.settings;
			nlohmann::json out = {
				{ "name", IsUtf8(player.name) ? player.name : "" }, { "seen", player.lastSeen },
				{ "friendly", s.friendly }, { "forceSafe", s.forceSafe }, { "priority", s.priority },
				{ "ownDamage", s.ownDamage }, { "minDamage", s.minDamage },
				{ "ownHitchance", s.ownHitchance }, { "hitchance", s.hitchance },
				{ "ownHitboxes", s.ownHitboxes }, { "hitboxes", s.hitboxes },
				{ "matchPattern", s.matchPattern }, { "matchBacktrack", s.matchBacktrack },
			};
			// each range: its shots, then their results as bits
			nlohmann::json& backtrack = out["backtrack"] = nlohmann::json::array();
			for (const BacktrackShots& range : player.pattern.backtrack.range)
				backtrack.push_back(nlohmann::json::array({ range.shots, range.results }));
			nlohmann::json& stances = out["pattern"] = nlohmann::json::object();
			for (int i = 0; i < STANCE_COUNT; ++i) {
				const StancePattern& stance = player.pattern.stance[i];
				// each sample: 1 a head hit or 0 a miss, then its offset from each reference in degrees (null: unknown)
				nlohmann::json samples = nlohmann::json::array();
				for (int k = 0; k < stance.sampleCount; ++k) {
					const Sample& sample = stance.samples[k];
					nlohmann::json entry = nlohmann::json::array({ int(sample.hit) });
					for (int r = 0; r < REFERENCE_COUNT; ++r)
						entry.push_back(sample.known[r] ? nlohmann::json(int(std::lround(sample.offset[r]))) : nlohmann::json());
					samples.push_back(entry);
				}
				stances[StanceName(Stance(i))] = { { "hits", stance.hits }, { "misses", stance.misses }, { "samples", samples } };
			}
			return out;
		}

		// null when there is none, or `object` isn't one
		const nlohmann::json& Field(const nlohmann::json& object, const char* key) {
			static const nlohmann::json none;
			if (!object.is_object())
				return none;
			const auto found = object.find(key);
			return found == object.end() ? none : *found;
		}

		bool ReadBool(const nlohmann::json& value) { return value.is_boolean() && value.get<bool>(); }

		// a number brought into range, 0 for anything else
		int ReadInt(const nlohmann::json& value, int low, int high) {
			return value.is_number() ? int(std::clamp(value.get<double>(), double(low), double(high))) : 0;
		}

		Player FromJson(const nlohmann::json& in) {
			Player player;
			const nlohmann::json& name = Field(in, "name");
			const nlohmann::json& seen = Field(in, "seen");
			player.name = name.is_string() ? name.get<std::string>() : "";
			player.lastSeen = seen.is_number_integer() ? seen.get<long long>() : 0;
			Settings& s = player.settings;
			s.friendly = ReadBool(Field(in, "friendly"));
			s.forceSafe = ReadBool(Field(in, "forceSafe"));
			s.priority = ReadBool(Field(in, "priority"));
			s.ownDamage = ReadBool(Field(in, "ownDamage"));
			s.minDamage = ReadInt(Field(in, "minDamage"), 0, MAX_DAMAGE);
			s.ownHitchance = ReadBool(Field(in, "ownHitchance"));
			s.hitchance = ReadInt(Field(in, "hitchance"), 0, 100);
			s.ownHitboxes = ReadBool(Field(in, "ownHitboxes"));
			s.hitboxes = ReadInt(Field(in, "hitboxes"), 0, ALL_HITBOXES);
			s.matchPattern = ReadBool(Field(in, "matchPattern"));
			s.matchBacktrack = ReadBool(Field(in, "matchBacktrack"));
			const nlohmann::json& backtrack = Field(in, "backtrack");
			for (size_t k = 0; backtrack.is_array() && k < backtrack.size() && k < size_t(BACKTRACK_RANGES); ++k) {
				if (!backtrack[k].is_array() || backtrack[k].size() != 2)
					continue;
				BacktrackShots& range = player.pattern.backtrack.range[k];
				range.shots = ReadInt(backtrack[k][0], 0, BacktrackShots::MAX_SHOTS);
				range.results = uint32_t(ReadInt(backtrack[k][1], 0, (1 << BacktrackShots::MAX_SHOTS) - 1)) & ((1u << range.shots) - 1); // never more hits than shots
			}
			for (int i = 0; i < STANCE_COUNT; ++i) {
				const nlohmann::json& saved = Field(Field(in, "pattern"), StanceName(Stance(i)));
				StancePattern& stance = player.pattern.stance[i];
				stance.misses = ReadInt(Field(saved, "misses"), 0, MAX_COUNT);
				const nlohmann::json& hits = Field(saved, "hits");
				for (size_t k = 0; hits.is_array() && k < hits.size() && k < std::size(stance.hits); ++k)
					stance.hits[k] = ReadInt(hits[k], 0, MAX_COUNT);
				const nlohmann::json& samples = Field(saved, "samples");
				for (size_t k = 0; samples.is_array() && k < samples.size(); ++k) {
					const nlohmann::json& entry = samples[k];
					if (!entry.is_array() || entry.size() != 1 + REFERENCE_COUNT)
						continue;
					Sample sample;
					sample.hit = ReadInt(entry[0], 0, 1) != 0;
					for (int r = 0; r < REFERENCE_COUNT; ++r) {
						sample.known[r] = entry[1 + r].is_number();
						sample.offset[r] = float(ReadInt(entry[1 + r], -180, 180));
					}
					AddSample(stance, sample);
				}
			}
			return player;
		}

		void Load() {
			const std::wstring file = File();
			if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES)
				return;
			std::ifstream in(file);
			if (!in) {
				keepFile = true;
				return Print("couldn't open vintage\\players.json: the player list isn't saved this session");
			}
			std::stringstream text;
			text << in.rdbuf();
			in.close();
			const nlohmann::json all = nade::ParseJson(text.str());
			if (!all.is_object()) {
				keepFile = !MoveFileExW(file.c_str(), (file + L".broken").c_str(), MOVEFILE_REPLACE_EXISTING);
				Print(keepFile ? "couldn't read vintage\\players.json: the player list isn't saved this session"
					: "couldn't read vintage\\players.json; kept it as players.json.broken");
				// a power cut can leave the last save full of zeros: go back to the one before it
				if (!keepFile && MoveFileExW((file + L".bak").c_str(), file.c_str(), 0)) {
					Print("went back to the player list's save before that one");
					Load();
				}
				return;
			}
			for (auto it = all.begin(); it != all.end(); ++it) {
				const std::string& key = it.key();
				if (key.empty() || key.size() > 19 || key.find_first_not_of("0123456789") != std::string::npos)
					continue;
				const uint64_t id = std::strtoull(key.c_str(), nullptr, 10);
				if (!id || id & SESSION_ONLY)
					continue;
				if (it.value().is_object()) {
					Player& player = known[id] = FromJson(it.value());
					player.json = ToJson(player).dump(); // now, not on the first save in the middle of a fight
				}
			}
		}

		// what players.json should hold now
		std::string FileText() {
			// everyone, for good: a pattern goes only when it is cleared in the menu
			std::string text = "{";
			for (auto& [id, player] : known) {
				if (id & SESSION_ONLY || !(IsSetUp(player.settings) || HasPattern(player.pattern)))
					continue;
				if (player.json.empty())
					player.json = ToJson(player).dump();
				text += (text.size() > 1 ? ",\"" : "\"") + std::to_string(id) + "\":" + player.json;
			}
			return text + "}";
		}

		// game thread. Written with the lock let go, so the menu never waits for the disk
		void Save() {
			std::string text;
			{
				std::lock_guard<std::mutex> guard(lock);
				if (!dirty)
					return;
				dirty = false;
				if (keepFile)
					return;
				text = FileText();
			}
			CreateDirectoryW(Folder().c_str(), nullptr);
			// a temp file swapped in, so a crash mid-write can't leave half a file; the save before it stays as .bak
			const std::wstring file = File(), temp = file + L".tmp";
			std::ofstream out(temp);
			out << text;
			out.close(); // a full disk only shows when the data is flushed
			if (out.fail() || (!ReplaceFileW(file.c_str(), temp.c_str(), (file + L".bak").c_str(), 0, nullptr, nullptr)
				&& !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))) { // (the first save: nothing to replace)
				Print("couldn't write vintage\\players.json: the player list's last changes aren't saved yet, trying again soon");
				std::lock_guard<std::mutex> guard(lock);
				dirty = true;
				saveAt = Interfaces::m_pGlobalVars->realtime + PATTERN_SAVE_SECONDS;
			}
		}

		void Refresh() {
			const int localIndex = Interfaces::m_pEngine->GetLocalPlayer();
			C_CSPlayer* const local = C_CSPlayer::GetLocalPlayer();
			for (int i = 1; i <= 64; ++i) {
				slots[i] = {};
				player_info_t info{};
				if (i > Interfaces::m_pGlobalVars->maxClients || i == localIndex || !Interfaces::m_pEngine->GetPlayerInfo(i, &info) || info.ishltv)
					continue;
				const std::string name(info.szName, strnlen(info.szName, sizeof(info.szName)));
				Slot& slot = slots[i];
				slot.id = IdOf(info, name);
				slot.bot = info.fakeplayer;
				if (C_CSPlayer* const player = C_CSPlayer::GetPlayerByIndex(i)) {
					const int team = player->m_iTeamNum();
					slot.playing = team > 1; // 2 and 3 play, 1 spectates
					slot.enemy = slot.playing && local && team != local->m_iTeamNum();
					slot.alive = !player->IsDead();
				}
				Player& player = known[slot.id];
				player.name = name;
				player.lastSeen = std::time(nullptr);
				player.json.clear();
			}
		}

		// the player in this slot, or null
		Player* At(int entityIndex) {
			if (entityIndex < 1 || entityIndex > 64 || !slots[entityIndex].id)
				return nullptr;
			const auto found = known.find(slots[entityIndex].id);
			return found == known.end() ? nullptr : &found->second;
		}
	}

	std::vector<Row> List() {
		std::lock_guard<std::mutex> guard(lock);
		std::vector<Row> rows;
		for (int i = 1; i <= 64; ++i) {
			const Player* const player = At(i);
			if (!player)
				continue;
			Row row;
			row.id = slots[i].id;
			row.name = player->name;
			row.bot = slots[i].bot;
			row.enemy = slots[i].enemy;
			row.alive = slots[i].alive;
			row.playing = slots[i].playing;
			row.settings = player->settings;
			for (const StancePattern& stance : player->pattern.stance) {
				row.headHits += stance.hits[1];
				for (const int hits : stance.hits)
					row.hits += hits;
				row.misses += stance.misses;
			}
			rows.push_back(row);
		}
		std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
			return a.enemy != b.enemy ? a.enemy : a.name != b.name ? a.name < b.name : a.id < b.id;
		});
		return rows;
	}

	bool GetSettings(uint64_t id, Settings& out) {
		std::lock_guard<std::mutex> guard(lock);
		const auto found = known.find(id);
		if (found == known.end())
			return false;
		out = found->second.settings;
		return true;
	}

	void SetSettings(uint64_t id, const Settings& settings) {
		std::lock_guard<std::mutex> guard(lock);
		const auto found = known.find(id);
		if (found == known.end())
			return;
		Settings wanted = settings;
		Clamp(wanted);
		if (wanted == found->second.settings)
			return;
		found->second.settings = wanted;
		Changed(id);
	}

	bool GetPattern(uint64_t id, Pattern& out) {
		std::lock_guard<std::mutex> guard(lock);
		const auto found = known.find(id);
		if (found == known.end())
			return false;
		out = found->second.pattern;
		return true;
	}

	void ClearPattern(uint64_t id) {
		std::lock_guard<std::mutex> guard(lock);
		const auto found = known.find(id);
		if (found == known.end())
			return;
		found->second.pattern = {};
		Changed(id);
	}

	void Update() {
		const float now = Interfaces::m_pGlobalVars->realtime;
		bool save = false;
		{
			std::lock_guard<std::mutex> guard(lock);
			if (!loaded) {
				loaded = true;
				Load();
			}
			if (!Interfaces::m_pEngine->IsInGame()) {
				std::fill(std::begin(slots), std::end(slots), Slot());
				if (nextRefresh != 0.f)
					saveAt = 0.f; // just left: save now
				nextRefresh = 0.f; // the next map's players at once
			}
			else if (now >= nextRefresh) {
				nextRefresh = now + REFRESH_SECONDS;
				Refresh();
			}
			save = dirty && now >= saveAt;
		}
		if (save)
			Save();
	}

	Settings For(int entityIndex) {
		std::lock_guard<std::mutex> guard(lock);
		const Player* const player = At(entityIndex);
		return player ? player->settings : Settings();
	}

	void Learn(int entityIndex, Stance stance, const Angles& angles, int hitgroup, bool proves) {
		std::lock_guard<std::mutex> guard(lock);
		Player* const player = At(entityIndex);
		if (!player)
			return;
		AddShot(player->pattern.stance[int(stance)], angles, hitgroup, proves);
		Changed(slots[entityIndex].id, PATTERN_SAVE_SECONDS);
	}

	void LearnBacktrack(int entityIndex, int ticks, bool hit) {
		std::lock_guard<std::mutex> guard(lock);
		Player* const player = At(entityIndex);
		if (!player)
			return;
		AddBacktrackShot(player->pattern.backtrack, ticks, hit);
		Changed(slots[entityIndex].id, PATTERN_SAVE_SECONDS);
	}

	int BacktrackFor(int entityIndex, const bool (&has)[BACKTRACK_RANGES]) {
		std::lock_guard<std::mutex> guard(lock);
		const Player* const player = At(entityIndex);
		return player && player->settings.matchBacktrack ? BacktrackToUse(player->pattern.backtrack, has) : -1;
	}

	Match PatternMatch(int entityIndex, Stance stance) {
		std::lock_guard<std::mutex> guard(lock);
		const Player* const player = At(entityIndex);
		return player && player->settings.matchPattern ? FindMatch(player->pattern.stance[int(stance)]) : Match();
	}

	bool PatternYaw(int entityIndex, Stance stance, const References& now, float& yaw) {
		return MatchYaw(PatternMatch(entityIndex, stance), now, yaw);
	}

	void Flush() { Save(); }
}
