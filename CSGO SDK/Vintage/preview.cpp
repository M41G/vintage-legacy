// The Players tab's preview pane: a drawn figure wearing the ESP, chams and glow settings as they stand, so a toggle
// or a colour shows the moment it changes. It is drawn with ImGui and not by the game: the shapes and fonts are
// close, not identical, and a material (shiny, metallic, crystal) shows only as its colour.

#include "bindings.hpp"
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
		constexpr ImU32 MODEL_GREY = Hex(0x7C828E); // the figure with no chams on it
		constexpr ImU32 SHADOW     = Hex(0x000000, 190);
		constexpr float BOX_ASPECT = 0.45f;         // an ESP box is about this wide for its height

		struct Rect { ImVec2 min, max; };

		ImU32 Ink(const FloatColor& color, float alpha = 1.0f)
		{
			return ImGui::ColorConvertFloat4ToU32(ImVec4(color.r, color.g, color.b, color.a * alpha));
		}

		// The body is thick lines between joints, and overlapping see-through lines would show every joint as a
		// darker blot. So a body colour is drawn solid, and its alpha is spent mixing it into the card behind.
		ImU32 Solid(const FloatColor& color)
		{
			return Mix(CARD_BG, Ink(color) | IM_COL32_A_MASK, color.a);
		}

		// A bone in units of the box: x across its width, y down its height, thickness in widths. The same bones
		// are the body (drawn thick) and the skeleton (drawn thin).
		struct Bone { float fromX, fromY, toX, toY, thickness; };
		constexpr Bone BONES[] = {
			{ 0.50f, 0.12f, 0.50f, 0.18f, 0.12f }, // neck
			{ 0.50f, 0.20f, 0.50f, 0.49f, 0.36f }, // torso
			{ 0.31f, 0.20f, 0.69f, 0.20f, 0.16f }, // shoulders
			{ 0.27f, 0.21f, 0.21f, 0.36f, 0.13f }, // upper arms and forearms, hands meeting on the weapon
			{ 0.21f, 0.36f, 0.38f, 0.45f, 0.11f },
			{ 0.73f, 0.21f, 0.79f, 0.36f, 0.13f },
			{ 0.79f, 0.36f, 0.62f, 0.45f, 0.11f },
			{ 0.40f, 0.52f, 0.37f, 0.74f, 0.17f }, // thighs and shins
			{ 0.37f, 0.74f, 0.35f, 0.96f, 0.13f },
			{ 0.60f, 0.52f, 0.63f, 0.74f, 0.17f },
			{ 0.63f, 0.74f, 0.65f, 0.96f, 0.13f },
		};
		constexpr float HEAD_X = 0.50f, HEAD_Y = 0.07f, HEAD_RADIUS = 0.15f; // radius in widths

		ImVec2 At(const Rect& box, float x, float y)
		{
			return ImVec2(box.min.x + (box.max.x - box.min.x) * x, box.min.y + (box.max.y - box.min.y) * y);
		}

		// the figure, every part `grow` pixels fatter (or thinner) than its own size
		void Figure(ImDrawList* drawList, const Rect& box, ImU32 color, float grow = 0.0f)
		{
			const float width = box.max.x - box.min.x;
			for (const Bone& bone : BONES) {
				const float thickness = bone.thickness * width + grow * 2.0f;
				if (thickness <= 0.0f)
					continue;

				const ImVec2 from = At(box, bone.fromX, bone.fromY), to = At(box, bone.toX, bone.toY);
				drawList->AddLine(from, to, color, thickness);
				drawList->AddCircleFilled(from, thickness * 0.5f, color);
				drawList->AddCircleFilled(to, thickness * 0.5f, color);
			}
			drawList->AddCircleFilled(At(box, HEAD_X, HEAD_Y), HEAD_RADIUS * width + grow, color, 24);
		}

		void Skeleton(ImDrawList* drawList, const Rect& box, ImU32 color)
		{
			for (const Bone& bone : BONES)
				drawList->AddLine(At(box, bone.fromX, bone.fromY), At(box, bone.toX, bone.toY), color, Scaled(1.2f));
			drawList->AddLine(At(box, HEAD_X, HEAD_Y), At(box, 0.50f, 0.12f), color, Scaled(1.2f));
		}

		// a body in its chams colour, with the inner glow as a rim: the glow colour drawn full size, the body over
		// it a little thinner
		void Model(ImDrawList* drawList, const Rect& box, ImU32 body, bool innerGlow, const FloatColor& glowColor, float strength)
		{
			if (!innerGlow) {
				Figure(drawList, box, body);
				return;
			}
			Figure(drawList, box, Solid(glowColor));
			Figure(drawList, box, body, -Scaled(1.0f + 2.5f * std::clamp(strength / 100.0f, 0.0f, 1.0f)));
		}

		// the glow outline: a soft halo around the whole figure, drawn before the body that covers its middle
		void Halo(ImDrawList* drawList, const Rect& box, const FloatColor& color)
		{
			for (int layer = 3; layer >= 1; --layer)
				Figure(drawList, box, Ink(color, 0.16f), Scaled(1.6f * layer));
		}

		// ESP text has a dark edge in game; here a one pixel drop shadow stands in for it
		void Text(ImDrawList* drawList, ImFont* font, float size, ImVec2 position, ImU32 color, const char* text, bool centred = false)
		{
			if (centred)
				position.x -= font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x * 0.5f;
			position = ImVec2(std::floor(position.x), std::floor(position.y));
			drawList->AddText(font, size, ImVec2(position.x + 1.0f, position.y + 1.0f), SHADOW, text);
			drawList->AddText(font, size, position, color, text);
		}

		// a bar with the ESP's dark backing; `fill` is the share shown
		void Bar(ImDrawList* drawList, ImVec2 min, ImVec2 max, float fill, ImU32 color)
		{
			drawList->AddRectFilled(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), Hex(0x0A0A0A, 180));
			drawList->AddRectFilled(min, ImVec2(min.x + (max.x - min.x) * fill, max.y), color);
		}

		Rect BoxIn(const Rect& frame, float shiftX)
		{
			const float height = std::floor((std::min)(Scaled(250.0f), frame.max.y - frame.min.y - Scaled(170.0f)));
			const float width  = std::floor(height * BOX_ASPECT);
			const ImVec2 min(std::floor((frame.min.x + frame.max.x - width) * 0.5f + shiftX), std::floor(frame.min.y + Scaled(46.0f)));
			return { min, ImVec2(min.x + width, min.y + height) };
		}

		void DrawEnemy(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp   = g_Vars.esp;
			const Fonts& fonts = Panel::GetFonts();
			const Rect   box   = BoxIn(frame, -Scaled(18.0f)); // left of centre: the flags stack on the right
			const float  width = box.max.x - box.min.x, height = box.max.y - box.min.y;
			if (height < Scaled(90.0f))
				return;

			const float tiny = fonts.monospace->FontSize * 0.82f;

			// a wall over the figure's left third, for the colour that shows through walls
			const Rect wall = { ImVec2(box.min.x - Scaled(16.0f), box.min.y - Scaled(12.0f)),
			                    ImVec2(std::floor(box.min.x + width * 0.36f), box.max.y + Scaled(8.0f)) };
			drawList->AddRectFilled(wall.min, wall.max, Hex(0x1A1E27), Scaled(3.0f));
			drawList->AddRect(wall.min, wall.max, CARD_RING, Scaled(3.0f));
			Text(drawList, fonts.monospace, tiny, ImVec2(wall.min.x + Scaled(4.0f), wall.max.y - tiny - Scaled(4.0f)), TEXT_DIM, "wall");

			if (esp.glow_enemy)
				Halo(drawList, box, esp.glow_enemy_color);

			// in the open: the visible colour, or the plain model. Behind the wall: only chams drawn through walls
			const bool  chams = esp.chams_enemy;
			const ImU32 seen  = chams && esp.enemy_chams_vis ? Solid(esp.enemy_chams_color_vis) : MODEL_GREY;
			drawList->PushClipRect(ImVec2(wall.max.x, frame.min.y), frame.max, true);
			Model(drawList, box, seen, chams && esp.chams_enemy_outline, esp.chams_enemy_outline_color, esp.chams_enemy_outline_value);
			drawList->PopClipRect();
			if (chams && esp.enemy_chams_xqz) {
				drawList->PushClipRect(wall.min, wall.max, true);
				Model(drawList, box, Solid(esp.enemy_chams_color_xqz), esp.chams_enemy_outline, esp.chams_enemy_outline_color, esp.chams_enemy_outline_value);
				drawList->PopClipRect();
			}

			if (!esp.esp_enable)
				return;

			if (esp.skeleton)
				Skeleton(drawList, box, Ink(esp.skeleton_color));

			if (esp.box) {
				drawList->AddRect(ImVec2(box.min.x - 1.0f, box.min.y - 1.0f), ImVec2(box.max.x + 1.0f, box.max.y + 1.0f), SHADOW);
				drawList->AddRect(ImVec2(box.min.x + 1.0f, box.min.y + 1.0f), ImVec2(box.max.x - 1.0f, box.max.y - 1.0f), SHADOW);
				drawList->AddRect(box.min, box.max, Ink(esp.box_color));
			}

			if (esp.name) {
				ImFont* font = esp.name_bold ? fonts.groupHeader : fonts.body;
				const float size = Scaled(13.0f);
				Text(drawList, font, size, ImVec2((box.min.x + box.max.x) * 0.5f, box.min.y - size - Scaled(4.0f)), Ink(esp.name_color), "Enemy", true);
			}

			if (esp.health) {
				// the ESP's own ramp, red to green by health
				constexpr int HEALTH = 78;
				const float share = HEALTH / 100.0f;
				const ImU32 ramp  = IM_COL32(int(254 + (120 - 254) * share), int(50 + (225 - 50) * share), int(81 + (80 - 81) * share), 210);
				const float bar   = Scaled(2.0f), barX = box.min.x - Scaled(4.0f) - bar;
				const float fillTop = box.max.y - height * share;
				drawList->AddRectFilled(ImVec2(barX - 1.0f, box.min.y - 1.0f), ImVec2(barX + bar + 1.0f, box.max.y + 1.0f), Hex(0x0A0A0A, 180));
				drawList->AddRectFilled(ImVec2(barX, fillTop), ImVec2(barX + bar, box.max.y), esp.health_override ? Ink(esp.health_color) : ramp);
				char text[8];
				std::snprintf(text, sizeof(text), "%d", HEALTH);
				Text(drawList, fonts.monospace, tiny, ImVec2(barX + bar * 0.5f, fillTop - tiny * 0.5f), Hex(0xFFFFFF, 220), text, true);
			}

			// under the box: ammo bar, LBY timer bar, weapon name, weapon icon
			float below = box.max.y + Scaled(4.0f);
			if (esp.draw_ammo_bar) {
				Bar(drawList, ImVec2(box.min.x, below), ImVec2(box.max.x, below + Scaled(2.0f)), 0.7f, Ink(esp.ammo_color));
				below += Scaled(5.0f);
			}
			if (esp.draw_lby_bar) {
				Bar(drawList, ImVec2(box.min.x, below), ImVec2(box.max.x, below + Scaled(2.0f)), 0.45f, Ink(esp.lby_color));
				below += Scaled(5.0f);
			}
			const float middle = (box.min.x + box.max.x) * 0.5f;
			if (esp.weapon) {
				Text(drawList, fonts.monospace, tiny, ImVec2(middle, below), Ink(esp.weapon_color), "SSG 08", true);
				below += tiny + Scaled(1.0f);
			}
			if (esp.weapon_icon)
				Text(drawList, fonts.weaponIcons, fonts.weaponIcons->FontSize, ImVec2(middle, below), Ink(esp.weapon_icon_color), "a", true); // the SSG 08's glyph

			// right of the box: the flags that are on, in the ESP's order and colours
			const struct { bool on; ImU32 color; const char* text; } flags[] = {
				{ esp.draw_scoped,      IM_COL32(0, 150, 255, 220),   "ZOOM" },
				{ esp.draw_flashed,     IM_COL32(255, 216, 0, 220),   "FLASH" },
				{ esp.draw_money,       IM_COL32(133, 198, 22, 220),  "$4750" },
				{ esp.draw_armor,       IM_COL32(255, 255, 255, 220), "HK" },
				{ esp.draw_bombc4,      IM_COL32(255, 0, 0, 220),     "BOMB" },
				{ esp.draw_defusing,    IM_COL32(235, 82, 82, 220),   "DEF" },
				{ esp.draw_distance,    IM_COL32(255, 255, 255, 220), "24 FT" },
				{ esp.draw_grenade_pin, IM_COL32(255, 255, 255, 220), "PIN" },
				{ esp.draw_resolver,    IM_COL32(255, 255, 255, 220), "LBY" },
				{ esp.draw_lethal,      IM_COL32(120, 225, 80, 220),  "LETHAL" },
				{ esp.draw_hitchance,   IM_COL32(255, 255, 255, 220), "85%" },
				{ esp.draw_fake,        IM_COL32(255, 255, 255, 220), "FAKE" },
			};
			float flagY = box.min.y;
			for (const auto& flag : flags) {
				if (!flag.on)
					continue;
				Text(drawList, fonts.monospace, tiny, ImVec2(box.max.x + Scaled(5.0f), flagY), flag.color, flag.text);
				flagY += tiny + Scaled(1.0f);
			}

			// the off-screen arrow, at the pane's edge as it sits at the screen's
			if (esp.offscren_enabled) {
				const float  size = Scaled(std::clamp(esp.offscren_size, 4.0f, 16.0f));
				const ImVec2 tip(frame.max.x - Scaled(10.0f), frame.min.y + Scaled(22.0f));
				drawList->AddTriangleFilled(tip, ImVec2(tip.x - size * 1.5f, tip.y - size * 0.7f), ImVec2(tip.x - size * 1.5f, tip.y + size * 0.7f),
				                            Ink(esp.offscreen_color));
			}
		}

		void DrawLocal(ImDrawList* drawList, const Rect& frame)
		{
			const auto&  esp   = g_Vars.esp;
			const Fonts& fonts = Panel::GetFonts();
			const Rect   box   = BoxIn(frame, esp.chams_ghost ? -Scaled(22.0f) : 0.0f);
			const float  width = box.max.x - box.min.x;
			if (box.max.y - box.min.y < Scaled(90.0f))
				return;

			const float tiny = fonts.monospace->FontSize * 0.82f;

			// the fake ghost stands where the fake angle is: here, half a body to the side and behind
			if (esp.chams_ghost) {
				const Rect ghost = { ImVec2(box.min.x + width * 0.55f, box.min.y), ImVec2(box.max.x + width * 0.55f, box.max.y) };
				Model(drawList, ghost, Solid(esp.chams_desync_color), esp.chams_ghost_outline, esp.chams_ghost_outline_color, esp.chams_ghost_outline_value);
				Text(drawList, fonts.monospace, tiny, ImVec2((ghost.min.x + ghost.max.x) * 0.5f + width * 0.2f, ghost.max.y + Scaled(6.0f)), TEXT_DIM,
				     esp.chams_ghost_mode == 0 ? "fake" : "LBY", true);
			}

			if (esp.glow_local)
				Halo(drawList, box, esp.glow_local_color);
			Model(drawList, box, esp.chams_local ? Solid(esp.chams_local_color) : MODEL_GREY, esp.chams_local && esp.chams_local_outline,
			      esp.chams_local_outline_color, esp.chams_local_outline_value);
			Text(drawList, fonts.monospace, tiny, ImVec2((box.min.x + box.max.x) * 0.5f - (esp.chams_ghost ? width * 0.2f : 0.0f), box.max.y + Scaled(6.0f)),
			     TEXT_DIM, "you", true);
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
		drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize, ImVec2(std::floor(frame.min.x + Scaled(10.0f)), std::floor(frame.min.y + Scaled(9.0f))),
		                  TEXT_CARD_TITLE, "PREVIEW");

		drawList->PushClipRect(frame.min, frame.max, true);
		switch (playersView) {
		case 1:  DrawLocal(drawList, frame); break;
		case 2:  DrawViewmodel(drawList, frame); break;
		default: DrawEnemy(drawList, frame); break;
		}

		// what the pane cannot show, said once at its foot
		const char*  note = "Live. Materials show as their colour only.";
		const float  size = fonts.monospace->FontSize * 0.82f;
		const float  pad  = Scaled(10.0f);
		const ImVec2 room = fonts.monospace->CalcTextSizeA(size, FLT_MAX, frame.max.x - frame.min.x - pad * 2.0f, note);
		drawList->AddText(fonts.monospace, size, ImVec2(frame.min.x + pad, frame.max.y - pad - room.y), TEXT_DIM, note, nullptr,
		                  frame.max.x - frame.min.x - pad * 2.0f);
		drawList->PopClipRect();
	}
}
