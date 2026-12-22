#include "Miscellaneous.hpp"
#include "../../Vintage/vpk.hpp"
#include <unordered_set>
#include "../../SDK/displacement.hpp"

#include "../../Source.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../Game/Prediction.hpp"
#include "../Visuals/BombSites.hpp"

namespace Interfaces
{
	inline float rgb_to_srgb(float flLinearValue) {
		return flLinearValue;
		// float x = Math::Clamp( flLinearValue, 0.0f, 1.0f );
		// return ( x <= 0.0031308f ) ? ( x * 12.92f ) : ( 1.055f * powf( x, ( 1.0f / 2.4f ) ) ) - 0.055f;
	}

	class C_Miscellaneous : public Miscellaneous {
	public:
		static Miscellaneous* Get();
		virtual void Main();

		C_Miscellaneous() { };
		virtual ~C_Miscellaneous() {
		}

	private:
		const char* skynames[16] = {
			"Default",
			"cs_baggage_skybox_",
			"cs_tibet",
			"embassy",
			"italy",
			"jungle",
			"nukeblank",
			"office",
			"sky_csgo_cloudy01",
			"sky_csgo_night02",
			"sky_csgo_night02b",
			"sky_dust",
			"sky_venice",
			"vertigo",
			"vietnam",
			"sky_descent"
		};

		// wall modulation stuff
		FloatColor walls = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
		FloatColor props = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
		FloatColor skybox = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);

		// clantag
		int clantag_step = 0;

		virtual void ModulateWorld();
		virtual void ClantagChanger();
		virtual void ViewModelChanger();
		virtual void SkyboxChanger();
		virtual void RagdollPhysics();
	};

	C_Miscellaneous g_Misc;
	Miscellaneous* C_Miscellaneous::Get() {
		return &g_Misc;
	}

	void C_Miscellaneous::Main() {
		SkyboxChanger(); // first: a sky loaded now is tinted by ModulateWorld in the same frame
		ModulateWorld();
		ViewModelChanger(); // in menus too, so an unload there still puts the player's FOV back
		RagdollPhysics();

		if (!g_Vars.globals.HackIsReady)
			return;

		ClantagChanger();
	}

	void C_Miscellaneous::ModulateWorld() {
		// out of game: forget what was applied so the next map gets every colour written again, white included (a
		// white cache skipped it, and stock materials kept from the last map stayed tinted)
		// ... except an unload before we're ready (team select, or the main menu after a game): the last map's tint is
		// still on the stock materials, and this is the only place that takes it off
		const bool unloadInGame = g_Vars.globals.hackUnload;
		if (!g_Vars.globals.HackIsReady && !unloadInGame) {
			walls = props = skybox = FloatColor(-1.0f, -1.0f, -1.0f, -1.0f);
			return;
		}

		if (!C_CSPlayer::GetLocalPlayer() && !unloadInGame)
			return;

		static auto w = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
		static auto p = FloatColor(0.9f, 0.9f, 0.9f, 1.0f);
		static auto s = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);;

		if (g_Vars.esp.night_mode) {
			// Night itself darkens: at 100% brightness the world sat at full light and night mode only tinted it by
			// the colour (a light blue cast and no night). The colours stay a tint on top; white keeps the map's own
			constexpr float NIGHT_LEVEL = 0.45f;
			float power = NIGHT_LEVEL * g_Vars.esp.world_adjustement_value / 100.f;
			float power_props = NIGHT_LEVEL * g_Vars.esp.prop_adjustement_value / 100.f;

			// tint by the picked colours, dimmed by the brightness sliders
			const FloatColor& worldTint = g_Vars.esp.world_color;
			const FloatColor& propTint = g_Vars.esp.prop_color;
			w = FloatColor(worldTint.r * power, worldTint.g * power, worldTint.b * power, 1.f);
			p = FloatColor(propTint.r * power_props, propTint.g * power_props, propTint.b * power_props,
				std::clamp<float>((g_Vars.esp.transparent_props + 0.1f) / 100.f, 0.f, 1.f));
		}
		else {
			w = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
			p = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
			//s = FloatColor( 1.0f, 1.0f, 1.0f, 1.0f );
		}

		if (g_Vars.esp.skybox) {
			s = g_Vars.esp.skybox_modulation;
		}
		else {
			s = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
		}

		// unloading: put every material back, or the tint stays until the game restarts
		if (g_Vars.globals.hackUnload)
			w = p = s = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);

		if (walls != w || props != p || skybox != s) {
			walls = w;
			props = p;
			skybox = s;

			// A material a map carries in its own file is named maps/<folder>/...: the game keeps the last map's
			// after a change, with the file they load from gone. Anything that makes one load (IsErrorMaterial,
			// the modulate calls) prints "CMaterial::PrecacheVars: error loading vmt file", thousands of lines a
			// map. So of those, only this map's are touched. The folder is the name the map was compiled under, not
			// its file name (de_dust2_old2's walls are maps/de_dust2/...): it is read from the map file. Unreadable,
			// every material is touched, as before
			//
			// A map can also carry materials under any other name (a Christmas map's xmas26s/..., models/props/...),
			// and those are left behind the same way. So a material is touched only when its file can still be
			// found: in this map's own pak, in the game's pak01, or loose in the game's materials folder
			static std::string folderLevel;
			static std::vector<std::string> folders;
			static std::unordered_set<std::string> mapFiles, stockFiles; // "materials/....vmt"
			static bool mapFilesRead = false, stockFilesTried = false;
			const std::string gameFolder = Interfaces::m_pEngine->GetGameDirectory();
			const char* level = Interfaces::m_pEngine->GetLevelName(); // "maps/de_dust2_old2.bsp"
			if (level && folderLevel != level) {
				folderLevel = level;
				folders = bombsites::MaterialFolders(bombsites::ReadLumps(gameFolder + "\\" + level));
				std::vector<std::string> carried;
				mapFilesRead = bombsites::PakFiles(gameFolder + "\\" + level, carried);
				mapFiles.clear();
				mapFiles.insert(carried.begin(), carried.end());
			}
			if (!stockFilesTried) {
				stockFilesTried = true;
				vpk::Directory pak;
				std::vector<unsigned char> unused;
				if (pak.Open(gameFolder + "\\pak01_dir.vpk")) {
					pak.Read("materials/dev/null.vmt", unused); // the first read indexes the pak
					for (const auto& record : pak.records)
						if (record.first.size() > 14 && record.first.compare(0, 10, "materials/") == 0
							&& record.first.compare(record.first.size() - 4, 4, ".vmt") == 0)
							stockFiles.insert(record.first);
				}
			}
			// no map loaded (an unload from the main menu): only stock materials, whose files are still there. The
			// last map's own ones are left in memory with their files gone, and touching them printed "error loading
			// vmt file" thousands of times
			const bool noMap = !level || !*level;
			const auto ownMaterial = [&](const char* name) {
				if (noMap) {
					if (_strnicmp(name, "maps/", 5) == 0)
						return false;
					// (pak01 unreadable: only loose files below; touching every material brought the "error loading vmt
					// file" spam back for the last map's own ones)
					std::string file = std::string("materials/") + name + ".vmt";
					for (char& c : file)
						c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
					return stockFiles.count(file) > 0
						|| GetFileAttributesA((gameFolder + "\\" + file).c_str()) != INVALID_FILE_ATTRIBUTES;
				}
				if (!folders.empty() && _strnicmp(name, "maps/", 5) == 0) {
					const char* end = strchr(name + 5, '/');
					for (const auto& folder : folders)
						if (end && size_t(end - name - 5) == folder.size() && !_strnicmp(name + 5, folder.c_str(), folder.size()))
							return true;
					return false;
				}
				// either list unreadable: nothing to judge by, touch it as before
				if (!mapFilesRead || stockFiles.empty())
					return true;
				std::string file = std::string("materials/") + name + ".vmt";
				for (char& c : file)
					c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
				if (mapFiles.count(file) || stockFiles.count(file))
					return true;
				return GetFileAttributesA((gameFolder + "\\" + file).c_str()) != INVALID_FILE_ATTRIBUTES;
			};

			auto invalid_material = Interfaces::m_pMatSystem->InvalidMaterial();
			for (auto i = Interfaces::m_pMatSystem->FirstMaterial();
				i != invalid_material;
				i = Interfaces::m_pMatSystem->NextMaterial(i)) {
				auto material = Interfaces::m_pMatSystem->GetMaterial(i);

				const char* name = material ? material->GetName() : nullptr;
				if (!name || !ownMaterial(name))
					continue;
				if (material->IsErrorMaterial())
					continue;

				FloatColor color = walls;
				auto group = material->GetTextureGroupName();

				if (*group == 'W') { // world textures
					if (group[4] != 'd')
						continue;
					color = walls;
				}
				else if (*group == 'S') { // staticprops & skybox
					auto thirdCharacter = group[3];
					if (thirdCharacter == 'B') {
						color = skybox;
					}
					else if (thirdCharacter == 't' && group[6] == 'P') {
						color = props;
					}
					else {
						continue;
					}
				}
				else {
					continue;
				}

				color.r = rgb_to_srgb(color.r);
				color.g = rgb_to_srgb(color.g);
				color.b = rgb_to_srgb(color.b);

				material->AlphaModulate(color.a);
				material->ColorModulate(color.r, color.g, color.b);
			}
		}
	}

	void C_Miscellaneous::ClantagChanger() {
		static bool run_once = false;
		static auto fnClantagChanged = (int(__fastcall*)(const char*, const char*)) Engine::Displacement.Function.m_uClanTagChange;
		static auto g_GameRules = *(uintptr_t**)(Engine::Displacement.Data.m_GameRules);
		// every tag change goes to the server as a KeyValues message, and anti-crash plugins kick a flood of them
		// (logs: "[Anti-Crash] KeyValues flood detected"): send only a tag that differs from the last one sent.
		// A new server or map knows no tag of ours: this only runs in game, so a second without a call means we left
		static int lastSent = -1;
		static float lastCall = 0.f;
		const float realtime = Interfaces::m_pGlobalVars->realtime;
		if (realtime - lastCall > 1.f)
			lastSent = -1;
		lastCall = realtime;

		if (!g_Vars.misc.clantag_changer || g_Vars.globals.hackUnload) { // unloading: the tag goes too
			if (run_once) {
				fnClantagChanged(XorStr(""), XorStr(""));
				run_once = false;
				lastSent = -1;
			}

			return;
		}

		if (!Interfaces::m_pPrediction->GetUnpredictedGlobals()) {
			if (run_once) {
				fnClantagChanged(XorStr(""), XorStr(""));
				run_once = false;
				lastSent = -1;
			}

			return;
		}

		run_once = true;

		// a star (U+2605, as UTF-8 bytes) and "vintage" typed out and back, one frame a second. Not the dove: the 2018
		// scoreboard draws characters past U+FFFF (emoji) as two boxes
#define MARK "\xE2\x98\x85 "
		static const char* const FRAMES[] = {
			"\xE2\x98\x85", MARK, MARK "v", MARK "vi", MARK "vin", MARK "vint", MARK "vinta", MARK "vintag", MARK "vintage",
			MARK "vintage ", MARK "vintage", MARK "vintag", MARK "vinta", MARK "vint", MARK "vin", MARK "vi", MARK "v", MARK,
		};
#undef MARK
		constexpr float FRAME_SECONDS = 1.0f; // 0.4 s sent 2.5 messages a second
		constexpr int   FRAME_COUNT = int(sizeof(FRAMES) / sizeof(FRAMES[0]));

		// freeze period: the whole name, held (it was re-sent every frame of the freeze)
		const bool freeze = Engine::GameRulesBool(0x20);
		const int frame = freeze ? 8 : int(Interfaces::m_pPrediction->GetUnpredictedGlobals()->curtime / FRAME_SECONDS) % FRAME_COUNT;
		if (frame != lastSent) {
			fnClantagChanged(FRAMES[frame], FRAMES[frame]);
			lastSent = frame;
		}
	}

	void C_Miscellaneous::ViewModelChanger() {
		static float original = -1.f; // the player's own viewmodel_fov, put back on unload
		if (original < 0.f)
			original = g_Vars.viewmodel_fov->GetFloat();
		const float want = g_Vars.globals.hackUnload ? original : float(g_Vars.misc.viewmodel_fov);
		if (g_Vars.viewmodel_fov->GetFloat() != want)
			g_Vars.viewmodel_fov->SetValue(want);
	}

	void C_Miscellaneous::RagdollPhysics() {
		// both client cvars; cl_ragdoll_gravity is FCVAR_CHEAT, which only blocks the console, not SetValue
		static ConVar* enable = Interfaces::m_pCvar->FindVar(XorStr("cl_ragdoll_physics_enable"));
		static ConVar* gravity = Interfaces::m_pCvar->FindVar(XorStr("cl_ragdoll_gravity"));
		if (!enable || !gravity)
			return;
		const int mode = g_Vars.globals.hackUnload ? 0 : g_Vars.esp.ragdoll_physics; // unloading: the game's defaults
		const int wantEnable = mode == 1 ? 0 : 1;
		const float wantGravity = mode == 2 ? 0.f : mode == 3 ? -10000.f : float(std::atof(gravity->GetString())); // GetString is the default ("600")
		if (enable->GetInt() != wantEnable)
			enable->SetValue(wantEnable);
		if (gravity->GetFloat() != wantGravity)
			gravity->SetValueFloat(wantGravity);
	}

	void C_Miscellaneous::SkyboxChanger() {
		static int iOldSky = 0;

		if (!g_Vars.globals.HackIsReady) {
			iOldSky = 0;
			return;
		}

		static auto fnLoadNamedSkys = (void(__fastcall*)(const char*))Engine::Displacement.Function.m_uLoadNamedSkys;
		static ConVar* default_skyname = Interfaces::m_pCvar->FindVar(XorStr("sv_skyname"));
		if (default_skyname) {
			const int sky = g_Vars.globals.hackUnload ? 0 : g_Vars.esp.sky_changer; // unloading: the map's own sky
			if (iOldSky != sky) {
				// the cvar's current value is what the map set (loading a sky never writes it); GetString is the default
				const char* sky_name = sky != 0 ? skynames[sky] : default_skyname->pParent->strString;
				fnLoadNamedSkys(sky_name);
				iOldSky = sky;
				skybox = FloatColor(-1.0f, -1.0f, -1.0f, -1.0f); // its materials are new: tint them
			}
		}
	}

	Miscellaneous* Miscellaneous::Get() {
		static C_Miscellaneous instance;
		return &instance;
	}
}
