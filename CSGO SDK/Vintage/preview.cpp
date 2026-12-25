// The Players tab's preview pane: a player wearing the ESP, chams and glow settings as they stand, so a toggle or a
// colour shows the moment it changes. It is drawn with ImGui and not by the game: the fonts are close, not identical.
//
// The player is the game's own model, read from its files and drawn in software (player_model.hpp), so chams show
// in their material and a drag turns it. When the model can't be read, the owner's flat picture stands in
// (assets/preview-figure.png, carried in the DLL as figure_png.hpp), with chams as a flat colour over it.
// Not shown: the chams' animated layer, wireframes and rim light.

#include "bindings.hpp"
#include "figure_png.hpp"
#include "viewmodel_png.hpp"
#include "host.hpp"
#include "player_model.hpp"
#include "vpk.hpp"
#include "style.h"
#include "menu.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "controls/controls.h"
#include "defs.h"
#include "../Features/Visuals/EspFlags.hpp"
#include "../Features/Visuals/ShownModelMath.hpp"
#include <string>
#include "../SDK/CVariables.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace menu
{
	using namespace menu::theme;

	int playersView = 0;

	namespace
	{
		constexpr ImU32 SHADOW     = Hex(0x000000, 190);

		struct Rect { ImVec2 min, max; };

		ImU32 Ink(const FloatColor& color, float alpha = 1.0f)
		{
			return ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, color.a * alpha));
		}

		/* ---- the figure ---- */

		// Where things are in the picture, as shares of its width and height. The body stands left of the
		// picture's middle: the rifle's barrel takes the right of it.
		constexpr float BODY_MIDDLE = 0.352f; // the line through the head and between the feet
		constexpr float BODY_RIGHT  = 0.704f; // the ESP box's right edge: as far right of the middle as the left arm is left

		// the skeleton the ESP draws through it, joint to joint
		struct Bone { float fromX, fromY, toX, toY; };
		constexpr Bone BONES[] = {
			{ 0.357f, 0.059f, 0.357f, 0.144f }, // head to neck
			{ 0.357f, 0.144f, 0.363f, 0.461f }, // spine
			{ 0.357f, 0.144f, 0.170f, 0.182f }, { 0.170f, 0.182f, 0.050f, 0.306f }, { 0.050f, 0.306f, 0.266f, 0.362f }, // the arm on the grip
			{ 0.357f, 0.144f, 0.545f, 0.182f }, { 0.545f, 0.182f, 0.613f, 0.292f }, { 0.613f, 0.292f, 0.596f, 0.376f }, // the arm under the handguard
			{ 0.363f, 0.461f, 0.272f, 0.475f }, { 0.272f, 0.475f, 0.221f, 0.665f }, { 0.221f, 0.665f, 0.187f, 0.939f }, // legs
			{ 0.363f, 0.461f, 0.460f, 0.475f }, { 0.460f, 0.475f, 0.511f, 0.665f }, { 0.511f, 0.665f, 0.516f, 0.939f },
		};

		// the picture's three textures, made on first use (the game's device exists by the time the menu draws)
		const vintage::host::Cutout& Pictures()
		{
			static vintage::host::Cutout cutout;
			static bool tried = false;
			if (!tried) {
				tried = true;
				vintage::host::LoadCutout(PREVIEW_FIGURE_PNG, sizeof(PREVIEW_FIGURE_PNG), cutout);
			}
			return cutout;
		}

		struct Figure
		{
			ImVec2 min; // the flat picture's top left; the model's own, for the one in 3D
			float  width, height;
			float  middle = 0.0f, right = 0.0f; // the line through the head, and the ESP box's right edge

			ImVec2 At(float x, float y) const { return ImVec2(min.x + x * width, min.y + y * height); }
			float  Middle() const { return std::floor(middle); }
			Rect   Box() const { return { min, ImVec2(std::floor(right), min.y + height) }; }
		};

		void Picture(ImDrawList* drawList, const Figure& figure, ImTextureID texture, ImU32 tint = IM_COL32_WHITE, ImVec2 shift = ImVec2(0.0f, 0.0f))
		{
			const ImVec2 min(figure.min.x + shift.x, figure.min.y + shift.y);
			drawList->AddImage(texture, min, ImVec2(min.x + figure.width, min.y + figure.height), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), tint);
		}

		// How a figure is dressed. Chams paint it one colour (a little of the picture is left showing through, so
		// it still reads as a body). The inner glow is a band of its colour along the inside of the outline.
		struct Look
		{
			bool       chams = false;
			FloatColor body;
			bool       rim = false;
			FloatColor rimColor;
			float      rimStrength = 0.0f; // 0..100, the slider's own range
		};

		// a picture dressed in a look: the player by default, or one part of the viewmodel
		void DrawFigure(ImDrawList* drawList, const Figure& figure, const Look& look, const vintage::host::Cutout* part = nullptr)
		{
			constexpr float LIFT  = 0.20f; // the tint is lifted toward white, or the dark picture times it is near black
			constexpr float FLOOD = 0.30f; // a flat wash of the colour over it, so dark cloth still takes the colour

			// Chams keep the picture's own shading: it is drawn multiplied by the colour (the image tint), then washed
			// with a little of the flat colour. Covering it flat lost the model to a silhouette
			const auto& pictures = part ? *part : Pictures();
			if (!look.chams)
				Picture(drawList, figure, pictures.picture);
			else {
				Picture(drawList, figure, pictures.picture, Mix(Ink(look.body) | IM_COL32_A_MASK, IM_COL32_WHITE, LIFT));
				Picture(drawList, figure, pictures.mask, Ink(look.body, FLOOD));
			}
			if (look.rim)
				Picture(drawList, figure, pictures.rim, Ink(look.rimColor, 0.45f + 0.55f * std::clamp(look.rimStrength / 100.0f, 0.0f, 1.0f)));
		}

		// the glow outline: the figure's shape in the glow colour, smeared a few pixels every way round, drawn
		// before the figure that covers its middle
		void Halo(ImDrawList* drawList, const Figure& figure, const FloatColor& color)
		{
			constexpr int DIRECTIONS = 8;
			const ImU32 ink = Ink(color, 0.07f);
			for (const float reach : { 1.5f, 3.0f, 4.5f })
				for (int direction = 0; direction < DIRECTIONS; ++direction) {
					const float angle = 6.2831853f * direction / DIRECTIONS; // a full turn
					Picture(drawList, figure, Pictures().mask, ink, ImVec2(std::cos(angle) * Scaled(reach), std::sin(angle) * Scaled(reach)));
				}
		}

		void Skeleton(ImDrawList* drawList, const Figure& figure, ImU32 color)
		{
			for (const Bone& bone : BONES)
				drawList->AddLine(figure.At(bone.fromX, bone.fromY), figure.At(bone.toX, bone.toY), color, Scaled(1.0f));
		}

		// the stage it stands on: a soft neutral spotlight behind it and a shadow under its feet
		void Stage(ImDrawList* drawList, const Figure& figure)
		{
			constexpr int LAYERS = 7;
			const ImVec2 middle(figure.Middle(), figure.min.y + figure.height * 0.46f), feet(figure.Middle(), figure.min.y + figure.height * 0.985f);
			for (int layer = LAYERS; layer >= 1; --layer) {
				const float share = float(layer) / LAYERS;
				drawList->AddEllipseFilled(middle, ImVec2(figure.height * 0.42f * share, figure.height * 0.60f * share), Hex(0x2C3446, 9), 0.0f, 48);
			}
			for (int layer = 5; layer >= 1; --layer)
				drawList->AddEllipseFilled(feet, ImVec2(figure.height * 0.30f * layer / 5.0f, figure.height * 0.028f * layer / 5.0f), Hex(0x000000, 34), 0.0f, 32);
		}


		/* ---- the ESP editor: drag an element to move it, scroll over it to resize it, right-click it for its settings ---- */

		enum Element { NAME, HEALTH, AMMO, LBY, WEAPON, ICON, FLAGS, ELEMENT_COUNT };

		struct ElementInfo
		{
			const char* title;
			const char* xId;
			const char* yId;
			const char* const rows[5]; // the right-click menu: these controls by id, then Reset
		};

		const ElementInfo ELEMENTS[ELEMENT_COUNT] = {
			{ "NAME", "espLayoutNameX", "espLayoutNameY", { "espName", "espNameColor", "espNameBold", "espLayoutNameSize" } },
			{ "HEALTH", "espLayoutHealthX", "espLayoutHealthY", { "espHealth", "espHealthOverride", "espHealthColor", "espLayoutHealthSize" } },
			{ "AMMO", "espLayoutAmmoX", "espLayoutAmmoY", { "espAmmo", "espAmmoColor", "espLayoutAmmoSize", nullptr } },
			{ "LBY TIMER", "espLayoutLbyTimerX", "espLayoutLbyTimerY", { "espLbyTimer", "espLbyTimerColor", "espLayoutLbyTimerSize", nullptr } },
			{ "WEAPON", "espLayoutWeaponX", "espLayoutWeaponY", { "espWeapon", "espWeaponColor", "espWeaponIcon", "espWeaponIconColor", "espLayoutWeaponSize" } },
			{ "WEAPON ICON", "espLayoutWeaponIconX", "espLayoutWeaponIconY", { "espWeaponIcon", "espWeaponIconColor", "espWeapon", "espWeaponColor", "espLayoutWeaponIconSize" } },
			{ "FLAGS", "espLayoutFlagsX", "espLayoutFlagsY", { "espFlags", "espLayoutFlagsSize", nullptr, nullptr } },
		};

		// an element's saved offset (axis 0 x, 1 y) or size (axis 2)
		int& Field(int element, int axis)
		{
			auto& esp = g_Vars.esp;
			switch (element) {
			case NAME:   return axis == 0 ? esp.layout_name_x   : axis == 1 ? esp.layout_name_y   : esp.layout_name_size;
			case HEALTH: return axis == 0 ? esp.layout_health_x : axis == 1 ? esp.layout_health_y : esp.layout_health_size;
			case AMMO:   return axis == 0 ? esp.layout_ammo_x   : axis == 1 ? esp.layout_ammo_y   : esp.layout_ammo_size;
			case LBY:    return axis == 0 ? esp.layout_lby_x    : axis == 1 ? esp.layout_lby_y    : esp.layout_lby_size;
			case WEAPON: return axis == 0 ? esp.layout_weapon_x : axis == 1 ? esp.layout_weapon_y : esp.layout_weapon_size;
			case ICON:   return axis == 0 ? esp.layout_icon_x   : axis == 1 ? esp.layout_icon_y   : esp.layout_icon_size;
			default:     return axis == 0 ? esp.layout_flags_x  : axis == 1 ? esp.layout_flags_y  : esp.layout_flags_size;
			}
		}

		// an element's move and size, as the preview draws them
		ImVec2 Shift(Element element) { return ImVec2(Scaled(float(Field(element, 0))), Scaled(float(Field(element, 1)))); }
		float Grow(Element element) { return Field(element, 2) / 100.0f; }
		// the pixel face only stays crisp at whole multiples of its size, as in game
		float PixelGrow(Element element) { return (std::max)(1.0f, std::round(Grow(element))); }

		const Control* FindById(const char* id)
		{
			int count = 0;
			const Tab* tabs = Tabs(count);
			for (int t = 0; t < count; ++t)
				for (int g = 0; g < tabs[t].groupCount; ++g)
					for (int c = 0; c < tabs[t].groups[g].controlCount; ++c)
						if (std::strcmp(tabs[t].groups[g].controls[c].id, id) == 0)
							return &tabs[t].groups[g].controls[c];
			return nullptr;
		}

		int editing = -1;     // whose right-click menu is open
		int editingFlag = -1; // which flag's, when a flag was right-clicked

		// The mouse over one drawn element: a ring round it, the drag, the wheel and the right-click. Called after the
		// element is drawn; the cursor is put back so the page's own layout carries on where it was
		void Edit(ImDrawList* drawList, Element element, ImVec2 min, ImVec2 max)
		{
			const float pad = Scaled(3.0f);
			min = ImVec2(min.x - pad, min.y - pad);
			max = ImVec2((std::max)(max.x, min.x + pad * 3.0f) + pad, (std::max)(max.y, min.y + pad * 3.0f) + pad);

			const ImVec2 cursor = ImGui::GetCursorScreenPos();
			ImGui::PushID(element);
			ImGui::SetCursorScreenPos(min);
			ImGui::InvisibleButton("##espElement", ImVec2(max.x - min.x, max.y - min.y));
			const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
			const ElementInfo& info = ELEMENTS[element];
			int& x = Field(element, 0);
			int& y = Field(element, 1);
			int& size = Field(element, 2);

			if (hovered || active) {
				drawList->AddRect(min, max, (accent & 0x00FFFFFFu) | ((active ? 230u : 140u) << 24), Scaled(3.0f), 0, Scaled(1.0f));
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
				ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // the wheel resizes this, it doesn't scroll the page
			}

			// a drag moves it in whole 1080p pixels, the remainder carried to the next frame
			static ImVec2 carry;
			if (ImGui::IsItemActivated())
				carry = ImVec2(0.0f, 0.0f);
			if (active) {
				const ImVec2 delta = ImGui::GetIO().MouseDelta;
				carry.x += delta.x / Scaled(1.0f);
				carry.y += delta.y / Scaled(1.0f);
				const int dx = int(carry.x), dy = int(carry.y);
				if (dx || dy) {
					x = std::clamp(x + dx, -200, 200);
					y = std::clamp(y + dy, -200, 200);
					carry.x -= float(dx);
					carry.y -= float(dy);
					Panel::Changed(info.xId);
					Panel::Changed(info.yId);
				}
			}

			const float wheel = ImGui::GetIO().MouseWheel;
			if (hovered && wheel != 0.0f) {
				size = std::clamp(size + (wheel > 0.0f ? 10 : -10), 50, 200);
				Panel::Changed(info.rows[0]);
			}
			if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
				editing = element;
			ImGui::PopID();
			ImGui::SetCursorScreenPos(cursor);
		}

		// A right-clicked flag's menu: shown or not, its colour, its nickname; then the column's size and reset
		void FlagMenu()
		{
			static const char* const TITLES[espflags::COUNT] = { "ZOOM", "FLASHED", "MONEY", "KEVLAR", "BOMB", "DEFUSING", "DISTANCE",
				"GRENADE PIN", "RESOLVER MODE", "LETHAL", "HIT CHANCE" };
			static const char* const IDS[espflags::COUNT] = { "Zoom", "Flashed", "Money", "Kevlar", "Bomb", "Defusing", "Distance", "Pin",
				"Resolver", "Lethal", "HitChance" };
			static int shown = -1;
			if (editingFlag >= 0) {
				ImGui::OpenPopup("##espFlagMenu");
				ImGui::SetNextWindowPos(ImGui::GetIO().MousePos);
				shown = editingFlag;
			}
			editingFlag = -1;

			if (BeginSmallPopup("##espFlagMenu", shown >= 0 && shown < espflags::COUNT ? TITLES[shown] : "Flag", Scaled(260.0f))) {
				if (shown >= 0 && shown < espflags::COUNT) {
					ImGui::PushItemWidth(-1.0f);
					const auto gap = [] { SmallPopupDivider(); };

					// shown or not: this flag's bit in the Flags setting
					if (const Control* flags = FindById("espFlags")) {
						int& mask = *static_cast<int*>(flags->value);
						bool on = (mask >> shown) & 1;
						if (Checkbox("Show", &on)) {
							mask = on ? (mask | (1 << shown)) : (mask & ~(1 << shown));
							Panel::Changed(flags->id);
						}
						gap();
					}
					char id[32];
					std::snprintf(id, sizeof(id), "espFlagColor%s", IDS[shown]);
					if (const Control* color = FindById(id)) {
						if (ColorSwatch(color->label, static_cast<ColorValue*>(color->value)))
							Panel::Changed(color->id);
						gap();
					}
					std::snprintf(id, sizeof(id), "espFlagName%s", IDS[shown]);
					if (const Control* name = FindById(id)) {
						if (TextBox(name->label, static_cast<char*>(name->value), name->capacity))
							Panel::Changed(name->id);
						ImGui::PushStyleColor(ImGuiCol_Text, TEXT_DIM);
						ImGui::PushTextWrapPos(0.0f);
						ImGui::TextUnformatted("Shown instead of the flag's word. A flag with a number keeps the number.");
						ImGui::PopTextWrapPos();
						ImGui::PopStyleColor();
						gap();
					}
					int& columnSize = Field(FLAGS, 2);
					if (Slider("Flags size", &columnSize, 50, 200, "%"))
						Panel::Changed("espLayoutFlagsSize");
					gap();
					if (Button("Reset position and size", ImVec2(-1.0f, 0.0f))) {
						Field(FLAGS, 0) = Field(FLAGS, 1) = 0;
						Field(FLAGS, 2) = 100;
						Panel::Changed("espLayoutFlagsX");
					}
					ImGui::PopItemWidth();
				}
				EndSmallPopup();
			}
		}

		// the right-click menu: the element's own rows, its size, and a reset
		void ElementMenu()
		{
			if (editing >= 0) {
				ImGui::OpenPopup("##espElementMenu");
				ImGui::SetNextWindowPos(ImGui::GetIO().MousePos);
			}
			static int shown = -1;
			if (editing >= 0)
				shown = editing;
			editing = -1;

			if (BeginSmallPopup("##espElementMenu", shown >= 0 && shown < ELEMENT_COUNT ? ELEMENTS[shown].title : "ESP", Scaled(260.0f))) {
				if (shown >= 0 && shown < ELEMENT_COUNT) {
					const ElementInfo& info = ELEMENTS[shown];
					ImGui::PushItemWidth(-1.0f);
					for (const char* id : info.rows) {
						const Control* control = id ? FindById(id) : nullptr;
						if (!control)
							continue;
						bool changed = false;
						switch (control->type) {
						case ControlType::Toggle:      changed = Checkbox(control->label, static_cast<bool*>(control->value)); break;
						case ControlType::Color:       changed = ColorSwatch(control->label, static_cast<ColorValue*>(control->value), control->extras, control->extrasCount); break;
						case ControlType::SliderInt:   changed = Slider(control->label, static_cast<int*>(control->value), int(control->minValue), int(control->maxValue), control->unit); break;
						case ControlType::MultiSelect: changed = MultiSelect(control->label, static_cast<int*>(control->value), control->options, control->optionCount); break;
						default: break;
						}
						if (changed)
							Panel::Changed(control->id);
						SmallPopupDivider();
					}
					if (Button("Reset position and size", ImVec2(-1.0f, 0.0f))) {
						Field(shown, 0) = Field(shown, 1) = 0;
						Field(shown, 2) = 100;
						Panel::Changed(info.xId);
					}
					ImGui::PopItemWidth();
				}
				EndSmallPopup();
			}
		}

		/* ---- the ESP around it ---- */

		// An ESP element that is switched off still shows in the editor, faint, so it can be right-clicked back on.
		// Text and Bar, and the health bar's own fills, draw at this share of their alpha
		float fade = 1.0f;
		constexpr float OFF_FADE = 0.28f;
		ImU32 Faded(ImU32 color)
		{
			const ImU32 alpha = ImU32(((color >> IM_COL32_A_SHIFT) & 0xFF) * fade + 0.5f);
			return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
		}

		// ESP text has a dark edge in game; here a one pixel drop shadow stands in for it. `bold` thickens the
		// strokes by drawing twice: the menu's own bold face is tracked wide, for headings
		void Text(ImDrawList* drawList, ImFont* font, float size, ImVec2 position, ImU32 color, const char* text, bool centred = false, bool bold = false)
		{
			if (centred)
				position.x -= font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x * 0.5f;
			position = ImVec2(std::floor(position.x), std::floor(position.y));
			drawList->AddText(font, size, ImVec2(position.x + 1.0f, position.y + 1.0f), Faded(SHADOW), text);
			drawList->AddText(font, size, position, Faded(color), text);
			if (bold)
				drawList->AddText(font, size, ImVec2(position.x + 0.6f, position.y), Faded(color), text);
		}

		// a bar with the ESP's dark backing; `fill` is the share shown
		void Bar(ImDrawList* drawList, ImVec2 min, ImVec2 max, float fill, ImU32 color)
		{
			drawList->AddRectFilled(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), Faded(Hex(0x0A0A0A, 180)));
			drawList->AddRectFilled(min, ImVec2(min.x + (max.x - min.x) * fill, max.y), Faded(color));
		}

		// Where the figure stands in the pane: as tall as the room allows, its body (not its rifle) `shiftX` off
		// the pane's middle. No height when the picture did not load or the pane is too short to show it.
		Figure Stand(const Rect& frame, float shiftX)
		{
			const auto& pictures = Pictures();
			const float room     = frame.max.y - frame.min.y - Scaled(150.0f); // the title and name above; bars and labels below
			if (!pictures.picture || room < Scaled(90.0f))
				return {};
			// as tall as the pane allows, and narrow enough that the rifle and the flags stay inside it
			const float fitsWidth = (frame.max.x - frame.min.x - Scaled(70.0f)) * pictures.height / pictures.width;
			const float height = std::floor((std::min)({ room, fitsWidth, Scaled(470.0f) }));
			const float width  = std::floor(height * pictures.width / pictures.height);
			const ImVec2 min(std::floor((frame.min.x + frame.max.x) * 0.5f + shiftX - width * BODY_MIDDLE), std::floor(frame.min.y + Scaled(66.0f)));
			return { min, width, height, min.x + width * BODY_MIDDLE, min.x + width * BODY_RIGHT };
		}

		/* ---- the figure in 3D: the game's own player model, drawn in software (player_model.hpp) ---- */

		constexpr char  ENEMY_MODEL[] = "models/player/custom_player/legacy/tm_phoenix";
		constexpr char  LOCAL_MODEL[] = "models/player/custom_player/legacy/ctm_sas";
		constexpr float START_TURN    = 20.0f; // degrees: a little of its side showing
		constexpr float FAKE_TURN     = 55.0f; // how far round from the body the fake ghost stands
		constexpr float WALL_SHARE    = 0.55f; // with behind-wall chams on, the legs stand behind a wall to show them

		struct Body3D
		{
			weaponview::PlayerModel model;
			ImTextureID texture = 0;
			ImVec2      origin;            // the picture's top left on screen
			int         width = 0, height = 0;
		};
		// one each: a switch of view shows its own model at once, with nothing read again. All three go when the page does
		std::unique_ptr<Body3D> enemyBody, localBody;
		std::unique_ptr<Body3D> fake; // the fake ghost, only while it shows
		int drawnFrame = -1;          // the last frame the page was drawn on

		Body3D& Made(std::unique_ptr<Body3D>& who)
		{
			if (!who)
				who = std::make_unique<Body3D>();
			return *who;
		}

		void Forget(std::unique_ptr<Body3D>& who)
		{
			if (who)
				vintage::host::Release(who->texture); // its picture is the host's, not the model's
			who.reset();
		}
		float  turn = START_TURN;     // dragged
		Rect   turnArea;              // the body as drawn this frame: a drag across it turns it
		bool   turnShown = false;
		vpk::Directory gameFiles;     // open only while a model is being read
		bool   gameFilesMissing = false, gameFilesWanted = false;

		// One chams pass in the renderer's terms. The menu's materials (Off, Flat, Material, Ghost, Outline, Shiny,
		// Metallic, Crystal) as its nearest (see player_model.hpp); an inner glow is its silhouette material.
		// Shine and pearl shape the Shiny material as they do in game: the highlight's strength, and the pearl colour
		// reflected (scaled by its amount). The glow strength widens the inner glow, as its falloff does in game.
		weaponview::PlayerPass Pass(bool on, int material, const FloatColor& color, bool rim, const FloatColor& rimColor, float rimStrength,
		                            float shine = 50.0f, float pearl = 0.0f, const FloatColor& pearlColor = FloatColor(1.0f, 1.0f, 1.0f, 1.0f))
		{
			constexpr int SHINY = 5;
			static constexpr int NEAREST[] = { 0, 1, 0, 5, 4, 2, 3, 5 };
			weaponview::PlayerPass pass;
			pass.enabled  = on && material > 0;
			pass.material = NEAREST[std::clamp(material, 0, int(IM_ARRAYSIZE(NEAREST)) - 1)];
			pass.color    = Ink(color);
			if (material == SHINY) {
				const float amount = std::clamp(pearl / 100.0f, 0.0f, 1.0f);
				pass.shine     = std::clamp(shine / 100.0f, 0.0f, 1.0f);
				pass.secondary = Ink(FloatColor(pearlColor.r * amount, pearlColor.g * amount, pearlColor.b * amount, 0.6f));
			}
			if (rim) {
				pass.material  = 4;
				pass.secondary = Ink(rimColor);
				// the game's falloff runs 20 (thin) to 1 (wide) as the strength goes 0 to 100
				const float falloff = std::clamp((100.0f - rimStrength) * 0.2f, 1.0f, 20.0f);
				pass.rimWidth = 0.6f + (falloff - 1.0f) / 19.0f * 5.0f;
			}
			return pass;
		}

		enum class Stood { Nothing, Flat, Model }; // nothing to draw yet; the flat picture instead; the model

		// The model `path` dressed in `scene`, standing where the flat picture would. Fills `figure` when it is drawn
		Stood Stand3D(Body3D& who, const char* path, const weaponview::PlayerScene& scene, const Rect& frame, float shiftX, Figure& figure)
		{
			constexpr float ASPECT = 0.66f; // the pose's width over its height from the front, with a little to spare
			const float room = frame.max.y - frame.min.y - Scaled(150.0f); // as the flat picture's
			if (room < Scaled(90.0f))
				return Stood::Nothing;
			const int tall   = int((std::min)({ room, (frame.max.x - frame.min.x - Scaled(110.0f)) / ASPECT, Scaled(470.0f) }));
			const int margin = weaponview::GlowMargin(tall) + 4; // the glow reaches past the body
			const int width  = int(tall * ASPECT) + margin * 2, height = tall + margin * 2;
			who.origin = ImVec2(std::floor((frame.min.x + frame.max.x) * 0.5f + shiftX - width * 0.5f), std::floor(frame.min.y + Scaled(66.0f)) - margin);

			const auto read = [](const std::string& file, std::vector<unsigned char>& out) {
				return vpk::ReadGameFile(gameFiles, gameFilesMissing, file, out);
			};
			if (who.model.Update(read, path, scene, width, height, float(margin), float(margin + tall), width * 0.5f)) {
				who.texture = static_cast<ImTextureID>(vintage::host::UpdatePicture(who.texture, who.model.Pixels().data(), who.model.Width(), who.model.Height()));
				who.width   = who.model.Width();
				who.height  = who.model.Height();
			}
			if (who.model.Failed())
				return Stood::Flat;
			if (!who.model.Ready())
				gameFilesWanted = true; // more of it to read next frame
			if (!who.texture || who.width <= 0)
				return Stood::Nothing;
			figure = { ImVec2(who.origin.x + who.model.Left(), who.origin.y + who.model.Top()),
			           who.model.Right() - who.model.Left(), who.model.Bottom() - who.model.Top(),
			           who.origin.x + who.width * 0.5f, who.origin.x + who.model.Right() };
			return Stood::Model;
		}

		void DrawModel(ImDrawList* drawList, const Body3D& who)
		{
			drawList->AddImage(who.texture, who.origin, ImVec2(who.origin.x + who.width, who.origin.y + who.height));
		}

		void Skeleton3D(ImDrawList* drawList, const Body3D& who, ImU32 color)
		{
			for (const weaponview::PlayerLine& line : who.model.Skeleton())
				drawList->AddLine(ImVec2(who.origin.x + line.x0, who.origin.y + line.y0), ImVec2(who.origin.x + line.x1, who.origin.y + line.y1), color, Scaled(1.0f));
		}

		// the wall the legs stand behind while behind-wall chams show: a faint slab with a lit top edge
		void Wall(ImDrawList* drawList, const Figure& figure)
		{
			const float top = std::floor(figure.min.y + figure.height * WALL_SHARE), out = Scaled(16.0f);
			const ImVec2 min(figure.min.x - out, top), max(figure.min.x + figure.width + out, figure.min.y + figure.height + Scaled(4.0f));
			drawList->AddRectFilled(min, max, Hex(0x7A88A6, 22));
			drawList->AddLine(min, ImVec2(max.x, min.y), Hex(0xA6B4D0, 80), Scaled(1.0f));
		}

		// A drag across the body turns it; a double click puts it back. Submitted after the ESP's elements, which
		// keep the mouse where they overlap it (ImGui gives a spot to the first item there)
		void Turn()
		{
			const ImVec2 cursor = ImGui::GetCursorScreenPos();
			ImGui::SetCursorScreenPos(turnArea.min);
			ImGui::InvisibleButton("##turnModel", ImVec2(turnArea.max.x - turnArea.min.x, turnArea.max.y - turnArea.min.y));
			if (ImGui::IsItemActive())
				turn = std::fmod(turn + ImGui::GetIO().MouseDelta.x * 0.75f, 360.0f);
			if (ImGui::IsItemHovered()) {
				ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
				if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					turn = START_TURN;
			}
			ImGui::SetCursorScreenPos(cursor);
		}

		void DrawEnemy(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp    = g_Vars.esp;
			const Fonts& fonts  = Panel::GetFonts();
			const float shiftX = -Scaled(22.0f); // left of the middle: the flags are on the right
			const bool  rim    = esp.chams_enemy && esp.chams_enemy_outline;

			// the model: visible chams on what stands clear, behind-wall chams on the legs behind a wall
			weaponview::PlayerScene scene;
			scene.held = ImGui::IsMouseDown(ImGuiMouseButton_Left); // a turn or a colour being dragged
			scene.yaw       = turn;
			scene.visible   = Pass(esp.chams_enemy && esp.enemy_chams_vis, esp.enemy_chams_mat, esp.enemy_chams_color_vis, rim, esp.chams_enemy_outline_color,
			                       esp.chams_enemy_outline_value, esp.chams_enemy_shine, esp.chams_enemy_pearlescence, esp.chams_enemy_pearlescence_color);
			scene.occluded  = Pass(esp.chams_enemy && esp.enemy_chams_xqz, esp.enemy_chams_mat, esp.enemy_chams_color_xqz, rim, esp.chams_enemy_outline_color,
			                       esp.chams_enemy_outline_value, esp.chams_enemy_shine, esp.chams_enemy_pearlescence, esp.chams_enemy_pearlescence_color);
			scene.visible.glowFill = scene.occluded.glowFill = g_Vars.chams_enemy_layers.glow_fill / 100.0f;
			scene.wallShare = scene.occluded.enabled ? WALL_SHARE : -1.0f;
			scene.glow      = esp.glow_enemy;
			scene.glowColor = Ink(esp.glow_enemy_color);
			scene.glowStyle = std::clamp(esp.glow_type, 0, 3);

			Figure      figure{};
			const Stood stood = Stand3D(Made(enemyBody), ENEMY_MODEL, scene, frame, shiftX, figure);
			if (stood == Stood::Nothing)
				return;
			if (stood == Stood::Flat)
				figure = Stand(frame, shiftX);
			if (figure.height <= 0.0f)
				return;

			const Rect  box  = figure.Box();
			const float tiny = fonts.pixel->FontSize; // the ESP's pixel face, at its own size
			Stage(drawList, figure);

			if (stood == Stood::Model) {
				if (scene.wallShare >= 0.0f)
					Wall(drawList, figure);
				DrawModel(drawList, *enemyBody);
				turnArea  = box;
				turnShown = true;
			}
			else {
				if (esp.glow_enemy)
					Halo(drawList, figure, esp.glow_enemy_color);
				// the flat picture: the visible chams colour, or the behind-wall one when only that is on
				Look look;
				look.chams       = esp.chams_enemy && (esp.enemy_chams_vis || esp.enemy_chams_xqz);
				look.body        = esp.enemy_chams_vis ? esp.enemy_chams_color_vis : esp.enemy_chams_color_xqz;
				look.rim         = rim;
				look.rimColor    = esp.chams_enemy_outline_color;
				look.rimStrength = esp.chams_enemy_outline_value;
				DrawFigure(drawList, figure, look);
			}

			if (!esp.esp_enable)
				return;

			if (esp.skeleton) {
				if (stood == Stood::Model)
					Skeleton3D(drawList, *enemyBody, Ink(esp.skeleton_color));
				else
					Skeleton(drawList, figure, Ink(esp.skeleton_color));
			}

			if (esp.box) {
				drawList->AddRect(ImVec2(box.min.x - 1.0f, box.min.y - 1.0f), ImVec2(box.max.x + 1.0f, box.max.y + 1.0f), SHADOW);
				drawList->AddRect(ImVec2(box.min.x + 1.0f, box.min.y + 1.0f), ImVec2(box.max.x - 1.0f, box.max.y - 1.0f), SHADOW);
				drawList->AddRect(box.min, box.max, Ink(esp.box_color));
			}

			// Each element where it usually sits, moved and sized by the editor, then made editable. Text measured for the
			// ring round it; the pixel face grows in whole steps, as in game
			const auto measure = [](ImFont* font, float size, const char* text) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text); };

			{
				fade = esp.name ? 1.0f : OFF_FADE;
				const float  size = Scaled(13.0f) * Grow(NAME);
				const ImVec2 shift = Shift(NAME), extent = measure(fonts.body, size, "Enemy");
				const ImVec2 at(figure.Middle() + shift.x, box.min.y - size - Scaled(7.0f) + shift.y);
				Text(drawList, fonts.body, size, at, Ink(esp.name_color), "Enemy", true, esp.name_bold);
				Edit(drawList, NAME, ImVec2(at.x - extent.x * 0.5f, at.y), ImVec2(at.x + extent.x * 0.5f, at.y + extent.y));
			}

			{
				fade = esp.health ? 1.0f : OFF_FADE;
				// the ESP's own ramp, red to green by health
				constexpr int HEALTH_SHOWN = 78;
				const float share = HEALTH_SHOWN / 100.0f;
				const ImU32 ramp  = IM_COL32(int(254 + (120 - 254) * share), int(50 + (225 - 50) * share), int(81 + (80 - 81) * share), 230);
				const ImVec2 shift = Shift(HEALTH);
				const float bar = Scaled(2.0f) * Grow(HEALTH), barX = box.min.x - Scaled(6.0f) - bar + shift.x;
				const float top = box.min.y + shift.y, bottom = box.max.y + shift.y, fillTop = bottom - (bottom - top) * share;
				drawList->AddRectFilled(ImVec2(barX - 1.0f, top - 1.0f), ImVec2(barX + bar + 1.0f, bottom + 1.0f), Faded(Hex(0x0A0A0A, 180)));
				drawList->AddRectFilled(ImVec2(barX, fillTop), ImVec2(barX + bar, bottom), Faded(esp.health_override ? Ink(esp.health_color) : ramp));
				char text[8];
				std::snprintf(text, sizeof(text), "%d", HEALTH_SHOWN);
				const float number = tiny * PixelGrow(HEALTH);
				Text(drawList, fonts.pixel, number, ImVec2(barX + bar * 0.5f, fillTop - number * 0.5f), Hex(0xFFFFFF, 230), text, true);
				Edit(drawList, HEALTH, ImVec2(barX - 1.0f, top - 1.0f), ImVec2(barX + bar + 1.0f, bottom + 1.0f));
			}

			// under the box: ammo bar, LBY timer bar, weapon name, weapon icon (each stacked under the last, then moved)
			float below = box.max.y + Scaled(6.0f);
			{
				fade = esp.draw_ammo_bar ? 1.0f : OFF_FADE;
				constexpr float AMMO_SHOWN = 0.7f; // the clip share the preview shows
				const ImVec2 shift = Shift(AMMO);
				const float thick = Scaled(2.0f) * Grow(AMMO), y = below + shift.y;
				Bar(drawList, ImVec2(box.min.x + shift.x, y), ImVec2(box.max.x + shift.x, y + thick), AMMO_SHOWN, Ink(esp.ammo_color));
				const float number = tiny * PixelGrow(AMMO);
				Text(drawList, fonts.pixel, number, ImVec2(box.min.x + shift.x + (box.max.x - box.min.x) * AMMO_SHOWN, y - number * 0.45f), Hex(0xFFFFFF, 230), "7", true);
				Edit(drawList, AMMO, ImVec2(box.min.x + shift.x, y - 1.0f), ImVec2(box.max.x + shift.x, y + thick + 1.0f));
				below += thick + Scaled(3.0f);
			}
			{
				fade = esp.draw_lby_bar ? 1.0f : OFF_FADE;
				const ImVec2 shift = Shift(LBY);
				const float thick = Scaled(2.0f) * Grow(LBY), y = below + shift.y;
				Bar(drawList, ImVec2(box.min.x + shift.x, y), ImVec2(box.max.x + shift.x, y + thick), 0.45f, Ink(esp.lby_color));
				Edit(drawList, LBY, ImVec2(box.min.x + shift.x, y - 1.0f), ImVec2(box.max.x + shift.x, y + thick + 1.0f));
				below += thick + Scaled(3.0f);
			}
			below += Scaled(2.0f);
			{
				fade = esp.weapon ? 1.0f : OFF_FADE;
				const float  size = tiny * PixelGrow(WEAPON);
				const ImVec2 shift = Shift(WEAPON), extent = measure(fonts.pixel, size, "AWP");
				const ImVec2 at(figure.Middle() + shift.x, below + shift.y);
				Text(drawList, fonts.pixel, size, at, Ink(esp.weapon_color), "AWP", true);
				Edit(drawList, WEAPON, ImVec2(at.x - extent.x * 0.5f, at.y), ImVec2(at.x + extent.x * 0.5f, at.y + extent.y));
				below += size + Scaled(2.0f);
			}
			{
				fade = esp.weapon_icon ? 1.0f : OFF_FADE;
				const float  size = fonts.weaponIcons->FontSize * Grow(ICON);
				const ImVec2 shift = Shift(ICON), extent = measure(fonts.weaponIcons, size, "Z"); // the AWP's glyph
				const ImVec2 at(figure.Middle() + shift.x, below + shift.y);
				Text(drawList, fonts.weaponIcons, size, at, Ink(esp.weapon_icon_color), "Z", true);
				Edit(drawList, ICON, ImVec2(at.x - extent.x * 0.5f, at.y), ImVec2(at.x + extent.x * 0.5f, at.y + extent.y));
			}

			// right of the box: every flag in the ESP's order, with its colour and nickname; one that is off shows faint.
			// The column moves and sizes as one (drag, scroll); right-clicking a flag opens that flag's own menu
			{
				const bool on[espflags::COUNT] = { esp.draw_scoped, esp.draw_flashed, esp.draw_money, esp.draw_armor, esp.draw_bombc4,
					esp.draw_defusing, esp.draw_distance, esp.draw_grenade_pin, esp.draw_resolver, esp.draw_lethal, esp.draw_hitchance };
				const FloatColor* const colors[espflags::COUNT] = { &esp.flag_color_zoom, &esp.flag_color_flashed, &esp.flag_color_money,
					&esp.flag_color_kevlar, &esp.flag_color_bomb, &esp.flag_color_defusing, &esp.flag_color_distance, &esp.flag_color_pin,
					&esp.flag_color_resolver, &esp.flag_color_lethal, &esp.flag_color_hitchance };
				static const char* const SAMPLES[espflags::COUNT] = { "", "", "4750", "HK", "", "", "24", "", "LBY", "", "85" };

				const float  size = tiny * PixelGrow(FLAGS);
				const ImVec2 shift = Shift(FLAGS), origin(box.max.x + Scaled(5.0f) + shift.x, box.min.y + shift.y);
				float flagY = origin.y, widest = 0.0f;
				float lineTop[espflags::COUNT], lineBottom[espflags::COUNT];
				// shortest first, as the game's ESP draws them
				std::string texts[espflags::COUNT];
				int order[espflags::COUNT];
				for (int flag = 0; flag < espflags::COUNT; ++flag) {
					texts[flag] = espflags::Text(flag, g_Vars.globals.esp_flag_names[flag], SAMPLES[flag]);
					if (flag == espflags::HITCHANCE)
						texts[flag] += espflags::Damage(42);
					order[flag] = flag;
				}
				std::stable_sort(order, order + espflags::COUNT, [&](int a, int b) { return texts[a].size() < texts[b].size(); });
				for (const int flag : order) {
					const std::string& text = texts[flag];
					fade = on[flag] ? 1.0f : OFF_FADE;
					lineTop[flag] = flagY;
					Text(drawList, fonts.pixel, size, ImVec2(origin.x, flagY), Ink(*colors[flag], 230.0f / 255.0f), text.c_str());
					widest = (std::max)(widest, measure(fonts.pixel, size, text.c_str()).x);
					flagY += size;
					lineBottom[flag] = flagY;
				}
				fade = 1.0f;

				// the flag under the mouse, outlined, and the one a right-click picks
				const ImVec2 mouse = ImGui::GetIO().MousePos;
				int under = -1;
				if (mouse.x >= origin.x - Scaled(3.0f) && mouse.x <= origin.x + widest + Scaled(3.0f))
					for (int flag = 0; flag < espflags::COUNT; ++flag)
						if (mouse.y >= lineTop[flag] && mouse.y < lineBottom[flag])
							under = flag;
				Edit(drawList, FLAGS, origin, ImVec2(origin.x + widest, flagY));
				if (under >= 0 && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
					drawList->AddRectFilled(ImVec2(origin.x - Scaled(2.0f), lineTop[under]), ImVec2(origin.x + widest + Scaled(2.0f), lineBottom[under]),
					                        (accent & 0x00FFFFFFu) | (40u << 24), Scaled(2.0f));
				if (editing == FLAGS && under >= 0) {
					editing = -1;
					editingFlag = under;
				}
			}

			// the off-screen arrow: small, at the pane's edge as it sits at the screen's
			if (esp.offscren_enabled) {
				const float  size = Scaled(std::clamp(esp.offscren_size * 0.5f, 4.0f, 16.0f)); // half size in the small pane, up to the 32 px max
				const ImVec2 tip(frame.max.x - Scaled(9.0f), box.max.y - figure.height * 0.12f);
				drawList->AddTriangleFilled(tip, ImVec2(tip.x - size * 1.5f, tip.y - size * 0.75f), ImVec2(tip.x - size * 1.5f, tip.y + size * 0.75f),
				                            Ink(esp.offscreen_color));
			}
		}

		// the agent changer's pick, the one of the two changed last; LOCAL_MODEL while there is none
		std::string LocalModel()
		{
			const auto& esp = g_Vars.esp;
			static int lastT = esp.agent_t, lastCt = esp.agent_ct;
			static bool showT = !esp.agent_ct;
			if (esp.agent_t != lastT || esp.agent_ct != lastCt)
				showT = esp.agent_t != lastT;
			lastT  = esp.agent_t;
			lastCt = esp.agent_ct;
			const int changed = showT ? lastT : lastCt;
			const int pick = changed ? changed : showT ? lastCt : lastT;
			if (!esp.agent_changer || pick <= 0 || pick >= ShownModelMath::MODEL_COUNT)
				return LOCAL_MODEL;
			return std::string(ShownModelMath::MODEL_FOLDER) + ShownModelMath::MODELS[pick];
		}

		void DrawLocal(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp    = g_Vars.esp;
			const Fonts& fonts  = Panel::GetFonts();
			const float shiftX = -Scaled(esp.chams_ghost ? 34.0f : 22.0f);
			const float tiny   = fonts.monospace->FontSize * 0.78f;

			weaponview::PlayerScene scene;
			scene.held = ImGui::IsMouseDown(ImGuiMouseButton_Left); // a turn or a colour being dragged
			scene.yaw       = turn;
			scene.visible   = Pass(esp.chams_local, esp.chams_local_mat, esp.chams_local_color, esp.chams_local && esp.chams_local_outline,
			                       esp.chams_local_outline_color, esp.chams_local_outline_value, esp.chams_local_shine, esp.chams_local_pearlescence,
			                       esp.chams_local_pearlescence_color);
			scene.visible.glowFill = g_Vars.chams_local_layers.glow_fill / 100.0f;
			scene.glow      = esp.glow_local;
			scene.glowColor = Ink(esp.glow_local_color);
			scene.glowStyle = std::clamp(esp.glow_type, 0, 3);

			Figure      figure{};
			const std::string model = LocalModel();
			const Stood stood = Stand3D(Made(localBody), model.c_str(), scene, frame, shiftX, figure);
			if (stood == Stood::Nothing)
				return;
			if (stood == Stood::Model) {
				const float label = figure.min.y + figure.height + Scaled(10.0f);
				Stage(drawList, figure);
				// the fake ghost: the same model in one flat colour, turned to where the fake angle is, behind the body
				if (esp.chams_ghost) {
					if (!fake)
						fake = std::make_unique<Body3D>();
					weaponview::PlayerScene ghost;
					ghost.held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
					ghost.yaw     = turn + FAKE_TURN;
					ghost.visible = Pass(true, 1, esp.chams_desync_color, esp.chams_ghost_outline, esp.chams_ghost_outline_color, esp.chams_ghost_outline_value);
					ghost.visible.glowFill = g_Vars.chams_ghost_layers.glow_fill / 100.0f;
					Figure at{};
					if (Stand3D(*fake, model.c_str(), ghost, frame, shiftX + Scaled(30.0f), at) == Stood::Model) {
						DrawModel(drawList, *fake);
						Text(drawList, fonts.monospace, tiny, ImVec2(at.right + Scaled(14.0f), label), TEXT_DIM, esp.chams_ghost_mode == 0 ? "FAKE" : "LBY", true);
					}
				}
				else
					Forget(fake);
				DrawModel(drawList, *localBody);
				turnArea  = figure.Box();
				turnShown = true;
				Text(drawList, fonts.monospace, tiny, ImVec2(figure.Middle(), label), TEXT_DIM, "YOU", true);
				return;
			}

			// the model can't be read: the flat picture
			figure = Stand(frame, shiftX);
			if (figure.height <= 0.0f)
				return;

			const float label = figure.min.y + figure.height + Scaled(10.0f);
			Stage(drawList, figure);

			// the fake ghost stands where the fake angle is: here, a step to the side and behind. In game it is the
			// model in one flat colour, so here it is the shape alone
			if (esp.chams_ghost) {
				const Figure ghost = { ImVec2(figure.min.x + figure.width * 0.30f, figure.min.y), figure.width, figure.height, figure.middle + figure.width * 0.30f };
				Picture(drawList, ghost, Pictures().mask, Ink(esp.chams_desync_color));
				if (esp.chams_ghost_outline)
					Picture(drawList, ghost, Pictures().rim, Ink(esp.chams_ghost_outline_color, 0.45f + 0.55f * std::clamp(esp.chams_ghost_outline_value / 100.0f, 0.0f, 1.0f)));
				Text(drawList, fonts.monospace, tiny, ImVec2(ghost.Middle() + figure.width * 0.16f, label), TEXT_DIM,
				     esp.chams_ghost_mode == 0 ? "FAKE" : "LBY", true);
			}

			if (esp.glow_local)
				Halo(drawList, figure, esp.glow_local_color);
			Look look;
			look.chams       = esp.chams_local;
			look.body        = esp.chams_local_color;
			look.rim         = esp.chams_local && esp.chams_local_outline;
			look.rimColor    = esp.chams_local_outline_color;
			look.rimStrength = esp.chams_local_outline_value;
			DrawFigure(drawList, figure, look);
			Text(drawList, fonts.monospace, tiny, ImVec2(figure.Middle() - (esp.chams_ghost ? figure.width * 0.10f : 0.0f), label), TEXT_DIM, "YOU", true);
		}

		// The viewmodel: the rifle and the arms holding it, cut from the same picture as the player
		// (scripts/viewmodel-cut.py), one picture per part so weapon, hand and attachment chams each tint their own.
		// The scope is the attachment; with attachment chams off it follows the weapon
		void DrawViewmodel(ImDrawList* drawList, const Rect& frame)
		{
			const auto& esp = g_Vars.esp;
			enum { WEAPON_PART, HANDS_PART, SCOPE_PART, PART_COUNT };
			static vintage::host::Cutout parts[PART_COUNT];
			static bool tried = false;
			if (!tried) {
				tried = true;
				vintage::host::LoadCutout(VIEWMODEL_WEAPON_PNG, sizeof(VIEWMODEL_WEAPON_PNG), parts[WEAPON_PART]);
				vintage::host::LoadCutout(VIEWMODEL_HANDS_PNG, sizeof(VIEWMODEL_HANDS_PNG), parts[HANDS_PART]);
				vintage::host::LoadCutout(VIEWMODEL_SCOPE_PNG, sizeof(VIEWMODEL_SCOPE_PNG), parts[SCOPE_PART]);
			}
			if (!parts[WEAPON_PART].picture || !parts[HANDS_PART].picture || !parts[SCOPE_PART].picture)
				return;

			// as wide as the pane allows, a little above its middle
			const float width  = std::floor((std::min)(frame.max.x - frame.min.x - Scaled(24.0f), Scaled(480.0f)));
			const float height = std::floor(width * parts[WEAPON_PART].height / parts[WEAPON_PART].width);
			const Figure at = { ImVec2(std::floor((frame.min.x + frame.max.x - width) * 0.5f),
			                           std::floor(frame.min.y + (frame.max.y - frame.min.y) * 0.40f - height * 0.5f)), width, height };

			// a soft neutral spotlight behind it
			constexpr int LAYERS = 7;
			const ImVec2 middle(at.min.x + width * 0.5f, at.min.y + height * 0.5f);
			for (int layer = LAYERS; layer >= 1; --layer) {
				const float share = float(layer) / LAYERS;
				drawList->AddEllipseFilled(middle, ImVec2(width * 0.55f * share, height * 1.3f * share), Hex(0x2C3446, 9), 0.0f, 48);
			}

			const auto look = [](bool chams, const FloatColor& color, bool rim, const FloatColor& rimColor, float rimStrength) {
				Look out;
				out.chams = chams;
				out.body = color;
				out.rim = chams && rim;
				out.rimColor = rimColor;
				out.rimStrength = rimStrength;
				return out;
			};
			const Look weapon = look(esp.chams_weapon, esp.weapon_chams_color, esp.chams_weapon_outline, esp.chams_weapon_outline_color,
			                         esp.chams_weapon_outline_value);
			const Look hands = look(esp.chams_hands, esp.hands_chams_color, esp.chams_hands_outline, esp.chams_hands_outline_color,
			                        esp.chams_hands_outline_value);
			const Look scope = esp.chams_attachments
				? look(true, esp.attachments_chams_color, esp.chams_attachments_outline, esp.chams_attachments_outline_color,
				       esp.chams_attachments_outline_value)
				: weapon;
			DrawFigure(drawList, at, weapon, &parts[WEAPON_PART]);
			DrawFigure(drawList, at, scope, &parts[SCOPE_PART]);
			DrawFigure(drawList, at, hands, &parts[HANDS_PART]);

			// what each part is, under it, in the order of the cards
			const Fonts& fonts = Panel::GetFonts();
			const float  size = fonts.monospace->FontSize * 0.8f;
			const char*  legend = "Weapon  \xC2\xB7  Hands  \xC2\xB7  Attachments (the scope)";
			const ImVec2 extent = fonts.monospace->CalcTextSizeA(size, FLT_MAX, 0.0f, legend);
			drawList->AddText(fonts.monospace, size, ImVec2(std::floor(middle.x - extent.x * 0.5f), std::floor(at.min.y + height + Scaled(22.0f))),
			                  TEXT_DIM, legend);
		}
	}

	void DrawPlayersPreview(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight)
	{
		const Fonts& fonts = Panel::GetFonts();

		// A stage on the page rather than a boxed card: a faint panel that fades out toward its foot, its title level
		// with the cards' titles beside it, and the view it shows as a chip in the corner
		const Rect frame = { topLeft, ImVec2(bottomRight.x, bottomRight.y - Scaled(2.0f)) };
		const float radius = Scaled(cardRadius);
		drawList->AddRectFilledMultiColor(ImVec2(frame.min.x, frame.min.y + radius), frame.max,
		                                  (CARD_BG & 0x00FFFFFFu) | (200u << 24), (CARD_BG & 0x00FFFFFFu) | (200u << 24),
		                                  CARD_BG & 0x00FFFFFFu, CARD_BG & 0x00FFFFFFu);
		drawList->AddRectFilled(frame.min, ImVec2(frame.max.x, frame.min.y + radius * 2.0f), (CARD_BG & 0x00FFFFFFu) | (200u << 24),
		                        radius, ImDrawFlags_RoundCornersTop);
		const float titleY = std::floor(frame.min.y + Scaled(11.0f));
		drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize, ImVec2(std::floor(frame.min.x + Scaled(12.0f)), titleY),
		                  TEXT_CARD_TITLE, "PREVIEW");
		{
			static const char* const VIEWS[] = { "Enemy", "Local", "Viewmodel" };
			const char*  view = VIEWS[std::clamp(playersView, 0, 2)];
			const float  size = fonts.monospace->FontSize * 0.86f;
			const ImVec2 text = fonts.monospace->CalcTextSizeA(size, FLT_MAX, 0.0f, view);
			const float  dot = Scaled(3.0f), pad = Scaled(9.0f);
			const ImVec2 chipMax(frame.max.x - Scaled(10.0f), titleY + fonts.groupHeader->FontSize + Scaled(4.0f));
			const ImVec2 chipMin(chipMax.x - text.x - pad * 2.0f - dot * 3.0f, chipMax.y - text.y - Scaled(8.0f));
			drawList->AddRectFilled(chipMin, chipMax, (accent & 0x00FFFFFFu) | (30u << 24), (chipMax.y - chipMin.y) * 0.5f);
			drawList->AddCircleFilled(ImVec2(chipMin.x + pad + dot, (chipMin.y + chipMax.y) * 0.5f), dot, accent, 12);
			drawList->AddText(fonts.monospace, size, ImVec2(std::floor(chipMin.x + pad + dot * 3.0f), std::floor(chipMin.y + Scaled(4.0f))), TEXT_TITLE, view);
		}

		drawList->PushClipRect(frame.min, frame.max, true);
		drawnFrame = ImGui::GetFrameCount();
		turnShown = gameFilesWanted = false;
		switch (playersView) {
		case 1:  DrawLocal(drawList, frame); break;
		case 2:  DrawViewmodel(drawList, frame); break;
		default: DrawEnemy(drawList, frame); break;
		}
		if (playersView == 0 && g_Vars.esp.esp_enable) {
			const char*  hint = "Drag to move  \xC2\xB7  scroll to resize  \xC2\xB7  right-click for settings";
			const float  size = fonts.monospace->FontSize * 0.8f;
			const ImVec2 extent = fonts.monospace->CalcTextSizeA(size, FLT_MAX, 0.0f, hint);
			drawList->AddText(fonts.monospace, size, ImVec2(std::floor((frame.min.x + frame.max.x - extent.x) * 0.5f), std::floor(frame.max.y - Scaled(14.0f) - extent.y)),
			                  TEXT_DIM, hint);
		}
		if (turnShown)
			Turn();
		if (!gameFilesWanted)
			gameFiles = {};
		ElementMenu();
		FlagMenu();

		drawList->PopClipRect();
	}

	void ReleaseIdlePreviews()
	{
		if (drawnFrame == ImGui::GetFrameCount())
			return;
		Forget(enemyBody);
		Forget(localBody);
		Forget(fake);
		gameFiles = {};
	}
}
