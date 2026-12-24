#include "game.hpp"
#include "Vintage/host.hpp"
#include "Vintage/vpk.hpp"
#include "Vintage/studio_model.hpp"
#include "Vintage/menu/hud.h"
#include "source.hpp"
#include "SDK/CVariables.hpp"
#include "Features/Miscellaneous/KitParser.hpp"
#include "Features/Rage/PlayerList.hpp"
#include "Features/Visuals/NadeHelper.hpp"
#include "Features/Visuals/NadeLineup.hpp"
#include <algorithm>
#include <cstring>
#include <map>
#include <sstream>

/* ---- the cheat's globals ---- */

std::vector<KeyBind_t*> g_keybinds;
CVariables g_Vars;
std::vector<item_skins> weapon_skins;

// ToRegularColor / SetColor(Color) belong to the game's colour class, which nothing here uses
FloatColor FloatColor::Black(0.0f, 0.0f, 0.0f, 1.0f);
FloatColor FloatColor::White(1.0f, 1.0f, 1.0f, 1.0f);
FloatColor FloatColor::Gray(0.75f, 0.75f, 0.75f, 1.0f);

const wchar_t* Interfaces::Localize::Find(const char* token) const
{
	static std::map<std::string, std::wstring> names; // our collections' tokens are their names
	auto& name = names[token];
	name.assign(token, token + std::strlen(token));
	return name.c_str();
}

/* ---- models: our own .vwm in place of the studio files (web/assets/README.md) ---- */

namespace weaponview
{
	bool parse_studio_model(std::span<const unsigned char> bytes, std::span<const unsigned char>, std::span<const unsigned char>, StudioMesh& mesh)
	{
		mesh = {};
		size_t at = 0;
		const auto take = [&](void* out, size_t size) {
			if (size > bytes.size() - at)
				return false;
			std::memcpy(out, bytes.data() + at, size);
			at += size;
			return true;
		};
		const auto name = [](const char (&text)[32]) { return std::string(text, strnlen(text, sizeof(text))); };

		char magic[4];
		uint32_t counts[4]; // vertices, indices, materials, bones
		if (!take(magic, 4) || std::memcmp(magic, "VWM1", 4) != 0 || !take(counts, sizeof(counts)))
			return false;
		const auto [vertices, indices, materials, bones] = counts;
		if (!vertices || vertices > 200000 || !indices || indices % 3 || indices > 1 << 21 || !materials || materials > 64 || bones > 256)
			return false;

		StudioMesh read;
		read.vertices.resize(vertices);
		read.indices.resize(indices);
		read.triangle_materials.resize(indices / 3);
		static_assert(sizeof(StudioMesh::Vertex) == 32);
		uint16_t padding;
		if (!take(read.vertices.data(), vertices * 32) || !take(read.indices.data(), indices * 4)
			|| !take(read.triangle_materials.data(), indices / 3 * 2) || (indices / 3 % 2 && !take(&padding, 2)))
			return false;
		char text[32];
		for (uint32_t i = 0; i < materials; ++i) {
			if (!take(text, 32))
				return false;
			read.materials.push_back(name(text));
		}
		for (uint32_t i = 0; i < bones; ++i) {
			StudioMesh::Bone bone;
			if (!take(bone.name.data(), 32) || !take(&bone.parent, 4) || !take(&bone.x, 12) || bone.parent < -1 || bone.parent >= int(bones))
				return false;
			bone.name.back() = '\0';
			read.bones.push_back(bone);
		}
		if (std::any_of(read.indices.begin(), read.indices.end(), [&](uint32_t i) { return i >= vertices; })
			|| std::any_of(read.triangle_materials.begin(), read.triangle_materials.end(), [&](uint16_t m) { return m >= materials; }))
			return false;

		read.minimum = { 1e30f, 1e30f, 1e30f };
		read.maximum = { -1e30f, -1e30f, -1e30f };
		for (const auto& vertex : read.vertices) {
			const float position[] = { vertex.x, vertex.y, vertex.z };
			for (int axis = 0; axis < 3; ++axis) {
				if (!std::isfinite(position[axis]))
					return false;
				read.minimum[axis] = std::min(read.minimum[axis], position[axis]);
				read.maximum[axis] = std::max(read.maximum[axis], position[axis]);
			}
		}
		mesh = std::move(read);
		return true;
	}
}

bool vintage::web::ReadFile(const std::string& path, std::vector<unsigned char>& out)
{
	static vpk::Directory pak;
	return (!pak.bytes.empty() || pak.Open("csgo/pak01_dir.vpk")) && pak.Read(path, out);
}

/* ---- skins: every finish of finishes.json on every weapon ---- */

void vintage::web::FillSkins()
{
	std::vector<unsigned char> bytes;
	const auto lines = [&](const char* path) {
		ReadFile(path, bytes);
		return std::istringstream(std::string(bytes.begin(), bytes.end()));
	};

	std::vector<paint_kit> kits;
	std::string line;
	for (auto file = lines("web/kits.txt"); std::getline(file, line);) { // "<id> <rarity> <name>"
		paint_kit kit;
		std::istringstream row(line);
		row >> kit.id >> kit.rarity >> std::ws;
		std::getline(row, kit.name);
		kits.push_back(kit);
	}
	std::sort(kits.begin(), kits.end());

	static std::vector<std::string> names; // item_skins::name only points at its text
	names.reserve(128);
	auto& changer = g_Vars.m_skin_changer;
	for (auto file = lines("web/items.txt"); std::getline(file, line);) { // "<id> <gun|knife|glove> <name> <shown name>"
		std::string type, name;
		item_skins item;
		std::istringstream row(line);
		row >> item.id >> type >> name >> std::ws;
		std::getline(row, item.display_name);
		names.push_back(name);
		item.name = names.back();
		item.group = 0;
		item.knife = type == "knife";
		item.glove = type == "glove";
		item.m_kits.insert(item.m_kits.end(), kits.begin(), kits.end());
		weapon_skins.push_back(item);
		changer[changer.AddEntry()]->m_definition_index = item.id;
	}
	std::sort(weapon_skins.begin(), weapon_skins.end(), [](const item_skins& a, const item_skins& b) { return a.display_name < b.display_name; });

	// a few weapons dressed to start with
	if (ReadFile("web/skins.txt", bytes))
		if (FILE* file = std::fopen("vintage_skins.txt", "wb")) {
			std::fwrite(bytes.data(), 1, bytes.size(), file);
			std::fclose(file);
		}
}

/* ---- the player list ---- */

namespace
{
	struct Player { players::Row row; players::Pattern pattern; };
	std::vector<Player> roster;

	Player* Find(uint64_t id)
	{
		const auto found = std::find_if(roster.begin(), roster.end(), [&](const Player& player) { return player.row.id == id; });
		return found == roster.end() ? nullptr : &*found;
	}
}

void vintage::web::FillPlayers()
{
	using namespace players;
	for (int i = 0; i < 10; ++i) {
		Player player;
		player.row.id = uint64_t(i + 1);
		player.row.name = "Player " + std::to_string(i + 1);
		player.row.enemy = i < 5;
		player.row.alive = i % 4 != 3;
		player.row.playing = true;
		if (i < 5)
			for (int shot = 0; shot < 9 + i * 7; ++shot) {
				const Stance stance = Stance((shot + i) % STANCE_COUNT);
				const bool hit = (shot * 7 + i) % 10 < 7 - i;
				Angles angles;
				angles.from.known[int(Reference::Lby)] = angles.from.known[int(Reference::AwayFromUs)] = true;
				angles.from.yaw[int(Reference::AwayFromUs)] = 40.f * shot;
				angles.resolved = 40.f * shot + (hit ? 12.f * i : 110.f);
				angles.from.yaw[int(Reference::Lby)] = angles.resolved - 70.f * (shot % 4);
				const int hitgroup = !hit ? -1 : shot % 3 == 2 ? 2 : 1;
				AddShot(player.pattern.stance[int(stance)], angles, hitgroup, hitgroup < 2);
				AddBacktrackShot(player.pattern.backtrack, shot * 5 % 13, hit);
				++(hit ? player.row.hits : player.row.misses);
				player.row.headHits += hitgroup == 1;
			}
		roster.push_back(player);
	}
	roster[1].row.settings.priority = true;
	roster[3].row.settings.matchPattern = true;
	roster[5].row.settings.friendly = true;
}

std::vector<players::Row> players::List()
{
	std::vector<Row> rows;
	for (const Player& player : roster)
		rows.push_back(player.row);
	return rows;
}

bool players::GetSettings(uint64_t id, Settings& out)
{
	const Player* player = Find(id);
	if (player)
		out = player->row.settings;
	return player;
}

void players::SetSettings(uint64_t id, const Settings& settings)
{
	if (Player* player = Find(id))
		player->row.settings = settings;
}

bool players::GetPattern(uint64_t id, Pattern& out)
{
	const Player* player = Find(id);
	if (player)
		out = player->pattern;
	return player;
}

void players::ClearPattern(uint64_t id)
{
	if (Player* player = Find(id)) {
		player->pattern = {};
		player->row.headHits = player->row.hits = player->row.misses = 0;
	}
}

/* ---- the Nades tab: NadeHelper.cpp's list and editor without a map to stand in ---- */

namespace nade
{
	namespace
	{
		std::vector<Lineup> lineups;
		Editor editor, synced;
		int picked = 0, shown = -2, generation = 1;
		ULONGLONG deleteArmedUntil = 0;

		template <size_t N> void Fill(char (&box)[N], const std::string& text) { snprintf(box, N, "%s", text.c_str()); }

		bool Editing() { return picked >= 0 && picked < int(lineups.size()); }

		void Load()
		{
			const Lineup l = Editing() ? lineups[picked] : Lineup();
			editor = {};
			Fill(editor.from, l.from);
			Fill(editor.to, l.to);
			Fill(editor.description, l.description);
			editor.pitch = l.pitch;
			editor.yaw = l.yaw;
			editor.strength = l.strength * 100.f;
			editor.run = l.runTicks > 0;
			editor.jump = l.jump;
			editor.style = int(l.jump) | int(editor.run) << 1;
			editor.runTicks = editor.run ? l.runTicks : 8;
			editor.runYaw = l.runYaw;
			editor.jumpTicks = l.jumpTicks;
			editor.duck = l.duck;
			editor.existing = Editing();
			editor.superToss = editor.style == 3 && l.strength >= 0.995f && l.runTicks >= 40 && l.jumpTicks == -MAX_LATE_JUMP && !l.duck;
			synced = editor;
			shown = picked;
		}

		void Store(Lineup& l)
		{
			l.pitch = editor.pitch;
			l.yaw = editor.yaw;
			l.strength = std::clamp(editor.strength / 100.f, 0.f, 1.f);
			l.runTicks = editor.run ? std::max(editor.runTicks, 1) : 0;
			l.runYaw = editor.runYaw;
			l.jump = editor.jump;
			l.jumpTicks = editor.jump ? editor.jumpTicks : 0;
			l.duck = editor.duck;
		}

		void StoreNames(Lineup& l)
		{
			l.from = editor.from;
			l.to = editor.to;
			l.description = editor.description;
		}

		void Select(int index)
		{
			picked = index;
			Load();
		}

		void NeedsGame() { vintage::host::PushLog("this needs a map: only in game"); }
	}

	Editor& GetEditor() { return editor; }

	List GetList()
	{
		if (shown != picked)
			Load();
		if (editor.superToss != synced.superToss) {
			editor.style = editor.superToss ? 3 : 0;
			editor.strength = 100.f;
			editor.runTicks = editor.superToss ? 40 : 8;
			editor.jumpTicks = editor.superToss ? -MAX_LATE_JUMP : 0;
			editor.duck = false;
		}
		if (editor.style == STYLE_RECORDED) {
			editor.style = synced.style;
			vintage::host::PushLog("no recorded movement here: turn on Record throws, then throw it yourself");
		}
		editor.run = editor.style & 2;
		editor.jump = editor.style & 1;
		if (Editing())
			Store(lineups[picked]);
		synced = editor;

		List list;
		list.generation = generation;
		list.editing = Editing() ? picked : -1;
		for (const Lineup& l : lineups)
			list.rows.push_back({ Title(l), l.from, l.to, l.description, Describe(l), l.kind });
		return list;
	}

	void Pick(int index, int from) { if (from == generation) Select(index == picked ? NEW_LINEUP : index); }
	void RenameSelected() { if (Editing()) StoreNames(lineups[picked]); }
	bool DeleteArmed() { return GetTickCount64() < deleteArmedUntil; }
	void DeleteSelected()
	{
		if (!DeleteArmed()) {
			deleteArmedUntil = GetTickCount64() + 3000;
			return;
		}
		deleteArmedUntil = 0;
		if (!Editing())
			return;
		lineups.erase(lineups.begin() + picked);
		++generation;
		Select(NEW_LINEUP);
	}
	void SaveNew()
	{
		Lineup l;
		Store(l);
		StoreNames(l);
		l.kind = Kind::Smoke;
		lineups.push_back(l);
		Select(int(lineups.size()) - 1);
	}
	void DuplicateSelected()
	{
		if (!Editing())
			return;
		lineups.push_back(lineups[picked]);
		Select(int(lineups.size()) - 1);
	}
	void CopySelected() { if (Editing()) ImGui::SetClipboardText(ToJson(lineups[picked]).dump().c_str()); }
	void CopyAll()
	{
		nlohmann::json all = nlohmann::json::array();
		for (const Lineup& l : lineups)
			all.push_back(ToJson(l));
		ImGui::SetClipboardText(all.dump().c_str());
	}
	void UseSpot() { NeedsGame(); }
	void UseAim() { NeedsGame(); }
	void TeleportToSelected() { NeedsGame(); }
	void WalkToSelected() { NeedsGame(); }
	void TestSelected() { NeedsGame(); }
	void ImportHelper() { NeedsGame(); }
	void PasteLineups() { NeedsGame(); }
}

void vintage::web::FillLineups()
{
	using nade::Kind;
	const auto add = [](const char* from, const char* to, const char* description, Kind kind, float pitch, float yaw) -> nade::Lineup& {
		nade::Lineup l;
		l.from = from;
		l.to = to;
		l.description = description;
		l.kind = kind;
		l.pitch = pitch;
		l.yaw = yaw;
		nade::lineups.push_back(l);
		return nade::lineups.back();
	};
	add("Spawn", "Middle smoke", "Left corner of the wall, aim at the lamp", Kind::Smoke, -24.5f, 91.2f).jump = true;
	add("Garage", "Window smoke", "", Kind::Smoke, -38.1f, 12.7f);
	auto& toss = add("Long hall", "Site smoke", "Full speed at the doorway", Kind::Smoke, -17.3f, 178.4f);
	toss.runTicks = 40, toss.jump = true, toss.jumpTicks = -nade::MAX_LATE_JUMP;
	add("Stairs", "Corner molotov", "", Kind::Fire, -9.8f, -45.0f).runTicks = 12;
	add("Roof", "Pop flash", "Over the crates", Kind::Flash, -52.0f, 133.6f).strength = 0.5f;
	add("Tunnel", "Box HE", "", Kind::HE, -6.4f, -120.5f).duck = true;
	nade::Load();
}
