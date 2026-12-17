// The cheat's own tables for the Vintage menu framework: replaces vintage-menu's
// demo defs.cpp. Every option of Pastedora's old menu (Menu/Elements.cpp) lives
// here. Plain bool/int/float controls point straight at g_Vars; the three kinds
// g_Vars stores differently (FloatColor, groups of bools, the manual anti-aim
// direction) get a menu-side value that SyncToCheat pushes into g_Vars each frame.
//
// Keys bind straight onto a feature's own row (right-click it): Hold turns the row on while
// the key is down, Toggle flips it. SyncToCheat mirrors those rows into the cheat's KeyBind_t.

#include "defs.h"
#include "vars.h"
#include "menu.h"
#include "config.h"
#include "imgui.h"
#include "controls/controls.h"

#include "bindings.hpp"
#include "host.hpp"
#include "../SDK/CVariables.hpp"
#include "../source.hpp"
#include "../Features/Visuals/NadeHelper.hpp"
#include "../Features/Miscellaneous/KitParser.hpp"

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <map>
#include <type_traits>
#include <array>
#include <cmath>
#include <deque>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

namespace menu
{
	namespace
	{
		/* ---- option tables ---- */

		const char* const TARGET_OPTIONS[]      = { "Highest damage", "Nearest to crosshair", "Lowest health", "Lowest distance", "Lowest latency" };
		const char* const HITBOX_OPTIONS[]      = { "Head", "Chest", "Stomach", "Pelvis", "Arms", "Legs", "Feet" };
		const char* const MULTIPOINT_OPTIONS[]  = { "Head", "Chest", "Stomach", "Legs", "Feet" };
		const char* const WEAPON_TYPE_OPTIONS[] = { "Default", "Pistols", "Heavy pistols", "Rifles", "AWP", "Scout",
			"Auto snipers", "Sub machines", "Heavys", "Shotguns" };
		constexpr int WEAPON_TYPE_COUNT = IM_ARRAYSIZE(WEAPON_TYPE_OPTIONS);
		const char* const KNIFE_BOT_OPTIONS[]   = { "Default", "Backstab", "Quick" };
		const char* const AUTOSTOP_OPTIONS[]    = { "Between shots", "Full stop", "Duck", "Early" }; // bit order = AUTOSTOP_* in Movement.hpp

		const char* const PITCH_OPTIONS[]       = { "Off", "Down", "Up", "Zero" };
		const char* const YAW_OPTIONS[]         = { "Off", "180", "180z", "Jitter" };
		const char* const JITTER_OPTIONS[]      = { "Random", "Center" };
		const char* const AA_CONDITION_OPTIONS[] = { "Standing", "Moving", "In air", "Fake-walking", "Crouching", "Air crouch" };
		constexpr int AA_CONDITION_COUNT = IM_ARRAYSIZE(AA_CONDITION_OPTIONS);
		constexpr int YAW_JITTER = 3; // YAW_OPTIONS index of "Jitter"
		const char* const FAKE_YAW_OPTIONS[]    = { "Off", "Static", "Default", "Freestand (exposed)" };
		const char* const BODY_YAW_OPTIONS[]    = { "Off", "Twist", "Static", "Break logic", "Pre-flick" };
		const char* const DISTORT_OFF_OPTIONS[] = { "Fakewalking", "Running", "Airborne" };
		const char* const LAG_WHEN_OPTIONS[]    = { "Moving", "In air", "On shot", "On peek", "LBY update", "Break LC" };
		const char* const LAG_TYPE_OPTIONS[]    = { "Maximum", "Dynamic", "Fluctuate" };

		const char* const FLAG_OPTIONS[]        = { "Zoom", "Flashed", "Money", "Kevlar", "Bomb", "Defusing", "Distance", "Grenade pin", "Resolver mode", "Lethal", "Hit chance", "Fake" };
		const char* const HITMARKER_OPTIONS[]   = { "World", "Screen" };
		const char* const HITSOUND_OPTIONS[]    = { "Default", "Custom" };
		// indices match CChams' ChamsMaterials; Shiny's pearlescence/shine sliders exist for enemy and local only
		const char* const MATERIAL_OPTIONS[]    = { "Off", "Flat", "Material", "Ghost", "Outline", "Shiny", "Metallic", "Crystal" };
		const char* const SHINY_MAT_OPTIONS[]   = { "Off", "Flat", "Material", "Ghost", "Outline", "Shiny", "Metallic", "Crystal" };
		const char* const GLOW_STYLE_OPTIONS[]  = { "Default", "Rim pulse", "Edge", "Edge pulse" };
		const char* const GHOST_MODE_OPTIONS[]  = { "Fake (sent yaw)", "LBY" };

		const char* const DROPPED_OPTIONS[]     = { "Text", "Ammo" };
		const char* const WORLD_ADJ_OPTIONS[]   = { "Nightmode", "Fullbright", "Skybox colour" };
		const char* const SKYBOX_OPTIONS[]      = { "Default", "cs_baggage_skybox_", "cs_tibet", "embassy", "italy", "jungle", "nukeblank", "office",
			"sky_csgo_cloudy01", "sky_csgo_night02", "sky_csgo_night02b", "sky_dust", "sky_venice", "vertigo", "vietnam", "sky_descent" };
		const char* const REMOVAL_OPTIONS[]     = { "Smoke", "Flashbang", "Scope", "Scope zoom", "Scope blur", "Recoil shake", "Recoil punch", "View bob" };
		const char* const SCOPE_TYPE_OPTIONS[]  = { "Static" };
		const char* const TRACER_OPTIONS[]      = { "Line", "Beam" };

		const char* const PRIMARY_OPTIONS[]     = { "None", "SCAR-20 / G3SG1", "SSG-08", "AWP" };
		const char* const SECONDARY_OPTIONS[]   = { "None", "Dualies", "Desert Eagle / R8 Revolver" };
		const char* const UTILITY_OPTIONS[]     = { "Armor", "Flashbang", "HE grenade", "Molotov", "Smoke", "Decoy", "Taser", "Defuse kit" };
		const char* const NADE_CLICK_OPTIONS[]  = { "Left click", "Both (half throw)", "Right click" };
		const char* const NADE_RUN_OPTIONS[]    = { "Forward", "Back", "Left", "Right" };
		const char* const INDICATOR_OPTIONS[]   = { "Exploits", "Damage override", "Prefer baim", "LBY", "LC", "Manual direction", "Bomb" };
		const char* const MENU_SCALE_OPTIONS[]  = { "100%", "125%", "150%", "175%", "200%" };
		const char* const EVENT_OPTIONS[]       = { "Bomb", "Damage dealt", "Damage taken", "Purchases", "Misses" };

		const char* const DEGREES = "\xC2\xB0";

		/* ---- factories ---- */

		Control MakeToggle(const char* id, const char* label, bool& value)
		{
			return { ControlType::Toggle, id, label, &value };
		}

		Control MakeSlider(const char* id, const char* label, int& value, int minValue, int maxValue,
			const char* unit = "")
		{
			return { ControlType::SliderInt, id, label, &value, nullptr, 0,
				static_cast<float>(minValue), static_cast<float>(maxValue), 0, unit };
		}

		Control MakeSlider(const char* id, const char* label, float& value, float minValue, float maxValue,
			int decimals, const char* unit = "")
		{
			return { ControlType::SliderFloat, id, label, &value, nullptr, 0,
				minValue, maxValue, decimals, unit };
		}

		Control MakeColor(const char* id, const char* label, ColorValue& value)
		{
			return { ControlType::Color, id, label, &value };
		}

		template <int N>
		Control MakeDropdown(const char* id, const char* label, int& value, const char* const (&options)[N])
		{
			return { ControlType::Dropdown, id, label, &value, options, N };
		}

		template <int N>
		Control MakeMultiSelect(const char* id, const char* label, int& value, const char* const (&options)[N])
		{
			static_assert(N <= 31, "bitmask is a signed int, so 31 options is the ceiling");
			return { ControlType::MultiSelect, id, label, &value, options, N };
		}

		template <int N>
		Control MakeText(const char* id, const char* label, char (&value)[N])
		{
			Control control{ ControlType::Text, id, label, value };
			control.capacity = N;
			return control;
		}

		Control MakeAction(const char* id, const char* label, void (*action)())
		{
			return { ControlType::Action, id, label, nullptr, nullptr, 0,
				0.0f, 0.0f, 0, "", action };
		}

		/* ---- Skins: the rows show one item's skin_changer_data; vintage_skins.txt keeps every item ---- */

		Control Transient(Control control)
		{
			control.transient = true;
			return control;
		}

		namespace skins
		{
			struct Item { int id; const char* name; };

			const char* const PLACEHOLDER[] = { "Loading..." };
			const char* const FILE_NAME = "vintage_skins.txt";

			// the game's item schema is read at load (initialize_kits): these lists are filled on the first frame after it
			// no gloves: CSkinChanger::GloveChanger returns before doing anything, so glove rows would be inert
			std::vector<Item> guns, knives;
			std::vector<const char*> weaponNames, knifeNames, kitNames;
			std::vector<int> kitIds;
			std::string unlistedKit; // a saved kit this item's list doesn't offer, kept so viewing doesn't drop it
			Control* weaponRow = nullptr;
			Control* knifeRow = nullptr;
			Control* kitRow = nullptr;

			// what the rows edit; weapon 0 is the chosen knife, then every gun
			bool active = false, enabled = false;
			int weapon = 0, knife = 0, kit = 0, seed = 0, statTrak = 0;
			float wear = 0.0f;

			int SelectedItem()
			{
				return weapon == 0 ? knives[knife].id : guns[weapon - 1].id;
			}

			CVariables::skin_changer_data* DataFor(int id)
			{
				auto& all = g_Vars.m_skin_changer;
				for (size_t i = 0; id && i < all.Size(); ++i)
					if (all[i]->m_definition_index == id)
						return all[i];
				return nullptr;
			}

			int IndexOf(const std::vector<Item>& list, int id)
			{
				for (size_t i = 0; i < list.size(); ++i)
					if (list[i].id == id)
						return int(i);
				return 0;
			}

			void Point(Control* row, std::vector<const char*>& names)
			{
				row->options = names.data();
				row->optionCount = int(names.size());
			}

			// item -> rows: its paint kits become the Skin list, its saved values the rows
			void ViewItem()
			{
				kitNames.assign(1, "-");
				kitIds.assign(1, 0);
				const int id = SelectedItem();
				for (const auto& item : weapon_skins)
					if (item.id == id)
						for (size_t i = 1; i < item.m_kits.size(); ++i) {
							kitNames.push_back(item.m_kits[i].name.c_str());
							kitIds.push_back(item.m_kits[i].id);
						}
				const auto* data = DataFor(id);
				if (data && data->m_paint_kit && std::find(kitIds.begin(), kitIds.end(), data->m_paint_kit) == kitIds.end()) {
					unlistedKit = "Kit #" + std::to_string(data->m_paint_kit);
					kitNames.push_back(unlistedKit.c_str());
					kitIds.push_back(data->m_paint_kit);
				}
				Point(kitRow, kitNames);

				enabled = data && data->m_enabled;
				kit = 0;
				for (size_t i = 0; data && i < kitIds.size(); ++i)
					if (kitIds[i] == data->m_paint_kit)
						kit = int(i);
				wear = data && std::isfinite(data->m_wear) ? std::clamp(data->m_wear, 0.0f, 1.0f) : 0.0f;
				seed = data ? int(data->m_seed) : 0;
				statTrak = data ? int(data->m_stat_trak) : 0;
			}

			void StoreGlobal()
			{
				auto& global = g_Vars.m_global_skin_changer;
				global.m_active = active;
				global.m_knife_idx = knives[knife].id;
				global.m_knife_changer = knife > 0;
				global.m_gloves_idx = 0;
				global.m_glove_changer = false;
			}

			// rows -> the item they were showing
			void StoreItem(int id)
			{
				if (auto* data = DataFor(id)) {
					data->m_enabled = enabled;
					data->m_filter_paint_kits = true;
					data->m_paint_kit = kitIds[std::clamp(kit, 0, int(kitIds.size()) - 1)];
					data->m_wear = std::max(wear, std::numeric_limits<float>::min());
					data->m_seed = float(seed);
					data->m_stat_trak = float(statTrak);
				}
			}

			void Save()
			{
				std::FILE* file = std::fopen(FILE_NAME, "w");
				if (!file)
					return;
				const auto& global = g_Vars.m_global_skin_changer;
				std::fprintf(file, "# Vintage skins: item <definition index> <on> <paint kit> <wear> <seed> <stattrak>\n");
				std::fprintf(file, "active %d\nknife %d\n", int(global.m_active), global.m_knife_idx);
				auto& all = g_Vars.m_skin_changer;
				for (size_t i = 0; i < all.Size(); ++i)
					if (all[i]->m_enabled || all[i]->m_paint_kit)
						std::fprintf(file, "item %d %d %d %.4f %d %d\n", int(all[i]->m_definition_index), int(all[i]->m_enabled),
							all[i]->m_paint_kit, all[i]->m_wear, int(all[i]->m_seed), int(all[i]->m_stat_trak));
				std::fclose(file);
			}

			void Load()
			{
				std::FILE* file = std::fopen(FILE_NAME, "r");
				if (!file)
					return;
				char line[160];
				while (std::fgets(line, sizeof(line), file)) {
					int a = 0, id = 0, on = 0, paintKit = 0, seedValue = 0, statTrakValue = 0;
					float wearValue = 0.0f;
					if (std::sscanf(line, "active %d", &a) == 1)
						active = a != 0;
					else if (std::sscanf(line, "knife %d", &id) == 1)
						knife = IndexOf(knives, id);
					else if (std::sscanf(line, "item %d %d %d %f %d %d", &id, &on, &paintKit, &wearValue, &seedValue, &statTrakValue) == 6)
						if (auto* data = DataFor(id)) {
							data->m_enabled = on != 0;
							data->m_filter_paint_kits = true;
							data->m_paint_kit = paintKit;
							data->m_wear = std::isfinite(wearValue) ? std::clamp(wearValue, std::numeric_limits<float>::min(), 1.0f)
								: std::numeric_limits<float>::min();
							data->m_seed = float(seedValue);
							data->m_stat_trak = float(statTrakValue);
						}
				}
				std::fclose(file);
			}

			bool Ready()
			{
				if (!knives.empty())
					return true;
				if (weapon_skins.empty() || !g_Vars.m_skin_changer.Size() || !kitRow)
					return false;

				knives.push_back({ 0, "Default" });
				for (const auto& item : weapon_skins)
					if (!item.glove)
						(item.knife ? knives : guns).push_back({ item.id, item.display_name.c_str() });

				weaponNames = { "Knife" };
				for (const auto& item : guns) weaponNames.push_back(item.name);
				for (const auto& item : knives) knifeNames.push_back(item.name);
				Point(weaponRow, weaponNames);
				Point(knifeRow, knifeNames);

				Load();
				StoreGlobal();
				ViewItem();
				g_Vars.m_global_skin_changer.m_update_skins = g_Vars.m_global_skin_changer.m_update_gloves = true;
				return true;
			}

			// called every frame after the menu draws
			void Sync()
			{
				if (!Ready())
					return;

				struct View {
					bool active, enabled; int item, knife, kit, seed, statTrak; float wear;
					bool operator==(const View&) const = default;
				};
				static bool first = true;
				static View last{};
				static bool pending = false;
				static double changedAt = 0.0;

				View now{ active, enabled, SelectedItem(), knife, kit, seed, statTrak, wear };
				if (first) {
					// Ready() already loaded and queued the update: start from here, not from a zeroed view
					first = false;
					last = now;
					return;
				}
				if (now.item != last.item) {
					// another item shown: keep the old one's rows, show the new one's. Browsing alone changes
					// nothing; picking another knife model does, so that one still applies
					StoreItem(last.item);
					ViewItem();
					if (now.knife != last.knife || now.active != last.active)
						pending = true, changedAt = ImGui::GetTime();
					now = { active, enabled, SelectedItem(), knife, kit, seed, statTrak, wear };
				}
				else if (!(now == last)) {
					pending = true;
					changedAt = ImGui::GetTime();
				}
				last = now;

				// a full update per slider step stutters the game: apply once the rows have been still for 0.4 s
				if (pending && ImGui::GetTime() - changedAt > 0.4) {
					StoreGlobal();
					StoreItem(now.item);
					Save();
					g_Vars.m_global_skin_changer.m_update_skins = g_Vars.m_global_skin_changer.m_update_gloves = true;
					pending = false;
				}
			}
		}

		/* ---- bindings: menu-side values pushed into g_Vars by SyncToCheat ---- */

		// deques, not vectors: controls hold pointers into these, so they must never move
		struct ColorBinding { ColorValue value; FloatColor* target; };
		struct FlagsBinding { int mask = 0; std::vector<bool*> targets; };

		std::deque<ColorBinding> colorBindings;
		std::deque<FlagsBinding> flagsBindings;
		std::deque<std::string>  generatedIds;
		bool manualLeft = false, manualBack = false, manualRight = false; // one row per direction, each with its own key
		int weaponType = 0;
		int menuScaleChoice = 2;

		Control BindColor(const char* id, const char* label, FloatColor& target)
		{
			ColorBinding& binding = colorBindings.emplace_back();
			binding.target = &target;
			binding.value.primary[0] = target.r;
			binding.value.primary[1] = target.g;
			binding.value.primary[2] = target.b;
			binding.value.primary[3] = target.a;
			return MakeColor(id, label, binding.value);
		}

		template <int N>
		Control BindFlags(const char* id, const char* label, std::initializer_list<bool*> targets,
			const char* const (&options)[N])
		{
			IM_ASSERT(targets.size() == N);

			FlagsBinding& binding = flagsBindings.emplace_back();
			binding.targets = targets;
			for (int bit = 0; bit < N; ++bit)
				if (*binding.targets[bit])
					binding.mask |= 1 << bit;

			return MakeMultiSelect(id, label, binding.mask, options);
		}

		const char* GeneratedId(const char* prefix, const char* name)
		{
			return generatedIds.emplace_back(std::string(prefix) + name).c_str();
		}

		/* ---- custom hitsounds, listed from Documents\ams\*.wav ---- */

		constexpr const char* NO_HITSOUNDS = "None: Documents\\ams\\*.wav";
		std::vector<std::string> hitsoundNames;
		std::vector<const char*> hitsoundOptions;
		Control* hitsoundControl = nullptr;

		void ScanHitsounds()
		{
			hitsoundNames.clear();
			const std::string directory = GetDocumentsDirectory().append("\\ams\\");

			// never throws: the iterator steps with an error code, and a name outside ASCII (which PlaySoundA can't open
			// anyway) is skipped instead of converted, which threw for names the code page can't hold
			std::error_code error;
			for (auto it = std::filesystem::directory_iterator(directory, error); !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
				const std::filesystem::path& path = it->path();
				if (path.extension() != L".wav")
					continue;
				const std::wstring wide = path.filename().wstring();
				if (std::all_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0 && c < 128; }))
					hitsoundNames.emplace_back(wide.begin(), wide.end());
			}

			hitsoundOptions.clear();
			for (const std::string& name : hitsoundNames)
				hitsoundOptions.push_back(name.c_str());
			if (hitsoundOptions.empty())
				hitsoundOptions.push_back(NO_HITSOUNDS);

			{
				std::lock_guard<std::mutex> lock(HitsoundsLock());
				g_Vars.globals.m_hitsounds = hitsoundNames;
			}
			const int last = static_cast<int>(hitsoundOptions.size()) - 1;
			if (g_Vars.misc.hitsound_custom > last)
				g_Vars.misc.hitsound_custom = last;

			if (hitsoundControl) {
				hitsoundControl->options = hitsoundOptions.data();
				hitsoundControl->optionCount = static_cast<int>(hitsoundOptions.size());
			}
		}

		/* ---- per-condition anti-aim: one card per condition, plus its jitter card ---- */

		int aaCondition = 0;

		/* Standing keeps the old ids so old configs load; it has no override row since the others fall back to it. */
		struct AntiAimCards
		{
			std::array<Control, 8> main;
			int                    mainCount;
			std::array<Control, 2> jitter;
		};

		AntiAimCards AntiAimControls(const char* prefix, CVariables::ANTIAIM_STATE& state, bool standing)
		{
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };
			AntiAimCards cards{ { {
				MakeToggle(id("Override"), "Use even when all Off (else standing's)", state.override_stand),
				MakeDropdown(id("Pitch"), "Pitch", state.pitch, PITCH_OPTIONS),
				MakeDropdown(id("Yaw"), "Yaw", state.base_yaw, YAW_OPTIONS),
				MakeSlider(id("YawAddition"), "Yaw addition", state.yaw_addition, -180, 180, DEGREES),
				MakeDropdown(id("FakeYaw"), "Fake yaw", state.fake_yaw, FAKE_YAW_OPTIONS),
				MakeDropdown(id("BodyYaw"), "Body yaw", state.yaw, BODY_YAW_OPTIONS),
				MakeSlider(id("Delta"), "Delta", state.break_delta, -179, 179, DEGREES),
			} }, 7, { {
				MakeDropdown(id("JitterMode"), "Jitter mode", state.jitter_mode, JITTER_OPTIONS),
				MakeSlider(id("JitterAmount"), "Jitter amount", state.jitter_amount, -360, 360, DEGREES),
			} } };
			if (standing) {
				std::copy(cards.main.begin() + 1, cards.main.begin() + 7, cards.main.begin());
				cards.mainCount = 6;
			}
			return cards;
		}

		/* ---- per-weapon rage settings: one card per group ---- */

		constexpr int WEAPON_AIMBOT_COUNT = 10;
		constexpr int WEAPON_OTHER_COUNT  = 7;

		/* One weapon type's settings, split into the AIMBOT and OTHER cards. Ids are unchanged, so old configs load. */
		struct WeaponCards
		{
			std::array<Control, WEAPON_AIMBOT_COUNT> aimbot;
			std::array<Control, WEAPON_OTHER_COUNT>  other;
		};

		WeaponCards WeaponControls(const char* prefix, CVariables::RAGE& rbot)
		{
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };

			return { { {
				MakeDropdown(id("Target"), "Target selection", rbot.target_selection, TARGET_OPTIONS),
				BindFlags(id("Hitboxes"), "Hitboxes", { &rbot.hitboxes_head, &rbot.hitboxes_chest, &rbot.hitboxes_stomach,
					&rbot.hitboxes_pelvis, &rbot.hitboxes_arms, &rbot.hitboxes_legs, &rbot.hitboxes_feets }, HITBOX_OPTIONS),
				BindFlags(id("Multipoints"), "Multipoints", { &rbot.mp_hitboxes_head, &rbot.mp_hitboxes_chest,
					&rbot.mp_hitboxes_stomach, &rbot.mp_hitboxes_legs, &rbot.mp_hitboxes_feets }, MULTIPOINT_OPTIONS),
				MakeSlider(id("HeadScale"), "Head scale (0 = auto)", rbot.point_scale, 0.0f, 100.0f, 0, "%"),
				MakeSlider(id("BodyScale"), "Body scale (0 = auto)", rbot.body_point_scale, 0.0f, 100.0f, 0, "%"),
				MakeSlider(id("HitChance"), "Hit chance", rbot.hitchance, 0.0f, 100.0f, 0, "%"),
				MakeSlider(id("MinDamage"), "Minimum damage (100+ = HP+)", rbot.min_damage_visible, 1, 130, " hp"),
				MakeToggle(id("DamageOverride"), "Minimum damage override", rbot.min_damage_override),
				MakeSlider(id("DamageOverrideAmount"), "Override amount", rbot.min_damage_override_amount, 1, 130, " hp"),
				MakeToggle(id("PreferBody"), "Prefer baim", rbot.prefer_body),
			} }, { {
				MakeToggle(id("Override"), "Override group", rbot.active),
				MakeToggle(id("Autowall"), "Automatic penetration", rbot.autowall),
				MakeToggle(id("AutoScope"), "Automatic scope", rbot.autoscope),
				MakeToggle(id("AutoStop"), "Auto stop", rbot.autostop_check),
				MakeMultiSelect(id("AutoStopModes"), "Auto stop modes", rbot.autostop_modes, AUTOSTOP_OPTIONS),
				MakeToggle(id("IgnoreLimbs"), "Ignore limbs when moving", rbot.ignorelimbs_ifwalking),
				MakeToggle(id("RemoveSpread"), "Remove spread", rbot.compensate_spread),
			} } };
		}

		/* ---- tables ---- */

		bool      controlsBuilt = false;
		Category* categoryTable = nullptr;
		Tab*      tabTable = nullptr;
		int       categoryCount = 0;
		int       tabCount = 0;
		Settings* liveSettings = nullptr;

		void ResetStyleDefaults()
		{
			const Settings defaults;
			liveSettings->styleShadowColor    = defaults.styleShadowColor;
			liveSettings->styleShadowStrength = defaults.styleShadowStrength;
			liveSettings->styleShadowSize     = defaults.styleShadowSize;
			liveSettings->styleTabPillOpacity = defaults.styleTabPillOpacity;
			liveSettings->styleTabPillRadius  = defaults.styleTabPillRadius;
			liveSettings->styleIconOpacity    = defaults.styleIconOpacity;
			liveSettings->stylePanelRadius    = defaults.stylePanelRadius;
			liveSettings->styleCardRadius     = defaults.styleCardRadius;
			liveSettings->styleButtonRadius   = defaults.styleButtonRadius;
			liveSettings->styleBlur           = defaults.styleBlur;
			menuScaleChoice = 2;
		}

		// per-map world look: the World tab's WORLD, FOG and SHADOWS cards follow the config's global values,
		// or with "Own settings for <map>" on, a copy kept for that map in vintage_maps.txt
		namespace maps
		{
#define WORLD_LOOK(X) X(night_mode) X(fullbright) X(skybox) X(world_adjustement_value) X(prop_adjustement_value) \
			X(world_color) X(prop_color) X(transparent_props) X(sky_changer) X(skybox_modulation) X(ambient_ligtning) \
			X(ambient_ligtning_color) X(fog_effect) X(fog_start) X(fog_distance) X(fog_density) X(fog_color) \
			X(shadow_override) X(shadow_pitch) X(shadow_yaw) X(shadow_distance)

			struct Look
			{
#define LOOK_FIELD(field) std::remove_reference_t<decltype(g_Vars.esp.field)> field;
				WORLD_LOOK(LOOK_FIELD)
#undef LOOK_FIELD
			};

			const char* const FILE_NAME = "vintage_maps.txt";
			std::map<std::string, Look> saved;
			Look global;
			std::string current = "?"; // forces the first Sync to pick a profile
			bool own = false, shownOwn = false, started = false;
			double saveAt = 0.0;
			char label[64] = "Own settings for this map";

			Look Capture()
			{
				Look look;
				std::memset(&look, 0, sizeof(look)); // padding zeroed, so memcmp compares only the values
#define CAPTURE(field) look.field = g_Vars.esp.field;
				WORLD_LOOK(CAPTURE)
#undef CAPTURE
				return look;
			}

			bool IsLookField(const void* address)
			{
				return false
#define IS_FIELD(field) || address == static_cast<const void*>(&g_Vars.esp.field)
					WORLD_LOOK(IS_FIELD)
#undef IS_FIELD
					;
			}

			// The menu's colour and multi-select rows hold their own copy of what they edit, and SyncToCheat writes it
			// over the cheat's value every frame. For the look's fields the two are brought into line here: to the rows
			// after a look is applied (or the row's old value came straight back and the map's look never showed), to
			// the cheat's values before a look is captured from them.
			void SyncLookRows(bool toRows)
			{
				for (ColorBinding& binding : colorBindings) {
					if (!IsLookField(binding.target))
						continue;
					FloatColor& target = *binding.target;
					float* row = binding.value.primary;
					if (toRows)
						row[0] = target.r, row[1] = target.g, row[2] = target.b, row[3] = target.a;
					else
						target.r = row[0], target.g = row[1], target.b = row[2], target.a = row[3];
				}
				for (FlagsBinding& binding : flagsBindings)
					for (size_t bit = 0; bit < binding.targets.size(); ++bit) {
						if (!IsLookField(binding.targets[bit]))
							continue;
						if (!toRows)
							*binding.targets[bit] = (binding.mask >> bit) & 1;
						else if (*binding.targets[bit])
							binding.mask |= 1 << bit;
						else
							binding.mask &= ~(1 << bit);
					}
			}

			void Apply(const Look& look)
			{
#define APPLY(field) g_Vars.esp.field = look.field;
				WORLD_LOOK(APPLY)
#undef APPLY
				SyncLookRows(true);
			}

			// shortcut: a profile is the raw bytes of Look, so adding a field drops every saved map (size check); fine while the list is stable
			void Save()
			{
				FILE* file = std::fopen(FILE_NAME, "w");
				if (!file)
					return;
				for (const auto& [name, look] : saved) {
					std::fprintf(file, "%s %u ", name.c_str(), static_cast<unsigned>(sizeof(Look)));
					const auto* bytes = reinterpret_cast<const unsigned char*>(&look);
					for (size_t i = 0; i < sizeof(Look); ++i)
						std::fprintf(file, "%02x", bytes[i]);
					std::fprintf(file, "\n");
				}
				std::fclose(file);
			}

			void Load()
			{
				FILE* file = std::fopen(FILE_NAME, "r");
				if (!file)
					return;
				char name[128];
				unsigned size = 0;
				while (std::fscanf(file, "%127s %u", name, &size) == 2) {
					Look look = Capture();
					auto* bytes = reinterpret_cast<unsigned char*>(&look);
					bool ok = size == sizeof(Look);
					for (unsigned i = 0; i < size; ++i) {
						unsigned byte = 0;
						if (std::fscanf(file, "%2x", &byte) != 1) {
							ok = false;
							break;
						}
						if (ok)
							bytes[i] = static_cast<unsigned char>(byte);
					}
					if (ok)
						saved[name] = look;
				}
				std::fclose(file);
			}

			std::string MapNow()
			{
				if (!Interfaces::m_pEngine->IsInGame())
					return "";
				const char* map = Interfaces::m_pEngine->GetLevelNameShort();
				return map ? map : "";
			}

			void Sync()
			{
				if (!started) {
					started = true;
					Load();
					global = Capture();
				}

				const std::string map = MapNow();
				if (map != current) {
					current = map;
					own = shownOwn = !map.empty() && saved.count(map);
					Apply(own ? saved[map] : global);
					if (map.empty())
						std::snprintf(label, sizeof(label), "Own settings for this map (join one)");
					else
						std::snprintf(label, sizeof(label), "Own settings for %s", map.c_str());
					return;
				}

				if (own != shownOwn) {
					if (map.empty())
						own = false;
					else if (own)
						saved[map] = Capture(); // starts as a copy of the global look it was showing
					else {
						saved.erase(map);
						Apply(global);
					}
					shownOwn = own;
					Save();
					return;
				}

				SyncLookRows(false); // this frame's edits to the colour and flag rows count too
				const Look now = Capture();
				if (own) {
					Look& mine = saved[map];
					if (std::memcmp(&mine, &now, sizeof(Look)) != 0) {
						mine = now;
						saveAt = ImGui::GetTime() + 0.5;
					}
				} else
					global = now;

				if (saveAt > 0.0 && ImGui::GetTime() >= saveAt) {
					saveAt = 0.0;
					Save();
				}
			}

			// a config only ever holds the global look: the map's own values are swapped out around a save or load
			void AroundFileIo(bool before)
			{
				if (!started || !own)
					return;
				if (before)
					Apply(global);
				else {
					SyncLookRows(false); // a load filled the rows; the cheat's values follow before they are read
					global = Capture();
					Apply(saved[current]);
				}
			}
#undef WORLD_LOOK
		}

		// custom title-bar logos: image files dropped in vintage_logos\ next to the game, listed A-Z after the VL mark
		namespace logos
		{
			const char* const FOLDER = "vintage_logos";
			std::vector<std::wstring> files;
			std::vector<std::string> names;
			std::vector<const char*> options;
			Control* row = nullptr;
			int shown = -1;

			void Scan()
			{
				files.clear();
				std::error_code error;
				std::filesystem::create_directory(FOLDER, error);
				// never throws: stepped with an error code, and the label is built by hand (path::string() threw for a
				// name the code page can't hold, which crashed the game on every inject with such a file in the folder)
				for (auto it = std::filesystem::directory_iterator(FOLDER, error); !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
					std::wstring extension = it->path().extension().wstring();
					for (wchar_t& c : extension)
						c = towlower(c);
					if (extension == L".png" || extension == L".jpg" || extension == L".jpeg" || extension == L".bmp")
						files.push_back(it->path().wstring());
				}
				std::sort(files.begin(), files.end());

				names.assign(1, "Vintage");
				for (const std::wstring& file : files) {
					std::string label;
					for (wchar_t c : std::filesystem::path(file).stem().wstring())
						label += c > 0 && c < 128 ? static_cast<char>(c) : '?';
					names.push_back(label);
				}
				options.clear();
				for (const std::string& name : names)
					options.push_back(name.c_str());
				if (row) {
					row->options = options.data();
					row->optionCount = static_cast<int>(options.size());
				}
				shown = -1; // reload: the chosen file may have been replaced
			}

			void Sync()
			{
				// shortcut: the choice is saved as an index, so adding a file that sorts earlier shifts it; save the name if that bites
				int& choice = liveSettings->menuLogo;
				if (choice < 0 || choice >= static_cast<int>(options.size()))
					choice = 0;
				if (choice == shown)
					return;
				shown = choice;
				int width = 0, height = 0;
				const ImTextureID texture = choice > 0 ? vintage::host::LoadLogo(files[choice - 1].c_str(), width, height) : nullptr;
				menu::SetLogo(texture, width, height);
			}
		}

		FloatColor ToFloatColor(ImU32 color)
		{
			const ImVec4 rgba = ImGui::ColorConvertU32ToFloat4(color);
			return FloatColor(rgba.x, rgba.y, rgba.z, rgba.w);
		}
	}

	void BuildControls(Settings& settings)
	{
		if (controlsBuilt)
			return;

		controlsBuilt = true;
		liveSettings = &settings;
		menu::config::aroundFileIo = maps::AroundFileIo;

		/* ---- Rage ---- */

		static Control rageGeneral[] = {
			MakeToggle("rageEnabled", "Enabled", g_Vars.rage.enabled),
			MakeToggle("rageAutoFire", "Automatic fire", g_Vars.rage.auto_fire),
			MakeToggle("rageSilentAim", "Silent aim", g_Vars.rage.silent_aim),
			MakeToggle("rageDamageOverrideKey", "Damage override", g_Vars.rage.key_dmg_override.enabled),
		};
		static Control rageAccuracy[] = {
			MakeToggle("extendedBacktrack", "Extended backtrack", g_Vars.misc.extended_backtrack),
			MakeSlider("extendedBacktrackTime", "Extended backtrack time", g_Vars.misc.extended_backtrack_time, 0.0f, 1.0f, 2, " s"),
			MakeToggle("forceBodyAim", "Force body aim", g_Vars.rage.prefer_body.enabled),
			MakeToggle("preferSafePoint", "Prefer safe points", g_Vars.rage.prefer_safe.enabled),
			MakeToggle("forceSafePoint", "Force safe points", g_Vars.rage.force_safe_point.enabled),
			MakeToggle("overrideResolver", "Override resolver", g_Vars.rage.override_reoslver.enabled),
			MakeToggle("overrideResolverFlicks", "Override LBY flicks", g_Vars.rage.override_resolver_flicks),
		};
		static Control rageOther[] = {
			MakeToggle("knifeBot", "Knife bot", g_Vars.misc.knife_bot),
			MakeDropdown("knifeBotType", "Knife bot type", g_Vars.misc.knife_bot_type, KNIFE_BOT_OPTIONS),
			MakeToggle("zeusBot", "Zeus bot", g_Vars.misc.zeus_bot),
			MakeSlider("zeusBotHitChance", "Zeus bot hit chance", g_Vars.misc.zeus_bot_hitchance, 1.0f, 80.0f, 0, "%"),
		};
		static Control rageDoubleTap[] = {
			MakeToggle("doubleTap", "Double tap", g_Vars.rage.exploit),
		};
		static Group rage[] = {
			{ "AIMBOT",   rageGeneral,  IM_ARRAYSIZE(rageGeneral) },
			{ "DOUBLE TAP", rageDoubleTap, IM_ARRAYSIZE(rageDoubleTap) },
			{ "ACCURACY", rageAccuracy, IM_ARRAYSIZE(rageAccuracy) },
			{ "OTHER",    rageOther,    IM_ARRAYSIZE(rageOther) },
		};

		/* ---- Weapons: every group listed, so every group saves and searches ---- */

		static WeaponCards weaponCards[WEAPON_TYPE_COUNT] = {
			WeaponControls("rageDefault", g_Vars.rage_default),
			WeaponControls("ragePistols", g_Vars.rage_pistols),
			WeaponControls("rageHeavyPistols", g_Vars.rage_heavypistols),
			WeaponControls("rageRifles", g_Vars.rage_rifles),
			WeaponControls("rageAwp", g_Vars.rage_awp),
			WeaponControls("rageScout", g_Vars.rage_scout),
			WeaponControls("rageAutoSnipers", g_Vars.rage_autosnipers),
			WeaponControls("rageSmgs", g_Vars.rage_smgs),
			WeaponControls("rageHeavys", g_Vars.rage_heavys),
			WeaponControls("rageShotguns", g_Vars.rage_shotguns),
		};
		static Control weaponTypePicker[] = {
			MakeDropdown("weaponType", "Weapon type", weaponType, WEAPON_TYPE_OPTIONS),
		};

		/*
		 * The picker, then every type's OTHER card, then every type's AIMBOT card. Only the picked
		 * type's two cards show, so the page reads picker + AIMBOT on the left, OTHER on the right.
		 * Every card stays in the table, so configs save and search finds all of them.
		 */
		static Group weapons[1 + WEAPON_TYPE_COUNT * 2] = { { "WEAPON TYPE", weaponTypePicker, IM_ARRAYSIZE(weaponTypePicker) } };
		for (int type = 0; type < WEAPON_TYPE_COUNT; ++type) {
			weapons[1 + type] = { "OTHER", weaponCards[type].other.data(), WEAPON_OTHER_COUNT, &weaponType, type };
			weapons[1 + WEAPON_TYPE_COUNT + type] = { "AIMBOT", weaponCards[type].aimbot.data(), WEAPON_AIMBOT_COUNT, &weaponType, type };
		}

		/* ---- Anti-aim ---- */

		static Control antiAimMain[] = {
			MakeToggle("antiAimEnabled", "Enabled", g_Vars.antiaim.enabled),
			MakeDropdown("antiAimCondition", "Condition", aaCondition, AA_CONDITION_OPTIONS),
			MakeToggle("antiAimFreestand", "Freestanding (hide head behind cover)", g_Vars.antiaim.freestand),
			MakeToggle("annihilator", "Deatomizer", g_Vars.antiaim.annihilator),
			MakeToggle("antiAimAtTargets", "At targets (aim from the nearest enemy)", g_Vars.antiaim.at_targets),
			MakeToggle("antiAimLastMoveDecoy", "Last-move decoy", g_Vars.antiaim.last_move_decoy),
			MakeToggle("antiAimHideMiss", "Hide in last miss", g_Vars.antiaim.hide_in_miss),
		};
		CVariables::ANTIAIM_STATE* const conditionStates[AA_CONDITION_COUNT] = { &g_Vars.antiaim_stand, &g_Vars.antiaim_move,
			&g_Vars.antiaim_air, &g_Vars.antiaim_fakewalk, &g_Vars.antiaim_crouch, &g_Vars.antiaim_air_crouch };
		static AntiAimCards conditionCards[AA_CONDITION_COUNT] = {
			AntiAimControls("antiAim", g_Vars.antiaim_stand, true),
			AntiAimControls("antiAimMove", g_Vars.antiaim_move, false),
			AntiAimControls("antiAimAir", g_Vars.antiaim_air, false),
			AntiAimControls("antiAimFakeWalk", g_Vars.antiaim_fakewalk, false),
			AntiAimControls("antiAimCrouch", g_Vars.antiaim_crouch, false),
			AntiAimControls("antiAimAirCrouch", g_Vars.antiaim_air_crouch, false),
		};
		static const char* const CONDITION_TITLES[AA_CONDITION_COUNT] = { "STANDING", "MOVING", "IN AIR", "FAKE-WALKING",
			"CROUCHING", "AIR CROUCH" };
		static Control antiAimManual[] = {
			MakeToggle("antiAimManual", "Manual", g_Vars.antiaim.manual),
			BindColor("antiAimManualColor", "Manual colour", g_Vars.antiaim.manual_color),
			MakeToggle("antiAimManualLeft", "Left", manualLeft),
			MakeToggle("antiAimManualBack", "Back", manualBack),
			MakeToggle("antiAimManualRight", "Right", manualRight),
		};
		static Control antiAimDistortion[] = {
			MakeToggle("distort", "Distortion", g_Vars.antiaim.distort),
			MakeToggle("distortManual", "Manual override", g_Vars.antiaim.distort_manual_aa),
			MakeToggle("distortSpin", "Spin", g_Vars.antiaim.distort_spin),
			MakeSlider("distortSpeed", "Speed", g_Vars.antiaim.distort_speed, 1.0f, 10.0f, 1),
			MakeSlider("distortRange", "Range", g_Vars.antiaim.distort_range, 0.0f, 360.0f, 0, DEGREES),
			BindFlags("distortDisablers", "Disable when", { &g_Vars.antiaim.distort_disable_fakewalk,
				&g_Vars.antiaim.distort_disable_run, &g_Vars.antiaim.distort_disable_air }, DISTORT_OFF_OPTIONS),
		};
		static Control antiAimFakeWalk[] = {
			MakeToggle("fakeWalk", "Fake-walk", g_Vars.misc.slow_walk),
			MakeSlider("fakeWalkSpeed", "Fake-walk speed", g_Vars.misc.slow_walk_speed, 4, 14),
		};
		static Control antiAimFakeLag[] = {
			MakeToggle("fakeLagEnabled", "Enabled", g_Vars.fakelag.enabled),
			BindFlags("fakeLagConditions", "Conditions", { &g_Vars.fakelag.when_moving, &g_Vars.fakelag.when_air,
				&g_Vars.fakelag.trigger_shooting, &g_Vars.fakelag.trigger_on_peek, &g_Vars.fakelag.lby_update,
				&g_Vars.fakelag.break_lag_compensation }, LAG_WHEN_OPTIONS),
			MakeDropdown("fakeLagType", "Type", g_Vars.fakelag.choke_type, LAG_TYPE_OPTIONS),
			MakeSlider("fakeLagLimit", "Limit", g_Vars.fakelag.choke, 2, 14, " t"),
			MakeSlider("fakeLagAlternateLimit", "Alternate limit", g_Vars.fakelag.alternative_choke, 2, 14, " t"),
			MakeSlider("fakeLagVariance", "Variance", g_Vars.fakelag.variance, 0.0f, 100.0f, 0, "%"),
		};
		/* Left: the condition picker, that condition's card and its jitter card (Jitter yaw only), fake lag. Right: manual, fake-walk, distortion. */
		constexpr int LEFT = 0, RIGHT = 1;
		static Group antiAim[1 + AA_CONDITION_COUNT * 2 + 4];
		int groupCount = 0;
		antiAim[groupCount++] = { "ANTI-AIM", antiAimMain, IM_ARRAYSIZE(antiAimMain), nullptr, 0, nullptr, 0, LEFT };
		for (int condition = 0; condition < AA_CONDITION_COUNT; ++condition) {
			AntiAimCards& cards = conditionCards[condition];
			antiAim[groupCount++] = { CONDITION_TITLES[condition], cards.main.data(), cards.mainCount, &aaCondition, condition, nullptr, 0, LEFT };
			antiAim[groupCount++] = { "JITTER", cards.jitter.data(), 2, &aaCondition, condition, &conditionStates[condition]->base_yaw, YAW_JITTER, LEFT };
		}
		antiAim[groupCount++] = { "FAKE LAG",   antiAimFakeLag,    IM_ARRAYSIZE(antiAimFakeLag),    nullptr, 0, nullptr, 0, LEFT };
		antiAim[groupCount++] = { "MANUAL",     antiAimManual,     IM_ARRAYSIZE(antiAimManual),     nullptr, 0, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "FAKE-WALK",  antiAimFakeWalk,   IM_ARRAYSIZE(antiAimFakeWalk),   nullptr, 0, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "DISTORTION", antiAimDistortion, IM_ARRAYSIZE(antiAimDistortion), nullptr, 0, nullptr, 0, RIGHT };

		/* ---- Players ---- */

		auto& esp = g_Vars.esp;
		ScanHitsounds();
		static Control playersEsp[] = {
			MakeToggle("espEnabled", "Enabled", esp.esp_enable),
			MakeSlider("espScale", "Text scale", esp.esp_scale, 50, 300, "%"),
			MakeToggle("espDormant", "Dormant", esp.fade_esp),
			MakeToggle("espBox", "Box", esp.box),
			BindColor("espBoxColor", "Box colour", esp.box_color),
			MakeToggle("espOffscreen", "Offscreen", esp.offscren_enabled),
			BindColor("espOffscreenColor", "Offscreen colour", esp.offscreen_color),
			MakeSlider("espOffscreenDistance", "Offscreen distance", esp.offscren_distance, 10.0f, 100.0f, 0, "%"),
			MakeSlider("espOffscreenSize", "Offscreen size", esp.offscren_size, 4.0f, 16.0f, 0, " px"),
			MakeToggle("espName", "Name", esp.name),
			BindColor("espNameColor", "Name colour", esp.name_color),
			MakeToggle("espNameBold", "Bold name", esp.name_bold),
			MakeToggle("espHealth", "Health", esp.health),
			MakeToggle("espHealthOverride", "Health colour override", esp.health_override),
			BindColor("espHealthColor", "Health colour", esp.health_color),
			MakeToggle("espSkeleton", "Skeleton", esp.skeleton),
			BindColor("espSkeletonColor", "Skeleton colour", esp.skeleton_color),
			MakeToggle("espHitSkeleton", "On-shot skeleton", esp.hitskeleton),
			BindColor("espHitSkeletonColor", "On-shot skeleton colour", esp.hitskeleton_color),
			MakeSlider("espHitSkeletonTime", "On-shot skeleton duration", esp.hitskeleton_time, 0.5f, 10.0f, 1, "s"),
			MakeToggle("espAmmo", "Ammo", esp.draw_ammo_bar),
			BindColor("espAmmoColor", "Ammo colour", esp.ammo_color),
			MakeToggle("espLbyTimer", "LBY timer", esp.draw_lby_bar),
			BindColor("espLbyTimerColor", "LBY timer colour", esp.lby_color),
			MakeToggle("espWeapon", "Weapon", esp.weapon),
			BindColor("espWeaponColor", "Weapon colour", esp.weapon_color),
			MakeToggle("espWeaponIcon", "Weapon icon", esp.weapon_icon),
			BindColor("espWeaponIconColor", "Weapon icon colour", esp.weapon_icon_color),
			BindFlags("espFlags", "Flags", { &esp.draw_scoped, &esp.draw_flashed, &esp.draw_money, &esp.draw_armor,
				&esp.draw_bombc4, &esp.draw_defusing, &esp.draw_distance, &esp.draw_grenade_pin, &esp.draw_resolver, &esp.draw_lethal, &esp.draw_hitchance,
				&esp.draw_fake }, FLAG_OPTIONS),
		};
		static Control playersHits[] = {
			BindFlags("hitmarkers", "Hitmarkers", { &esp.visualize_hitmarker_world, &esp.vizualize_hitmarker }, HITMARKER_OPTIONS),
			MakeToggle("hitsound", "Hitsound", g_Vars.misc.hitsound),
			MakeDropdown("hitsoundType", "Hitsound type", g_Vars.misc.hitsound_type, HITSOUND_OPTIONS),
			{ ControlType::Dropdown, "hitsoundCustom", "Custom hitsound", &g_Vars.misc.hitsound_custom,
				hitsoundOptions.data(), static_cast<int>(hitsoundOptions.size()) },
			MakeSlider("hitsoundVolume", "Sound volume", g_Vars.misc.hitsound_volume, 1.0f, 100.0f, 0, "%"),
			MakeAction("hitsoundRefresh", "Refresh sounds", ScanHitsounds),
		};
		hitsoundControl = &playersHits[3];

		static Control playersEnemyChams[] = {
			MakeToggle("enemyChams", "Enemy chams", esp.chams_enemy),
			MakeToggle("enemyChamsVisible", "Visible chams", esp.enemy_chams_vis),
			BindColor("enemyChamsVisibleColor", "Visible colour", esp.enemy_chams_color_vis),
			MakeToggle("enemyChamsHidden", "Behind wall chams", esp.enemy_chams_xqz),
			BindColor("enemyChamsHiddenColor", "Behind wall colour", esp.enemy_chams_color_xqz),
			MakeDropdown("enemyChamsMaterial", "Material", esp.enemy_chams_mat, SHINY_MAT_OPTIONS),
			MakeSlider("enemyPearlescence", "Pearlescence (shiny)", esp.chams_enemy_pearlescence, 0.0f, 100.0f, 0),
			BindColor("enemyPearlescenceColor", "Pearlescence colour", esp.chams_enemy_pearlescence_color),
			MakeSlider("enemyShine", "Shine (shiny)", esp.chams_enemy_shine, 0.0f, 100.0f, 0),
		};
		static Control playersEnemyGlow[] = {
			MakeToggle("enemyGlow", "Glow", esp.glow_enemy),
			BindColor("enemyGlowColor", "Glow colour", esp.glow_enemy_color),
			MakeDropdown("glowStyle", "Glow style", esp.glow_type, GLOW_STYLE_OPTIONS),
			MakeToggle("enemyOutline", "Add glow", esp.chams_enemy_outline),
			BindColor("enemyOutlineColor", "Add glow colour", esp.chams_enemy_outline_color),
			MakeToggle("enemyOutlineWireframe", "Wireframe", esp.chams_enemy_outline_wireframe),
			MakeSlider("enemyOutlineStrength", "Glow strength", esp.chams_enemy_outline_value, 1.0f, 100.0f, 0),
		};
		static Control playersLocal[] = {
			MakeToggle("localGlow", "Local glow", esp.glow_local),
			BindColor("localGlowColor", "Local glow colour", esp.glow_local_color),
			MakeToggle("localChams", "Local chams", esp.chams_local),
			BindColor("localChamsColor", "Local chams colour", esp.chams_local_color),
			MakeDropdown("localChamsMaterial", "Material", esp.chams_local_mat, SHINY_MAT_OPTIONS),
			MakeSlider("localPearlescence", "Pearlescence (shiny)", esp.chams_local_pearlescence, 0.0f, 100.0f, 0),
			BindColor("localPearlescenceColor", "Pearlescence colour", esp.chams_local_pearlescence_color),
			MakeSlider("localShine", "Shine (shiny)", esp.chams_local_shine, 0.0f, 100.0f, 0),
			MakeToggle("localOutline", "Add glow", esp.chams_local_outline),
			BindColor("localOutlineColor", "Add glow colour", esp.chams_local_outline_color),
			MakeToggle("localOutlineWireframe", "Wireframe", esp.chams_local_outline_wireframe),
			MakeSlider("localOutlineStrength", "Glow strength", esp.chams_local_outline_value, 1.0f, 100.0f, 0),
			MakeToggle("scopeTransparency", "Transparency in scope", esp.blur_in_scoped),
			MakeSlider("scopeTransparencyValue", "Transparency", esp.blur_in_scoped_value, 0.0f, 100.0f, 0, "%"),
		};
		static Control playersGhost[] = {
			MakeToggle("ghostChams", "Ghost chams (third person)", esp.chams_ghost),
			MakeDropdown("ghostChamsMode", "Ghost shows", esp.chams_ghost_mode, GHOST_MODE_OPTIONS),
			BindColor("ghostChamsColor", "Ghost colour", esp.chams_desync_color),
			MakeDropdown("ghostChamsMaterial", "Ghost material", esp.chams_desync_mat, SHINY_MAT_OPTIONS),
			MakeToggle("ghostOutline", "Ghost add glow", esp.chams_ghost_outline),
			BindColor("ghostOutlineColor", "Ghost glow colour", esp.chams_ghost_outline_color),
			MakeToggle("ghostOutlineWireframe", "Ghost wireframe", esp.chams_ghost_outline_wireframe),
			MakeSlider("ghostOutlineStrength", "Ghost glow strength", esp.chams_ghost_outline_value, 1.0f, 100.0f, 0),
		};
		static Control playersHistory[] = {
			MakeToggle("historyChams", "Backtrack chams", esp.chams_history),
			BindColor("historyChamsColor", "Backtrack chams colour", esp.chams_history_color),
			MakeDropdown("historyChamsMaterial", "Backtrack chams material", esp.chams_history_mat, MATERIAL_OPTIONS),
			MakeToggle("shotChams", "Shot chams", esp.hitmatrix),
			BindColor("shotChamsColor", "Shot chams colour", esp.hitmatrix_color),
			MakeSlider("shotChamsTime", "Expire time", esp.hitmatrix_time, 1.0f, 10.0f, 0, " s"),
			MakeToggle("shotCapsules", "Shot capsules", esp.draw_hitboxes),
			BindColor("shotCapsulesColor", "Shot capsules colour", esp.hitboxes_color),
		};
		static Control playersWeapon[] = {
			MakeToggle("weaponChams", "Weapon chams", esp.chams_weapon),
			BindColor("weaponChamsColor", "Weapon colour", esp.weapon_chams_color),
			MakeDropdown("weaponChamsMaterial", "Weapon material", esp.weapon_chams_mat, MATERIAL_OPTIONS),
			MakeToggle("weaponOutline", "Weapon add glow", esp.chams_weapon_outline),
			BindColor("weaponOutlineColor", "Weapon glow colour", esp.chams_weapon_outline_color),
			MakeToggle("weaponOutlineWireframe", "Weapon wireframe", esp.chams_weapon_outline_wireframe),
			MakeSlider("weaponOutlineStrength", "Weapon glow strength", esp.chams_weapon_outline_value, 1.0f, 100.0f, 0),
		};
		static Control playersHands[] = {
			MakeToggle("handChams", "Hand chams", esp.chams_hands),
			BindColor("handChamsColor", "Hand colour", esp.hands_chams_color),
			MakeDropdown("handChamsMaterial", "Hand material", esp.hands_chams_mat, MATERIAL_OPTIONS),
			MakeToggle("handOutline", "Hand add glow", esp.chams_hands_outline),
			BindColor("handOutlineColor", "Hand glow colour", esp.chams_hands_outline_color),
			MakeToggle("handOutlineWireframe", "Hand wireframe", esp.chams_hands_outline_wireframe),
			MakeSlider("handOutlineStrength", "Hand glow strength", esp.chams_hands_outline_value, 1.0f, 100.0f, 0),
		};
		static Control playersAttachments[] = {
			MakeToggle("attachmentChams", "Attachment chams", esp.chams_attachments),
			BindColor("attachmentChamsColor", "Attachment colour", esp.attachments_chams_color),
			MakeDropdown("attachmentChamsMaterial", "Attachment material", esp.attachments_chams_mat, MATERIAL_OPTIONS),
			MakeToggle("attachmentOutline", "Attachment add glow", esp.chams_attachments_outline),
			BindColor("attachmentOutlineColor", "Attachment glow colour", esp.chams_attachments_outline_color),
			MakeToggle("attachmentOutlineWireframe", "Attachment wireframe", esp.chams_attachments_outline_wireframe),
			MakeSlider("attachmentOutlineStrength", "Attachment glow strength", esp.chams_attachments_outline_value, 1.0f, 100.0f, 0),
		};
		static Group players[] = {
			{ "ESP",          playersEsp,         IM_ARRAYSIZE(playersEsp) },
			{ "HITS",         playersHits,        IM_ARRAYSIZE(playersHits) },
			{ "ENEMY CHAMS",  playersEnemyChams,  IM_ARRAYSIZE(playersEnemyChams) },
			{ "ENEMY GLOW",   playersEnemyGlow,   IM_ARRAYSIZE(playersEnemyGlow) },
			{ "LOCAL",        playersLocal,       IM_ARRAYSIZE(playersLocal) },
			{ "FAKE GHOST",   playersGhost,       IM_ARRAYSIZE(playersGhost) },
			{ "HISTORY",      playersHistory,     IM_ARRAYSIZE(playersHistory) },
			{ "WEAPON",       playersWeapon,      IM_ARRAYSIZE(playersWeapon) },
			{ "HANDS",        playersHands,       IM_ARRAYSIZE(playersHands) },
			{ "ATTACHMENTS",  playersAttachments, IM_ARRAYSIZE(playersAttachments) },
		};

		/* ---- World ---- */

		static Control worldMap[] = {
			Transient(MakeToggle("worldOwnMap", maps::label, maps::own)),
		};
		static Control worldLook[] = {
			BindFlags("worldAdjustment", "World adjustment", { &esp.night_mode, &esp.fullbright, &esp.skybox }, WORLD_ADJ_OPTIONS),
			MakeSlider("worldBrightness", "World brightness", esp.world_adjustement_value, 1.0f, 100.0f, 0, "%"),
			MakeSlider("propBrightness", "Prop brightness", esp.prop_adjustement_value, 1.0f, 100.0f, 0, "%"),
			BindColor("worldColor", "World colour", esp.world_color),
			BindColor("propColor", "Prop colour", esp.prop_color),
			MakeSlider("propTransparency", "Prop transparency", esp.transparent_props, 0.0f, 100.0f, 0, "%"),
			MakeDropdown("skyboxChanger", "Skybox changer", esp.sky_changer, SKYBOX_OPTIONS),
			BindColor("skyboxColor", "Skybox colour", esp.skybox_modulation),
			MakeToggle("ambientLighting", "Ambient lighting", esp.ambient_ligtning),
			BindColor("ambientLightingColor", "Ambient lighting colour", esp.ambient_ligtning_color),
		};
		static Control worldFog[] = {
			MakeToggle("fogOverride", "Override fog", esp.fog_effect),
			MakeSlider("fogStart", "Start", esp.fog_start, 0, 5000, " u"),
			MakeSlider("fogEnd", "End", esp.fog_distance, 0, 10000, " u"),
			MakeSlider("fogDensity", "Thickness", esp.fog_density, 0.0f, 100.0f, 0, "%"),
			BindColor("fogColor", "Fog colour", esp.fog_color),
		};
		static Control worldShadows[] = {
			MakeToggle("shadowOverride", "Override shadows", esp.shadow_override),
			MakeSlider("shadowPitch", "Sun height", esp.shadow_pitch, 0.0f, 90.0f, 0, DEGREES),
			MakeSlider("shadowYaw", "Sun direction", esp.shadow_yaw, 0.0f, 360.0f, 0, DEGREES),
			MakeSlider("shadowDistance", "Shadow distance", esp.shadow_distance, 0.0f, 3000.0f, 0, " u"),
		};
		static Control worldRemovals[] = {
			BindFlags("removals", "Removals", { &esp.remove_smoke, &esp.remove_flash, &esp.remove_scope, &esp.remove_scope_zoom,
				&esp.remove_scope_blur, &esp.remove_recoil_shake, &esp.remove_recoil_punch, &esp.remove_bob }, REMOVAL_OPTIONS),
			MakeDropdown("scopeEffectType", "Scope effect type", esp.remove_scope_type, SCOPE_TYPE_OPTIONS),
			MakeToggle("removeSleeves", "Remove sleeve rendering", esp.remove_sleeves),
			MakeToggle("disablePostProcessing", "Disable post processing", esp.remove_post_proccesing),
			MakeToggle("skipOcclusion", "Skip occlusion", esp.skip_occulusion),
		};
		static Control worldEsp[] = {
			MakeToggle("bomb", "Bomb", esp.draw_c4_bar),
			BindColor("bombColor", "Bomb colour", esp.c4_color),
			BindFlags("droppedWeapons", "Dropped weapons", { &esp.dropped_weapons, &esp.dropped_weapons_ammo }, DROPPED_OPTIONS),
			BindColor("droppedWeaponsColor", "Dropped weapons colour", esp.dropped_weapons_color),
			MakeToggle("grenades", "Grenades", esp.nades),
			MakeToggle("grenadePrediction", "Grenade prediction", esp.NadePred),
			MakeToggle("grenadeWarning", "Grenade warning", esp.nade_warning),
			MakeToggle("bulletTracers", "Bullet tracers", esp.beam_enabled),
			MakeDropdown("bulletTracersType", "Bullet tracers type", esp.beam_type, TRACER_OPTIONS),
			BindColor("bulletTracersColor", "Bullet tracers colour", esp.beam_color),
			MakeToggle("clientImpacts", "Client bullet impacts", g_Vars.misc.impacts_spoof),
			BindColor("clientImpactsColor", "Client impacts colour", esp.client_impacts),
			MakeToggle("serverImpacts", "Server bullet impacts", g_Vars.misc.server_impacts_spoof),
			BindColor("serverImpactsColor", "Server impacts colour", esp.server_impacts),
			MakeToggle("taserRange", "Taser range", esp.zeus_distance),
			BindColor("taserRangeColor", "Taser range colour", esp.zeus_distance_color),
		};
		static Control worldView[] = {
			MakeSlider("overrideFov", "Override FOV", esp.world_fov, 0.0f, 200.0f, 0, DEGREES),
			MakeSlider("viewModelFov", "Override viewmodel FOV", g_Vars.misc.viewmodel_fov, 0.0f, 200.0f, 0, DEGREES),
			MakeToggle("aspectRatio", "Aspect ratio", esp.aspect_ratio),
			MakeSlider("aspectRatioValue", "Aspect ratio value", esp.aspect_ratio_value, 0.02f, 5.0f, 2),
			MakeToggle("thirdPerson", "Third person", g_Vars.misc.third_person),
			MakeToggle("thirdPersonGrenade", "Disable on grenade", g_Vars.misc.third_person_on_grenade),
			MakeSlider("thirdPersonDistance", "Distance", g_Vars.misc.third_person_dist, 0.0f, 250.0f, 0),
		};
		static Control worldScreen[] = {
			MakeToggle("preserveKillfeed", "Preserve killfeed", esp.preserve_killfeed),
			MakeToggle("visualizeDamage", "Visualize damage", esp.visualize_damage),
			MakeToggle("keybindList", "Keybind list", settings.screenKeybinds),
			MakeToggle("spectatorList", "Spectator list", esp.spec_window_enabled),
			MakeToggle("radar", "Radar", g_Vars.misc.ingame_radar),
			MakeToggle("penetrationCrosshair", "Penetration crosshair", esp.autowall_crosshair),
			MakeToggle("forceCrosshair", "Force crosshair", esp.force_sniper_crosshair),
		};
		static Group world[] = {
			{ "MAP",        worldMap,      IM_ARRAYSIZE(worldMap) },
			{ "WORLD",      worldLook,     IM_ARRAYSIZE(worldLook) },
			{ "FOG",        worldFog,      IM_ARRAYSIZE(worldFog) },
			{ "SHADOWS",    worldShadows,  IM_ARRAYSIZE(worldShadows) },
			{ "REMOVALS",   worldRemovals, IM_ARRAYSIZE(worldRemovals) },
			{ "WORLD ESP",  worldEsp,      IM_ARRAYSIZE(worldEsp) },
			{ "VIEW",       worldView,     IM_ARRAYSIZE(worldView) },
			{ "SCREEN",     worldScreen,   IM_ARRAYSIZE(worldScreen) },
		};

		/* ---- Misc ---- */

		auto& misc = g_Vars.misc;
		static Control miscMovement[] = {
			MakeToggle("autoJump", "Auto jump", misc.autojump),
			MakeToggle("autoStrafer", "Auto strafe", misc.autostrafer),
			MakeToggle("directionalStrafe", "Directional strafe", misc.autostrafer_wasd),
			MakeToggle("avoidWalls", "Avoid walls", misc.avoid_walls),
			MakeSlider("avoidWallsSmooth", "Avoid walls smoothness", misc.avoid_walls_smooth, 0, 100, "%"),
			MakeToggle("moveExploit", "Move exploit", misc.move_exploit),
			MakeToggle("autoPeek", "Auto peek", misc.autopeek),
			MakeToggle("autoPeekVisualise", "Auto peek visualise", misc.autopeek_visualise),
			BindColor("autoPeekColor", "Auto peek colour", misc.autopeek_color),
			MakeToggle("instantStop", "Instant stop in air", misc.instant_stop),
			MakeToggle("edgeJump", "Edge jump", misc.edgejump),
			MakeToggle("airJump", "Air jump (needs double tap)", misc.air_jump),
			MakeToggle("fastStop", "Fast stop", misc.quickstop),
			MakeToggle("accurateWalk", "Accurate walk", misc.accurate_walk),
			MakeToggle("slideWalk", "Slide walk", misc.slide_walk),
			MakeToggle("infiniteStamina", "Infinite stamina", misc.fastduck),
		};
		static Control miscGeneral[] = {
			MakeToggle("moneyRevealer", "Money revealer", misc.money_revealer),
			MakeToggle("unlockInventory", "Unlock inventory", misc.unlock_inventory),
			MakeToggle("autoAccept", "Auto accept", misc.auto_accept),
			MakeToggle("clanTag", "Clan tag", misc.clantag_changer),
			MakeToggle("watermark", "Watermark", settings.screenWatermark),
			BindFlags("indicators", "Indicators", { &esp.indicator_exploits, &esp.indicator_dmg, &esp.indicator_baim,
				&esp.indicator_lby, &esp.indicator_breaklc, &esp.indicator_side, &esp.indicator_bomb }, INDICATOR_OPTIONS),
			BindFlags("notifications", "Notifications", { &esp.event_bomb, &esp.event_dmg, &esp.event_harm,
				&esp.event_buy, &esp.event_resolver }, EVENT_OPTIONS),
			MakeToggle("overrideLogColor", "Override log colour", misc.print_color),
			BindColor("logColor", "Log colour", misc.log_color),
			MakeToggle("resolverDebug", "Resolver debug log", misc.resolver_debug),
		};
		static Control miscBuyBot[] = {
			MakeToggle("buyBot", "Buy bot", misc.autobuy_enabled),
			MakeDropdown("buyBotPrimary", "Primary weapon", misc.autobuy_first_weapon, PRIMARY_OPTIONS),
			MakeDropdown("buyBotSecondary", "Secondary weapon", misc.autobuy_second_weapon, SECONDARY_OPTIONS),
			BindFlags("buyBotUtility", "Utility", { &misc.autobuy_armor, &misc.autobuy_flashbang, &misc.autobuy_hegrenade,
				&misc.autobuy_molotovgrenade, &misc.autobuy_smokegreanade, &misc.autobuy_decoy, &misc.autobuy_zeus,
				&misc.autobuy_defusekit }, UTILITY_OPTIONS),
		};
		static Control miscMenu[] = {
			MakeDropdown("menuKey", "Panel key", settings.menuKey, MENU_KEY_OPTIONS),
		};
		// the editor works on the lineup you stand on and aim nearest to
		auto& nadeEditor = nade::GetEditor();
		static Control miscNades[] = {
			MakeToggle("nadeHelper", "Nade helper", misc.nade_helper),
			MakeToggle("nadeAssist", "Auto throw", misc.nade_assist),
			MakeToggle("nadeRecord", "Record throws", misc.nade_record),
			MakeAction("nadeImport", "Import v3_helper.data", nade::ImportOtc),
			// the editor rows below show the lineup you stand on; saved in a config, loading it wrote stale values over that lineup
			Transient(MakeText("nadeName", "Name", nadeEditor.name)),
			MakeAction("nadeRename", "Rename this lineup", nade::RenameSelected),
			Transient(MakeSlider("nadePitch", "Pitch", nadeEditor.pitch, -89.0f, 89.0f, 2)),
			Transient(MakeSlider("nadeYaw", "Yaw", nadeEditor.yaw, -180.0f, 180.0f, 2)),
			Transient(MakeDropdown("nadeClick", "Throw with", nadeEditor.click, NADE_CLICK_OPTIONS)),
			Transient(MakeSlider("nadeRunTicks", "Run before throw", nadeEditor.runTicks, 0, 64, " ticks")),
			Transient(MakeDropdown("nadeRunDir", "Run direction", nadeEditor.runDir, NADE_RUN_OPTIONS)),
			Transient(MakeToggle("nadeJump", "Jump", nadeEditor.jump)),
			Transient(MakeSlider("nadeJumpTicks", "Throw after jump", nadeEditor.jumpTicks, 0, 32, " ticks")),
			Transient(MakeToggle("nadeDuck", "Crouch", nadeEditor.duck)),
			MakeAction("nadeMoveHere", "Set to my spot and aim", nade::MoveSelectedHere),
			MakeAction("nadeDelete", "Delete this lineup", nade::DeleteSelected),
		};
		static Group miscTab[] = {
			{ "MOVEMENT", miscMovement, IM_ARRAYSIZE(miscMovement) },
			{ "NADE HELPER", miscNades, IM_ARRAYSIZE(miscNades) },
			{ "GENERAL",  miscGeneral,  IM_ARRAYSIZE(miscGeneral) },
			{ "BUY BOT",  miscBuyBot,   IM_ARRAYSIZE(miscBuyBot) },
			{ "MENU",     miscMenu,     IM_ARRAYSIZE(miscMenu) },
		};

		/* ---- Style ---- */

		static Control styleTheme[] = {
			MakeColor("accentColor", "Theme colour", settings.accentColor),
			MakeToggle("styleBlur", "Blur behind menu", settings.styleBlur),
		};
		static Control styleShadow[] = {
			MakeColor("styleShadowColor", "Shadow colour", settings.styleShadowColor),
			MakeSlider("styleShadowStrength", "Shadow strength", settings.styleShadowStrength, 0, 200, "%"),
			MakeSlider("styleShadowSize", "Shadow size", settings.styleShadowSize, 0, 96, " px"),
		};
		static Control styleSidebar[] = {
			MakeSlider("styleIconOpacity", "Icon opacity", settings.styleIconOpacity, 0, 100, "%"),
		};
		static Control styleRounding[] = {
			MakeSlider("stylePanelRadius", "Panel corners", settings.stylePanelRadius, 0, 16, " px"),
			MakeSlider("styleCardRadius", "Card corners", settings.styleCardRadius, 0, 16, " px"),
			MakeSlider("styleButtonRadius", "Button corners", settings.styleButtonRadius, 0, 16, " px"),
		};
		static Control styleScale[] = {
			MakeDropdown("menuScale", "Menu scale", menuScaleChoice, MENU_SCALE_OPTIONS),
		};
		static Control styleBranding[] = {
			MakeText("menuName", "Menu name", settings.menuName),
			MakeDropdown("menuLogo", "Logo", settings.menuLogo, skins::PLACEHOLDER),
			MakeAction("menuLogoRefresh", "Refresh logos", logos::Scan),
		};
		logos::row = &styleBranding[1];
		logos::Scan();
		static Control styleActions[] = {
			MakeAction("styleReset", "Reset to defaults", ResetStyleDefaults),
		};
		static Group style[] = {
			{ "THEME",    styleTheme,    IM_ARRAYSIZE(styleTheme) },
			{ "SHADOW",   styleShadow,   IM_ARRAYSIZE(styleShadow) },
			{ "SIDEBAR",  styleSidebar,  IM_ARRAYSIZE(styleSidebar) },
			{ "ROUNDING", styleRounding, IM_ARRAYSIZE(styleRounding) },
			{ "SCALE",    styleScale,    IM_ARRAYSIZE(styleScale) },
			{ "BRANDING", styleBranding, IM_ARRAYSIZE(styleBranding) },
			{ "DEFAULTS", styleActions,  IM_ARRAYSIZE(styleActions) },
		};

		static Control skinsGeneral[] = {
			Transient(MakeToggle("skinChanger", "Skin changer", skins::active)),
			Transient(MakeDropdown("skinKnife", "Knife", skins::knife, skins::PLACEHOLDER)),
		};
		static Control skinsItem[] = {
			Transient(MakeDropdown("skinWeapon", "Weapon", skins::weapon, skins::PLACEHOLDER)),
			Transient(MakeToggle("skinEnabled", "Custom skin", skins::enabled)),
			Transient(MakeDropdown("skinKit", "Skin", skins::kit, skins::PLACEHOLDER)),
			Transient(MakeSlider("skinWear", "Wear", skins::wear, 0.0f, 1.0f, 2)),
			Transient(MakeSlider("skinSeed", "Pattern seed", skins::seed, 0, 1000)),
			Transient(MakeSlider("skinStatTrak", "StatTrak (0 = off)", skins::statTrak, 0, 9999)),
		};
		skins::knifeRow = &skinsGeneral[1];
		skins::weaponRow = &skinsItem[0];
		skins::kitRow = &skinsItem[2];
		static Group skinsTab[] = {
			{ "SKINS",       skinsGeneral, IM_ARRAYSIZE(skinsGeneral) },
			{ "WEAPON SKIN", skinsItem,    IM_ARRAYSIZE(skinsItem) },
		};

		// no Braces or List icon: those ask menu.cpp for the script and player list panes
		static Tab tabs[] = {
			{ "Rage",     rage,     IM_ARRAYSIZE(rage),     TabIcon::Crosshair },
			{ "Weapons",  weapons,  IM_ARRAYSIZE(weapons),  TabIcon::Rifle },
			{ "Anti-aim", antiAim,  IM_ARRAYSIZE(antiAim),  TabIcon::Compass },
			{ "Players",  players,  IM_ARRAYSIZE(players),  TabIcon::Person },
			{ "World",    world,    IM_ARRAYSIZE(world),    TabIcon::Globe },
			{ "Skins",    skinsTab, IM_ARRAYSIZE(skinsTab), TabIcon::Crate },
			{ "Misc",     miscTab,  IM_ARRAYSIZE(miscTab),  TabIcon::Sliders },
			{ "Style",    style,    IM_ARRAYSIZE(style),    TabIcon::Droplet },
		};

		static Category categories[] = {
			{ "Aimbot",        tabs + 0, 3 },
			{ "Visuals",       tabs + 3, 3 },
			{ "Miscellaneous", tabs + 6, 2 },
		};

		tabTable = tabs;
		tabCount = IM_ARRAYSIZE(tabs);
		categoryTable = categories;
		categoryCount = IM_ARRAYSIZE(categories);
	}

	const Category* Categories(int& outCount)
	{
		outCount = categoryCount;
		return categoryTable;
	}

	const Tab* Tabs(int& outCount)
	{
		outCount = tabCount;
		return tabTable;
	}

	float MenuScale()
	{
		return 1.0f + 0.25f * menuScaleChoice;
	}

	void SyncToCheat()
	{
		if (menu::UnloadRequested())
			g_Vars.globals.hackUnload = true;
		skins::Sync();
		logos::Sync();
		maps::Sync();
		for (const ColorBinding& binding : colorBindings)
			*binding.target = ToFloatColor(ResolveColor(binding.value));

		for (const FlagsBinding& binding : flagsBindings)
			for (size_t bit = 0; bit < binding.targets.size(); ++bit)
				*binding.targets[bit] = (binding.mask >> bit) & 1;

		// each feature runs on "feature && its KeyBind_t"; the row's own hotkey now drives the feature
		const std::pair<bool*, KeyBind_t*> keyedFeatures[] = {
			{ &g_Vars.rage.enabled, &g_Vars.rage.key },
			{ &g_Vars.misc.extended_backtrack, &g_Vars.misc.extended_backtrack_key },
			{ &g_Vars.rage.exploit, &g_Vars.rage.double_tap_bind },
			{ &g_Vars.antiaim.annihilator, &g_Vars.antiaim.annihilator_bind },
			{ &g_Vars.misc.slow_walk, &g_Vars.misc.slow_walk_bind },
			{ &g_Vars.misc.third_person, &g_Vars.misc.third_person_bind },
			{ &g_Vars.misc.move_exploit, &g_Vars.misc.move_exploit_key },
			{ &g_Vars.misc.autopeek, &g_Vars.misc.autopeek_bind },
			{ &g_Vars.misc.nade_assist, &g_Vars.misc.nade_assist_bind },
			{ &g_Vars.misc.edgejump, &g_Vars.misc.edgejump_bind },
			{ &g_Vars.misc.air_jump, &g_Vars.misc.air_jump_bind },
			{ &g_Vars.misc.instant_stop, &g_Vars.misc.instant_stop_key }, // its old key flag was never set any more
		};
		for (const auto& [feature, bind] : keyedFeatures)
			bind->enabled = *feature;

		// dropdown Off/Left/Back/Right -> the cheat's -1/0/1/2
		// one direction at a time: the row just switched on (by its key or a click) turns the other two off
		static bool wasLeft = false, wasBack = false, wasRight = false;
		if (manualLeft && !wasLeft)
			manualBack = manualRight = false;
		else if (manualBack && !wasBack)
			manualLeft = manualRight = false;
		else if (manualRight && !wasRight)
			manualLeft = manualBack = false;
		wasLeft = manualLeft, wasBack = manualBack, wasRight = manualRight;

		// the cheat's -1 off / 0 left / 1 back / 2 right; the Manual toggle gates it
		const int direction = manualLeft ? 0 : manualBack ? 1 : manualRight ? 2 : -1;
		g_Vars.globals.manual_aa = g_Vars.antiaim.manual ? direction : -1;

		if (liveSettings)
			g_Vars.menu.ascent = ToFloatColor(ResolveColor(liveSettings->accentColor));

		// values Pastedora's old menu forced every frame
		g_Vars.esp.team_check = true;
		g_Vars.fakelag.trigger_duck = false;
		g_Vars.fakelag.trigger_weapon_activity = false;
		g_Vars.fakelag.trigger_reloading = false;
		g_Vars.fakelag.trigger_land = true;
		g_Vars.misc.chat_spammer = false;
		if (g_Vars.esp.preserve_killfeed)
			g_Vars.esp.preserve_killfeed_time = 300.0f;
	}
}
