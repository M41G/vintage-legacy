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
#include "skins.hpp"
#include "host.hpp"
#include "../SDK/CVariables.hpp"
#include "../source.hpp"
#include "../Features/Visuals/NadeHelper.hpp"
#include "../Features/Visuals/ShownModelMath.hpp"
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
		const char* const DEBUG_OUTPUT_OPTIONS[] = { "Console", "Log files" }; // bit order = misc.debug_output

		const char* const PITCH_OPTIONS[]       = { "Off", "Down", "Up", "Zero", "Half down", "Auto" };
		const char* const AA_CONDITION_OPTIONS[] = { "Global", "Moving", "In air", "Fake-walking", "Crouching", "Air crouch" };
		constexpr int AA_CONDITION_COUNT = IM_ARRAYSIZE(AA_CONDITION_OPTIONS);
		const char* const FAKE_YAW_OPTIONS[]    = { "Off", "Opposite", "Opposite, wobbling", "Freestand (exposed)" };
		const char* const DISTORT_MODE_OPTIONS[] = { "Off", "Sway", "Hop", "Dodge" };
		const char* const BODY_AIM_OPTIONS[]    = { "In air", "Yaw is a guess", "After a miss" };
		const char* const AUTOSCOPE_OPTIONS[]   = { "Standing", "Moving", "Crouching", "In air" };
		const char* const LAG_WHEN_OPTIONS[]    = { "Moving", "In air", "On shot", "On peek", "LBY update", "Break LC" };
		const char* const LAG_TYPE_OPTIONS[]    = { "Maximum", "Dynamic", "Fluctuate" };

		const char* const FLAG_OPTIONS[]        = { "Zoom", "Flashed", "Money", "Kevlar", "Bomb", "Defusing", "Distance", "Grenade pin", "Resolver mode", "Lethal", "Hit chance" };
		const char* const HITMARKER_OPTIONS[]   = { "World", "Screen" };
		const char* const HITSOUND_OPTIONS[]    = { "Default", "Custom" };
		// indices match CChams' ChamsMaterials; Shiny is the one with rows of its own (ChamsControls)
		const char* const MATERIAL_OPTIONS[]    = { "Off", "Flat", "Material", "Ghost", "Outline", "Shiny", "Metallic", "Crystal" };
		const char* const SHINY_MAT_OPTIONS[]   = { "Off", "Flat", "Material", "Ghost", "Outline", "Shiny", "Metallic", "Crystal" };
		const char* const ANIMATED_OPTIONS[]    = { "Off", "Tazer beam", "Phone cable", "Hemisphere", "Bendy beam", "Metal fence", "Ring wave", "Star" }; // 1 + CChams' ANIMATED_TEXTURES
		const char* const GLOW_STYLE_OPTIONS[]  = { "Default", "Rim pulse", "Edge", "Edge pulse" };
		const char* const GHOST_MODE_OPTIONS[]  = { "Fake (sent yaw)", "LBY" };
		const char* const LEG_SLIDE_OPTIONS[]   = { "Off", "Forward", "Backwards" }; // LooksMath::LegSlide
		// "Default", the CTs, then the Ts: the order of ShownModelMath::MODELS
		const char* const AGENT_OPTIONS[]       = { "Default",
			"FBI", "FBI A", "FBI B", "FBI C", "FBI D",
			"GIGN", "GIGN A", "GIGN B", "GIGN C", "GIGN D",
			"GSG-9", "GSG-9 A", "GSG-9 B", "GSG-9 C", "GSG-9 D",
			"IDF", "IDF B", "IDF C", "IDF D", "IDF E", "IDF F",
			"SAS", "SAS A", "SAS B", "SAS C", "SAS D", "SAS E",
			"SEAL Team 6", "SEAL Team 6 A", "SEAL Team 6 B", "SEAL Team 6 C", "SEAL Team 6 D",
			"SWAT", "SWAT A", "SWAT B", "SWAT C", "SWAT D",
			"CT Heavy",
			"Anarchist", "Anarchist A", "Anarchist B", "Anarchist C", "Anarchist D",
			"Balkan A", "Balkan B", "Balkan C", "Balkan D", "Balkan E",
			"Elite Crew A", "Elite Crew B", "Elite Crew C", "Elite Crew D", "Elite Crew E",
			"Phoenix", "Phoenix A", "Phoenix B", "Phoenix C", "Phoenix D", "Phoenix Heavy",
			"Pirate", "Pirate A", "Pirate B", "Pirate C", "Pirate D",
			"Professional", "Professional 1", "Professional 2", "Professional 3", "Professional 4",
			"Separatist", "Separatist A", "Separatist B", "Separatist C", "Separatist D" };
		static_assert(IM_ARRAYSIZE(AGENT_OPTIONS) == ShownModelMath::MODEL_COUNT);

		const char* const DROPPED_OPTIONS[]     = { "Text", "Ammo" };
		const char* const WORLD_ADJ_OPTIONS[]   = { "Nightmode", "Fullbright" };
		const char* const WEATHER_OPTIONS[]     = { "Off", "Rain", "Snow" }; // WeatherController maps these to particle types
		const char* const SKYBOX_OPTIONS[]      = { "Default", "cs_baggage_skybox_", "cs_tibet", "embassy", "italy", "jungle", "nukeblank", "office",
			"sky_csgo_cloudy01", "sky_csgo_night02", "sky_csgo_night02b", "sky_dust", "sky_venice", "vertigo", "vietnam", "sky_descent" };
		const char* const REMOVAL_OPTIONS[]     = { "Smoke", "Flashbang", "Scope", "Scope zoom", "Scope blur", "Recoil shake", "Recoil punch", "View bob" };
		const char* const SCOPE_TYPE_OPTIONS[]  = { "Static", "Gradient lines" };
		const char* const TRACER_OPTIONS[]      = { "Line", "Beam" };
		const char* const RAGDOLL_OPTIONS[]     = { "Normal", "Disabled", "Zero gravity", "Launch to space" };

		const char* const PRIMARY_OPTIONS[]     = { "None", "SCAR-20 / G3SG1", "SSG-08", "AWP" };
		const char* const SECONDARY_OPTIONS[]   = { "None", "Dualies", "Desert Eagle / R8 Revolver" };
		const char* const UTILITY_OPTIONS[]     = { "Armor", "Flashbang", "HE grenade", "Molotov", "Smoke", "Decoy", "Taser", "Defuse kit" };
		const char* const NADE_STYLE_OPTIONS[]  = { "Stand", "Jump", "Run", "Run + jump", "Recorded movement" }; // bit 0 jump, bit 1 run (nade::Editor::style)
		const char* const INDICATOR_OPTIONS[]   = { "Exploits", "Damage override", "Prefer baim", "LBY", "LC", "Manual direction", "Bomb" };
		const char* const MENU_SCALE_OPTIONS[]  = { "100%", "125%", "150%", "175%", "200%" };
		const char* const EVENT_OPTIONS[]       = { "Bomb", "Damage dealt", "Damage taken", "Purchases", "Misses" };

		const char* const DEGREES = "\xC2\xB0";

		/* ---- factories ---- */

		Control MakeToggle(const char* id, const char* label, bool& value)
		{
			return { ControlType::Toggle, id, label, &value };
		}

		/* Wraps any factory: Info(MakeToggle(...), "what it is for") puts an (i) mark with that text on the row. */
		Control Info(Control control, const char* text)
		{
			control.info = text;
			return control;
		}

		// hides the row while *on is true or *zero is 0 (either may be null)
		Control HiddenWhen(Control control, const bool* on, const int* zero)
		{
			control.hideWhenOn = on;
			control.hideWhenZero = zero;
			return control;
		}

		// shown only while `on` is: a setting that does nothing with its switch off
		Control ShownWith(Control control, const bool* on)
		{
			control.hideWhenOff = on;
			return control;
		}

		// a button greyed out and not clickable while *on is false
		Control EnabledWith(Control control, const bool* on)
		{
			control.disabledWhenOff = on;
			return control;
		}

		// an angle slider drawn as a round dial: 0 at the top, positive to the right
		Control Dial(Control control)
		{
			control.dial = true;
			return control;
		}

		// a colour drawn on the row of the toggle right above it
		Control Inline(Control control)
		{
			control.inlined = true;
			return control;
		}

		// a colour whose picker also holds these controls: what the colour is tied to (a material, its shine)
		template <int N>
		Control Extras(Control control, const Control (&extras)[N])
		{
			control.extras = extras;
			control.extrasCount = N;
			return control;
		}

		template <size_t N>
		Control Extras(Control control, const std::array<Control, N>& extras)
		{
			control.extras = extras.data();
			control.extrasCount = N;
			return control;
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

		/* A row that opens a panel of `rows` (menu/controls/panelrow.cpp): an Action, so it has no value of its own to
		   save; the rows are also listed in a hidden card, so configs save them and search finds them. */
		template <size_t N>
		Control MakePanel(const char* id, const char* label, const Control (&rows)[N])
		{
			Control control = MakeAction(id, label, nullptr);
			control.extras = rows;
			control.extrasCount = N;
			return control;
		}

		// a control the config file skips: its value is saved elsewhere (skins.cpp) or not at all (a page's view)

		Control Transient(Control control)
		{
			control.transient = true;
			return control;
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
		Group*   nadeLineupCard = nullptr; // its title and Delete's label follow the editor (SyncToCheat)
		Control* nadeDeleteRow = nullptr;
		Control* nadePartRow = nullptr; // the recorded run-up's: its label and range follow the lineup
		Control* nadePartTicksRow = nullptr;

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

		/* Global (standing, and every condition without its own settings) keeps the old ids so old configs load; it
		   has no override row since the others fall back to it. */
		struct AntiAimCards
		{
			std::array<Control, 6> main;
			int                    mainCount;
		};

		AntiAimCards AntiAimControls(const char* prefix, CVariables::ANTIAIM_STATE& state, bool standing, bool flicks = true)
		{
			// hidden, not left out: its value still saves and loads, and still sets the mode (ConditionSettings)
			static const bool NEVER_FLICKS = true;
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };
			AntiAimCards cards{ { {
				Info(MakeToggle(id("Override"), "Own settings", state.override_stand),
					"Off: this condition uses Global's settings. On: it uses its own below, even when they are all Off."),
				Info(MakeDropdown(id("Pitch"), "Pitch", state.pitch, PITCH_OPTIONS),
					"Half down (44) makes resolvers that test the pitch take you for a player without anti-aim: they shoot your fake. "
					"Down (89) hides the head lowest. Auto uses Down while you run, where your real shows anyway, and Half down otherwise, "
					"until an enemy keeps hitting your head on it: against them it switches to whichever gets you hit less."),
				Info(MakeSlider(id("YawAddition"), "Yaw offset", state.yaw_addition, -180, 180, DEGREES),
					"Turns your real from facing away from the enemy (0). Freestanding, when it finds cover, picks the angle "
					"itself."),
				Info(MakeSlider(id("JitterAmount"), "Jitter", state.jitter_amount, 0, 180, DEGREES),
					"Your real wobbles randomly within this many degrees, kept inside cover. 0 holds it still."),
				MakeDropdown(id("FakeYaw"), "Fake", state.fake_yaw, FAKE_YAW_OPTIONS),
				HiddenWhen(Info(MakeSlider(id("Delta"), "LBY breaker", state.break_delta, -170, 170, DEGREES),
					"Standing, flicks your LBY this far from your real so resolvers aim at the wrong angle. 0 turns it off. Flicks "
					"go to the side where your head would be in the open when freestanding knows it; otherwise plus alternates "
					"sides and minus keeps them on one. With Random breaker delta on, each flick picks its own distance."),
					flicks ? nullptr : &NEVER_FLICKS, nullptr),
			} }, 6 };
			if (standing) {
				std::copy(cards.main.begin() + 1, cards.main.begin() + 6, cards.main.begin());
				cards.mainCount = 5;
			}
			return cards;
		}

		/* One condition's distortion. Global's prefix is the old shared card's, so old configs load. */
		std::array<Control, 3> DistortionControls(const char* prefix, CVariables::ANTIAIM_STATE& state)
		{
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };
			return { {
				Info(MakeDropdown(id("Mode"), "Distortion", state.distort_mode, DISTORT_MODE_OPTIONS),
					"Standing, moves your real around so resolvers can't pin it down, but only to angles where your head stays "
					"behind cover, isn't sideways to an enemy and keeps clear of your LBY. Sway: smoothly back and forth. Hop: a "
					"new random angle every packet, nothing for a resolver to learn. Dodge: hops, but keeps your head on the side "
					"away from where an enemy last shot. Each tab has its own; with Own settings off it uses Global's."),
				HiddenWhen(Info(MakeSlider(id("Range"), "Range", state.distort_range, 0.0f, 90.0f, 0, DEGREES),
					"How far either side of your real it may go. Less where cover is tight: it never leaves it."),
					nullptr, &state.distort_mode),
				HiddenWhen(Info(MakeSlider(id("Speed"), "Sway speed", state.distort_speed, 1.0f, 10.0f, 1),
					"Sway only: 1 swings once every 2 seconds, 10 five times a second."), nullptr, &state.distort_mode),
			} };
		}

		/* ---- per-weapon rage settings: one card per group ---- */

		constexpr int WEAPON_AIMBOT_COUNT = 13;
		constexpr int WEAPON_OTHER_COUNT  = 6;

		/* One weapon type's settings, split into the AIMBOT and OTHER cards. Ids are unchanged, so old configs load. */
		struct WeaponCards
		{
			std::array<Control, WEAPON_AIMBOT_COUNT> aimbot;
			std::array<Control, WEAPON_OTHER_COUNT>  other;
		};

		WeaponCards WeaponControls(const char* prefix, CVariables::RAGE& rbot, bool scoped)
		{
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };
			// a group with no scoped gun hides the unscoped hit chance (kept, so the card's rows stay the same)
			static const bool NO_SCOPE = true;

			return { { {
				// first, under the weapon picker: whether the rest of this page applies to this weapon at all
				Info(MakeToggle(id("Override"), "Own settings", rbot.active),
					"Off: this weapon uses Default's settings. On: it uses its own below."),
				MakeDropdown(id("Target"), "Target selection", rbot.target_selection, TARGET_OPTIONS),
				BindFlags(id("Hitboxes"), "Hitboxes", { &rbot.hitboxes_head, &rbot.hitboxes_chest, &rbot.hitboxes_stomach,
					&rbot.hitboxes_pelvis, &rbot.hitboxes_arms, &rbot.hitboxes_legs, &rbot.hitboxes_feets }, HITBOX_OPTIONS),
				BindFlags(id("Multipoints"), "Multipoints", { &rbot.mp_hitboxes_head, &rbot.mp_hitboxes_chest,
					&rbot.mp_hitboxes_stomach, &rbot.mp_hitboxes_legs, &rbot.mp_hitboxes_feets }, MULTIPOINT_OPTIONS),
				MakeSlider(id("HeadScale"), "Head scale (0 = auto)", rbot.point_scale, 0.0f, 100.0f, 0, "%"),
				MakeSlider(id("BodyScale"), "Body scale (0 = auto)", rbot.body_point_scale, 0.0f, 100.0f, 0, "%"),
				MakeSlider(id("HitChance"), "Hit chance", rbot.hitchance, 0.0f, 100.0f, 0, "%"),
				HiddenWhen(Info(MakeSlider(id("HitChanceNoScope"), "Unscoped hit chance", rbot.hitchance_noscope, 0.0f, 100.0f, 0, "%"),
					"The hit chance for a shot without the scope (auto scope off, or before it scopes). 0: the hit chance above."),
					scoped ? nullptr : &NO_SCOPE, nullptr),
				MakeSlider(id("MinDamage"), "Minimum damage (100+ = HP+)", rbot.min_damage_visible, 1, 130, " hp"),
				// always shown: the menu keeps its key binds itself, so the setting's own key field stays 0 and hid it for good
				Info(MakeSlider(id("DamageOverrideAmount"), "Damage override", rbot.min_damage_override_amount, 0, 130, " hp"),
					"The minimum damage while Damage override (Rage page) is on. 0: this weapon keeps its normal minimum."),
				MakeToggle(id("PreferBody"), "Prefer body aim", rbot.prefer_body),
				Info(BindFlags(id("BodyAimWhen"), "Body aim first when", { &rbot.body_aim_air, &rbot.body_aim_unsure,
					&rbot.body_aim_missed }, BODY_AIM_OPTIONS),
					"Shoots the body before the head on these targets, even when only a head shot would kill. In air, the scout also takes body shots of 60 damage or more, below your minimum damage."),
				Info(MakeToggle(id("WaitForBody"), "Wait for a body kill", rbot.body_aim_if_lethal),
					"Enemies below 75 hp: only their head shows and we guess where it is, but a body shot would kill. Holds up to 125 ms when their body is about to show, then shoots the head."),
			} }, { {
				MakeToggle(id("Autowall"), "Automatic penetration", rbot.autowall),
				MakeToggle(id("AutoScope"), "Automatic scope", rbot.autoscope),
				ShownWith(BindFlags(id("AutoScopeWhen"), "Auto scope when", { &rbot.autoscope_stand, &rbot.autoscope_move,
					&rbot.autoscope_crouch, &rbot.autoscope_air }, AUTOSCOPE_OPTIONS), &rbot.autoscope),
				MakeToggle(id("AutoStop"), "Auto stop", rbot.autostop_check),
				ShownWith(Info(MakeMultiSelect(id("AutoStopModes"), "Auto stop modes", rbot.autostop_modes, AUTOSTOP_OPTIONS),
					"Auto stop slows you to accurate speed and you keep moving. Full stop stands you still instead."), &rbot.autostop_check),
				MakeToggle(id("IgnoreLimbs"), "Ignore limbs when moving", rbot.ignorelimbs_ifwalking),
			} } };
		}

		/* ---- per-group chams: what a chams colour is tied to, apart from its material (a row of its own on the card) ----
		   Drawn inside that colour's picker: the Colors as tabs next to it, the rest as rows under it. */

		// whether a group's material is Shiny, for the rows only Shiny has. Kept up by SyncToCheat; a deque, as rows point in
		struct ShinyCheck { const int* material; bool on; };
		std::deque<ShinyCheck> shinyChecks;

		constexpr int CHAMS_ROW_COUNT = 17;
		using ChamsRows = std::array<Control, CHAMS_ROW_COUNT>;

		/* Shine, reflections and the glow come in on their own: they are older than CHAMS_LAYERS and stay where they were,
		   as do their ids ("Pearlescence" is the reflections), so old configs load. */
		ChamsRows ChamsControls(const char* prefix, CVariables::CHAMS_LAYERS& layers, int& material, float& shine, float& reflections,
			FloatColor& reflectionsColor, bool& glow, FloatColor& glowColor, float& glowStrength, bool& glowWireframe)
		{
			const auto id = [prefix](const char* name) { return GeneratedId(prefix, name); };
			const bool* const shiny = &shinyChecks.emplace_back(ShinyCheck{ &material, false }).on;
			const auto animated = [&layers](Control control) { return HiddenWhen(control, nullptr, &layers.animated); };

			return { {
				// nothing to draw as wires with the material Off: that is the model's own look
				HiddenWhen(MakeToggle(id("Wireframe"), "Wireframe", layers.wireframe), nullptr, &material),
				ShownWith(MakeSlider(id("Shine"), "Shine", shine, 0.0f, 100.0f, 0), shiny),
				ShownWith(MakeSlider(id("Pearlescence"), "Reflections", reflections, 0.0f, 100.0f, 0), shiny),
				ShownWith(BindColor(id("PearlescenceColor"), "Reflect", reflectionsColor), shiny),
				ShownWith(MakeSlider(id("RimLight"), "Rim light", layers.rim_light, 0.0f, 100.0f, 0), shiny),
				MakeDropdown(id("Animated"), "Animated layer", layers.animated, ANIMATED_OPTIONS),
				animated(BindColor(id("AnimatedColor"), "Animated", layers.animated_color)),
				animated(MakeSlider(id("AnimatedScale"), "Texture scale", layers.animated_scale, 0.1f, 10.0f, 1, "x")),
				animated(MakeSlider(id("AnimatedAngle"), "Texture angle", layers.animated_angle, 0.0f, 360.0f, 0, DEGREES)),
				animated(MakeSlider(id("AnimatedDirection"), "Scroll direction", layers.animated_direction, 0.0f, 360.0f, 0, DEGREES)),
				animated(MakeSlider(id("AnimatedSpeed"), "Scroll speed", layers.animated_speed, 0.0f, 5.0f, 1)),
				animated(MakeToggle(id("AnimatedWireframe"), "Animated wireframe", layers.animated_wireframe)),
				MakeToggle(id("Outline"), "Inner glow", glow),
				BindColor(id("OutlineColor"), "Inner glow", glowColor),
				MakeSlider(id("OutlineStrength"), "Glow strength", glowStrength, 1.0f, 100.0f, 0),
				MakeSlider(id("GlowFill"), "Glow fill", layers.glow_fill, 0.0f, 100.0f, 0),
				MakeToggle(id("OutlineWireframe"), "Glow wireframe", glowWireframe),
			} };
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
				// temporary file moved over the old one: a crash mid-save keeps every saved map
				const std::string temp = std::string(FILE_NAME) + ".tmp";
				FILE* file = std::fopen(temp.c_str(), "w");
				if (!file)
					return;
				for (const auto& [name, look] : saved) {
					std::fprintf(file, "%s %u ", name.c_str(), static_cast<unsigned>(sizeof(Look)));
					const auto* bytes = reinterpret_cast<const unsigned char*>(&look);
					for (size_t i = 0; i < sizeof(Look); ++i)
						std::fprintf(file, "%02x", bytes[i]);
					std::fprintf(file, "\n");
				}
				const bool written = !std::ferror(file);
				if (std::fclose(file) == 0 && written)
					MoveFileExA(temp.c_str(), FILE_NAME, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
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
					// the config loaded on inject is in the menu's rows; its switches (night mode...) and colours reach the
					// cheat only after this runs (SyncToCheat), so take them from the rows first. Capturing first kept the
					// defaults as the global look and applied them straight back, wiping the loaded world look
					SyncLookRows(false);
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

				if (saveAt > 0.0 && (ImGui::GetTime() >= saveAt || flushing)) {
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

		// Saved configs find a row by its id, never by its card: rows move between cards freely, ids never change
		static Control rageGeneral[] = {
			MakeToggle("rageEnabled", "Enabled", g_Vars.rage.enabled),
			MakeToggle("rageAutoFire", "Automatic fire", g_Vars.rage.auto_fire),
			MakeToggle("rageSilentAim", "Silent aim", g_Vars.rage.silent_aim),
			Info(MakeToggle("removeSpread", "Remove spread", g_Vars.rage.remove_spread),
				"Aims each shot against the spread the game will roll for it. One switch for every weapon."),
			Info(MakeToggle("noSpreadFix", "No spread fix", g_Vars.rage.no_spread_fix),
				"The closest to no spread on a normal server. Ignores your hit chance: any shot is taken, however unlikely, unless a "
				"clearly better one is moments away. In the air, Auto stop slows you to accurate speed for the top of the jump, "
				"mostly with the scout. On servers with spread off it never slows you."),
		};
		static Control rageTargeting[] = {
			Info(MakeToggle("rageDamageOverrideKey", "Damage override", g_Vars.rage.key_dmg_override.enabled),
				"While on (bind it to a key), every weapon shoots at its Damage override amount instead of its minimum "
				"damage. Set the amounts on the Weapons page; a weapon left at 0 keeps its normal minimum."),
			MakeToggle("forceBodyAim", "Force body aim", g_Vars.rage.prefer_body.enabled),
			Info(MakeToggle("preferSafePoint", "Prefer safe points", g_Vars.rage.prefer_safe.enabled),
				"Aims first where the enemy's real, LBY and fake models overlap: those spots hit whichever one is real."),
			MakeToggle("forceSafePoint", "Force safe points", g_Vars.rage.force_safe_point.enabled),
			Info(MakeToggle("preferBacktrack", "Prefer backtrack", g_Vars.rage.prefer_backtrack),
				"Shoots where the enemy is now whenever that still does your minimum damage. Only when it doesn't (they've "
				"pulled back behind cover) does it shoot where they were up to 100 ms ago, at whichever moment takes the "
				"most damage, so a peek is still caught."),
			Info(MakeToggle("retroFire", "Retro-fire", g_Vars.rage.retro_fire),
				"While you stand still choking fake lag, a shot moves back into the oldest choked tick where it was already "
				"possible, so your gun's cooldown starts that many ticks sooner: faster follow-up shots, mostly for the scout "
				"and AWP."),
		};
		static Control rageExploits[] = {
			MakeToggle("doubleTap", "Double tap", g_Vars.rage.exploit), // the id stays: saved configs carry it
			Info(MakeToggle("hideShots", "Hide shots", g_Vars.rage.hide_shots),
				"Your on-shot never shows: every shot, the aimbot's and your own clicks, is held back and sent behind the "
				"next tick's anti-aim angle, so enemies never see you face them. No faster shooting, no charge. "
				"Double tap shots aren't hidden."),
			Info(MakeToggle("airJump", "Air jump", g_Vars.misc.air_jump),
				"Spends the double tap charge to jump again in mid-air. Needs Double tap on and charged."),
		};
		static Control rageResolver[] = {
			MakeToggle("overrideResolver", "Override resolver", g_Vars.rage.override_reoslver.enabled),
			MakeToggle("overrideResolverFlicks", "Override LBY flicks", g_Vars.rage.override_resolver_flicks),
		};
		static Control rageBacktrack[] = {
			MakeToggle("extendedBacktrack", "Extended backtrack", g_Vars.misc.extended_backtrack),
			MakeSlider("extendedBacktrackTime", "Extended backtrack time", g_Vars.misc.extended_backtrack_time, 0.0f, 0.2f, 2, " s"),
		};
		static Control rageOther[] = {
			MakeToggle("knifeBot", "Knife bot", g_Vars.misc.knife_bot),
			MakeDropdown("knifeBotType", "Knife bot type", g_Vars.misc.knife_bot_type, KNIFE_BOT_OPTIONS),
			MakeToggle("zeusBot", "Zeus bot", g_Vars.misc.zeus_bot),
			MakeSlider("zeusBotHitChance", "Zeus bot hit chance", g_Vars.misc.zeus_bot_hitchance, 1.0f, 80.0f, 0, "%"),
		};
		// left: aimbot, exploits, backtrack; right: targeting, resolver, knife and zeus
		static Group rage[] = {
			{ "AIMBOT",         rageGeneral,   IM_ARRAYSIZE(rageGeneral),   nullptr, 0, nullptr, 0, 0 },
			{ "TARGETING",      rageTargeting, IM_ARRAYSIZE(rageTargeting), nullptr, 0, nullptr, 0, 1 },
			{ "EXPLOITS",       rageExploits,  IM_ARRAYSIZE(rageExploits),  nullptr, 0, nullptr, 0, 0 },
			{ "RESOLVER",       rageResolver,  IM_ARRAYSIZE(rageResolver),  nullptr, 0, nullptr, 0, 1 },
			{ "FAKE LATENCY",   rageBacktrack, IM_ARRAYSIZE(rageBacktrack), nullptr, 0, nullptr, 0, 0 },
			{ "KNIFE AND ZEUS", rageOther,     IM_ARRAYSIZE(rageOther),     nullptr, 0, nullptr, 0, 1 },
		};

		/* ---- Weapons: every group listed, so every group saves and searches ---- */

		static WeaponCards weaponCards[WEAPON_TYPE_COUNT] = {
			// last: has a scoped gun (rifles: the AUG and SG 553)
			WeaponControls("rageDefault", g_Vars.rage_default, true),
			WeaponControls("ragePistols", g_Vars.rage_pistols, false),
			WeaponControls("rageHeavyPistols", g_Vars.rage_heavypistols, false),
			WeaponControls("rageRifles", g_Vars.rage_rifles, true),
			WeaponControls("rageAwp", g_Vars.rage_awp, true),
			WeaponControls("rageScout", g_Vars.rage_scout, true),
			WeaponControls("rageAutoSnipers", g_Vars.rage_autosnipers, true),
			WeaponControls("rageSmgs", g_Vars.rage_smgs, false),
			WeaponControls("rageHeavys", g_Vars.rage_heavys, false),
			WeaponControls("rageShotguns", g_Vars.rage_shotguns, false),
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
			// Default is what every type without its own settings uses, so it has no "Own settings" (its first row)
			const int skip = type == 0 ? 1 : 0;
			weapons[1 + type] = { "OTHER", weaponCards[type].other.data(), WEAPON_OTHER_COUNT, &weaponType, type };
			weapons[1 + WEAPON_TYPE_COUNT + type] = { "AIMBOT", weaponCards[type].aimbot.data() + skip, WEAPON_AIMBOT_COUNT - skip, &weaponType, type };
		}

		/* ---- Anti-aim ---- */

		static Control antiAimMain[] = {
			MakeToggle("antiAimEnabled", "Enabled", g_Vars.antiaim.enabled),
			MakeDropdown("antiAimCondition", "Condition", aaCondition, AA_CONDITION_OPTIONS), // drawn as the page's tabs
			Info(MakeToggle("antiAimAtTargets", "At targets", g_Vars.antiaim.at_targets),
				"Backwards means away from the nearest enemy, not away from where your camera looks."),
		};
		// what keeps the real head out of the shot: cover, the stop, and the last miss
		static Control antiAimProtection[] = {
			Info(MakeToggle("antiAimFreestand", "Freestanding", g_Vars.antiaim.freestand),
				"Turns your real head to the side enemies can't shoot: behind walls when there is cover, away from them "
				"in the open."),
			Info(MakeToggle("antiAimLastMoveDecoy", "Last-move decoy", g_Vars.antiaim.last_move_decoy),
				"When you stop moving, most resolvers shoot your last moving LBY first.\n\n"
				"This turns your head 90\xC2\xB0 away as you slow to a stop, so that first shot goes where your "
				"head isn't.\n\n"
				"Safe with freestanding: it only turns to a side that's still behind cover."),
			Info(MakeToggle("antiAimNeverSideways", "Never sideways", g_Vars.antiaim.never_sideways),
				"Your real head never turns sideways to the nearest enemy, the easiest head to hit. Whatever picked the "
				"angle (freestanding, the decoy, the anti-brute), it's turned to within 45\xC2\xB0 of facing them or "
				"away. Manual left and right are left alone."),
			Info(MakeToggle("antiAimMisdirection", "Misdirection", g_Vars.antiaim.misdirection),
				"Standing, fake-walking and in the air, your real head jumps to a new random spot every packet: usually out to "
				"the left or right of the nearest enemy's line to you, sometimes in the middle. No one angle stays right for "
				"a resolver. Your fake turns at random too, but never onto the enemy's line to your real head, so a shot at "
				"it goes past.\n\n"
				"With freestanding on, only spots behind cover are used. Manual directions win. Running on the ground, your "
				"real stays as it was, and so it does with no enemy around.\n\n"
				"While it moves your head it takes over from Never sideways, Distortion, Jitter, Yaw offset, the anti-brute and "
				"the gap kept from your LBY. The LBY breaker keeps working, and so does Last-move decoy while you slow down."),
			Info(MakeToggle("antiAimRandomBreakDelta", "Random breaker delta", g_Vars.antiaim.random_break_delta),
				"Every LBY flick lands at a new, random delta instead of your Delta slider, never on the 90, 120 or 180 "
				"that resolvers try first. Their LBY guesses stop lining up from one flick to the next."),
		};
		static AntiAimCards conditionCards[AA_CONDITION_COUNT] = {
			AntiAimControls("antiAim", g_Vars.antiaim_stand, true),
			// moving, the game sets the LBY to your real every packet; in the air it stays where the takeoff left it: no breaker there
			AntiAimControls("antiAimMove", g_Vars.antiaim_move, false, false),
			AntiAimControls("antiAimAir", g_Vars.antiaim_air, false, false),
			AntiAimControls("antiAimFakeWalk", g_Vars.antiaim_fakewalk, false),
			AntiAimControls("antiAimCrouch", g_Vars.antiaim_crouch, false),
			AntiAimControls("antiAimAirCrouch", g_Vars.antiaim_air_crouch, false, false),
		};
		static const char* const CONDITION_TITLES[AA_CONDITION_COUNT] = { "GLOBAL", "MOVING", "IN AIR", "FAKE-WALKING",
			"CROUCHING", "AIR CROUCH" };
		static Control antiAimManual[] = {
			MakeToggle("antiAimManual", "Manual", g_Vars.antiaim.manual),
			Inline(BindColor("antiAimManualColor", "Manual colour", g_Vars.antiaim.manual_color)),
			MakeToggle("antiAimManualLeft", "Left", manualLeft),
			MakeToggle("antiAimManualBack", "Back", manualBack),
			MakeToggle("antiAimManualRight", "Right", manualRight),
		};
		// not for the moving and air tabs: there the game shows the real, or there is no standing pose to move
		static std::array<Control, 3> distortionGlobal = DistortionControls("distort", g_Vars.antiaim_stand);
		static std::array<Control, 3> distortionFakeWalk = DistortionControls("antiAimFakeWalkDistort", g_Vars.antiaim_fakewalk);
		static std::array<Control, 3> distortionCrouch = DistortionControls("antiAimCrouchDistort", g_Vars.antiaim_crouch);
		static Control antiAimFakeWalk[] = {
			MakeToggle("fakeWalk", "Fake-walk", g_Vars.misc.slow_walk),
			MakeSlider("fakeWalkSpeed", "Fake-walk speed", g_Vars.misc.slow_walk_speed, 4, 14),
			Info(MakeToggle("autoFakeWalk", "Fake-walk when seen", g_Vars.misc.auto_fake_walk),
				"Fake-walks by itself while an enemy can hit you, and lets you run again once you're out of sight. Moving, "
				"the 2018 game puts your LBY right on your head, so anyone can resolve you; fake-walking you count as "
				"standing and the LBY breaker covers you."),
		};
		static Control antiAimFakeLag[] = {
			Info(MakeToggle("fakeLagEnabled", "Enabled", g_Vars.fakelag.enabled),
				"With Double tap or Hide shots on, fake lag chokes 1 tick at most (fake-walk excepted): longer "
				"chokes show to everyone as lag and use up the ticks the shift needs."),
			Info(BindFlags("fakeLagConditions", "Conditions", { &g_Vars.fakelag.when_moving, &g_Vars.fakelag.when_air,
				&g_Vars.fakelag.trigger_shooting, &g_Vars.fakelag.trigger_on_peek, &g_Vars.fakelag.lby_update,
				&g_Vars.fakelag.break_lag_compensation }, LAG_WHEN_OPTIONS),
				"On peek: just before an enemy could hit you round a corner it sends where you are, still hidden, then chokes as "
				"long as the server allows, so your shot lands before they see you come out. Run out from at least 30 units "
				"behind the corner; from closer, or with a scoped AWP, there isn't enough time. Not with a double tap charge held."),
			MakeDropdown("fakeLagType", "Type", g_Vars.fakelag.choke_type, LAG_TYPE_OPTIONS),
			MakeSlider("fakeLagLimit", "Limit", g_Vars.fakelag.choke, 2, 14, " t"),
			Info(MakeSlider("fakeLagAlternateLimit", "Alternate limit", g_Vars.fakelag.alternative_choke, 2, 14, " t"),
				"The limit for On shot, LBY update and Break LC. On peek always uses the most the server allows."),
			MakeSlider("fakeLagVariance", "Variance", g_Vars.fakelag.variance, 0.0f, 100.0f, 0, "%"),
		};
		/* Left: the switches, that condition's card and its jitter card (Jitter yaw only), fake lag. Right: protection,
		   distortion, manual, fake-walk. */
		constexpr int LEFT = 0, RIGHT = 1;
		static Group antiAim[1 + AA_CONDITION_COUNT + 7];
		int groupCount = 0;
		antiAim[groupCount++] = { "ANTI-AIM", antiAimMain, IM_ARRAYSIZE(antiAimMain), nullptr, 0, nullptr, 0, LEFT };
		for (int condition = 0; condition < AA_CONDITION_COUNT; ++condition) {
			AntiAimCards& cards = conditionCards[condition];
			antiAim[groupCount++] = { CONDITION_TITLES[condition], cards.main.data(), cards.mainCount, &aaCondition, condition, nullptr, 0, LEFT };
		}
		antiAim[groupCount++] = { "FAKE LAG",   antiAimFakeLag,    IM_ARRAYSIZE(antiAimFakeLag),    nullptr, 0, nullptr, 0, LEFT };
		antiAim[groupCount++] = { "PROTECTION", antiAimProtection, IM_ARRAYSIZE(antiAimProtection), nullptr, 0, nullptr, 0, RIGHT };
		// 0, 3 and 4: Global, Fake-walking and Crouching in AA_CONDITION_OPTIONS
		antiAim[groupCount++] = { "DISTORTION", distortionGlobal.data(),   3, &aaCondition, 0, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "DISTORTION", distortionFakeWalk.data(), 3, &aaCondition, 3, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "DISTORTION", distortionCrouch.data(),   3, &aaCondition, 4, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "MANUAL",     antiAimManual,     IM_ARRAYSIZE(antiAimManual),     nullptr, 0, nullptr, 0, RIGHT };
		antiAim[groupCount++] = { "FAKE MOVES", antiAimFakeWalk,   IM_ARRAYSIZE(antiAimFakeWalk),   nullptr, 0, nullptr, 0, RIGHT };

		/* ---- Players ---- */

		auto& esp = g_Vars.esp;
		ScanHitsounds();
		// the ESP in four short cards instead of one long one: the box and name, the bars and labels round it, the
		// skeletons, and the arrows for players off screen
		static Control playersEsp[] = {
			MakeToggle("espEnabled", "Enabled", esp.esp_enable),
			Info(MakeToggle("espDormant", "Dormant", esp.fade_esp),
				"Players you can no longer see stay at their last known spot for a few seconds, in grey."),
			MakeSlider("espScale", "Text scale", esp.esp_scale, 50, 300, "%"),
			MakeToggle("espBox", "Box", esp.box),
			Inline(BindColor("espBoxColor", "Box colour", esp.box_color)),
			MakeToggle("espName", "Name", esp.name),
			Inline(BindColor("espNameColor", "Name colour", esp.name_color)),
			MakeToggle("espNameBold", "Bold name", esp.name_bold),
		};
		static Control playersEspSkeleton[] = {
			MakeToggle("espSkeleton", "Skeleton", esp.skeleton),
			Inline(BindColor("espSkeletonColor", "Skeleton colour", esp.skeleton_color)),
			Info(MakeToggle("espHitSkeleton", "On-shot skeleton", esp.hitskeleton),
				"Where the enemy's bones were when your shot landed, left in place for a moment."),
			Inline(BindColor("espHitSkeletonColor", "On-shot skeleton colour", esp.hitskeleton_color)),
			MakeSlider("espHitSkeletonTime", "Duration", esp.hitskeleton_time, 0.5f, 10.0f, 1, "s"),
		};
		static Control playersEspOffscreen[] = {
			MakeToggle("espOffscreen", "Arrows", esp.offscren_enabled),
			Inline(BindColor("espOffscreenColor", "Offscreen colour", esp.offscreen_color)),
			MakeSlider("espOffscreenDistance", "Distance", esp.offscren_distance, 10.0f, 100.0f, 0, "%"),
			MakeSlider("espOffscreenSize", "Size", esp.offscren_size, 4.0f, 32.0f, 0, " px"),
		};
		static Control playersEspInfo[] = {
			MakeToggle("espHealth", "Health", esp.health),
			MakeToggle("espHealthOverride", "Custom health colour", esp.health_override),
			Inline(BindColor("espHealthColor", "Health colour", esp.health_color)),
			MakeToggle("espAmmo", "Ammo", esp.draw_ammo_bar),
			Inline(BindColor("espAmmoColor", "Ammo colour", esp.ammo_color)),
			MakeToggle("espLbyTimer", "LBY timer", esp.draw_lby_bar),
			Inline(BindColor("espLbyTimerColor", "LBY timer colour", esp.lby_color)),
			MakeToggle("espWeapon", "Weapon", esp.weapon),
			Inline(BindColor("espWeaponColor", "Weapon colour", esp.weapon_color)),
			MakeToggle("espWeaponIcon", "Weapon icon", esp.weapon_icon),
			Inline(BindColor("espWeaponIconColor", "Weapon icon colour", esp.weapon_icon_color)),
			BindFlags("espFlags", "Flags", { &esp.draw_scoped, &esp.draw_flashed, &esp.draw_money, &esp.draw_armor,
				&esp.draw_bombc4, &esp.draw_defusing, &esp.draw_distance, &esp.draw_grenade_pin, &esp.draw_resolver, &esp.draw_lethal, &esp.draw_hitchance },
				FLAG_OPTIONS),
		};
		// The ESP editor's numbers, edited in the preview (drag, scroll, right-click), never shown as a card. Listed so
		// configs save them and the right-click menu can find its rows by id
		static Control playersEspLayout[] = {
			MakeSlider("espLayoutNameX", "Name x", esp.layout_name_x, -200, 200, " px"),
			MakeSlider("espLayoutNameY", "Name y", esp.layout_name_y, -200, 200, " px"),
			MakeSlider("espLayoutNameSize", "Size", esp.layout_name_size, 50, 200, "%"),
			MakeSlider("espLayoutHealthX", "Health x", esp.layout_health_x, -200, 200, " px"),
			MakeSlider("espLayoutHealthY", "Health y", esp.layout_health_y, -200, 200, " px"),
			MakeSlider("espLayoutHealthSize", "Size", esp.layout_health_size, 50, 200, "%"),
			MakeSlider("espLayoutAmmoX", "Ammo x", esp.layout_ammo_x, -200, 200, " px"),
			MakeSlider("espLayoutAmmoY", "Ammo y", esp.layout_ammo_y, -200, 200, " px"),
			MakeSlider("espLayoutAmmoSize", "Size", esp.layout_ammo_size, 50, 200, "%"),
			MakeSlider("espLayoutLbyTimerX", "LBY timer x", esp.layout_lby_x, -200, 200, " px"),
			MakeSlider("espLayoutLbyTimerY", "LBY timer y", esp.layout_lby_y, -200, 200, " px"),
			MakeSlider("espLayoutLbyTimerSize", "Size", esp.layout_lby_size, 50, 200, "%"),
			MakeSlider("espLayoutWeaponX", "Weapon x", esp.layout_weapon_x, -200, 200, " px"),
			MakeSlider("espLayoutWeaponY", "Weapon y", esp.layout_weapon_y, -200, 200, " px"),
			MakeSlider("espLayoutWeaponSize", "Size", esp.layout_weapon_size, 50, 200, "%"),
			MakeSlider("espLayoutWeaponIconX", "Weapon icon x", esp.layout_icon_x, -200, 200, " px"),
			MakeSlider("espLayoutWeaponIconY", "Weapon icon y", esp.layout_icon_y, -200, 200, " px"),
			MakeSlider("espLayoutWeaponIconSize", "Size", esp.layout_icon_size, 50, 200, "%"),
			MakeSlider("espLayoutFlagsX", "Flags x", esp.layout_flags_x, -200, 200, " px"),
			MakeSlider("espLayoutFlagsY", "Flags y", esp.layout_flags_y, -200, 200, " px"),
			MakeSlider("espLayoutFlagsSize", "Size", esp.layout_flags_size, 50, 200, "%"),
		};
		// Each flag's colour and nickname, edited by right-clicking that flag in the preview, never shown as a card.
		// Pairs in Flags order: the preview finds flag i's rows at 2i and 2i + 1
		static Control playersEspFlags[] = {
			BindColor("espFlagColorZoom", "Colour", esp.flag_color_zoom),
			MakeText("espFlagNameZoom", "Nickname", g_Vars.globals.esp_flag_names[0]),
			BindColor("espFlagColorFlashed", "Colour", esp.flag_color_flashed),
			MakeText("espFlagNameFlashed", "Nickname", g_Vars.globals.esp_flag_names[1]),
			BindColor("espFlagColorMoney", "Colour", esp.flag_color_money),
			MakeText("espFlagNameMoney", "Nickname", g_Vars.globals.esp_flag_names[2]),
			BindColor("espFlagColorKevlar", "Colour", esp.flag_color_kevlar),
			MakeText("espFlagNameKevlar", "Nickname", g_Vars.globals.esp_flag_names[3]),
			BindColor("espFlagColorBomb", "Colour", esp.flag_color_bomb),
			MakeText("espFlagNameBomb", "Nickname", g_Vars.globals.esp_flag_names[4]),
			BindColor("espFlagColorDefusing", "Colour", esp.flag_color_defusing),
			MakeText("espFlagNameDefusing", "Nickname", g_Vars.globals.esp_flag_names[5]),
			BindColor("espFlagColorDistance", "Colour", esp.flag_color_distance),
			MakeText("espFlagNameDistance", "Nickname", g_Vars.globals.esp_flag_names[6]),
			BindColor("espFlagColorPin", "Colour", esp.flag_color_pin),
			MakeText("espFlagNamePin", "Nickname", g_Vars.globals.esp_flag_names[7]),
			Info(BindColor("espFlagColorResolver", "Colour", esp.flag_color_resolver),
				"In game this flag is coloured by how sure the resolver is, red to green; this colour shows in the preview only."),
			MakeText("espFlagNameResolver", "Nickname", g_Vars.globals.esp_flag_names[8]),
			BindColor("espFlagColorLethal", "Colour", esp.flag_color_lethal),
			MakeText("espFlagNameLethal", "Nickname", g_Vars.globals.esp_flag_names[9]),
			BindColor("espFlagColorHitChance", "Colour", esp.flag_color_hitchance),
			MakeText("espFlagNameHitChance", "Nickname", g_Vars.globals.esp_flag_names[10]),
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

		static const ChamsRows enemyMaterial = ChamsControls("enemy", g_Vars.chams_enemy_layers, esp.enemy_chams_mat,
			esp.chams_enemy_shine, esp.chams_enemy_pearlescence, esp.chams_enemy_pearlescence_color,
			esp.chams_enemy_outline, esp.chams_enemy_outline_color, esp.chams_enemy_outline_value, esp.chams_enemy_outline_wireframe);
		static const ChamsRows localMaterial = ChamsControls("local", g_Vars.chams_local_layers, esp.chams_local_mat,
			esp.chams_local_shine, esp.chams_local_pearlescence, esp.chams_local_pearlescence_color,
			esp.chams_local_outline, esp.chams_local_outline_color, esp.chams_local_outline_value, esp.chams_local_outline_wireframe);
		const auto layeredChams = [](const char* prefix, CVariables::CHAMS_LAYERS& layers, int& material, bool& glow, FloatColor& glowColor,
			float& glowStrength, bool& glowWireframe) {
			return ChamsControls(prefix, layers, material, layers.shine, layers.reflections, layers.reflections_color, glow, glowColor,
				glowStrength, glowWireframe);
		};
		static const ChamsRows ghostMaterial = layeredChams("ghost", g_Vars.chams_ghost_layers, esp.chams_desync_mat,
			esp.chams_ghost_outline, esp.chams_ghost_outline_color, esp.chams_ghost_outline_value, esp.chams_ghost_outline_wireframe);
		static const ChamsRows weaponMaterial = layeredChams("weapon", g_Vars.chams_weapon_layers, esp.weapon_chams_mat,
			esp.chams_weapon_outline, esp.chams_weapon_outline_color, esp.chams_weapon_outline_value, esp.chams_weapon_outline_wireframe);
		static const ChamsRows handMaterial = layeredChams("hand", g_Vars.chams_hands_layers, esp.hands_chams_mat,
			esp.chams_hands_outline, esp.chams_hands_outline_color, esp.chams_hands_outline_value, esp.chams_hands_outline_wireframe);
		static const ChamsRows attachmentMaterial = layeredChams("attachment", g_Vars.chams_attachments_layers, esp.attachments_chams_mat,
			esp.chams_attachments_outline, esp.chams_attachments_outline_color, esp.chams_attachments_outline_value,
			esp.chams_attachments_outline_wireframe);

		static Control playersEnemy[] = {
			MakeToggle("enemyChams", "Enemy chams", esp.chams_enemy),
			MakeToggle("enemyChamsVisible", "Visible chams", esp.enemy_chams_vis),
			Extras(Inline(BindColor("enemyChamsVisibleColor", "Visible chams", esp.enemy_chams_color_vis)), enemyMaterial),
			MakeToggle("enemyChamsHidden", "Behind wall chams", esp.enemy_chams_xqz),
			Extras(Inline(BindColor("enemyChamsHiddenColor", "Behind wall chams", esp.enemy_chams_color_xqz)), enemyMaterial),
			MakeDropdown("enemyChamsMaterial", "Material", esp.enemy_chams_mat, SHINY_MAT_OPTIONS),
			MakeToggle("enemyGlow", "Glow outline", esp.glow_enemy),
			Inline(BindColor("enemyGlowColor", "Glow outline", esp.glow_enemy_color)),
			MakeDropdown("glowStyle", "Glow style", esp.glow_type, GLOW_STYLE_OPTIONS),
		};
		static Control playersLocal[] = {
			MakeToggle("localChams", "Local chams", esp.chams_local),
			Extras(Inline(BindColor("localChamsColor", "Local chams", esp.chams_local_color)), localMaterial),
			MakeDropdown("localChamsMaterial", "Material", esp.chams_local_mat, SHINY_MAT_OPTIONS),
			MakeToggle("localGlow", "Glow outline", esp.glow_local),
			Inline(BindColor("localGlowColor", "Local glow outline", esp.glow_local_color)),
			Info(MakeToggle("scopeTransparency", "Transparency in scope", esp.blur_in_scoped),
				"Your own model, ghost, gun, arms and gloves fade while you are scoped."),
			Info(MakeToggle("grenadeTransparency", "Transparency with a grenade", esp.blur_with_grenade),
				"The same while you hold a grenade."),
			Info(MakeSlider("scopeTransparencyValue", "Transparency", esp.blur_in_scoped_value, 0.0f, 100.0f, 0, "%"),
				"How much of them is left while faded: 0% is gone, 100% is solid."),
		};
		static Control playersAgent[] = {
			Info(MakeToggle("agentChanger", "Agent changer", esp.agent_changer),
				"Only you see it: your own player in third person as another of the game's player models. The server and "
				"everyone else keep your real one, and so do your hitboxes and shots. The first time a model shows on a map "
				"can hitch for a moment."),
			ShownWith(MakeDropdown("agentCt", "As CT", esp.agent_ct, AGENT_OPTIONS), &esp.agent_changer),
			ShownWith(MakeDropdown("agentT", "As T", esp.agent_t, AGENT_OPTIONS), &esp.agent_changer),
		};
		static Control playersPose[] = {
			Info(MakeDropdown("lookLegSlide", "Leg slide", esp.look_leg_slide, LEG_SLIDE_OPTIONS),
				"Only you see it: your own model in third person slides instead of running, legs out in front (Forward) or "
				"trailing behind (Backwards). Slide walk on the Misc page is the one other players see."),
			Info(MakeToggle("lookStaticSlowWalk", "Static legs on fake-walk", esp.look_static_slow_walk),
				"Only you see it: your legs stand still while you fake-walk (Anti-aim page), and don't slide."),
			Info(MakeToggle("lookStaticAir", "Static legs in air", esp.look_static_air),
				"Only you see it: your legs hold the falling pose for the whole jump."),
			Info(MakeToggle("lookLeanAir", "Lean in air", esp.look_lean_air),
				"Only you see it: your model runs and leans in the air. With Static legs in air on too, the legs stay static "
				"and it only leans."),
			Info(MakeToggle("lookFlatLanding", "Look ahead on landing", esp.look_flat_landing),
				"Only you see it: your model looks straight ahead for a second after landing."),
		};
		static Control playersGhost[] = {
			Info(MakeToggle("ghostChams", "Ghost chams", esp.chams_ghost),
				"Your fake or LBY model drawn where the server has it, seen in third person."),
			Extras(Inline(BindColor("ghostChamsColor", "Ghost chams", esp.chams_desync_color)), ghostMaterial),
			MakeDropdown("ghostChamsMaterial", "Material", esp.chams_desync_mat, SHINY_MAT_OPTIONS),
			MakeDropdown("ghostChamsMode", "Ghost shows", esp.chams_ghost_mode, GHOST_MODE_OPTIONS),
		};
		static Control playersHistory[] = {
			MakeToggle("historyChams", "Backtrack chams", esp.chams_history),
			Inline(BindColor("historyChamsColor", "Backtrack chams", esp.chams_history_color)),
			MakeDropdown("historyChamsMaterial", "Material", esp.chams_history_mat, MATERIAL_OPTIONS),
			Info(MakeToggle("shotChams", "Shot chams", esp.hitmatrix),
				"A ghost of where the enemy was when you fired, the pose the server checked your shot against. It fades "
				"away over the expire time."),
			Inline(BindColor("shotChamsColor", "Shot chams", esp.hitmatrix_color)),
			MakeSlider("shotChamsTime", "Expire time", esp.hitmatrix_time, 1.0f, 10.0f, 0, " s"),
			MakeToggle("shotCapsules", "Shot capsules", esp.draw_hitboxes),
			Inline(BindColor("shotCapsulesColor", "Shot capsules", esp.hitboxes_color)),
		};
		static Control playersViewmodel[] = {
			MakeToggle("weaponChams", "Weapon chams", esp.chams_weapon),
			Extras(Inline(BindColor("weaponChamsColor", "Weapon chams", esp.weapon_chams_color)), weaponMaterial),
			MakeDropdown("weaponChamsMaterial", "Weapon material", esp.weapon_chams_mat, MATERIAL_OPTIONS),
			Info(MakeToggle("handChams", "Arm chams", esp.chams_hands),
				"Your first-person arms and sleeves. Not the gloves: they take the glove's own chams on the Skins page."),
			Extras(Inline(BindColor("handChamsColor", "Arm chams", esp.hands_chams_color)), handMaterial),
			MakeDropdown("handChamsMaterial", "Arm material", esp.hands_chams_mat, MATERIAL_OPTIONS),
			MakeToggle("attachmentChams", "Attachment chams", esp.chams_attachments),
			Extras(Inline(BindColor("attachmentChamsColor", "Attachment chams", esp.attachments_chams_color)), attachmentMaterial),
			MakeDropdown("attachmentChamsMaterial", "Attachment material", esp.attachments_chams_mat, MATERIAL_OPTIONS),
		};
		// a selector that never matches: these groups are never drawn as cards, only listed, so configs, keybinds
		// and the search still reach the controls a picker holds
		static int inPicker = 0;
		// whose settings the page shows, drawn as tabs across its top; the preview pane follows it. Not saved.
		static const char* const PLAYERS_VIEW_OPTIONS[] = { "Enemy", "Local", "Viewmodel" };
		static Control playersViewPicker[] = {
			Transient(MakeDropdown("playersView", "View", playersView, PLAYERS_VIEW_OPTIONS)),
		};
		enum { VIEW_ENEMY, VIEW_LOCAL, VIEW_VIEWMODEL };
		static Group players[] = {
			{ "VIEW",         playersViewPicker, IM_ARRAYSIZE(playersViewPicker) },
			{ "ENEMY MODEL",  playersEnemy,     IM_ARRAYSIZE(playersEnemy),     &playersView, VIEW_ENEMY },
			{ "ESP",          playersEsp,       IM_ARRAYSIZE(playersEsp),       &playersView, VIEW_ENEMY },
			{ "BARS AND LABELS", playersEspInfo, IM_ARRAYSIZE(playersEspInfo),  &playersView, VIEW_ENEMY },
			{ "SKELETON",     playersEspSkeleton, IM_ARRAYSIZE(playersEspSkeleton), &playersView, VIEW_ENEMY },
			{ "OFFSCREEN ARROWS", playersEspOffscreen, IM_ARRAYSIZE(playersEspOffscreen), &playersView, VIEW_ENEMY },
			{ "HISTORY",      playersHistory,   IM_ARRAYSIZE(playersHistory),   &playersView, VIEW_ENEMY },
			{ "HITS",         playersHits,      IM_ARRAYSIZE(playersHits),      &playersView, VIEW_ENEMY },
			{ "LOCAL MODEL",  playersLocal,     IM_ARRAYSIZE(playersLocal),     &playersView, VIEW_LOCAL },
			{ "AGENT",        playersAgent,     IM_ARRAYSIZE(playersAgent),     &playersView, VIEW_LOCAL },
			{ "YOUR MODEL'S POSE", playersPose, IM_ARRAYSIZE(playersPose),      &playersView, VIEW_LOCAL },
			{ "FAKE GHOST",   playersGhost,     IM_ARRAYSIZE(playersGhost),     &playersView, VIEW_LOCAL },
			{ "VIEWMODEL",    playersViewmodel, IM_ARRAYSIZE(playersViewmodel), &playersView, VIEW_VIEWMODEL },
			{ "ENEMY CHAMS COLOUR",      enemyMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "LOCAL CHAMS COLOUR",      localMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "GHOST CHAMS COLOUR",      ghostMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "WEAPON CHAMS COLOUR",     weaponMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "ARM CHAMS COLOUR",       handMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "ATTACHMENT CHAMS COLOUR", attachmentMaterial.data(), CHAMS_ROW_COUNT, &inPicker, 1 },
			{ "ESP LAYOUT",              playersEspLayout,   IM_ARRAYSIZE(playersEspLayout),   &inPicker, 1 },
			{ "ESP FLAGS",               playersEspFlags,    IM_ARRAYSIZE(playersEspFlags),    &inPicker, 1 },
		};

		/* ---- World ---- */

		// Each card holds rows that open their own panel (Lighting, Fog, Removals...) and the plain switches: the page
		// reads as a short list, the settings sit one click away. Every row keeps its id, so saved configs load
		static Control worldMap[] = {
			Transient(MakeToggle("worldOwnMap", maps::label, maps::own)),
		};
		static Control worldLighting[] = {
			BindFlags("worldAdjustment", "World adjustment", { &esp.night_mode, &esp.fullbright }, WORLD_ADJ_OPTIONS),
			// night mode's own settings: shown with it, they do nothing without it
			ShownWith(Info(MakeSlider("worldBrightness", "World brightness", esp.world_adjustement_value, 1.0f, 100.0f, 0, "%"),
				"How bright the night is: 100% is a normal night, lower is darker."), &esp.night_mode),
			ShownWith(MakeSlider("propBrightness", "Prop brightness", esp.prop_adjustement_value, 1.0f, 100.0f, 0, "%"), &esp.night_mode),
			ShownWith(Info(BindColor("worldColor", "World colour", esp.world_color),
				"A tint over the night. White keeps the map's own colours."), &esp.night_mode),
			ShownWith(BindColor("propColor", "Prop colour", esp.prop_color), &esp.night_mode),
			ShownWith(MakeSlider("propTransparency", "Prop transparency", esp.transparent_props, 0.0f, 100.0f, 0, "%"), &esp.night_mode),
			MakeToggle("ambientLighting", "Ambient lighting", esp.ambient_ligtning),
			Inline(BindColor("ambientLightingColor", "Ambient lighting colour", esp.ambient_ligtning_color)),
		};
		static Control worldSky[] = {
			MakeDropdown("skyboxChanger", "Skybox", esp.sky_changer, SKYBOX_OPTIONS),
			// its switch was a "World adjustment" option, away from the sky it colours
			MakeToggle("skyboxColorOn", "Skybox colour", esp.skybox),
			Inline(BindColor("skyboxColor", "Skybox colour", esp.skybox_modulation)),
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
		static Control worldWeather[] = {
			Info(MakeDropdown("weather", "Weather", esp.weather, WEATHER_OPTIONS),
				"Aztec's rain or the winter maps' snow, on any map. Only on your screen: other players and the server see nothing."),
			MakeSlider("weatherAlpha", "Visibility", esp.weather_alpha, 0.0f, 100.0f, 0, "%"),
		};
		static Control worldLook[] = {
			MakePanel("worldLightingPanel", "Lighting", worldLighting),
			MakePanel("worldSkyPanel", "Sky", worldSky),
			MakePanel("worldFogPanel", "Fog", worldFog),
			MakePanel("worldWeatherPanel", "Weather", worldWeather),
		};

		static Control worldFov[] = {
			MakeSlider("overrideFov", "Field of view", esp.world_fov, 0.0f, 200.0f, 0, DEGREES),
			MakeSlider("viewModelFov", "Viewmodel field of view", g_Vars.misc.viewmodel_fov, 0.0f, 200.0f, 0, DEGREES),
		};
		static Control worldAspect[] = {
			MakeToggle("aspectRatio", "Aspect ratio", esp.aspect_ratio),
			MakeSlider("aspectRatioValue", "Ratio", esp.aspect_ratio_value, 0.02f, 5.0f, 2),
		};
		static Control worldThirdPerson[] = {
			MakeToggle("thirdPerson", "Third person", g_Vars.misc.third_person),
			MakeToggle("thirdPersonGrenade", "Off while holding a grenade", g_Vars.misc.third_person_on_grenade),
			MakeSlider("thirdPersonDistance", "Distance", g_Vars.misc.third_person_dist, 0.0f, 250.0f, 0),
		};
		static Control worldView[] = {
			MakePanel("worldFovPanel", "Field of view", worldFov),
			MakePanel("worldAspectPanel", "Aspect ratio", worldAspect),
			MakePanel("worldThirdPersonPanel", "Third person", worldThirdPerson),
		};

		static Control worldDropped[] = {
			BindFlags("droppedWeapons", "Dropped weapons", { &esp.dropped_weapons, &esp.dropped_weapons_ammo }, DROPPED_OPTIONS),
			BindColor("droppedWeaponsColor", "Dropped weapons colour", esp.dropped_weapons_color),
		};
		static Control worldEsp[] = {
			MakeToggle("bomb", "Bomb", esp.draw_c4_bar),
			Inline(BindColor("bombColor", "Bomb colour", esp.c4_color)),
			MakePanel("worldDroppedPanel", "Dropped weapons", worldDropped),
			MakeToggle("grenades", "Grenades", esp.nades),
			MakeToggle("grenadePrediction", "Grenade trajectory", esp.NadePred),
			MakeToggle("grenadeWarning", "Grenade warnings", esp.nade_warning),
			MakeToggle("taserRange", "Taser range", esp.zeus_distance),
			Inline(BindColor("taserRangeColor", "Taser range colour", esp.zeus_distance_color)),
		};

		static Control worldTracers[] = {
			MakeToggle("bulletTracers", "Bullet tracers", esp.beam_enabled),
			MakeDropdown("bulletTracersType", "Type", esp.beam_type, TRACER_OPTIONS),
			BindColor("bulletTracersColor", "Bullet tracers colour", esp.beam_color),
		};
		static Control worldImpacts[] = {
			MakeToggle("clientImpacts", "Client impacts", g_Vars.misc.impacts_spoof),
			Inline(BindColor("clientImpactsColor", "Client impacts colour", esp.client_impacts)),
			MakeToggle("serverImpacts", "Server impacts", g_Vars.misc.server_impacts_spoof),
			Inline(BindColor("serverImpactsColor", "Server impacts colour", esp.server_impacts)),
		};
		static Control worldRemovals[] = {
			BindFlags("removals", "Remove", { &esp.remove_smoke, &esp.remove_flash, &esp.remove_scope, &esp.remove_scope_zoom,
				&esp.remove_scope_blur, &esp.remove_recoil_shake, &esp.remove_recoil_punch, &esp.remove_bob }, REMOVAL_OPTIONS),
			MakeDropdown("scopeEffectType", "Scope effect", esp.remove_scope_type, SCOPE_TYPE_OPTIONS),
			// the gradient lines' own settings: hidden while the effect is Static (0)
			HiddenWhen(MakeSlider("scopeLineLength", "Line length", esp.scope_line_length, 1, 100, " px"), nullptr, &esp.remove_scope_type),
			HiddenWhen(MakeSlider("scopeLineGap", "Line gap", esp.scope_line_gap, 1, 100, " px"), nullptr, &esp.remove_scope_type),
			HiddenWhen(MakeSlider("scopeLineThickness", "Line thickness", esp.scope_line_thickness, 1, 5, " px"), nullptr, &esp.remove_scope_type),
			HiddenWhen(Info(MakeSlider("scopeLineSpeed", "Animation speed", esp.scope_line_speed, 1, 500, "%"),
				"How fast the lines grow in when you scope and shrink out after: 100% takes a second, 200% half a second."),
				nullptr, &esp.remove_scope_type),
			HiddenWhen(Info(MakeToggle("scopeLineSpread", "Spread with inaccuracy", esp.scope_line_spread),
				"Pushes the lines out to your weapon's current spread and inaccuracy, as hit chance sees it."),
				nullptr, &esp.remove_scope_type),
			HiddenWhen(BindColor("scopeLineInner", "Inner colour", esp.scope_line_inner), nullptr, &esp.remove_scope_type),
			HiddenWhen(BindColor("scopeLineOuter", "Outer colour", esp.scope_line_outer), nullptr, &esp.remove_scope_type),
			Info(MakeToggle("sameScopeSensitivity", "Same sensitivity in scope", esp.same_scope_sensitivity),
				"Your mouse turns as far scoped as it does unscoped. Off: the game slows it down with the zoom."),
			Info(MakeToggle("viewmodelInScope", "Viewmodel in scope", esp.viewmodel_in_scope),
				"Keeps your gun on screen while a sniper is scoped, instead of the game hiding it."),
			MakeToggle("removeSleeves", "Remove sleeves", esp.remove_sleeves),
			MakeToggle("disablePostProcessing", "Disable post processing", esp.remove_post_proccesing),
		};
		static Control worldEffects[] = {
			MakePanel("worldTracersPanel", "Bullet tracers", worldTracers),
			MakePanel("worldImpactsPanel", "Bullet impacts", worldImpacts),
			MakePanel("worldRemovalsPanel", "Removals", worldRemovals),
			Info(MakeDropdown("ragdollPhysics", "Ragdoll physics", esp.ragdoll_physics, RAGDOLL_OPTIONS),
				"How bodies fall, on your screen only: without physics, floating, or flung upwards."),
			Info(MakeToggle("wireframeFire", "Wireframe fire", esp.wireframe_fire),
				"Molotov and incendiary flames drawn as wireframe, so you can see through them."),
		};

		static Control worldCrosshairs[] = {
			MakeToggle("penetrationCrosshair", "Penetration crosshair", esp.autowall_crosshair),
			MakeToggle("forceCrosshair", "Sniper crosshair", esp.force_sniper_crosshair),
		};
		static Control worldWindows[] = {
			MakeToggle("keybindList", "Keybind list", settings.screenKeybinds),
			MakeToggle("spectatorList", "Spectator list", esp.spec_window_enabled),
		};
		static Control worldScreen[] = {
			MakeToggle("radar", "Radar", g_Vars.misc.ingame_radar),
			MakeToggle("preserveKillfeed", "Keep kill feed", esp.preserve_killfeed),
			MakeToggle("visualizeDamage", "Damage numbers", esp.visualize_damage),
			Info(MakeToggle("netInfo", "Net info bar", esp.net_info),
				"A strip along the bottom: ping, frames per second, the server's frame-time variance and your speed."),
			Inline(BindColor("netInfoColor", "Net info bar colour", esp.net_info_color)),
			MakePanel("worldCrosshairsPanel", "Crosshairs", worldCrosshairs),
			MakePanel("worldWindowsPanel", "Windows", worldWindows),
		};

		// left: the map, its look and the view; right: what is drawn in the world, effects, and the screen
		static Group world[] = {
			{ "MAP",       worldMap,     IM_ARRAYSIZE(worldMap),     nullptr, 0, nullptr, 0, 0 },
			{ "WORLD ESP", worldEsp,     IM_ARRAYSIZE(worldEsp),     nullptr, 0, nullptr, 0, 1 },
			{ "LOOK",      worldLook,    IM_ARRAYSIZE(worldLook),    nullptr, 0, nullptr, 0, 0 },
			{ "EFFECTS",   worldEffects, IM_ARRAYSIZE(worldEffects), nullptr, 0, nullptr, 0, 1 },
			{ "VIEW",      worldView,    IM_ARRAYSIZE(worldView),    nullptr, 0, nullptr, 0, 0 },
			{ "HUD",       worldScreen,  IM_ARRAYSIZE(worldScreen),  nullptr, 0, nullptr, 0, 1 },
			// the panels' rows, never drawn as cards: listed so configs save them and search finds them
			{ "LIGHTING",        worldLighting,    IM_ARRAYSIZE(worldLighting),    &inPicker, 1 },
			{ "SKY",             worldSky,         IM_ARRAYSIZE(worldSky),         &inPicker, 1 },
			{ "FOG",             worldFog,         IM_ARRAYSIZE(worldFog),         &inPicker, 1 },
			{ "WEATHER",         worldWeather,     IM_ARRAYSIZE(worldWeather),     &inPicker, 1 },
			{ "SHADOWS",         worldShadows,     IM_ARRAYSIZE(worldShadows),     &inPicker, 1 }, // off the page; still saved
			{ "FIELD OF VIEW",   worldFov,         IM_ARRAYSIZE(worldFov),         &inPicker, 1 },
			{ "ASPECT RATIO",    worldAspect,      IM_ARRAYSIZE(worldAspect),      &inPicker, 1 },
			{ "THIRD PERSON",    worldThirdPerson, IM_ARRAYSIZE(worldThirdPerson), &inPicker, 1 },
			{ "DROPPED WEAPONS", worldDropped,     IM_ARRAYSIZE(worldDropped),     &inPicker, 1 },
			{ "BULLET TRACERS",  worldTracers,     IM_ARRAYSIZE(worldTracers),     &inPicker, 1 },
			{ "BULLET IMPACTS",  worldImpacts,     IM_ARRAYSIZE(worldImpacts),     &inPicker, 1 },
			{ "REMOVALS",        worldRemovals,    IM_ARRAYSIZE(worldRemovals),    &inPicker, 1 },
			{ "CROSSHAIRS",      worldCrosshairs,  IM_ARRAYSIZE(worldCrosshairs),  &inPicker, 1 },
			{ "WINDOWS",         worldWindows,     IM_ARRAYSIZE(worldWindows),     &inPicker, 1 },
		};

		/* ---- Misc ---- */

		auto& misc = g_Vars.misc;
		static Control miscMovement[] = {
			MakeToggle("autoJump", "Auto jump", misc.autojump),
			MakeToggle("autoStrafer", "Auto strafe", misc.autostrafer),
			MakeToggle("directionalStrafe", "Directional strafe", misc.autostrafer_wasd),
			MakeToggle("autoPeek", "Auto peek", misc.autopeek),
			Info(MakeToggle("retrackPeek", "Retrack peek", misc.retrack_peek),
				"After an auto peek shot, chokes while you walk back, so enemies see you jump back instead of walking. The shot "
				"itself always goes out at once."),
			MakeToggle("autoPeekVisualise", "Auto peek visualise", misc.autopeek_visualise),
			Inline(BindColor("autoPeekColor", "Auto peek colour", misc.autopeek_color)),
			MakeToggle("instantStop", "Instant stop in air", misc.instant_stop),
			MakeToggle("edgeJump", "Edge jump", misc.edgejump),
			MakeToggle("fastStop", "Fast stop", misc.quickstop),
			MakeToggle("accurateWalk", "Accurate walk", misc.accurate_walk),
			Info(MakeToggle("slideWalk", "Slide walk", misc.slide_walk),
				"Your legs slide instead of running, for other players and on your own model. Only at running speed on the "
				"ground: walking, crouching and fake-walk are too slow for it."),
			MakeToggle("infiniteStamina", "Infinite stamina", misc.fastduck),
		};
		static Control miscGeneral[] = {
			MakeToggle("clanTag", "Clan tag", misc.clantag_changer),
			MakeToggle("watermark", "Watermark", settings.screenWatermark),
			BindFlags("indicators", "Indicators", { &esp.indicator_exploits, &esp.indicator_dmg, &esp.indicator_baim,
				&esp.indicator_lby, &esp.indicator_breaklc, &esp.indicator_side, &esp.indicator_bomb }, INDICATOR_OPTIONS),
			MakeToggle("antiAimArrows", "Real and fake arrows", esp.aa_arrows),
			BindFlags("notifications", "Notifications", { &esp.event_bomb, &esp.event_dmg, &esp.event_harm,
				&esp.event_buy, &esp.event_resolver }, EVENT_OPTIONS),
			MakeToggle("overrideLogColor", "Override log colour", misc.print_color),
			Inline(BindColor("logColor", "Log colour", misc.log_color)),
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
		static Group miscTab[] = {
			{ "MOVEMENT", miscMovement, IM_ARRAYSIZE(miscMovement) },
			{ "GENERAL",  miscGeneral,  IM_ARRAYSIZE(miscGeneral) },
			{ "BUY BOT",  miscBuyBot,   IM_ARRAYSIZE(miscBuyBot) },
			{ "MENU",     miscMenu,     IM_ARRAYSIZE(miscMenu) },
		};

		/* ---- Nades ---- */

		// Import, Copy all and Paste are buttons over the list (DrawNadeList)
		static Control nadesHelper[] = {
			MakeToggle("nadeHelper", "Nade helper", misc.nade_helper),
			MakeToggle("nadeTagCustom", "Custom tag colour", misc.nade_tag_custom),
			Inline(BindColor("nadeTagColor", "Tag colour", misc.nade_tag_color)),
			MakeToggle("nadeAssist", "Auto throw", misc.nade_assist),
			// one row for fast throw and the skipped draw (old configs: on if any of nadeFastThrow, nadeFastSwap, nadeSkipDraw
			// was, menu/config.cpp)
			Info(MakeToggle("nadeFast", "Fast nades", misc.nade_fast),
				"Throw: auto throw runs a half or right-click throw's strength slide in one go, on a tick charge it takes while you "
				"stand still with a grenade out and nothing pressed (no double tap key needed; shares double tap's charge). "
				"Skip animation: your own view model shows the grenade ready at once (visual only; the server still decides when "
				"the pin comes out)."),
			MakeToggle("nadeRecord", "Record throws", misc.nade_record),
			MakeToggle("nadeOnlyHeld", "Only the grenade in hand", misc.nade_only_held),
			MakeSlider("nadeDrawDistance", "Draw distance", misc.nade_draw_distance, 250, 4000, " units"),
		};
		// One card for the lineup picked in the list (else the one you stand on): edit mode, changes write straight back.
		// With "+ New lineup" picked, or nothing, it builds a new one instead (create mode, title NEW LINEUP, Save).
		// Transient: saved in a config, loading it wrote stale values over that lineup
		auto& nadeEditor = nade::GetEditor();
		static Control nadesEditor[] = {
			// names
			Transient(MakeText("nadeFrom", "From", nadeEditor.from)),
			Transient(MakeText("nadeTo", "To", nadeEditor.to)),
			Transient(MakeText("nadeDescription", "Description", nadeEditor.description)),
			ShownWith(MakeAction("nadeRename", "Save names", nade::RenameSelected), &nadeEditor.existing),
			// position
			MakeAction("nadeUseSpot", "Use my spot", nade::UseSpot),
			MakeAction("nadeUseAim", "Use my aim", nade::UseAim),
			ShownWith(EnabledWith(Info(MakeAction("nadeTeleport", "Teleport there", nade::TeleportToSelected),
				"Needs sv_cheats 1 (local server): runs the game's setpos_exact and setang_exact."), &nadeEditor.cheats), &nadeEditor.existing),
			ShownWith(MakeAction("nadeWalk", "Walk there", nade::WalkToSelected), &nadeEditor.existing),
			Transient(MakeSlider("nadePitch", "Pitch", nadeEditor.pitch, -89.0f, 89.0f, 2)),
			Transient(MakeSlider("nadeYaw", "Yaw", nadeEditor.yaw, -180.0f, 180.0f, 2)),
			// throw
			Transient(MakeDropdown("nadeStyle", "Throw", nadeEditor.style, NADE_STYLE_OPTIONS)),
			Info(Transient(MakeSlider("nadeStrength", "Strength", nadeEditor.strength, 0.0f, 100.0f, 0, "%")),
				"100% is a left click, 50% both buttons, 0% a right click. Anything between is reached by holding the buttons for "
				"just long enough, so it comes out the same every time."),
			Info(Transient(MakeToggle("nadeSuperToss", "Super toss", nadeEditor.superToss)),
				"The longest throw the game allows: a run at full speed, 100% strength, and a jump timed so the nade leaves with "
				"all of its lift. Off puts your own throw settings back. A recorded bunny hop run-up goes further still."),
			ShownWith(Transient(MakeSlider("nadeRunTicks", "Run before throw", nadeEditor.runTicks, 1, 64, " ticks")), &nadeEditor.run),
			ShownWith(Dial(Transient(MakeSlider("nadeRunDir", "Run direction", nadeEditor.runYaw, -180.0f, 180.0f, 0, DEGREES))), &nadeEditor.run),
			ShownWith(Info(Transient(MakeSlider("nadeJumpTicks", "Throw after jump", nadeEditor.jumpTicks, -7, 32, " ticks")),
				"Below 0 the jump comes after letting go. The nade leaves 7 ticks after that, so -7 gives it the most lift."), &nadeEditor.jump),
			Transient(MakeToggle("nadeDuck", "Crouch", nadeEditor.duck)),
			// a recorded run-up, one part at a time
			ShownWith(Info(Transient(MakeSlider("nadePart", "Part", nadeEditor.part, 1, 2)),
				"Which stretch of the recorded movement the rows under it change. It is drawn in the theme colour in the game."), &nadeEditor.manyParts),
			ShownWith(Info(Transient(MakeSlider("nadePartTicks", "Length", nadeEditor.partTicks, 1, 2, " ticks")),
				"Longer or shorter: moves the jump, or the throw, at its end. A hop has none, it lasts until you land."), &nadeEditor.partHasLength),
			ShownWith(Dial(Info(Transient(MakeSlider("nadePartTurn", "Turn", nadeEditor.partTurn, -180.0f, 180.0f, 0, DEGREES)),
				"Turns the path from the start of this part on. Your aim at the throw stays: that is Pitch and Yaw.")), &nadeEditor.hasParts),
			ShownWith(Transient(MakeToggle("nadePartDuck", "Crouch in this part", nadeEditor.partDuck)), &nadeEditor.hasParts),
			// actions
			HiddenWhen(MakeAction("nadeSave", "Save", nade::SaveNew), &nadeEditor.existing, nullptr),
			ShownWith(MakeAction("nadeTest", "Test throw", nade::TestSelected), &nadeEditor.existing),
			ShownWith(MakeAction("nadeCopy", "Copy", nade::CopySelected), &nadeEditor.existing),
			ShownWith(MakeAction("nadeDuplicate", "Duplicate", nade::DuplicateSelected), &nadeEditor.existing),
			ShownWith(MakeAction("nadeDelete", "Delete", nade::DeleteSelected), &nadeEditor.existing),
		};
		nadeDeleteRow = &nadesEditor[IM_ARRAYSIZE(nadesEditor) - 1];
		for (Control& row : nadesEditor) {
			if (row.value == &nadeEditor.part)
				nadePartRow = &row;
			if (row.value == &nadeEditor.partTicks)
				nadePartTicksRow = &row;
		}
		// the map's lineups are the list under these cards (DrawNadeList)
		static Group nadesTab[] = {
			{ "NADE HELPER", nadesHelper, IM_ARRAYSIZE(nadesHelper) },
			{ "LINEUP",      nadesEditor, IM_ARRAYSIZE(nadesEditor) },
		};
		nadeLineupCard = &nadesTab[1];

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
		/* ---- Debug ---- */

		static Control debugGeneral[] = {
			Info(MakeToggle("resolverDebug", "Debug logs", misc.resolver_debug),
				"Detailed logs in the console and in log files next to the game, for tuning and for sending in when "
				"something misses. Pick which below."),
			ShownWith(Info(MakeMultiSelect("debugOutput", "Output", misc.debug_output, DEBUG_OUTPUT_OPTIONS),
				"Console: lines in the in-game console as they happen. Log files: log.resolver, log.antiaim and "
				"log.doubletap in the game folder. Log files alone keeps the console quiet while you play."), &misc.resolver_debug),
		};
		static Control debugLogs[] = {
			Info(MakeToggle("debugShots", "Shot reports", misc.debug_shots),
				"A full [shot] report for every shot: your speed and eye, the target's record and resolver, walls, timing, "
				"where the bullets went, and what a hit taught the resolver."),
			Info(MakeToggle("debugAimbot", "Aimbot", misc.debug_aimbot),
				"[autostop] stops that ended without a shot, [rage] kills held back and why, [retro-fire] moved shots."),
			Info(MakeToggle("debugAntiAim", "Anti-aim", misc.debug_antiaim),
				"[aa] every shot at you (where it passed, what it aimed at) and [lby] every flick, whether it landed, and "
				"your ping."),
			Info(MakeToggle("debugExploits", "Exploits", misc.debug_exploits),
				"Double tap charge and shots, hide shots and the server's command limit."),
			Info(MakeToggle("debugResolver", "Resolver", misc.debug_resolver),
				"[resolver] what each player's movement taught it (which side their feet stood when they started moving)."),
			Info(MakeToggle("debugGloves", "Gloves", misc.debug_gloves),
				"[gloves] every 2 seconds: our glove, its item and model, and what the first-person arms check before using it."),
			Info(MakeToggle("debugSkins", "Skins", misc.debug_skins),
				"[skins] once for each weapon you carry and each time its skin is rebuilt: the skin wanted, what the server "
				"sent and whether it was repainted."),
			Info(MakeToggle("debugWeather", "Weather", misc.debug_weather),
				"[weather] the state of the rain or snow every 2 seconds: the entity, its effects and how many drops they "
				"hold, and the game's own test of the rain volume."),
			Info(MakeToggle("debugLandingShots", "Landing shots (data)", misc.debug_landing_shots),
				"For measuring only: the ragebot fires straight after a landing instead of waiting for your eye height to "
				"settle, so the shot report's eye line shows where the server really fired from. Some of these shots miss. "
				"Leave off to play."),
		};
		static Group debug[] = {
			{ "DEBUG", debugGeneral, IM_ARRAYSIZE(debugGeneral) },
			{ "LOGS",  debugLogs,    IM_ARRAYSIZE(debugLogs) },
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
		};
		static Control skinsKnife[] = {
			Transient(MakeDropdown("skinKnife", "Model", skins::knife, skins::PLACEHOLDER)),
		};
		skins::knifeRow = &skinsKnife[0];
		static Control skinsGloves[] = {
			Info(Transient(MakeDropdown("skinGloves", "Model", skins::glove, skins::PLACEHOLDER)),
				"Your gloves, in first person and on your own model in thirdperson. Shown in your game only; others see the "
				"server's."),
		};
		skins::gloveRow = &skinsGloves[0];
		// the weapons themselves are the grid under these cards (skins::DrawGrid)
		static Group skinsTab[] = {
			{ "SKINS",  skinsGeneral, IM_ARRAYSIZE(skinsGeneral) },
			{ "KNIFE",  skinsKnife,   IM_ARRAYSIZE(skinsKnife) },
			{ "GLOVES", skinsGloves,  IM_ARRAYSIZE(skinsGloves) },
		};

		/* ---- Player list ---- */

		// Transient: kept by Steam ID in players.json, not in configs
		auto& player = playerlist::editing;
		static Control playerListPlayer[] = {
			Transient(MakeDropdown("playerPick", "Player", playerlist::choice, playerlist::NOBODY)),
			Info(Transient(MakeToggle("playerFriendly", "Friendly", player.friendly)),
				"Never a target: no shots, knife or zeus from the aimbot."),
			Info(Transient(MakeToggle("playerPriority", "Priority", player.priority)),
				"The aimbot picks them ahead of everyone without it."),
			Info(Transient(MakeToggle("playerForceSafe", "Force safe point", player.forceSafe)),
				"Only shoots them where their real, LBY and fake models overlap."),
		};
		playerlist::choiceRow = &playerListPlayer[0];
		static Control playerListOverrides[] = {
			Transient(MakeToggle("playerOwnDamage", "Own min damage", player.ownDamage)),
			ShownWith(Transient(MakeSlider("playerMinDamage", "Minimum damage (100+ = HP+)", player.minDamage, 1, 130, " hp")), &player.ownDamage),
			Transient(MakeToggle("playerOwnHitChance", "Own hit chance", player.ownHitchance)),
			ShownWith(Transient(MakeSlider("playerHitChance", "Hit chance", player.hitchance, 0, 100, "%")), &player.ownHitchance),
			Transient(MakeToggle("playerOwnHitboxes", "Own hitboxes", player.ownHitboxes)),
			// HITBOX_OPTIONS is in players::HitboxBit's order
			ShownWith(Transient(MakeMultiSelect("playerHitboxes", "Hitboxes", player.hitboxes, HITBOX_OPTIONS)), &player.ownHitboxes),
		};
		// the pattern and everyone on the server are under these cards (playerlist::Draw)
		static Group playerList[] = {
			{ "PLAYER",    playerListPlayer,    IM_ARRAYSIZE(playerListPlayer),    &playerlist::hasPick, 1 },
			{ "OVERRIDES", playerListOverrides, IM_ARRAYSIZE(playerListOverrides), &playerlist::hasPick, 1 },
		};

		// no Braces or List icon: those ask menu.cpp for the script and player list panes
		static Tab tabs[] = {
			{ "Rage",     rage,     IM_ARRAYSIZE(rage),     TabIcon::Crosshair },
			{ "Weapons",  weapons,  IM_ARRAYSIZE(weapons),  TabIcon::Rifle },
			{ "Anti-aim", antiAim,  IM_ARRAYSIZE(antiAim),  TabIcon::Compass },
			{ "Player list", playerList, IM_ARRAYSIZE(playerList), TabIcon::Roster, nullptr, playerlist::Draw },
			{ "Players",  players,  IM_ARRAYSIZE(players),  TabIcon::Person, DrawPlayersPreview },
			{ "World",    world,    IM_ARRAYSIZE(world),    TabIcon::Globe },
			{ "Skins",    skinsTab, IM_ARRAYSIZE(skinsTab), TabIcon::Crate, nullptr, skins::DrawGrid },
			{ "Misc",     miscTab,  IM_ARRAYSIZE(miscTab),  TabIcon::Sliders },
			{ "Nades",    nadesTab, IM_ARRAYSIZE(nadesTab), TabIcon::Grenade, nullptr, DrawNadeList },
			{ "Style",    style,    IM_ARRAYSIZE(style),    TabIcon::Droplet },
			{ "Debug",    debug,    IM_ARRAYSIZE(debug),    TabIcon::Terminal },
		};

		static Category categories[] = {
			{ "Aimbot",        tabs + 0, 4 },
			{ "Visuals",       tabs + 4, 3 },
			{ "Miscellaneous", tabs + 7, 4 },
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
		ReleaseIdlePreviews();
		logos::Sync();
		maps::Sync();
		for (const ColorBinding& binding : colorBindings)
			*binding.target = ToFloatColor(ResolveColor(binding.value));

		constexpr int SHINY = 5; // in MATERIAL_OPTIONS
		for (ShinyCheck& check : shinyChecks)
			check.on = *check.material == SHINY;

		for (const FlagsBinding& binding : flagsBindings)
			for (size_t bit = 0; bit < binding.targets.size(); ++bit)
				*binding.targets[bit] = (binding.mask >> bit) & 1;

		// each feature runs on "feature && its KeyBind_t"; the row's own hotkey now drives the feature
		const std::pair<bool*, KeyBind_t*> keyedFeatures[] = {
			{ &g_Vars.rage.enabled, &g_Vars.rage.key },
			{ &g_Vars.misc.extended_backtrack, &g_Vars.misc.extended_backtrack_key },
			{ &g_Vars.rage.exploit, &g_Vars.rage.double_tap_bind },
			{ &g_Vars.misc.slow_walk, &g_Vars.misc.slow_walk_bind },
			{ &g_Vars.misc.third_person, &g_Vars.misc.third_person_bind },
			{ &g_Vars.misc.autopeek, &g_Vars.misc.autopeek_bind },
			{ &g_Vars.misc.nade_assist, &g_Vars.misc.nade_assist_bind },
			{ &g_Vars.misc.edgejump, &g_Vars.misc.edgejump_bind },
			{ &g_Vars.misc.air_jump, &g_Vars.misc.air_jump_bind },
			{ &g_Vars.misc.instant_stop, &g_Vars.misc.instant_stop_key }, // its old key flag was never set any more
		};
		for (const auto& [feature, bind] : keyedFeatures)
			bind->enabled = *feature;

		// one direction at a time, in the cheat's order (-1 off, 0 left, 1 back, 2 right): the row just switched on (by
		// its key or a click) wins until it goes off. wasOn is taken before the losers are cleared: a held key writes its
		// row again every frame, and that must not count as a new press.
		static int  direction = -1;
		static bool wasOn[3] = {};
		bool* const manualRows[3] = { &manualLeft, &manualBack, &manualRight };
		if (direction >= 0 && !*manualRows[direction])
			direction = -1;
		for (int row = 2; row >= 0; --row)
		{
			const bool on = *manualRows[row];
			if (on && (!wasOn[row] || direction < 0))
				direction = row;
			wasOn[row] = on;
		}
		for (int row = 0; row < 3; ++row)
			*manualRows[row] = row == direction;

		// the Manual toggle gates it
		g_Vars.globals.manual_aa = g_Vars.antiaim.manual ? direction : -1;

		nadeLineupCard->title = nade::GetEditor().existing ? "LINEUP" : "NEW LINEUP";
		nadeDeleteRow->label = nade::DeleteArmed() ? "Click again to delete" : "Delete";
		nadePartRow->label = nade::GetEditor().partName;
		nadePartRow->maxValue = static_cast<float>(std::max(nade::GetEditor().parts, 2));
		nadePartTicksRow->maxValue = static_cast<float>(nade::GetEditor().partMaxTicks);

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
