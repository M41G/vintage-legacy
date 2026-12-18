#pragma once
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

	struct Lineup {
		std::string name;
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
		nlohmann::json j = {
			{ "name", l.name }, { "kind", KindName(l.kind) },
			{ "pos", { l.pos[0], l.pos[1], l.pos[2] } }, { "pitch", l.pitch }, { "yaw", l.yaw },
			{ "strength", l.strength }, { "runTicks", l.runTicks }, { "runDir", l.runDir },
			{ "jump", l.jump }, { "jumpTicks", l.jumpTicks }, { "duck", l.duck },
		};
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
		l.name = j.value("name", std::string());
		l.kind = KindFromName(j.value("kind", std::string()));
		if (l.kind == Kind::None)
			return std::nullopt;
		for (int i = 0; i < 3; ++i)
			l.pos[i] = j["pos"][i].get<float>();
		l.pitch = j.value("pitch", 0.f);
		l.yaw = j.value("yaw", 0.f);
		l.strength = j.value("strength", 1.f);
		l.runTicks = j.value("runTicks", 0);
		l.runDir = j.value("runDir", 0) & 3;
		l.jump = j.value("jump", false);
		l.jumpTicks = j.value("jumpTicks", 0);
		l.duck = j.value("duck", false);
		const auto point = [&](const char* key, bool& has, float (&out)[3]) {
			if (j.find(key) == j.end() || !j[key].is_array() || j[key].size() != 3)
				return;
			has = true;
			for (int i = 0; i < 3; ++i)
				out[i] = j[key][i].get<float>();
		};
		point("landing", l.hasLanding, l.landing);
		point("jumpPos", l.hasJumpPos, l.jumpPos);
		point("releasePos", l.hasReleasePos, l.releasePos);
		return l;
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
		const auto j = nlohmann::json::parse(line, nullptr, false);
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

		l.name = j[4].get<std::string>();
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
