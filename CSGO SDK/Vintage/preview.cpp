// The Players tab's preview pane: a picture of a player wearing the ESP, chams and glow settings as they stand, so
// a toggle or a colour shows the moment it changes. It is drawn with ImGui and not by the game: the fonts are
// close, not identical, and chams show as a flat colour over the picture whatever their material.
//
// The picture is the owner's own (assets/preview-figure.png, cut from its backdrop by scratchpad cutout.py) and is
// carried in the DLL (figure_png.hpp).

#include "bindings.hpp"
#include "figure_png.hpp"
#include "host.hpp"
#include "style.h"
#include "menu.h"
#include "imgui.h"
#include "../SDK/CVariables.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace menu
{
	using namespace menu::theme;

	int playersView = 0;

	namespace
	{
		constexpr ImU32 MODEL_GREY = Hex(0x868D9B); // the viewmodel's rifle with no chams on it
		constexpr ImU32 SHADOW     = Hex(0x000000, 190);

		struct Rect { ImVec2 min, max; };

		ImU32 Ink(const FloatColor& color, float alpha = 1.0f)
		{
			return ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, color.a * alpha));
		}

		// A colour for shapes that overlap: see-through ones would show every overlap as a darker blot, so it is
		// drawn solid and its alpha is spent mixing it into the card behind.
		ImU32 Solid(const FloatColor& color)
		{
			return Mix(CARD_BG, Ink(color) | IM_COL32_A_MASK, color.a);
		}

		/* ---- the figure ---- */

		// Where things are in the picture, as shares of its width and height. The body stands left of the
		// picture's middle: the rifle's barrel takes the right of it.
		constexpr float BODY_MIDDLE = 0.352f; // the line through the head and between the feet
		constexpr float BODY_RIGHT  = 0.704f; // the ESP box's right edge: as far right of the middle as the left arm is left
		constexpr float WALL_EDGE   = 0.300f; // where the wall for behind-wall chams ends, through the chest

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
			ImVec2 min; // the picture's top left
			float  width, height;

			ImVec2 At(float x, float y) const { return ImVec2(min.x + x * width, min.y + y * height); }
			float  Middle() const { return std::floor(min.x + BODY_MIDDLE * width); }
			Rect   Box() const { return { min, ImVec2(std::floor(min.x + BODY_RIGHT * width), min.y + height) }; }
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

		void DrawFigure(ImDrawList* drawList, const Figure& figure, const Look& look)
		{
			constexpr float COVER = 0.90f; // how much of the picture full-alpha chams hide

			const auto& pictures = Pictures();
			Picture(drawList, figure, pictures.picture);
			if (look.chams)
				Picture(drawList, figure, pictures.mask, Ink(look.body, COVER));
			if (look.rim)
				Picture(drawList, figure, pictures.rim, Ink(look.rimColor, 0.45f + 0.55f * std::clamp(look.rimStrength / 100.0f, 0.0f, 1.0f)));
		}

		// the glow outline: the figure's shape in the glow colour, smeared a few pixels every way round, drawn
		// before the figure that covers its middle
		void Halo(ImDrawList* drawList, const Figure& figure, const FloatColor& color)
		{
			constexpr int DIRECTIONS = 8;
			const ImU32 ink = Ink(color, 0.085f);
			for (const float reach : { 2.0f, 4.0f, 6.0f })
				for (int direction = 0; direction < DIRECTIONS; ++direction) {
					const float angle = 6.2831853f * direction / DIRECTIONS; // a full turn
					Picture(drawList, figure, Pictures().mask, ink, ImVec2(std::cos(angle) * Scaled(reach), std::sin(angle) * Scaled(reach)));
				}
		}

		void Skeleton(ImDrawList* drawList, const Figure& figure, ImU32 color)
		{
			for (const Bone& bone : BONES)
				drawList->AddLine(figure.At(bone.fromX, bone.fromY), figure.At(bone.toX, bone.toY), color, Scaled(1.2f));
		}

		// the stage it stands on: a faint pool of the theme colour behind it and a shadow under its feet
		void Stage(ImDrawList* drawList, const Figure& figure)
		{
			constexpr int LAYERS = 7;
			const ImVec2 middle(figure.Middle(), figure.min.y + figure.height * 0.46f), feet(figure.Middle(), figure.min.y + figure.height * 0.985f);
			for (int layer = LAYERS; layer >= 1; --layer) {
				const float share = float(layer) / LAYERS;
				drawList->AddEllipseFilled(middle, ImVec2(figure.height * 0.42f * share, figure.height * 0.60f * share), (accent & 0x00FFFFFFu) | (5u << 24), 0.0f, 48);
			}
			for (int layer = 5; layer >= 1; --layer)
				drawList->AddEllipseFilled(feet, ImVec2(figure.height * 0.30f * layer / 5.0f, figure.height * 0.028f * layer / 5.0f), Hex(0x000000, 34), 0.0f, 32);
		}

		/* ---- the ESP around it ---- */

		// ESP text has a dark edge in game; here a one pixel drop shadow stands in for it. `bold` thickens the
		// strokes by drawing twice: the menu's own bold face is tracked wide, for headings
		void Text(ImDrawList* drawList, ImFont* font, float size, ImVec2 position, ImU32 color, const char* text, bool centred = false, bool bold = false)
		{
			if (centred)
				position.x -= font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x * 0.5f;
			position = ImVec2(std::floor(position.x), std::floor(position.y));
			drawList->AddText(font, size, ImVec2(position.x + 1.0f, position.y + 1.0f), SHADOW, text);
			drawList->AddText(font, size, position, color, text);
			if (bold)
				drawList->AddText(font, size, ImVec2(position.x + 0.6f, position.y), color, text);
		}

		// a bar with the ESP's dark backing; `fill` is the share shown
		void Bar(ImDrawList* drawList, ImVec2 min, ImVec2 max, float fill, ImU32 color)
		{
			drawList->AddRectFilled(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), Hex(0x0A0A0A, 180));
			drawList->AddRectFilled(min, ImVec2(min.x + (max.x - min.x) * fill, max.y), color);
		}

		// Where the figure stands in the pane: as tall as the room allows, its body (not its rifle) `shiftX` off
		// the pane's middle. No height when the picture did not load or the pane is too short to show it.
		Figure Stand(const Rect& frame, float shiftX)
		{
			const auto& pictures = Pictures();
			const float room     = frame.max.y - frame.min.y - Scaled(190.0f); // the title and name above; bars, labels and the note below
			if (!pictures.picture || room < Scaled(90.0f))
				return {};
			const float height = std::floor((std::min)(room, Scaled(280.0f)));
			const float width  = std::floor(height * pictures.width / pictures.height);
			return { ImVec2(std::floor((frame.min.x + frame.max.x) * 0.5f + shiftX - width * BODY_MIDDLE), std::floor(frame.min.y + Scaled(74.0f))), width, height };
		}

		void DrawEnemy(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp    = g_Vars.esp;
			const Fonts& fonts  = Panel::GetFonts();
			const Figure figure = Stand(frame, -Scaled(22.0f)); // left of the middle: the rifle and the flags are on the right
			if (figure.height <= 0.0f)
				return;

			const Rect  box  = figure.Box();
			const float tiny = fonts.monospace->FontSize * 0.78f;
			Stage(drawList, figure);

			// Chams drawn through walls need a wall to show on: one stands over the figure's left side, only while
			// that colour is on, so the pane is otherwise just the figure
			const bool  chams  = esp.chams_enemy;
			const bool  walled = chams && esp.enemy_chams_xqz;
			const float wallEdge = std::floor(figure.At(WALL_EDGE, 0.0f).x);
			if (walled) {
				const ImVec2 wallMin(frame.min.x + Scaled(12.0f), figure.min.y - figure.height * 0.05f);
				const ImVec2 wallMax(wallEdge, figure.min.y + figure.height * 1.04f);
				drawList->AddRectFilledMultiColor(wallMin, wallMax, Hex(0x1D222D), Hex(0x1D222D), Hex(0x151922), Hex(0x151922));
				drawList->AddLine(ImVec2(wallMax.x, wallMin.y), wallMax, Hex(0x2C3342), 1.0f);
				Text(drawList, fonts.monospace, tiny, ImVec2(wallMin.x + Scaled(5.0f), wallMax.y - tiny - Scaled(5.0f)), TEXT_DIM, "WALL");
			}

			if (esp.glow_enemy)
				Halo(drawList, figure, esp.glow_enemy_color);

			Look seen;
			seen.chams       = chams && esp.enemy_chams_vis;
			seen.body        = esp.enemy_chams_color_vis;
			seen.rim         = chams && esp.chams_enemy_outline;
			seen.rimColor    = esp.chams_enemy_outline_color;
			seen.rimStrength = esp.chams_enemy_outline_value;
			if (!walled)
				DrawFigure(drawList, figure, seen);
			else {
				drawList->PushClipRect(ImVec2(wallEdge, frame.min.y), frame.max, true);
				DrawFigure(drawList, figure, seen);
				drawList->PopClipRect();

				Look hidden = seen;
				hidden.chams = true;
				hidden.body  = esp.enemy_chams_color_xqz;
				drawList->PushClipRect(frame.min, ImVec2(wallEdge, frame.max.y), true);
				DrawFigure(drawList, figure, hidden);
				drawList->PopClipRect();
			}

			if (!esp.esp_enable)
				return;

			if (esp.skeleton)
				Skeleton(drawList, figure, Ink(esp.skeleton_color));

			if (esp.box) {
				drawList->AddRect(ImVec2(box.min.x - 1.0f, box.min.y - 1.0f), ImVec2(box.max.x + 1.0f, box.max.y + 1.0f), SHADOW);
				drawList->AddRect(ImVec2(box.min.x + 1.0f, box.min.y + 1.0f), ImVec2(box.max.x - 1.0f, box.max.y - 1.0f), SHADOW);
				drawList->AddRect(box.min, box.max, Ink(esp.box_color));
			}

			if (esp.name) {
				const float size = Scaled(13.0f);
				Text(drawList, fonts.body, size, ImVec2(figure.Middle(), box.min.y - size - Scaled(7.0f)), Ink(esp.name_color), "Enemy", true, esp.name_bold);
			}

			if (esp.health) {
				// the ESP's own ramp, red to green by health
				constexpr int HEALTH = 78;
				const float share = HEALTH / 100.0f;
				const ImU32 ramp  = IM_COL32(int(254 + (120 - 254) * share), int(50 + (225 - 50) * share), int(81 + (80 - 81) * share), 230);
				const float bar   = Scaled(2.0f), barX = box.min.x - Scaled(6.0f) - bar;
				const float fillTop = box.max.y - figure.height * share;
				drawList->AddRectFilled(ImVec2(barX - 1.0f, box.min.y - 1.0f), ImVec2(barX + bar + 1.0f, box.max.y + 1.0f), Hex(0x0A0A0A, 180));
				drawList->AddRectFilled(ImVec2(barX, fillTop), ImVec2(barX + bar, box.max.y), esp.health_override ? Ink(esp.health_color) : ramp);
				char text[8];
				std::snprintf(text, sizeof(text), "%d", HEALTH);
				Text(drawList, fonts.monospace, tiny, ImVec2(barX + bar * 0.5f, fillTop - tiny * 0.5f), Hex(0xFFFFFF, 230), text, true);
			}

			// under the box: ammo bar, LBY timer bar, weapon name, weapon icon
			float below = box.max.y + Scaled(6.0f);
			if (esp.draw_ammo_bar) {
				Bar(drawList, ImVec2(box.min.x, below), ImVec2(box.max.x, below + Scaled(2.0f)), 0.7f, Ink(esp.ammo_color));
				below += Scaled(5.0f);
			}
			if (esp.draw_lby_bar) {
				Bar(drawList, ImVec2(box.min.x, below), ImVec2(box.max.x, below + Scaled(2.0f)), 0.45f, Ink(esp.lby_color));
				below += Scaled(5.0f);
			}
			below += Scaled(2.0f);
			if (esp.weapon) {
				Text(drawList, fonts.monospace, tiny, ImVec2(figure.Middle(), below), Ink(esp.weapon_color), "AWP", true);
				below += tiny + Scaled(2.0f);
			}
			if (esp.weapon_icon)
				Text(drawList, fonts.weaponIcons, fonts.weaponIcons->FontSize, ImVec2(figure.Middle(), below), Ink(esp.weapon_icon_color), "Z", true); // the AWP's glyph

			// right of the box: the flags that are on, in the ESP's order and colours
			const struct { bool on; ImU32 color; const char* text; } flags[] = {
				{ esp.draw_scoped,      IM_COL32(0, 150, 255, 230),   "ZOOM" },
				{ esp.draw_flashed,     IM_COL32(255, 216, 0, 230),   "FLASH" },
				{ esp.draw_money,       IM_COL32(133, 198, 22, 230),  "$4750" },
				{ esp.draw_armor,       IM_COL32(255, 255, 255, 230), "HK" },
				{ esp.draw_bombc4,      IM_COL32(255, 0, 0, 230),     "BOMB" },
				{ esp.draw_defusing,    IM_COL32(235, 82, 82, 230),   "DEF" },
				{ esp.draw_distance,    IM_COL32(255, 255, 255, 230), "24 FT" },
				{ esp.draw_grenade_pin, IM_COL32(255, 255, 255, 230), "PIN" },
				{ esp.draw_resolver,    IM_COL32(255, 255, 255, 230), "LBY" },
				{ esp.draw_lethal,      IM_COL32(120, 225, 80, 230),  "LETHAL" },
				{ esp.draw_hitchance,   IM_COL32(255, 255, 255, 230), "85%" },
				{ esp.draw_fake,        IM_COL32(255, 255, 255, 230), "FAKE" },
			};
			float flagY = box.min.y;
			for (const auto& flag : flags) {
				if (!flag.on)
					continue;
				Text(drawList, fonts.monospace, tiny, ImVec2(box.max.x + Scaled(6.0f), flagY), flag.color, flag.text);
				flagY += tiny + Scaled(1.0f);
			}

			// the off-screen arrow: small, at the pane's edge as it sits at the screen's
			if (esp.offscren_enabled) {
				const float  size = Scaled(std::clamp(esp.offscren_size * 0.5f, 4.0f, 8.0f));
				const ImVec2 tip(frame.max.x - Scaled(9.0f), box.max.y - figure.height * 0.12f);
				drawList->AddTriangleFilled(tip, ImVec2(tip.x - size * 1.5f, tip.y - size * 0.75f), ImVec2(tip.x - size * 1.5f, tip.y + size * 0.75f),
				                            Ink(esp.offscreen_color));
			}
		}

		void DrawLocal(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp    = g_Vars.esp;
			const Fonts& fonts  = Panel::GetFonts();
			const Figure figure = Stand(frame, -Scaled(esp.chams_ghost ? 34.0f : 22.0f));
			if (figure.height <= 0.0f)
				return;

			const float tiny  = fonts.monospace->FontSize * 0.78f;
			const float label = figure.min.y + figure.height + Scaled(10.0f);
			Stage(drawList, figure);

			// the fake ghost stands where the fake angle is: here, a step to the side and behind. In game it is the
			// model in one flat colour, so here it is the shape alone
			if (esp.chams_ghost) {
				const Figure ghost = { ImVec2(figure.min.x + figure.width * 0.30f, figure.min.y), figure.width, figure.height };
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

		// a rifle and the arm holding it, side on: flat shapes, the weapon and the hand each in their chams colour
		void DrawViewmodel(ImDrawList* drawList, const Rect& frame)
		{
			const auto& esp = g_Vars.esp;
			const float unit = (frame.max.x - frame.min.x) / 100.0f; // the drawing is 100 units wide
			const ImVec2 origin(frame.min.x, std::floor(frame.min.y + Scaled(80.0f)));
			const auto at = [&](float x, float y) { return ImVec2(origin.x + x * unit, origin.y + y * unit); };

			const ImU32 weapon = esp.chams_weapon ? Solid(esp.weapon_chams_color) : MODEL_GREY;
			const ImU32 hand   = esp.chams_hands ? Solid(esp.hands_chams_color) : Hex(0xA98F7E);

			const struct { ImVec2 a, b, c, d; } parts[] = {
				{ at(8, 22),  at(30, 20), at(30, 30), at(8, 36) },   // stock
				{ at(30, 18), at(62, 18), at(62, 30), at(30, 30) },  // receiver
				{ at(62, 20), at(80, 20), at(80, 28), at(62, 28) },  // handguard
				{ at(80, 22), at(95, 22), at(95, 25), at(80, 25) },  // barrel
				{ at(44, 30), at(53, 30), at(58, 48), at(49, 50) },  // magazine
				{ at(34, 30), at(41, 30), at(38, 44), at(31, 43) },  // grip
				{ at(46, 14), at(58, 14), at(58, 18), at(46, 18) },  // sight
			};
			for (const auto& part : parts)
				drawList->AddQuadFilled(part.a, part.b, part.c, part.d, weapon);
			if (esp.chams_weapon && esp.chams_weapon_outline)
				for (const auto& part : parts)
					drawList->AddQuad(part.a, part.b, part.c, part.d, Ink(esp.chams_weapon_outline_color), Scaled(1.5f));

			// forearm up from the corner to the grip, and the fist around it
			const ImVec2 elbow = at(14, 78), wrist = at(34, 44);
			const float  arm   = unit * 11.0f;
			if (esp.chams_hands && esp.chams_hands_outline) {
				const ImU32 rim = Solid(esp.chams_hands_outline_color);
				drawList->AddLine(elbow, wrist, rim, arm + Scaled(3.0f));
				drawList->AddCircleFilled(wrist, arm * 0.62f + Scaled(1.5f), rim, 24);
			}
			drawList->AddLine(elbow, wrist, hand, arm);
			drawList->AddCircleFilled(elbow, arm * 0.5f, hand, 24);
			drawList->AddCircleFilled(wrist, arm * 0.62f, hand, 24);
		}
	}

	void DrawPlayersPreview(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight)
	{
		const Fonts& fonts = Panel::GetFonts();

		// a card as tall as the page, its top level with the tabs beside it, so the title goes inside
		const Rect frame = { topLeft, ImVec2(bottomRight.x, bottomRight.y - Scaled(2.0f)) };
		FramedRect(drawList, frame.min, frame.max, CARD_BG, CARD_RING);
		drawList->AddRect(frame.min, frame.max, CARD_RING, Scaled(cardRadius));
		drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize, ImVec2(std::floor(frame.min.x + Scaled(12.0f)), std::floor(frame.min.y + Scaled(11.0f))),
		                  TEXT_CARD_TITLE, "PREVIEW");

		drawList->PushClipRect(frame.min, frame.max, true);
		switch (playersView) {
		case 1:  DrawLocal(drawList, frame); break;
		case 2:  DrawViewmodel(drawList, frame); break;
		default: DrawEnemy(drawList, frame); break;
		}

		// what the pane cannot show, said once at its foot, under a hairline
		const char*  note = "Live preview. Chams show as their colour, whatever the material.";
		const float  size = fonts.monospace->FontSize * 0.78f;
		const float  pad  = Scaled(12.0f);
		const float  wrap = frame.max.x - frame.min.x - pad * 2.0f;
		const ImVec2 room = fonts.monospace->CalcTextSizeA(size, FLT_MAX, wrap, note);
		const float  noteY = std::floor(frame.max.y - pad - room.y);
		drawList->AddLine(ImVec2(frame.min.x + pad, noteY - Scaled(8.0f)), ImVec2(frame.max.x - pad, noteY - Scaled(8.0f)), CARD_RING, 1.0f);
		drawList->AddText(fonts.monospace, size, ImVec2(frame.min.x + pad, noteY), TEXT_DIM, note, nullptr, wrap);
		drawList->PopClipRect();
	}
}
