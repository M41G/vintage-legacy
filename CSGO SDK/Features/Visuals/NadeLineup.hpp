#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include "../../Libraries/json.h"

// Grenade lineups: what one holds, its JSON form (one file per map), v1pix's nade helper's
// community file converted to it, and the short text that describes a throw.
namespace nade {
	enum class Kind { None, HE, Smoke, Fire, Flash, Decoy }; // Fire: molotov and incendiary fly alike
	enum RunDir { RunForward, RunBack, RunLeft, RunRight };

	// The next shorter name to look for a renamed map's lineups under, "" when there is none: a number off the last
	// part ("de_dust2_old2" -> "de_dust2_old"), else the last part off ("de_cbble_xmas26y" -> "de_cbble"). Never
	// below two parts, so de_dust2 doesn't become de_dust (another map)
	inline std::string ShorterMapName(std::string name) {
		const size_t last = name.rfind('_');
		if (last == std::string::npos || name.find('_') == last)
			return "";
		const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
		if (digit(name.back()) && last + 1 < name.size() && !digit(name[last + 1]))
			while (digit(name.back()))
				name.pop_back();
		else
			name.erase(last);
		return name;
	}

	// the engine's level name without its folders: a workshop map's is "workshop/<id>/de_x"
	inline std::string FileMapName(const std::string& level) {
		return level.substr(level.find_last_of("/\\") + 1);
	}

	// the longest run and jump-to-release a lineup holds: the editor's ranges
	constexpr int MAX_RUN_TICKS = 64, MAX_JUMP_TICKS = 32;

	// run ticks of a recorded throw: from the first tick moving (-1 never) to the release, coasting included, as the
	// replay runs right up to its release. A run started on the release tick still counts as one
	inline int RecordedRunTicks(int firstMoveTick, int releaseTick) {
		return firstMoveTick < 0 ? 0 : std::max(releaseTick - firstMoveTick, 1);
	}

	// brackets nested deeper than any lineup file's: json's destructor recurses once per level, so a pasted wall of
	// '[' would overflow the stack
	inline bool NestedTooDeep(const std::string& text) {
		constexpr int MAX_DEPTH = 16;
		int depth = 0;
		bool quoted = false;
		for (size_t i = 0; i < text.size(); ++i) {
			const char c = text[i];
			if (quoted && c == '\\')
				++i; // the escaped character ends nothing
			else if (c == '"')
				quoted = !quoted;
			else if (!quoted && (c == '[' || c == '{') && ++depth > MAX_DEPTH)
				return true;
			else if (!quoted && (c == ']' || c == '}'))
				--depth;
		}
		return false;
	}

	// text from a file or the clipboard; a discarded value when it isn't JSON or is nested too deep
	inline nlohmann::json ParseJson(const std::string& text) {
		if (NestedTooDeep(text))
			return nlohmann::json(nlohmann::json::value_t::discarded);
		return nlohmann::json::parse(text, nullptr, false);
	}

	struct Lineup {
		std::string from, to; // where it's thrown from (a place) and what it does ("Xbox smoke"); either may be empty
		std::string description;
		Kind kind = Kind::None;
		float pos[3] = {};     // where to stand (feet)
		float pitch = 0.f, yaw = 0.f;
		float strength = 1.f;  // 1 left click, 0.5 both, 0 right click
		int runTicks = 0;      // ticks running in runDir (relative to the aim) before the release
		int runDir = RunForward;
		bool jump = false;
		int jumpTicks = 0;     // ticks from the jump to the release; 0 = jump on the release tick
		bool duck = false;
		bool hasLanding = false;
		float landing[3] = {};
		// recorded throws only: where the jump left the ground and where we were at the release
		bool hasJumpPos = false, hasReleasePos = false;
		float jumpPos[3] = {}, releasePos[3] = {};
	};

	inline const char* KindName(Kind kind) {
		switch (kind) {
		case Kind::HE: return "HE";
		case Kind::Smoke: return "Smoke";
		case Kind::Fire: return "Molotov";
		case Kind::Flash: return "Flash";
		case Kind::Decoy: return "Decoy";
		default: return "";
		}
	}

	inline Kind KindFromName(const std::string& name) {
		for (Kind kind : { Kind::HE, Kind::Smoke, Kind::Fire, Kind::Flash, Kind::Decoy })
			if (name == KindName(kind))
				return kind;
		return Kind::None;
	}

	// "From → To", or whichever of the two is set
	inline std::string Title(const Lineup& l) {
		if (l.from.empty() || l.to.empty())
			return l.from.empty() ? l.to : l.from;
		return l.from + " \xE2\x86\x92 " + l.to;
	}

	// "Jumpthrow", "Run 15 + jump", "Strafe left 10, half throw, crouch", ...
	inline std::string Describe(const Lineup& l) {
		static const char* dirs[] = { "Run", "Run back", "Strafe left", "Strafe right" };
		std::string text;
		if (l.runTicks > 0)
			text = std::string(dirs[l.runDir & 3]) + " " + std::to_string(l.runTicks);
		if (l.jump) {
			const std::string jump = l.jumpTicks > 0 ? "jump, throw " + std::to_string(l.jumpTicks) + " ticks later" : "jumpthrow";
			text += text.empty() ? std::string(1, char(std::toupper(jump[0]))) + jump.substr(1) : " + " + jump;
		}
		if (text.empty())
			text = "Throw";
		if (l.strength < 0.25f)
			text += ", right click";
		else if (l.strength < 0.75f)
			text += ", half throw";
		if (l.duck)
			text += ", crouch";
		return text;
	}

	// the dominant direction of movement input (forwardmove, sidemove; sidemove > 0 is right)
	inline int RunDirFromInput(float forward, float side) {
		if (std::fabs(forward) >= std::fabs(side))
			return forward >= 0.f ? RunForward : RunBack;
		return side >= 0.f ? RunRight : RunLeft;
	}

	// the game's place names are joined words ("BombsiteA", "CTSpawn"): "Bombsite A", "CT Spawn"
	inline std::string SpacePlaceName(const std::string& place) {
		std::string out;
		for (size_t i = 0; i < place.size(); ++i) {
			const char c = place[i];
			if (i > 0 && std::isupper(static_cast<unsigned char>(c)) && std::islower(static_cast<unsigned char>(place[i - 1])))
				out += ' ';
			else if (i > 0 && std::isupper(static_cast<unsigned char>(c)) && i + 1 < place.size()
				&& std::islower(static_cast<unsigned char>(place[i + 1])) && std::isupper(static_cast<unsigned char>(place[i - 1])))
				out += ' ';
			out += c;
		}
		return out;
	}

	inline nlohmann::json ToJson(const Lineup& l) {
		// "name" only for older builds, which read nothing else: without it one of them saving the file drops the names
		nlohmann::json j = {
			{ "name", Title(l) }, { "from", l.from }, { "to", l.to }, { "kind", KindName(l.kind) },
			{ "pos", { l.pos[0], l.pos[1], l.pos[2] } }, { "pitch", l.pitch }, { "yaw", l.yaw },
			{ "strength", l.strength }, { "runTicks", l.runTicks }, { "runDir", l.runDir },
			{ "jump", l.jump }, { "jumpTicks", l.jumpTicks }, { "duck", l.duck },
		};
		if (!l.description.empty())
			j["description"] = l.description;
		if (l.hasLanding)
			j["landing"] = { l.landing[0], l.landing[1], l.landing[2] };
		if (l.hasJumpPos)
			j["jumpPos"] = { l.jumpPos[0], l.jumpPos[1], l.jumpPos[2] };
		if (l.hasReleasePos)
			j["releasePos"] = { l.releasePos[0], l.releasePos[1], l.releasePos[2] };
		return j;
	}

	inline std::optional<Lineup> FromJson(const nlohmann::json& j) {
		if (!j.is_object() || j.find("pos") == j.end() || !j["pos"].is_array() || j["pos"].size() != 3)
			return std::nullopt;
		Lineup l;
		// files from before from/to: the one name becomes To
		if (j.find("from") == j.end() && j.find("to") == j.end())
			l.to = j.value("name", std::string());
		else {
			l.from = j.value("from", std::string());
			l.to = j.value("to", std::string());
		}
		l.description = j.value("description", std::string());
		l.kind = KindFromName(j.value("kind", std::string()));
		if (l.kind == Kind::None)
			return std::nullopt;
		bool finite = true;
		const auto number = [&](float value) { finite &= std::isfinite(value); return value; };
		for (int i = 0; i < 3; ++i)
			l.pos[i] = number(j["pos"][i].get<float>());
		l.pitch = std::clamp(number(j.value("pitch", 0.f)), -89.f, 89.f);
		l.yaw = number(j.value("yaw", 0.f));
		l.strength = std::clamp(number(j.value("strength", 1.f)), 0.f, 1.f);
		l.runTicks = std::clamp(j.value("runTicks", 0), 0, MAX_RUN_TICKS);
		l.runDir = j.value("runDir", 0) & 3;
		l.jump = j.value("jump", false);
		l.jumpTicks = std::clamp(j.value("jumpTicks", 0), 0, MAX_JUMP_TICKS);
		l.duck = j.value("duck", false);
		const auto point = [&](const char* key, bool& has, float (&out)[3]) {
			if (j.find(key) == j.end() || !j[key].is_array() || j[key].size() != 3)
				return;
			has = true;
			for (int i = 0; i < 3; ++i)
				out[i] = number(j[key][i].get<float>());
		};
		point("landing", l.hasLanding, l.landing);
		point("jumpPos", l.hasJumpPos, l.jumpPos);
		point("releasePos", l.hasReleasePos, l.releasePos);
		if (!finite || std::fabs(l.yaw) > 360.f)
			return std::nullopt; // NaN or garbage: a spot nobody can stand on, and NaN would spread into the aim
		return l;
	}

	// One location in sapphyrus's gamesense helper format: { name: [from, to] or "to", description, weapon: "weapon_smokegrenade",
	// position: [x, y, z] (feet), viewangles: [pitch, yaw], duck, grenade: { jump, run (ticks), run_yaw (0 forward, 90 left),
	// strength (1 left, 0.5 both, 0 right) } }. Put through FromJson for the same checks; `ignored` gets the keys we
	// have no setting for
	inline std::optional<Lineup> FromHelperJson(const nlohmann::json& j, std::string& ignored) {
		if (!j.is_object() || j.find("position") == j.end() || j.find("viewangles") == j.end() || !j["viewangles"].is_array()
			|| j["viewangles"].size() < 2)
			return std::nullopt;
		const std::string weapon = j.value("weapon", std::string());
		const Kind kind = weapon == "weapon_hegrenade" ? Kind::HE : weapon == "weapon_smokegrenade" ? Kind::Smoke
			: weapon == "weapon_molotov" || weapon == "weapon_incgrenade" ? Kind::Fire : weapon == "weapon_flashbang" ? Kind::Flash
			: weapon == "weapon_decoy" ? Kind::Decoy : Kind::None;
		if (kind == Kind::None)
			return std::nullopt;
		nlohmann::json ours = {
			{ "kind", KindName(kind) }, { "pos", j["position"] }, { "pitch", j["viewangles"][0] }, { "yaw", j["viewangles"][1] },
			{ "duck", j.value("duck", false) }, { "description", j.value("description", std::string()) },
		};
		const auto name = j.find("name");
		if (name != j.end() && name->is_array() && name->size() == 2) {
			ours["from"] = (*name)[0].get<std::string>();
			ours["to"] = (*name)[1].get<std::string>();
		}
		else if (name != j.end() && name->is_string())
			ours["to"] = name->get<std::string>();
		const auto note = [&](const std::string& key) { ignored += (ignored.empty() ? "" : ", ") + key; };
		for (auto it = j.begin(); it != j.end(); ++it)
			if (it.key() != "name" && it.key() != "description" && it.key() != "weapon" && it.key() != "position"
				&& it.key() != "viewangles" && it.key() != "duck" && it.key() != "grenade")
				note(it.key());
		const auto grenade = j.find("grenade");
		if (grenade != j.end() && grenade->is_object()) {
			const nlohmann::json& g = *grenade;
			ours["jump"] = g.value("jump", false);
			ours["runTicks"] = g.value("run", 0);
			// the run's direction against the aim, to the nearest of forward, left, back and right
			const int quarter = int(std::lround(std::remainder(g.value("run_yaw", 0.f), 360.f) / 90.f)) & 3;
			ours["runDir"] = quarter == 0 ? RunForward : quarter == 1 ? RunLeft : quarter == 2 ? RunBack : RunRight;
			ours["strength"] = g.value("strength", 1.f);
			for (auto it = g.begin(); it != g.end(); ++it)
				if (it.key() != "jump" && it.key() != "run" && it.key() != "run_yaw" && it.key() != "strength")
					note("grenade." + it.key());
		}
		return FromJson(ours);
	}

	// One line of v1pix's nade helper file, v3_helper.data:
	//   ["map", [x, y, z], [pitch, yaw, roll], "type", "name", "move", runTicks, "fakelag_off" or '', jumpTicks or '', [landing]],
	// Its moves: Throw, Runthrow, Jumpthrow, RunJumpthrow(+Back), Half throw, Jump+Half throw, Runleft/right (jump).
	inline std::optional<std::pair<std::string, Lineup>> ParseHelperLine(std::string line) {
		const size_t open = line.find('['), close = line.rfind(']');
		if (open == std::string::npos || close == std::string::npos || close < open || line.find("//") < open)
			return std::nullopt;
		line = line.substr(open, close - open + 1);
		for (char& c : line)
			if (c == '\'')
				c = '"';
		const auto j = ParseJson(line);
		if (j.is_discarded() || !j.is_array() || j.size() < 7 || !j[0].is_string() || !j[1].is_array() || !j[2].is_array()
			|| j[1].size() != 3 || j[2].size() < 2 || !j[3].is_string() || !j[4].is_string() || !j[5].is_string())
			return std::nullopt;

		const std::string type = j[3].get<std::string>();
		Lineup l;
		l.kind = type == "hegrenade" ? Kind::HE : type == "smokegrenade" || type == "smoke grenade" || type == "smoke" ? Kind::Smoke
			: type == "molotov" || type == "incgrenade" ? Kind::Fire : type == "flashbang" ? Kind::Flash
			: type == "decoy" ? Kind::Decoy : Kind::None;
		const std::string move = j[5].get<std::string>();
		if (l.kind == Kind::None || move == "wallbang")
			return std::nullopt;

		l.to = j[4].get<std::string>();
		// that file stores where to stand at standing eye level (feet + 64); its landing points are on the ground
		constexpr float EYE = 64.f;
		for (int i = 0; i < 3; ++i)
			l.pos[i] = j[1][i].get<float>();
		l.pos[2] -= EYE;
		l.pitch = j[2][0].get<float>();
		l.yaw = j[2][1].get<float>();
		const int run = j[6].is_number() ? j[6].get<int>() : 0;
		const int jumpDelay = j.size() > 8 && j[8].is_number() ? j[8].get<int>() : 0;

		const bool runs = move.rfind("Run", 0) == 0;
		l.runTicks = runs ? run : 0;
		l.runDir = move.rfind("Runleft", 0) == 0 ? RunLeft : move.rfind("Runright", 0) == 0 ? RunRight : RunForward;
		l.jump = move.find("Jump") != std::string::npos || move.find("jump") != std::string::npos;
		l.jumpTicks = move == "Jumpthrow" ? jumpDelay : 0;
		l.strength = move.find("Half") != std::string::npos ? 0.5f : 1.f;

		// -999999 marks "no landing point" in that file
		if (j.size() > 9 && j[9].is_array() && j[9].size() == 3 && j[9][0].get<float>() > -99999.f) {
			l.hasLanding = true;
			for (int i = 0; i < 3; ++i)
				l.landing[i] = j[9][i].get<float>();
		}
		return std::make_pair(j[0].get<std::string>(), l);
	}
}
