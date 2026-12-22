// The Skins tab: which skin each weapon wears, picked from a grid of the game's own weapon pictures.
//
// One item is "viewed" at a time: its saved values are copied out to the editor's variables, edited there, and
// copied back by Sync once they have been still for a moment. vintage_skins.txt keeps every item.

#include "skins.hpp"
#include "bindings.hpp"
#include "host.hpp"
#include "vpk.hpp"
#include "weapon_model.hpp"
#include "vtf_image.hpp"
#include "item_sets.hpp"

#include "defs.h"
#include "style.h"
#include "fonts.h"
#include "menu.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "controls/controls.h"

#include "../SDK/CVariables.hpp"
#include "../source.hpp"
#include "../Features/Miscellaneous/KitParser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace menu::skins
{
	using namespace menu::theme;

	const char* const PLACEHOLDER[1] = { "Loading..." };
	bool     active = false;
	int      knife = 0;
	int      glove = 0;
	Control* knifeRow = nullptr;
	Control* gloveRow = nullptr;

	namespace
	{
		struct Item { int id; const char* name; std::string picture; }; // picture: the item's own name, which its image file carries

		const char* const FILE_NAME = "vintage_skins.txt";

		// the game's item schema is read at load (initialize_kits): these lists are filled on the first frame after it
		std::vector<Item> guns, knives, gloves;
		std::vector<const char*> knifeNames, gloveNames, kitNames;
		std::vector<int> kitIds;
		std::string unlistedKit; // a saved kit this item's list doesn't offer, kept so viewing doesn't drop it

		// what the editor shows; weapon 0 is the chosen knife, then every gun, then the chosen gloves (GloveSlot)
		bool enabled = false;
		int weapon = 0, kit = 0, seed = 0, statTrak = 0;
		bool statTrakOn = false;
		float wear = 0.0f;
		int chamsMaterial = 0, chamsOverlay = 0; // 0 each: the weapon chams on the Players page
		ColorValue chamsColor, overlayColor;
		float chamsStrength = 50.0f;             // the overlay glow's

		FloatColor ToFloat(const ColorValue& value)
		{
			return FloatColor(value.primary[0], value.primary[1], value.primary[2], value.primary[3]);
		}

		ColorValue FromFloat(const FloatColor& color)
		{
			ColorValue value;
			value.primary[0] = color.r, value.primary[1] = color.g, value.primary[2] = color.b, value.primary[3] = color.a;
			return value;
		}

		int GloveSlot()
		{
			return int(guns.size()) + 1;
		}

		int SelectedItem()
		{
			return weapon == 0 ? knives[knife].id : weapon == GloveSlot() ? gloves[glove].id : guns[weapon - 1].id;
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

		// item -> editor: its paint kits become the skin list, its saved values the editor's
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
			enabled = data && data->m_enabled;
			kit = 0;
			for (size_t i = 0; data && i < kitIds.size(); ++i)
				if (kitIds[i] == data->m_paint_kit)
					kit = int(i);
			wear = data && std::isfinite(data->m_wear) ? std::clamp(data->m_wear, 0.0f, 1.0f) : 0.0f;
			seed = data ? int(data->m_seed) : 0;
			statTrak = data ? int(data->m_stat_trak) : 0;
			statTrakOn = data && data->m_stat_trak_on;
			chamsMaterial = data ? std::clamp(data->m_chams_material, 0, 8) : 0;
			chamsOverlay  = data ? std::clamp(data->m_chams_overlay, 0, 3) : 0;
			chamsColor    = FromFloat(data ? data->m_chams_color : FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
			overlayColor  = FromFloat(data ? data->m_overlay_color : FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
			chamsStrength = data ? std::clamp(data->m_overlay_strength, 1.0f, 100.0f) : 50.0f;
		}

		// editor -> the item's chams: live, as they need no full update to show
		void StoreChams(int id)
		{
			if (auto* data = DataFor(id)) {
				data->m_chams_material = chamsMaterial;
				data->m_chams_color = ToFloat(chamsColor);
				data->m_chams_overlay = chamsOverlay;
				data->m_overlay_color = ToFloat(overlayColor);
				data->m_overlay_strength = chamsStrength;
			}
		}

		void StoreGlobal()
		{
			auto& global = g_Vars.m_global_skin_changer;
			global.m_active = active;
			global.m_knife_idx = knives[knife].id;
			global.m_knife_changer = knife > 0;
			global.m_gloves_idx = gloves[std::clamp(glove, 0, int(gloves.size()) - 1)].id;
			global.m_glove_changer = glove > 0;
		}

		// editor -> the item it was showing
		void StoreItem(int id)
		{
			if (auto* data = DataFor(id)) {
				data->m_enabled = enabled;
				data->m_filter_paint_kits = true;
				data->m_paint_kit = kitIds[std::clamp(kit, 0, int(kitIds.size()) - 1)];
				data->m_wear = std::max(wear, std::numeric_limits<float>::min());
				data->m_seed = float(seed);
				data->m_stat_trak = float(statTrak);
				data->m_stat_trak_on = statTrakOn;
			}
		}

		// written to a temporary file and moved over the old one, so a crash mid-save keeps the old file whole
		void Save()
		{
			const std::string temp = std::string(FILE_NAME) + ".tmp";
			std::FILE* file = std::fopen(temp.c_str(), "w");
			if (!file)
				return;
			const auto& global = g_Vars.m_global_skin_changer;
			std::fprintf(file, "# Vintage skins: item <definition index> <on> <paint kit> <wear> <seed> <stattrak kills> <stattrak on>\n");
			std::fprintf(file, "# chams <definition index> <model 0 global, 1 off, 2+ material> <r g b a> <overlay 0 global, 1 off, 2 glow, 3 wireframe> <r g b a> <glow strength>\n");
			std::fprintf(file, "active %d\nknife %d\ngloves %d\n", int(global.m_active), global.m_knife_idx, global.m_gloves_idx);
			auto& all = g_Vars.m_skin_changer;
			for (size_t i = 0; i < all.Size(); ++i)
				if (all[i]->m_enabled || all[i]->m_paint_kit || all[i]->m_stat_trak_on || all[i]->m_stat_trak > 0.0f)
					std::fprintf(file, "item %d %d %d %.4f %d %d %d\n", int(all[i]->m_definition_index), int(all[i]->m_enabled),
						all[i]->m_paint_kit, all[i]->m_wear, int(all[i]->m_seed), int(all[i]->m_stat_trak), int(all[i]->m_stat_trak_on));
			for (size_t i = 0; i < all.Size(); ++i)
				if (all[i]->m_chams_material || all[i]->m_chams_overlay) {
					const FloatColor& m = all[i]->m_chams_color;
					const FloatColor& o = all[i]->m_overlay_color;
					std::fprintf(file, "chams %d %d %.3f %.3f %.3f %.3f %d %.3f %.3f %.3f %.3f %.0f\n", int(all[i]->m_definition_index),
						all[i]->m_chams_material, m.r, m.g, m.b, m.a, all[i]->m_chams_overlay, o.r, o.g, o.b, o.a, all[i]->m_overlay_strength);
				}
			const bool written = !std::ferror(file);
			if (std::fclose(file) == 0 && written)
				MoveFileExA(temp.c_str(), FILE_NAME, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		}

		void Load()
		{
			std::FILE* file = std::fopen(FILE_NAME, "r");
			if (!file)
				return;
			char line[160];
			while (std::fgets(line, sizeof(line), file)) {
				int a = 0, id = 0, on = 0, paintKit = 0, seedValue = 0, statTrakValue = 0, statTrakOnValue = -1, model = 0, overlay = 0;
				float wearValue = 0.0f, mc[4] = {}, oc[4] = {}, strength = 50.0f;
				if (std::sscanf(line, "active %d", &a) == 1)
					active = a != 0;
				else if (std::sscanf(line, "knife %d", &id) == 1)
					knife = IndexOf(knives, id);
				else if (std::sscanf(line, "gloves %d", &id) == 1)
					glove = IndexOf(gloves, id);
				else if (std::sscanf(line, "item %d %d %d %f %d %d %d", &id, &on, &paintKit, &wearValue, &seedValue, &statTrakValue,
				                     &statTrakOnValue) >= 6) {
					if (auto* data = DataFor(id)) {
						data->m_enabled = on != 0;
						data->m_filter_paint_kits = true;
						data->m_paint_kit = paintKit;
						data->m_wear = std::isfinite(wearValue) ? std::clamp(wearValue, std::numeric_limits<float>::min(), 1.0f)
							: std::numeric_limits<float>::min();
						data->m_seed = float(seedValue);
						data->m_stat_trak = float(std::clamp(statTrakValue, 0, 999999));
						// files from before the toggle: a count above 0 meant on
						data->m_stat_trak_on = statTrakOnValue >= 0 ? statTrakOnValue != 0 : statTrakValue > 0;
					}
				}
				else if (std::sscanf(line, "chams %d %d %f %f %f %f %d %f %f %f %f %f", &id, &model, &mc[0], &mc[1], &mc[2], &mc[3],
				                     &overlay, &oc[0], &oc[1], &oc[2], &oc[3], &strength) >= 11)
					if (auto* data = DataFor(id)) {
						const auto unit = [](float v) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 1.0f; };
						data->m_chams_material = std::clamp(model, 0, 8);
						data->m_chams_color = FloatColor(unit(mc[0]), unit(mc[1]), unit(mc[2]), unit(mc[3]));
						data->m_chams_overlay = std::clamp(overlay, 0, 3);
						data->m_overlay_color = FloatColor(unit(oc[0]), unit(oc[1]), unit(oc[2]), unit(oc[3]));
						data->m_overlay_strength = std::isfinite(strength) ? std::clamp(strength, 1.0f, 100.0f) : 50.0f;
					}
			}
			std::fclose(file);
		}

		bool Ready()
		{
			if (!knives.empty())
				return true;
			if (weapon_skins.empty() || !g_Vars.m_skin_changer.Size() || !knifeRow)
				return false;

			knives.push_back({ 0, "Default", "weapon_knife" });
			// the game's own gloves as "Default": its own id (not 0, the default knife's: pictures are kept by id), and the
			// game's T gloves picture, the only glove pictures it ships (pak01 base_weapons: t_gloves, ct_gloves)
			gloves.push_back({ GLOVE_T_SIDE, "Default", "t_gloves" });
			for (const auto& item : weapon_skins)
				if (item.glove) {
					if (item.id != GLOVE_T_SIDE && item.id != GLOVE_CT_SIDE)
						gloves.push_back({ item.id, item.display_name.c_str(), "t_gloves" });
				}
				else
					(item.knife ? knives : guns).push_back({ item.id, item.display_name.c_str(), std::string(item.name) });

			for (const auto& item : knives) knifeNames.push_back(item.name);
			for (const auto& item : gloves) gloveNames.push_back(item.name);
			Point(knifeRow, knifeNames);
			if (gloveRow)
				Point(gloveRow, gloveNames);

			Load();
			StoreGlobal();
			ViewItem();
			g_Vars.m_global_skin_changer.m_update_skins = g_Vars.m_global_skin_changer.m_update_gloves = true;
			return true;
		}

		/* ---- pictures: the game's own inventory image of each base weapon, read out of its pak ---- */

		struct Picture { ImTextureID texture{}; int width = 0, height = 0; bool tried = false; };
		std::map<int, Picture> pictures; // by item id
		vpk::Directory pak;
		bool pakMissing = false;
		bool picturesPending = false; // some tile is still waiting for its picture this frame

		// At most one picture is decoded a frame, so opening the tab costs a few milliseconds a frame for under a
		// second instead of one long hitch. Until its turn comes, a tile shows its name alone.
		const Picture& PictureOf(const Item& item)
		{
			static int decodedOnFrame = -1;
			Picture& picture = pictures[item.id];
			if (picture.tried || pakMissing)
				return picture;
			picturesPending = true;
			if (decodedOnFrame == ImGui::GetFrameCount())
				return picture;
			if (pak.bytes.empty() && !pak.Open("csgo/pak01_dir.vpk")) { // relative to the game's folder, like the config files
				pakMissing = true;
				return picture;
			}
			decodedOnFrame = ImGui::GetFrameCount();
			picture.tried = true;
			std::vector<unsigned char> file;
			if (pak.Read("resource/flash/econ/weapons/base_weapons/" + item.picture + ".png", file))
				picture.texture = static_cast<ImTextureID>(
					vintage::host::LoadTrimmed(file.data(), static_cast<unsigned>(file.size()), picture.width, picture.height));
			return picture;
		}

		/* ---- the picture in the skin it wears: the weapon's own model in that skin, drawn from the side (weapon_model.hpp) ---- */

		bool ReadGameFile(const std::string& path, std::vector<unsigned char>& out)
		{
			return vpk::ReadGameFile(pak, pakMissing, path, out);
		}

		struct Painted { int kit = 0, seed = 0, wearStep = -1; Picture picture; };
		std::map<int, Painted> painted; // by item id: its picture in the skin it shows now
		std::unique_ptr<weaponview::WeaponModel> tileModel; // draws them, one at a time; let go once none is waiting
		int tileJob = 0, tileJobFrame = -1;                 // the item being drawn, and the frame it last moved on

		// The item's picture in skin `kitId` (0: the plain one) at that wear and seed. Drawn once per finish it is set
		// to, a step a frame and one tile at a time: until it is ready the last one shows, or the plain picture.
		// `job` names the tile asking (an item id for the grid's, KIT_JOBS + a kit id for the editor's), so a tile
		// that stops asking gives up its turn
		constexpr int KIT_JOBS = 1 << 20;
		const Picture& PaintedPicture(Painted& entry, int job, const Item& item, int kitId, float itemWear, int itemSeed)
		{
			constexpr int WIDTH = 480, HEIGHT = 270; // a rifle comes out about 265 across: a tile's width
			constexpr int WEAR_STEPS = 20;           // a wear slider dragged redraws it this many times at most

			const Picture& plain = PictureOf(item);
			if (kitId == 0)
				return plain;
			const Picture& shown = entry.picture.texture ? entry.picture : plain;
			const int      wearStep = int(std::clamp(itemWear, 0.0f, 1.0f) * WEAR_STEPS + 0.5f);
			if (entry.picture.tried && entry.kit == kitId && entry.seed == itemSeed && entry.wearStep == wearStep)
				return shown;

			picturesPending = true; // keeps the pak and the model until this one is drawn
			const int frame = ImGui::GetFrameCount();
			// a tile scrolled out of sight stops asking, and so gives up its turn
			const bool othersTurn = tileJob != 0 && tileJob != job && frame - tileJobFrame <= 1;
			if (tileJobFrame == frame || othersTurn)
				return shown;
			tileJob = job;
			tileJobFrame = frame;
			if (!tileModel)
				tileModel = std::make_unique<weaponview::WeaponModel>();

			weaponview::View view;
			view.definition = item.id;
			view.paintKit = kitId;
			view.painted = true;
			view.wear = wearStep / float(WEAR_STEPS);
			view.seed = itemSeed;
			view.yaw = view.pitch = 0.0f; // flat from the side, as the plain pictures are
			tileModel->Update(ReadGameFile, view, WIDTH, HEIGHT);
			if (!tileModel->Ready() && !tileModel->Failed())
				return shown;

			tileJob = 0;
			entry.kit = kitId;
			entry.seed = itemSeed;
			entry.wearStep = wearStep;
			entry.picture.tried = true;

			// the weapon alone, cut out of the picture it was drawn in
			const std::vector<std::uint32_t>& pixels = tileModel->Pixels();
			const int width = tileModel->Width(), height = tileModel->Height();
			int left = width, top = height, right = -1, bottom = -1;
			if (!tileModel->Failed())
				for (int y = 0; y < height; ++y)
					for (int x = 0; x < width; ++x)
						if (pixels[size_t(y) * width + x] >> 24) {
							left = (std::min)(left, x), right = (std::max)(right, x);
							top = (std::min)(top, y), bottom = (std::max)(bottom, y);
						}
			if (right < left) { // no model for this weapon (the pak doesn't carry every one): the plain picture
				vintage::host::Release(entry.picture.texture);
				entry.picture = Picture{ {}, 0, 0, true };
				return plain;
			}
			const int cutWidth = right - left + 1, cutHeight = bottom - top + 1;
			std::vector<unsigned> cut(size_t(cutWidth) * cutHeight);
			for (int y = 0; y < cutHeight; ++y)
				std::copy_n(&pixels[size_t(top + y) * width + left], cutWidth, &cut[size_t(y) * cutWidth]);
			entry.picture.texture = static_cast<ImTextureID>(vintage::host::UpdatePicture(entry.picture.texture, cut.data(), cutWidth, cutHeight));
			entry.picture.width = cutWidth;
			entry.picture.height = cutHeight;
			return entry.picture.texture ? entry.picture : plain;
		}

		const Picture& PictureOf(const Item& item, int kitId, float itemWear, int itemSeed)
		{
			return PaintedPicture(painted[item.id], item.id, item, kitId, itemWear, itemSeed);
		}

		/* ---- the grid ---- */

		constexpr float TILE_HEIGHT = 96.0f, TILE_GAP = 6.0f, PICTURE_HEIGHT = 44.0f; // 8 pad, picture, 5, two text lines (15 + 2 + 14), 8 pad

		const Item& ItemAt(int slot)
		{
			return slot == 0 ? knives[std::clamp(knife, 0, int(knives.size()) - 1)]
				: slot == GloveSlot() ? gloves[std::clamp(glove, 0, int(gloves.size()) - 1)] : guns[slot - 1];
		}

		// The skin an item wears, null for none, and whether it is switched on. The viewed item's comes from the
		// editor's live values: what is saved for it lags them until Sync stores them.
		const char* SkinOf(int slot, const Item& item, bool& custom)
		{
			if (slot == weapon) {
				const int index = std::clamp(kit, 0, int(kitIds.size()) - 1);
				custom = enabled && kitIds[index] != 0;
				return kitIds[index] ? kitNames[index] : nullptr;
			}
			const auto* data = DataFor(item.id);
			custom = data && data->m_enabled && data->m_paint_kit;
			if (!data || !data->m_paint_kit)
				return nullptr;
			for (const auto& entry : weapon_skins)
				if (entry.id == item.id)
					for (const auto& paintKit : entry.m_kits)
						if (paintKit.id == data->m_paint_kit)
							return paintKit.name.c_str();
			return "Custom";
		}

		// The skin id an item shows, 0 for none or switched off (as SkinOf decides)
		int KitIdOf(int slot, const Item& item)
		{
			if (slot == weapon) {
				const int index = std::clamp(kit, 0, int(kitIds.size()) - 1);
				return enabled ? kitIds[index] : 0;
			}
			const auto* data = DataFor(item.id);
			return data && data->m_enabled ? data->m_paint_kit : 0;
		}

		// The item's picture as it stands: the open item's from the editor's live wear and seed, the others' as saved
		const Picture& PictureOf(int slot, const Item& item)
		{
			const auto* data = DataFor(item.id);
			const bool  live = slot == weapon;
			return PictureOf(item, KitIdOf(slot, item), live ? wear : data ? data->m_wear : 0.0f, live ? seed : data ? int(data->m_seed) : 0);
		}

		// One weapon: its picture, its name, the skin it wears. True when clicked.
		bool Tile(int slot, ImVec2 topLeft, float width, bool editing)
		{
			ImDrawList*  drawList = ImGui::GetWindowDrawList();
			const Fonts& fonts    = Panel::GetFonts();
			const Item&  item     = ItemAt(slot);
			const ImVec2 bottomRight(topLeft.x + width, topLeft.y + Scaled(TILE_HEIGHT));
			const float  pad = Scaled(8.0f);

			ImGui::PushID(slot);
			ImGui::SetCursorScreenPos(topLeft);
			ImGui::InvisibleButton("##tile", ImVec2(width, Scaled(TILE_HEIGHT)));
			const float hover   = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
			const bool  clicked = ImGui::IsItemClicked();
			ImGui::PopID();

			FramedRect(drawList, topLeft, bottomRight, Mix(CARD_BG, SELECTED_BG, hover),
			           editing ? accent : Mix(CARD_RING, accent, hover * 0.5f));

			// the picture, as large as its box allows
			const ImVec2   boxMin(topLeft.x + pad, topLeft.y + pad), boxMax(bottomRight.x - pad, topLeft.y + pad + Scaled(PICTURE_HEIGHT));
			const Picture& picture = PictureOf(slot, item);
			if (picture.texture) {
				const float  scale = (std::min)((boxMax.x - boxMin.x) / picture.width, (boxMax.y - boxMin.y) / picture.height);
				const ImVec2 size(picture.width * scale, picture.height * scale);
				const ImVec2 min(std::floor((boxMin.x + boxMax.x - size.x) * 0.5f), std::floor((boxMin.y + boxMax.y - size.y) * 0.5f));
				drawList->AddImage(picture.texture, min, ImVec2(min.x + size.x, min.y + size.y));
			}

			bool        custom = false;
			const char* skin   = SkinOf(slot, item, custom);
			const float nameY  = boxMax.y + Scaled(5.0f);
			drawList->PushClipRect(ImVec2(boxMin.x, nameY), ImVec2(boxMax.x, bottomRight.y), true);
			drawList->AddText(fonts.body, fonts.body->FontSize, ImVec2(boxMin.x, std::floor(nameY)), Mix(TEXT_LABEL, TEXT_TITLE, hover), item.name);
			drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(boxMin.x, std::floor(nameY + fonts.body->FontSize + Scaled(2.0f))),
			                  custom ? accent : TEXT_DIM, skin ? skin : "Default");
			drawList->PopClipRect();

			if (custom) // the mark of a tile that changes something in game
				drawList->AddRectFilled(ImVec2(topLeft.x + Scaled(10.0f), bottomRight.y - Scaled(2.0f)),
				                        ImVec2(bottomRight.x - Scaled(10.0f), bottomRight.y), accent, Scaled(1.0f));
			return clicked;
		}

		/* ---- the editor: a popup beside the clicked tile ---- */

		char   editorSearch[48] = "";
		int    rarityFilter = 0; // index into RARITY_FILTERS
		bool   editorOpenNext = false;

		bool ContainsNoCase(const char* text, const char* part)
		{
			const size_t length = std::strlen(part);
			for (; *text; ++text)
				if (_strnicmp(text, part, length) == 0)
					return true;
			return length == 0;
		}

		/* ---- the editor's 3D preview: the weapon's own model in the skin being edited (weapon_model.hpp) ---- */

		weaponview::WeaponModel preview;
		weaponview::View        previewView;        // its camera stays as left between weapons
		ImTextureID             previewTexture = 0;
		int                     previewWidth = 0, previewHeight = 0;
		int                     previewDefinition = 0; // the weapon the picture shows: the last one stays up inside the model while the next loads
		bool                    previewLoading = false; // the editor is up: keeps the pak open, as each skin picked reads more files
		int                     gridFrame = -1;         // the last frame the grid was drawn on: the menu can close with the editor up

		// The preview in `boxMin`..`boxMax`: left drag turns it, right drag moves it, the wheel zooms, a double click
		// puts the camera back. False when the model can't be drawn (the caller shows the flat picture instead)
		bool DrawPreview3D(ImDrawList* drawList, ImVec2 boxMin, ImVec2 boxMax, const Item& item)
		{
			using namespace weaponview;
			const int width = int(boxMax.x - boxMin.x), height = int(boxMax.y - boxMin.y);
			if (width < 16 || height < 16)
				return false;

			ImGui::SetCursorScreenPos(boxMin);
			ImGui::InvisibleButton("##preview3d", ImVec2(float(width), float(height)),
			                       ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
			const ImGuiIO& io = ImGui::GetIO();
			const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
			View& view = previewView;
			if (held && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
				view.yaw = std::fmod(view.yaw + io.MouseDelta.x * YAW_PER_PIXEL, 360.0f);
				view.pitch = std::clamp(view.pitch + io.MouseDelta.y * PITCH_PER_PIXEL, MIN_PITCH, MAX_PITCH);
			}
			else if (held && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
				view.panX = std::clamp(view.panX + io.MouseDelta.x, -MAX_PAN_X * width, MAX_PAN_X * width);
				view.panY = std::clamp(view.panY + io.MouseDelta.y, -MAX_PAN_Y * height, MAX_PAN_Y * height);
			}
			if (hovered && io.MouseWheel != 0.0f)
				view.zoom = std::clamp(view.zoom * std::pow(ZOOM_STEP, io.MouseWheel), MIN_ZOOM, MAX_ZOOM);
			if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
				view.yaw = START_YAW, view.pitch = START_PITCH, view.zoom = START_ZOOM;
				view.panX = view.panY = 0.0f;
			}

			const int kitId = kit >= 0 && kit < int(kitIds.size()) ? kitIds[kit] : 0;
			view.definition = item.id;
			view.paintKit = kitId;
			view.painted = enabled && kitId != 0;
			view.wear = wear;
			view.seed = seed;
			view.dragging = held; // a moving view is drawn coarser, so it keeps up with the mouse
			if (preview.Update(ReadGameFile, view, width, height)) {
				previewTexture = static_cast<ImTextureID>(vintage::host::UpdatePicture(previewTexture, preview.Pixels().data(), preview.Width(), preview.Height()));
				previewWidth = preview.Width();
				previewDefinition = item.id;
				previewHeight = preview.Height();
			}
			previewLoading = true;
			if (preview.Failed() || !previewTexture || previewWidth <= 0 || previewDefinition != item.id)
				return false;

			drawList->AddImage(previewTexture, boxMin, ImVec2(boxMin.x + float(width), boxMin.y + float(height)));
			if (hovered || held) {
				// where the camera is, to read off a view worth keeping; the position is a share of the box, so it holds at any menu scale
				char readout[96];
				std::snprintf(readout, sizeof readout, "yaw %.0f  pitch %.0f  x %+.0f%%  y %+.0f%%  zoom %.2f",
				              view.yaw < 0.0f ? view.yaw + 360.0f : view.yaw, view.pitch,
				              100.0f * view.panX / float(width), 100.0f * view.panY / float(height), view.zoom);
				const Fonts& fonts = Panel::GetFonts();
				drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(boxMin.x + Scaled(6.0f), boxMin.y + Scaled(4.0f)), TEXT_DIM, readout);
			}
			if (hovered && !held) {
				const char* hint = "drag to turn, wheel to zoom";
				const Fonts& fonts = Panel::GetFonts();
				const ImVec2 size = fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, hint);
				drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
				                  ImVec2(boxMax.x - size.x - Scaled(6.0f), boxMax.y - size.y - Scaled(4.0f)), TEXT_DIM, hint);
			}
			return true;
		}

		/* ---- the editor: the weapon large with its finish and chams beside it, every skin it can wear under it ---- */

		// A finish's grade and collection, from items_game.txt (item_sets.hpp), read when an editor first opens
		itemsets::Sets itemSets;
		bool itemSetsRead = false;
		std::map<std::string, std::string> setNames; // "#CSGO_set_x" -> "The X Collection", as the game words it

		const std::string* CodeNameOf(int kitId)
		{
			const auto* info = kitId ? weaponview::find_paintkit_info(ReadGameFile, kitId) : nullptr;
			return info ? &info->name : nullptr;
		}

		itemsets::Grade GradeOf(int kitId)
		{
			if (!itemSetsRead) {
				itemSetsRead = true;
				std::vector<unsigned char> text;
				if (ReadGameFile("scripts/items/items_game.txt", text))
					itemSets = itemsets::Parse({ reinterpret_cast<const char*>(text.data()), text.size() });
			}
			const std::string* code = CodeNameOf(kitId);
			const auto rarity = code ? itemSets.rarity.find(*code) : itemSets.rarity.end();
			return rarity == itemSets.rarity.end() ? itemsets::Grade{ "", 0 } : itemsets::GradeOf(rarity->second);
		}

		// "The Dust Collection", or "" when the finish belongs to none (knife finishes, a kit this weapon isn't sold in)
		const char* CollectionOf(const Item& item, int kitId)
		{
			const std::string* code = CodeNameOf(kitId);
			const auto set = code ? itemSets.set.find("[" + *code + "]" + item.picture) : itemSets.set.end();
			if (set == itemSets.set.end() || set->second.size() < 2)
				return "";
			auto [name, added] = setNames.try_emplace(set->second);
			if (added)
				if (const wchar_t* wide = Interfaces::m_pLocalize->Find(set->second.c_str() + 1)) { // the token without its '#'
					char text[128] = "";
					WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr);
					name->second = text;
				}
			return name->second.c_str();
		}

		// the viewed item's skins as tiles, by kit id: let go when another item is viewed or the editor closes
		std::map<int, Painted> kitPainted;
		int kitPaintedItem = -1;

		void ForgetKitPictures()
		{
			for (auto& [id, entry] : kitPainted)
				vintage::host::Release(entry.picture.texture);
			kitPainted.clear();
			kitPaintedItem = -1;
		}

		// The game's wear bands, in the colours its own wear bar uses
		struct WearBand { float upTo; const char* name; ImU32 color; };
		constexpr WearBand WEAR_BANDS[] = {
			{ 0.07f, "Factory New",    IM_COL32(46, 126, 142, 255) },
			{ 0.15f, "Minimal Wear",   IM_COL32(112, 168, 72, 255) },
			{ 0.38f, "Field-Tested",   IM_COL32(232, 222, 104, 255) },
			{ 0.45f, "Well-Worn",      IM_COL32(240, 152, 72, 255) },
			{ 1.00f, "Battle-Scarred", IM_COL32(228, 82, 62, 255) },
		};

		// "Wear" and the band it falls in over a bar of the five bands, a marker at the value: drag along it, or wheel
		// over it for a hundredth a notch. Returns where the next row starts
		float WearBar(ImDrawList* drawList, ImVec2 at, float width, float* value)
		{
			const Fonts& fonts = Panel::GetFonts();
			const float  rowHeight = Scaled(layout.rowHeight), barHeight = Scaled(6.0f), marker = Scaled(4.5f);
			const WearBand* band = &WEAR_BANDS[IM_ARRAYSIZE(WEAR_BANDS) - 1];
			for (const WearBand& candidate : WEAR_BANDS)
				if (*value < candidate.upTo) {
					band = &candidate;
					break;
				}

			const float textY = std::floor(at.y + (rowHeight - ImGui::GetFontSize()) * 0.5f);
			drawList->AddText(ImVec2(at.x, textY), TEXT_LABEL, "Wear");
			char number[16];
			std::snprintf(number, sizeof number, "%.4f", *value);
			const float numberWidth = fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, number).x;
			const float nameWidth = ImGui::CalcTextSize(band->name).x;
			drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(at.x + width - numberWidth, textY + Scaled(1.0f)), TEXT_DIM, number);
			drawList->AddText(ImVec2(at.x + width - numberWidth - Scaled(8.0f) - nameWidth, textY), TEXT_TITLE, band->name);

			const float top = at.y + rowHeight + marker * 1.6f;
			ImGui::SetCursorScreenPos(ImVec2(at.x, top - marker * 2.0f - Scaled(2.0f)));
			ImGui::InvisibleButton("##wear", ImVec2(width, barHeight + marker * 2.0f + Scaled(8.0f)));
			if (ImGui::IsItemActive())
				*value = std::clamp((ImGui::GetIO().MousePos.x - at.x) / width, 0.0f, 1.0f);
			if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.0f)
				*value = std::clamp(*value + ImGui::GetIO().MouseWheel * 0.01f, 0.0f, 1.0f);

			float from = 0.0f;
			for (int i = 0; i < IM_ARRAYSIZE(WEAR_BANDS); ++i) {
				const ImDrawFlags ends = i == 0 ? ImDrawFlags_RoundCornersLeft
				                       : i == IM_ARRAYSIZE(WEAR_BANDS) - 1 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone;
				drawList->AddRectFilled(ImVec2(at.x + from * width, top), ImVec2(at.x + WEAR_BANDS[i].upTo * width, top + barHeight),
				                        WEAR_BANDS[i].color, barHeight * 0.5f, ends);
				from = WEAR_BANDS[i].upTo;
			}
			const float x = std::floor(at.x + *value * width) + 0.5f;
			drawList->AddTriangleFilled(ImVec2(x - marker, top - marker * 1.6f - Scaled(2.0f)), ImVec2(x + marker, top - marker * 1.6f - Scaled(2.0f)),
			                            ImVec2(x, top - Scaled(2.0f)), TEXT_TITLE);
			return top + barHeight + Scaled(layout.controlGap) + Scaled(4.0f);
		}

		// the grade filter over the skin grid: 0 is every grade, then the grades as the game names them
		constexpr const char* RARITY_FILTERS[] = { "Any rarity", "Consumer Grade", "Industrial Grade", "Mil-Spec", "Restricted",
		                                           "Classified", "Covert", "Contraband" };

		// A framed square button with a drawn cross, as the menu's header buttons
		bool CloseButton(ImDrawList* drawList, ImVec2 min, float size)
		{
			ImGui::SetCursorScreenPos(min);
			const bool clicked = ImGui::InvisibleButton("##close", ImVec2(size, size));
			const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
			FramedRect(drawList, min, ImVec2(min.x + size, min.y + size), Mix(BUTTON_FACE, BUTTON_FACE_HOVER, hover), BUTTON_RING);
			const ImVec2 mid(min.x + size * 0.5f, min.y + size * 0.5f);
			const float  arm = Scaled(4.5f);
			const ImU32  ink = Mix(TEXT_LABEL, TEXT_TITLE, hover);
			drawList->AddLine(ImVec2(mid.x - arm, mid.y - arm), ImVec2(mid.x + arm, mid.y + arm), ink, Scaled(1.6f));
			drawList->AddLine(ImVec2(mid.x + arm, mid.y - arm), ImVec2(mid.x - arm, mid.y + arm), ink, Scaled(1.6f));
			return clicked;
		}

		void DrawEditor(bool justOpened, const ImRect& menuRect)
		{
			static const char* const MODEL_OPTIONS[]   = { "Global", "Off", "Flat", "Material", "Ghost", "Outline", "Shiny", "Metallic", "Crystal" };
			static const char* const OVERLAY_OPTIONS[] = { "Global", "Off", "Glow", "Wireframe" };

			previewLoading = false; // set again below while the editor is drawn
			ImGui::SetNextWindowPos(menuRect.Min);
			ImGui::SetNextWindowSize(menuRect.GetSize());
			// popped once after the popup, so no early return between here and there
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
			if (!ImGui::BeginPopup("##skin", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
			                                 ImGuiWindowFlags_NoScrollWithMouse)) {
				ImGui::PopStyleVar();
				ForgetKitPictures();
				return;
			}
			const Fonts& fonts = Panel::GetFonts();
			ImDrawList*  drawList = ImGui::GetWindowDrawList();
			const ImVec2 topLeft = menuRect.Min, bottomRight = menuRect.Max;
			// over the whole menu, as the game's own item inspect: the menu shows faintly through
			drawList->AddRectFilled(topLeft, bottomRight, (PANEL_BG & 0x00FFFFFFu) | (246u << 24), Scaled(panelRadius));
			drawList->AddRect(topLeft, bottomRight, CARD_RING, Scaled(panelRadius));

			const Item& item = ItemAt(weapon);
			if (kitPaintedItem != item.id) {
				ForgetKitPictures();
				kitPaintedItem = item.id;
			}
			const int kitId = kitIds[std::clamp(kit, 0, int(kitIds.size()) - 1)];
			const itemsets::Grade grade = GradeOf(kitId);
			const ImU32 gradeColor = grade.color ? grade.color : accent;

			const float pad = Scaled(18.0f), gap = Scaled(12.0f), radius = Scaled(cardRadius);
			const float leftMin = topLeft.x + pad, rightMax = bottomRight.x - pad, middle = (topLeft.x + bottomRight.x) * 0.5f;
			float y = topLeft.y + pad;

			// header: the weapon and its finish centred, the collection and grade under it, a bar in the grade's colour;
			// the close button at the right
			{
				const float close = Scaled(30.0f);
				if (CloseButton(drawList, ImVec2(rightMax - close, y), close))
					ImGui::CloseCurrentPopup();

				std::string title = item.name;
				if (kitId)
					title += std::string("  |  ") + kitNames[kit];
				const float titleWidth = fonts.title->CalcTextSizeA(fonts.title->FontSize, FLT_MAX, 0.0f, title.c_str()).x;
				drawList->AddText(fonts.title, fonts.title->FontSize, ImVec2(std::floor(middle - titleWidth * 0.5f), y), TEXT_TITLE, title.c_str());
				y += fonts.title->FontSize + Scaled(4.0f);

				const char* collection = kitId ? CollectionOf(item, kitId) : "Default finish";
				const float collectionWidth = fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, collection).x;
				const float gradeWidth = *grade.name ? Scaled(16.0f) + fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, grade.name).x : 0.0f;
				float x = std::floor(middle - (collectionWidth + gradeWidth) * 0.5f);
				drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(x, y), TEXT_DIM, collection);
				if (*grade.name) {
					x += collectionWidth + Scaled(8.0f);
					drawList->AddCircleFilled(ImVec2(x + Scaled(3.0f), y + fonts.monospace->FontSize * 0.55f), Scaled(3.0f), grade.color);
					drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(x + Scaled(10.0f), y), grade.color, grade.name);
				}
				y += fonts.monospace->FontSize + Scaled(8.0f);

				const float barHalf = (std::max)(titleWidth, collectionWidth + gradeWidth) * 0.5f + Scaled(60.0f), barHeight = Scaled(3.0f);
				drawList->AddRectFilled(ImVec2(middle - barHalf, y), ImVec2(middle + barHalf, y + barHeight), gradeColor, barHeight * 0.5f);
				y = (std::max)(y + barHeight, topLeft.y + pad + close) + gap;
			}
			const float bodyTop = y, bodyBottom = bottomRight.y - pad;
			const float rightWidth = std::clamp((rightMax - leftMin) * 0.34f, Scaled(260.0f), Scaled(330.0f));
			const float rightMin = rightMax - rightWidth;

			// the weapon in 3D, large and unframed, with a soft light in the grade's colour behind it
			const float viewHeight = std::clamp((bodyBottom - bodyTop) * 0.46f, Scaled(200.0f), Scaled(440.0f));
			const float viewBottom = bodyTop + viewHeight;
			{
				const ImVec2 boxMin(leftMin, bodyTop), boxMax(rightMin - gap, viewBottom);
				const ImVec2 centre((boxMin.x + boxMax.x) * 0.5f, (boxMin.y + boxMax.y) * 0.5f);
				const float  glow = (std::min)(boxMax.x - boxMin.x, viewHeight) * 0.5f;
				for (int ring = 0; ring < 6; ++ring) // rings that stack up toward the centre: a soft spot without a gradient
					drawList->AddCircleFilled(centre, glow * (1.0f - ring * 0.15f), (gradeColor & 0x00FFFFFFu) | (5u << 24), 48);
				const Picture& picture = PictureOf(item);
				if (!DrawPreview3D(drawList, boxMin, boxMax, item) && picture.texture) { // a weapon the pak has no model for
					const float  scale = (std::min)((boxMax.x - boxMin.x - Scaled(40.0f)) / picture.width, (viewHeight - Scaled(40.0f)) / picture.height);
					const ImVec2 size(picture.width * scale, picture.height * scale);
					const ImVec2 min(std::floor(centre.x - size.x * 0.5f), std::floor(centre.y - size.y * 0.5f));
					drawList->AddImage(picture.texture, min, ImVec2(min.x + size.x, min.y + size.y));
				}
			}

			// filters across the full width: the grade, then the search
			const float fieldHeight = Scaled(30.0f), fieldTop = viewBottom + gap;
			{
				const float chooserWidth = Scaled(170.0f);
				const ImVec2 chooserMin(leftMin, fieldTop), chooserMax(leftMin + chooserWidth, fieldTop + fieldHeight);
				ImGui::SetCursorScreenPos(chooserMin);
				if (ImGui::InvisibleButton("##rarityButton", ImVec2(chooserWidth, fieldHeight)))
					ImGui::OpenPopup("##rarity");
				const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
				FramedRect(drawList, chooserMin, chooserMax, Mix(SUNKEN_BG, BUTTON_FACE_HOVER, hover), INPUT_RING);
				const float textY = std::floor(fieldTop + (fieldHeight - ImGui::GetFontSize()) * 0.5f);
				drawList->AddText(ImVec2(chooserMin.x + Scaled(10.0f), textY), TEXT_STRONG, RARITY_FILTERS[rarityFilter]);
				const ImVec2 arrow(chooserMax.x - Scaled(14.0f), fieldTop + fieldHeight * 0.5f);
				const float  arm = Scaled(3.5f);
				drawList->AddLine(ImVec2(arrow.x - arm, arrow.y - arm * 0.5f), ImVec2(arrow.x, arrow.y + arm * 0.5f), TEXT_LABEL, Scaled(1.4f));
				drawList->AddLine(ImVec2(arrow.x, arrow.y + arm * 0.5f), ImVec2(arrow.x + arm, arrow.y - arm * 0.5f), TEXT_LABEL, Scaled(1.4f));
				ImGui::SetNextWindowPos(ImVec2(chooserMin.x, chooserMax.y + Scaled(4.0f)));
				ImGui::SetNextWindowSize(ImVec2(chooserWidth, 0.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Scaled(6.0f), Scaled(6.0f)));
				if (ImGui::BeginPopup("##rarity")) {
					PopupFrame(ImGui::GetWindowDrawList(), ImGui::GetWindowPos(),
					           ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
					for (int option = 0; option < IM_ARRAYSIZE(RARITY_FILTERS); ++option)
						if (ImGui::Selectable(RARITY_FILTERS[option], option == rarityFilter))
							rarityFilter = option;
					ImGui::EndPopup();
				}
				ImGui::PopStyleVar();

				const ImVec2 fieldMin(chooserMax.x + Scaled(8.0f), fieldTop), fieldMax(rightMin - gap, fieldTop + fieldHeight);
				FramedRect(drawList, fieldMin, fieldMax, SUNKEN_BG, INPUT_RING);
				ImGui::SetCursorScreenPos(ImVec2(fieldMin.x + Scaled(10.0f), textY));
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
				ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
				ImGui::PushStyleColor(ImGuiCol_Text, TEXT_STRONG);
				ImGui::SetNextItemWidth(fieldMax.x - fieldMin.x - Scaled(20.0f));
				ImGui::InputTextWithHint("##search", "Search skins", editorSearch, sizeof(editorSearch));
				ImGui::PopStyleColor(2);
				ImGui::PopStyleVar();
			}

			// the skins this item can wear, each a tile in its own finish with its name under it; a child, so the wheel and
			// scrollbar are its own
			{
				const float tileWidth = Scaled(132.0f), pictureHeight = Scaled(82.0f), nameHeight = Scaled(24.0f), tileGap = Scaled(10.0f);
				const float tileHeight = pictureHeight + nameHeight;
				const ImVec2 gridMin(leftMin, fieldTop + fieldHeight + Scaled(10.0f));
				ImGui::SetCursorScreenPos(gridMin);
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tileGap, Scaled(4.0f)));
				ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
				if (ImGui::BeginChild("##kits", ImVec2(rightMin - gap - leftMin, (std::max)(tileHeight, bodyBottom - gridMin.y)))) {
					ImDrawList* list = ImGui::GetWindowDrawList();
					const float room = ImGui::GetContentRegionAvail().x;
					const int   columns = (std::max)(1, int((room + tileGap) / (tileWidth + tileGap)));
					const float width = std::floor((room - tileGap * (columns - 1)) / columns);
					const float corner = radius * 0.8f;
					int shown = 0;
					for (int index = 0; index < int(kitNames.size()); ++index) {
						const char* name = kitIds[index] ? kitNames[index] : "Default"; // the first entry is no skin at all
						if (!ContainsNoCase(name, editorSearch))
							continue;
						const int tileKit = kitIds[index];
						const itemsets::Grade tileGrade = GradeOf(tileKit);
						if (rarityFilter && std::strcmp(tileGrade.name, RARITY_FILTERS[rarityFilter]) != 0)
							continue;
						if (shown++ % columns)
							ImGui::SameLine();

						const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + width, min.y + pictureHeight);
						ImGui::PushID(index);
						ImGui::InvisibleButton("##kit", ImVec2(width, tileHeight));
						const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
						if (ImGui::IsItemClicked()) {
							kit = index;
							if (tileKit)
								enabled = true; // picking a skin means wanting to see it
						}
						const bool visible = ImGui::IsItemVisible();
						ImGui::PopID();
						const bool chosen = index == kit;
						if (chosen && justOpened)
							ImGui::SetScrollHereY(0.3f);
						if (!visible)
							continue;

						const ImU32 stripColor = tileGrade.color ? tileGrade.color : RULE;
						list->AddRectFilled(min, max, chosen ? SELECTED_BG : Mix(CARD_BG, HOVER_BG, hover), corner, ImDrawFlags_RoundCornersTop);
						list->AddRect(min, ImVec2(max.x, max.y + Scaled(3.0f)), chosen ? accent : Mix(CARD_RING, SUNKEN_RING, hover), corner, 0,
						              chosen ? Scaled(1.5f) : 1.0f);
						list->AddRectFilled(ImVec2(min.x, max.y), ImVec2(max.x, max.y + Scaled(3.0f)), stripColor, corner, ImDrawFlags_RoundCornersBottom);
						if (chosen)
							list->AddCircleFilled(ImVec2(max.x - Scaled(10.0f), min.y + Scaled(10.0f)), Scaled(3.0f), accent);

						const Picture& picture = tileKit ? PaintedPicture(kitPainted[tileKit], KIT_JOBS + tileKit, item, tileKit, 0.0f, 0)
						                                 : PictureOf(item);
						if (picture.texture) {
							const float  scale = (std::min)((width - Scaled(18.0f)) / picture.width, (pictureHeight - Scaled(14.0f)) / picture.height);
							const ImVec2 size(picture.width * scale, picture.height * scale);
							const ImVec2 at(std::floor(min.x + (width - size.x) * 0.5f), std::floor(min.y + (pictureHeight - size.y) * 0.5f));
							list->AddImage(picture.texture, at, ImVec2(at.x + size.x, at.y + size.y));
						}
						list->PushClipRect(ImVec2(min.x, max.y), ImVec2(max.x, min.y + tileHeight), true);
						list->AddText(ImVec2(min.x + Scaled(2.0f), max.y + Scaled(7.0f)), chosen ? TEXT_TITLE : Mix(TEXT_LABEL, TEXT_TITLE, hover), name);
						list->PopClipRect();
					}
				}
				ImGui::EndChild();
				ImGui::PopStyleColor();
				ImGui::PopStyleVar();
			}

			// right: the finish and this weapon's chams, in a child of their own so they scroll when the page is short; each
			// card's frame is drawn under it once its height is known
			ImGui::SetCursorScreenPos(ImVec2(rightMin, bodyTop));
			ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
			if (ImGui::BeginChild("##settings", ImVec2(rightWidth, bodyBottom - bodyTop))) {
				ImDrawList* cards = ImGui::GetWindowDrawList();
				const float cardPad = Scaled(12.0f), controlGap = Scaled(layout.controlGap);
				const float left = ImGui::GetCursorScreenPos().x, inner = ImGui::GetContentRegionAvail().x - cardPad * 2.0f, x = left + cardPad;
				const float cardRight = left + inner + cardPad * 2.0f;
				float cardTop = ImGui::GetCursorScreenPos().y, cy = 0.0f;
				cards->ChannelsSplit(2);
				cards->ChannelsSetCurrent(1);
				const auto beginCard = [&](const char* title) {
					cards->AddText(fonts.groupHeader, fonts.groupHeader->FontSize, ImVec2(x, cardTop + cardPad), TEXT_CARD_TITLE, title);
					cy = cardTop + cardPad + fonts.groupHeader->FontSize + Scaled(8.0f);
				};
				const auto below = [&]() { cy = (std::max)(ImGui::GetItemRectMax().y + controlGap, ImGui::GetCursorScreenPos().y); };
				const auto endCard = [&]() {
					const float bottom = cy - controlGap + cardPad;
					cards->ChannelsSetCurrent(0);
					cards->AddRectFilled(ImVec2(left, cardTop), ImVec2(cardRight, bottom), CARD_BG, radius);
					cards->AddRect(ImVec2(left, cardTop), ImVec2(cardRight, bottom), CARD_RING, radius);
					cards->ChannelsSetCurrent(1);
					cardTop = bottom + gap;
				};
				ImGui::PushItemWidth(inner);

				// the game's own knife or gloves have no settings to keep: say how to get one instead of showing dead controls
				const bool skinnable = DataFor(SelectedItem()) != nullptr;
				if (!skinnable) {
					beginCard("FINISH");
					ImGui::SetCursorScreenPos(ImVec2(x, cy));
					ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + inner);
					ImGui::PushStyleColor(ImGuiCol_Text, TEXT_DIM);
					ImGui::TextUnformatted(weapon == GloveSlot() ? "Pick a glove model to skin it." : "Pick a knife model to skin it.");
					ImGui::PopStyleColor();
					ImGui::PopTextWrapPos();
					below();
					endCard();
				}
				if (skinnable) {
				beginCard("FINISH");
				ImGui::SetCursorScreenPos(ImVec2(x, cy));
				Checkbox("Custom skin", &enabled);
				below();
				if (enabled && !kitIds[std::clamp(kit, 0, int(kitIds.size()) - 1)]) {
					ImGui::SetCursorScreenPos(ImVec2(x, cy));
					ImGui::PushStyleColor(ImGuiCol_Text, TEXT_DIM);
					ImGui::TextUnformatted("No skin picked yet.");
					ImGui::PopStyleColor();
					below();
				}
				cy = WearBar(cards, ImVec2(x, cy), inner, &wear);
				ImGui::SetCursorScreenPos(ImVec2(x, cy));
				Slider("Pattern seed", &seed, 0, 1000);
				below();
				const bool canStatTrak = weapon != GloveSlot(); // gloves have no counter
				if (canStatTrak) {
				ImGui::SetCursorScreenPos(ImVec2(x, cy));
				Checkbox("StatTrak", &statTrakOn);
				below();
				}
				if (canStatTrak && statTrakOn) {
					ImGui::SetCursorScreenPos(ImVec2(x, cy));
					Slider("Kills", &statTrak, 0, 999999); // counts up with your kills with it, in your game only
					below();
					ImGui::SetCursorScreenPos(ImVec2(x, cy));
					if (Button("Reset kills", ImVec2(inner, 0.0f)))
						statTrak = 0;
					below();
				}
				endCard();

				// the choice, then a swatch at the row's end: "Model   Flat v  [swatch]"
				beginCard("CHAMS");
				const float swatchRoom = Scaled(42.0f + 10.0f);
				const auto chamsRow = [&](const char* label, int* choice, const char* const* options, int count, ColorValue* color) {
					const float rowTop = cy;
					ImGui::PushItemWidth(inner - swatchRoom);
					ImGui::SetCursorScreenPos(ImVec2(x, rowTop));
					Dropdown(label, choice, options, count);
					ImGui::PopItemWidth();
					below();
					const float after = cy;
					const ImVec2 swatchTopRight(x + inner, rowTop);
					ImGui::PushID(label);
					ColorSwatch(label, color, nullptr, 0, &swatchTopRight);
					ImGui::PopID();
					cy = after;
				};
				chamsRow("Model", &chamsMaterial, MODEL_OPTIONS, IM_ARRAYSIZE(MODEL_OPTIONS), &chamsColor);
				chamsRow("Overlay", &chamsOverlay, OVERLAY_OPTIONS, IM_ARRAYSIZE(OVERLAY_OPTIONS), &overlayColor);
				if (chamsOverlay >= 2) { // its own glow: how strong
					ImGui::SetCursorScreenPos(ImVec2(x, cy));
					Slider("Glow strength", &chamsStrength, 1.0f, 100.0f, 0);
					below();
				}
				ImGui::SetCursorScreenPos(ImVec2(x, cy));
				ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + inner); // in the child's own coordinates
				ImGui::PushFont(fonts.monospace);
				ImGui::PushStyleColor(ImGuiCol_Text, TEXT_DIM);
				ImGui::TextUnformatted("Global follows the weapon chams on the Players page. Shown in first person only.");
				ImGui::PopStyleColor();
				ImGui::PopFont();
				ImGui::PopTextWrapPos();
				below();
				endCard();
				}

				ImGui::PopItemWidth();
				cards->ChannelsMerge();
				ImGui::SetCursorScreenPos(ImVec2(left, cardTop - gap)); // the child scrolls to the last card's foot
				ImGui::Dummy(ImVec2(1.0f, 1.0f));
			}
			ImGui::EndChild();
			ImGui::PopStyleColor();

			ImGui::EndPopup();
			ImGui::PopStyleVar();
		}
	}

	void Sync()
	{
		if (gridFrame != ImGui::GetFrameCount()) { // the tab isn't shown: nothing is waiting on the pak
			previewLoading = false;
			tileModel.reset();
			pak = {};
		}
		if (!Ready())
			return;

		struct View {
			bool active, enabled, statTrakOn; int item, knife, glove, kit, seed, statTrak; float wear;
			bool operator==(const View&) const = default;
		};
		static bool first = true;
		static View last{};
		static bool pending = false;
		static double changedAt = 0.0;

		struct Look {
			int material, overlay; ColorValue model, glow; float strength;
			bool operator==(const Look& other) const
			{
				return material == other.material && overlay == other.overlay && strength == other.strength &&
				       !std::memcmp(model.primary, other.model.primary, sizeof model.primary) &&
				       !std::memcmp(glow.primary, other.glow.primary, sizeof glow.primary);
			}
		};
		static Look lastLook{};
		static bool lookPending = false;
		static double lookChangedAt = 0.0;
		const Look look{ chamsMaterial, chamsOverlay, chamsColor, overlayColor, chamsStrength };

		// a kill counted on a StatTrak weapon (ISkinChanger::OnKill raised its count): show it if it's the one open, and save
		if (g_Vars.m_global_skin_changer.m_kills_changed) {
			g_Vars.m_global_skin_changer.m_kills_changed = false;
			// also mid-edit: the edit's apply stores the editor's count, which must be the raised one
			if (const auto* data = DataFor(SelectedItem()))
				statTrak = last.statTrak = int(data->m_stat_trak);
			Save();
		}

		View now{ active, enabled, statTrakOn, SelectedItem(), knife, glove, kit, seed, statTrak, wear };
		if (first) {
			// Ready() already loaded and queued the update: start from here, not from a zeroed view
			first = false;
			last = now;
			lastLook = look;
			return;
		}

		if (now.item != last.item) {
			// another item shown: keep the old one's rows, show the new one's. Browsing alone changes
			// nothing; picking another knife model does, so that one still applies
			StoreItem(last.item);
			StoreChams(last.item);
			ViewItem();
			lastLook = { chamsMaterial, chamsOverlay, chamsColor, overlayColor, chamsStrength };
			if (now.knife != last.knife || now.glove != last.glove || now.active != last.active)
				pending = true, changedAt = ImGui::GetTime();
			now = { active, enabled, statTrakOn, SelectedItem(), knife, glove, kit, seed, statTrak, wear };
		}
		else if (!(now == last)) {
			pending = true;
			changedAt = ImGui::GetTime();
		}
		else if (!(look == lastLook)) {
			StoreChams(now.item);
			lookPending = true;
			lookChangedAt = ImGui::GetTime();
			lastLook = look;
		}
		last = now;
		if (lookPending && !pending && (ImGui::GetTime() - lookChangedAt > 0.4 || menu::flushing)) {
			Save();
			lookPending = false;
		}

		// applied once the rows have been still a moment: each apply rebuilds the weapon's skin textures, too much for
		// every slider step (it used to be a full update, so it waited 0.4 s)
		if (pending && (ImGui::GetTime() - changedAt > 0.15 || menu::flushing)) {
			StoreGlobal();
			StoreItem(now.item);
			StoreChams(now.item);
			Save();
			lookPending = false;
			// the gloves are made again only when they changed: another glove model, or the glove editor's own values
			static int appliedGlove = -1;
			g_Vars.m_global_skin_changer.m_update_skins = true;
			g_Vars.m_global_skin_changer.m_update_gloves = glove != appliedGlove || weapon == GloveSlot();
			appliedGlove = glove;
			pending = false;
		}
	}

	void DrawGrid()
	{
		gridFrame = ImGui::GetFrameCount();
		ImDrawList*  drawList = ImGui::GetWindowDrawList();
		const Fonts& fonts    = Panel::GetFonts();
		const ImVec2 origin   = ImGui::GetCursorScreenPos();

		// Sync fills the lists on the first frame after the game's item schema is read
		if (knives.empty()) {
			drawList->AddText(origin, TEXT_DIM, PLACEHOLDER[0]);
			ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize()));
			return;
		}

		// which guns stand in which column, by definition index, in buy-menu order
		constexpr int COLUMNS = 3;
		static const char* const TITLES[COLUMNS] = { "PISTOLS", "MID-TIER", "RIFLES" };
		static const std::vector<int> COLUMN_ITEMS[COLUMNS] = {
			{ 4, 32, 61, 2, 36, 30, 3, 63, 1, 64 },             // Glock, P2000, USP-S, Dualies, P250, Tec-9, Five-SeveN, CZ75, Deagle, R8
			{ 17, 34, 33, 24, 19, 26, 35, 25, 29, 27, 14, 28 }, // MAC-10, MP9, MP7, UMP, P90, Bizon, Nova, XM1014, Sawed-Off, MAG-7, M249, Negev
			{ 13, 10, 7, 16, 60, 39, 8, 40, 9, 11, 38 },        // Galil, FAMAS, AK, M4A4, M4A1-S, SG 553, AUG, SSG 08, AWP, G3SG1, SCAR-20
		};
		static std::vector<int> columns[COLUMNS]; // indices into guns
		static bool placed = false;
		if (!placed) {
			placed = true;
			std::vector<bool> listed(guns.size());
			for (int column = 0; column < COLUMNS; ++column)
				for (const int id : COLUMN_ITEMS[column])
					for (size_t gun = 0; gun < guns.size(); ++gun)
						if (guns[gun].id == id) {
							columns[column].push_back(int(gun));
							listed[gun] = true;
						}
			for (size_t gun = 0; gun < guns.size(); ++gun)
				if (!listed[gun])
					columns[COLUMNS - 1].push_back(int(gun)); // an item the lists above don't know still gets a tile
		}

		const float gap         = Scaled(layout.padding);
		const float columnWidth = std::floor((ImGui::GetContentRegionAvail().x - gap * (COLUMNS - 1)) / COLUMNS);
		const float titleHeight = Scaled(layout.groupHeaderHeight);

		// a click opens the editor a frame late: Sync, which runs after this draw, is what points it at the new item
		const bool justOpened = editorOpenNext;
		const bool editorOpen = justOpened || ImGui::IsPopupOpen("##skin");
		if (editorOpenNext) {
			ImGui::OpenPopup("##skin");
			editorOpenNext = false;
		}

		picturesPending = false;
		float bottom = origin.y;
		int clickedSlot = -1; // applied after the tiles: mid-loop, the tiles after it would read the editor's values as the new item's
		ImVec2 at;
		const auto title = [&](const char* text) {
			drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize,
			                  ImVec2(std::floor(at.x + Scaled(2.0f)), std::floor(at.y + titleHeight - fonts.groupHeader->FontSize - Scaled(7.0f))),
			                  TEXT_CARD_TITLE, text);
			at.y += titleHeight;
		};
		const auto tile = [&](int slot) {
			if (Tile(slot, at, columnWidth, editorOpen && slot == weapon)) {
				clickedSlot     = slot;
				editorSearch[0] = '\0';
				rarityFilter    = 0;
				editorOpenNext  = true;
			}
			at.y += Scaled(TILE_HEIGHT + TILE_GAP);
		};
		for (int column = 0; column < COLUMNS; ++column) {
			at = ImVec2(origin.x + (columnWidth + gap) * column, origin.y);
			title(TITLES[column]);
			for (const int gun : columns[column])
				tile(gun + 1);
			if (column == 0) {
				title("KNIFE");
				tile(0);
				title("GLOVES");
				tile(GloveSlot());
			}
			bottom = (std::max)(bottom, at.y);
		}
		if (clickedSlot >= 0)
			weapon = clickedSlot;

		// the pak's directory is several megabytes: let it go once every tile has its picture
		if (!picturesPending && !previewLoading) { // kept while the editor is up: each skin, seed or wear picked redraws a tile
			tileModel.reset();
			pak = {};
		}

		// the cursor ends under the last tile, on an item, so the page knows how far it scrolls
		ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom - Scaled(TILE_GAP)));
		ImGui::Dummy(ImVec2(0.0f, 0.0f));

		DrawEditor(justOpened, ImGui::GetCurrentWindow()->RootWindow->Rect()); // over the whole menu
	}
}
