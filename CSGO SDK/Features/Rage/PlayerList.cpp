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
		constexpr size_t MAX_SAVED = 500;
		constexpr float REFRESH_SECONDS = 0.5f, SAVE_DELAY_SECONDS = 3.f;
		constexpr int MAX_DAMAGE = 130;    // the weapon slider's range: 100+ = HP + the rest
		constexpr int MAX_COUNT = 1000000; // a loaded hit or miss count
		constexpr int ALL_HITBOXES = HitHead | HitChest | HitStomach | HitPelvis | HitArms | HitLegs | HitFeet;

		struct Player {
			std::string name;
			Settings settings;
			Pattern pattern;
			long long lastSeen = 0; // unix time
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
		float changedAt = 0.f, nextRefresh = 0.f; // realtime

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

		void Changed(uint64_t id) {
			if (id & SESSION_ONLY)
				return;
			if (!dirty) // from the first unsaved change: hits in a row kept putting the save off
				changedAt = Interfaces::m_pGlobalVars->realtime;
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

		bool HasPattern(const Pattern& pattern) {
			for (const StancePattern& stance : pattern.stance)
				if (stance.sampleCount || stance.misses || std::any_of(std::begin(stance.hits), std::end(stance.hits), [](int n) { return n != 0; }))
					return true;
			return false;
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
				{ "matchPattern", s.matchPattern },
			};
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
				return Print(keepFile ? "couldn't read vintage\\players.json: the player list isn't saved this session"
					: "couldn't read vintage\\players.json; kept it as players.json.broken");
			}
			for (auto it = all.begin(); it != all.end(); ++it) {
				const std::string& key = it.key();
				if (key.empty() || key.size() > 19 || key.find_first_not_of("0123456789") != std::string::npos)
					continue;
				const uint64_t id = std::strtoull(key.c_str(), nullptr, 10);
				if (!id || id & SESSION_ONLY)
					continue;
				if (it.value().is_object())
					known[id] = FromJson(it.value());
			}
		}

		// what players.json should hold now
		std::string FileText() {
			std::vector<std::pair<uint64_t, const Player*>> saved;
			for (const auto& [id, player] : known)
				if (!(id & SESSION_ONLY) && (player.settings != Settings() || HasPattern(player.pattern)))
					saved.emplace_back(id, &player);
			// players set up by hand first: strangers with only a learned pattern must not push them out of the file
			std::sort(saved.begin(), saved.end(), [](const auto& a, const auto& b) {
				const bool aSet = a.second->settings != Settings(), bSet = b.second->settings != Settings();
				return aSet != bSet ? aSet : a.second->lastSeen > b.second->lastSeen;
			});
			if (saved.size() > MAX_SAVED)
				saved.resize(MAX_SAVED);
			nlohmann::json all = nlohmann::json::object();
			for (const auto& [id, player] : saved)
				all[std::to_string(id)] = ToJson(*player);
			return all.dump();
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
			// a temp file swapped in, so a crash mid-write can't leave half a file
			const std::wstring file = File(), temp = file + L".tmp";
			std::ofstream out(temp);
			out << text;
			out.close(); // a full disk only shows when the data is flushed
			if (out.fail() || !MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
				Print("couldn't write vintage\\players.json: the player list's last changes aren't saved");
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
				nextRefresh = 0.f; // the next map's players at once
			}
			else if (now >= nextRefresh) {
				nextRefresh = now + REFRESH_SECONDS;
				Refresh();
			}
			save = dirty && (!Interfaces::m_pEngine->IsInGame() || now - changedAt >= SAVE_DELAY_SECONDS);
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
		Changed(slots[entityIndex].id);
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
