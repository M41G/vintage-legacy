// The Skins tab: which skin each weapon wears, picked from a grid of the game's own weapon pictures.
//
// One item is "viewed" at a time: its saved values are copied out to the editor's variables, edited there, and
// copied back by Sync once they have been still for a moment. vintage_skins.txt keeps every item.

#include "skins.hpp"
#include "bindings.hpp"
#include "host.hpp"
#include "vpk.hpp"
#include "weapon_model.hpp"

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
	Control* knifeRow = nullptr;

	namespace
	{
		struct Item { int id; const char* name; std::string picture; }; // picture: the item's own name, which its image file carries

		const char* const FILE_NAME = "vintage_skins.txt";

		// the game's item schema is read at load (initialize_kits): these lists are filled on the first frame after it
		// no gloves: CSkinChanger::GloveChanger returns before doing anything, so glove rows would be inert
		std::vector<Item> guns, knives;
		std::vector<const char*> knifeNames, kitNames;
		std::vector<int> kitIds;
		std::string unlistedKit; // a saved kit this item's list doesn't offer, kept so viewing doesn't drop it

		// what the editor shows; weapon 0 is the chosen knife, then every gun
		bool enabled = false;
		int weapon = 0, kit = 0, seed = 0, statTrak = 0;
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
			if (weapon_skins.empty() || !g_Vars.m_skin_changer.Size() || !knifeRow)
				return false;

			knives.push_back({ 0, "Default", "weapon_knife" });
			for (const auto& item : weapon_skins)
				if (!item.glove)
					(item.knife ? knives : guns).push_back({ item.id, item.display_name.c_str(), std::string(item.name) });

			for (const auto& item : knives) knifeNames.push_back(item.name);
			Point(knifeRow, knifeNames);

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
		const Picture& PictureOf(const Item& item, int kitId, float itemWear, int itemSeed)
		{
			constexpr int WIDTH = 480, HEIGHT = 270; // a rifle comes out about 265 across: a tile's width
			constexpr int WEAR_STEPS = 20;           // a wear slider dragged redraws it this many times at most

			const Picture& plain = PictureOf(item);
			if (kitId == 0)
				return plain;
			Painted&       entry = painted[item.id];
			const Picture& shown = entry.picture.texture ? entry.picture : plain;
			const int      wearStep = int(std::clamp(itemWear, 0.0f, 1.0f) * WEAR_STEPS + 0.5f);
			if (entry.picture.tried && entry.kit == kitId && entry.seed == itemSeed && entry.wearStep == wearStep)
				return shown;

			picturesPending = true; // keeps the pak and the model until this one is drawn
			const int frame = ImGui::GetFrameCount();
			// a tile scrolled out of sight stops asking, and so gives up its turn
			const bool othersTurn = tileJob != 0 && tileJob != item.id && frame - tileJobFrame <= 1;
			if (tileJobFrame == frame || othersTurn)
				return shown;
			tileJob = item.id;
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

		/* ---- the grid ---- */

		constexpr float TILE_HEIGHT = 96.0f, TILE_GAP = 6.0f, PICTURE_HEIGHT = 44.0f; // 8 pad, picture, 5, two text lines (15 + 2 + 14), 8 pad

		const Item& ItemAt(int slot)
		{
			return slot == 0 ? knives[std::clamp(knife, 0, int(knives.size()) - 1)] : guns[slot - 1];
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

		ImVec2 editorAnchorMin, editorAnchorMax; // the clicked tile
		char   editorSearch[48] = "";
		bool   editorOpenNext = false;
		float  editorHeight = 0.0f;              // measured as it is drawn; a guess on the frame it opens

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
			if (hovered && !held) {
				const char* hint = "drag to turn, wheel to zoom";
				const Fonts& fonts = Panel::GetFonts();
				const ImVec2 size = fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, hint);
				drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
				                  ImVec2(boxMax.x - size.x - Scaled(6.0f), boxMax.y - size.y - Scaled(4.0f)), TEXT_DIM, hint);
			}
			return true;
		}

		void DrawEditor(bool justOpened)
		{
			constexpr int   VISIBLE_KITS   = 8;
			constexpr float PREVIEW_HEIGHT = 150.0f;
			constexpr float FIRST_GUESS    = 520.0f;

			previewLoading = false; // set again below while the editor is drawn
			const Fonts& fonts = Panel::GetFonts();
			const float  pad = Scaled(layout.groupPadding), width = Scaled(280.0f), inner = width - pad * 2.0f;
			const float  gap = Scaled(layout.controlGap), fieldHeight = Scaled(28.0f);
			const float  kitHeight = Scaled(24.0f), listHeight = kitHeight * VISIBLE_KITS;
			const float  height = editorHeight > 0.0f ? editorHeight : Scaled(FIRST_GUESS);

			// beside the tile, on whichever side has the room, and kept inside the menu (it ran off its foot)
			const ImGuiWindow* root = ImGui::GetCurrentWindow()->RootWindow;
			const ImVec2 areaMin = root->Pos, areaMax(root->Pos.x + root->Size.x, root->Pos.y + root->Size.y);
			const float  edge = Scaled(10.0f);
			ImVec2 position(editorAnchorMax.x + Scaled(8.0f), editorAnchorMin.y);
			if (position.x + width > areaMax.x - edge)
				position.x = editorAnchorMin.x - Scaled(8.0f) - width;
			position.x = std::clamp(position.x, areaMin.x + edge, (std::max)(areaMin.x + edge, areaMax.x - edge - width));
			position.y = std::clamp(position.y, areaMin.y + edge, (std::max)(areaMin.y + edge, areaMax.y - edge - height));
			ImGui::SetNextWindowPos(position);
			ImGui::SetNextWindowSize(ImVec2(width, height));

			// popped once after the popup, so no early return between here and there
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
			if (ImGui::BeginPopup("##skin", ImGuiWindowFlags_NoBackground)) {
				ImDrawList*  drawList = ImGui::GetWindowDrawList();
				const ImVec2 topLeft = ImGui::GetWindowPos();
				const ImVec2 bottomRight(topLeft.x + width, topLeft.y + height);
				// the page behind it dimmed, so the editor stands out from the grid, then the small popups' frame
				drawList->PushClipRectFullScreen();
				drawList->AddRectFilled(areaMin, areaMax, IM_COL32(4, 4, 6, 110), Scaled(panelRadius));
				drawList->PopClipRect();
				PopupFrame(drawList, topLeft, bottomRight);

				const float x = topLeft.x + pad;
				float       y = topLeft.y + pad;
				// a control advances the cursor by its own height: the next row starts a full gap under it
				const auto below = [&]() { y = (std::max)(ImGui::GetItemRectMax().y + gap, ImGui::GetCursorScreenPos().y); };

				// the weapon in the skin picked, large, over its name and the skin's
				{
					const Item&    item = ItemAt(weapon);
					const Picture& picture = PictureOf(weapon, item);
					const ImVec2   boxMin(x, y), boxMax(x + inner, y + Scaled(PREVIEW_HEIGHT));
					drawList->AddRectFilled(boxMin, boxMax, SUNKEN_BG, Scaled(cardRadius) * 0.6f);
					// the weapon in 3D; its flat picture when the model can't be read (a weapon the pak doesn't carry)
					if (!DrawPreview3D(drawList, boxMin, boxMax, item) && picture.texture) {
						const float  scale = (std::min)((inner - Scaled(16.0f)) / picture.width, (Scaled(PREVIEW_HEIGHT) - Scaled(12.0f)) / picture.height);
						const ImVec2 size(picture.width * scale, picture.height * scale);
						const ImVec2 min(std::floor((boxMin.x + boxMax.x - size.x) * 0.5f), std::floor((boxMin.y + boxMax.y - size.y) * 0.5f));
						drawList->AddImage(picture.texture, min, ImVec2(min.x + size.x, min.y + size.y));
					}
					y = boxMax.y + gap;
					bool        custom = false;
					const char* skin = SkinOf(weapon, item, custom);
					drawList->AddText(fonts.tabLabel, fonts.tabLabel->FontSize, ImVec2(x, y), TEXT_TITLE, item.name);
					const float nameWidth = fonts.tabLabel->CalcTextSizeA(fonts.tabLabel->FontSize, FLT_MAX, 0.0f, item.name).x;
					drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
					                  ImVec2(x + nameWidth + Scaled(8.0f), y + (fonts.tabLabel->FontSize - fonts.monospace->FontSize) * 0.5f),
					                  custom ? accent : TEXT_DIM, skin ? skin : "Default");
					y += fonts.tabLabel->FontSize + gap;
				}

				ImGui::PushItemWidth(inner);
				ImGui::SetCursorScreenPos(ImVec2(x, y));
				Checkbox("Custom skin", &enabled);
				below();

				const ImVec2 fieldMin(x, y), fieldMax(x + inner, y + fieldHeight);
				FramedRect(drawList, fieldMin, fieldMax, SUNKEN_BG, INPUT_RING);
				ImGui::SetCursorScreenPos(ImVec2(fieldMin.x + Scaled(8.0f), std::floor(fieldMin.y + (fieldHeight - ImGui::GetFontSize()) * 0.5f)));
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
				ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
				ImGui::PushStyleColor(ImGuiCol_Text, TEXT_STRONG);
				ImGui::SetNextItemWidth(inner - Scaled(16.0f));
				ImGui::InputTextWithHint("##search", "Search skins", editorSearch, sizeof(editorSearch));
				ImGui::PopStyleColor(2);
				ImGui::PopStyleVar();
				y = fieldMax.y + gap;

				// the skins this item can wear; an ImGui child, so the wheel and the scrollbar are its own
				const ImVec2 listMin(x, y), listMax(x + inner, y + listHeight);
				FramedRect(drawList, listMin, listMax, SUNKEN_BG, INPUT_RING);
				ImGui::SetCursorScreenPos(ImVec2(listMin.x + 1.0f, listMin.y + 1.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
				ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
				if (ImGui::BeginChild("##kits", ImVec2(inner - 2.0f, listHeight - 2.0f))) {
					ImDrawList* listDraw = ImGui::GetWindowDrawList();
					for (int index = 0; index < int(kitNames.size()); ++index) {
						const char* name = kitIds[index] ? kitNames[index] : "Default"; // the first entry is no skin at all
						if (!ContainsNoCase(name, editorSearch))
							continue;

						const ImVec2 rowMin = ImGui::GetCursorScreenPos();
						const ImVec2 rowMax(rowMin.x + ImGui::GetContentRegionAvail().x, rowMin.y + kitHeight);
						ImGui::PushID(index);
						ImGui::InvisibleButton("##kit", ImVec2(rowMax.x - rowMin.x, kitHeight));
						const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
						if (ImGui::IsItemClicked()) {
							kit = index;
							if (kitIds[index])
								enabled = true; // picking a skin means wanting to see it
						}
						ImGui::PopID();

						const bool chosen = index == kit;
						if (chosen) {
							listDraw->AddRectFilled(rowMin, rowMax, SELECTED_BG);
							listDraw->AddRectFilled(rowMin, ImVec2(rowMin.x + Scaled(2.0f), rowMax.y), accent);
							if (justOpened)
								ImGui::SetScrollHereY(0.5f);
						}
						else if (hover > 0.0f)
							listDraw->AddRectFilled(rowMin, rowMax, Mix(HOVER_BG & 0x00FFFFFFu, HOVER_BG, hover));
						listDraw->AddText(ImVec2(rowMin.x + Scaled(9.0f), std::floor(rowMin.y + (kitHeight - ImGui::GetFontSize()) * 0.5f)),
						                  chosen ? TEXT_TITLE : Mix(TEXT_LABEL, TEXT_TITLE, hover), name);
					}
				}
				ImGui::EndChild();
				ImGui::PopStyleColor();
				ImGui::PopStyleVar();
				y = listMax.y + gap;

				ImGui::SetCursorScreenPos(ImVec2(x, y));
				Slider("Wear", &wear, 0.0f, 1.0f, 2);
				below();
				ImGui::SetCursorScreenPos(ImVec2(x, y));
				Slider("Pattern seed", &seed, 0, 1000);
				below();
				ImGui::SetCursorScreenPos(ImVec2(x, y));
				Slider("StatTrak (0 = off)", &statTrak, 0, 9999);
				below();
				ImGui::PopItemWidth();

				editorHeight = y - gap + pad - topLeft.y;
				ImGui::EndPopup();
			}
			ImGui::PopStyleVar();
		}
	}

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

	void DrawGrid()
	{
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
		static const char* const TITLES[COLUMNS] = { "PISTOLS", "SMGS AND HEAVY", "RIFLES" };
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
				editorAnchorMin = at;
				editorAnchorMax = ImVec2(at.x + columnWidth, at.y + Scaled(TILE_HEIGHT));
				editorSearch[0] = '\0';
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

		DrawEditor(justOpened);
	}
}
