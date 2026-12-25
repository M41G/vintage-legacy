#pragma once
#include "../Utils/FnvHash.hpp"
#include <any>
#include <variant>
#include <map>
#include <d3d9.h>
#include <mutex>

// guards g_Vars.globals.m_hitsounds between the menu's refresh and a hit playing one
inline std::mutex& HitsoundsLock() { static std::mutex lock; return lock; }
#include "../Libraries/json.h"
#include "Valve/vector.hpp"
#include "Valve/qangle.hpp"
#include "Classes/CStudioRender.hpp" 

#if 1
#define USE_XOR
#endif

#include "../Utils/XorStr.hpp"

// Vintage's client-only entities take the top of the 2048 entity slots, in this order of priority: servers fill slots
// from the bottom, so the highest ones are the last a server reaches (and a server entity always wins its slot)
constexpr int SLOT_GLOVE = 2047;          // our first-person glove (our own look first)
constexpr int SLOT_GLOVE_THIRD = 2046;    // our third-person glove
constexpr int SLOT_WEATHER = 2045;        // rain or snow
constexpr int SLOT_VINTAGE_BELOW = 2044;  // anything else of Vintage's: the highest free slot from here down


class CUserCmd;

namespace KeyBindType
{
	enum {
		ALWAYS_ON = 0,
		HOLD,
		TOGGLE,
		OFFHOLD,
	};
};

struct KeyBind_t {
	KeyBind_t() { }

	int key = 0, cond = 1;
	bool enabled = false;

	void to_json(nlohmann::json& j) {
		j = nlohmann::json{
			{ (XorStr("key")), key },
			{ (XorStr("cond")), cond },
		};
	}

	void from_json(nlohmann::json& j) {
		j.at(XorStr("key")).get_to(key);
		j.at(XorStr("cond")).get_to(cond);
	}
};

extern std::vector<KeyBind_t*> g_keybinds;

class Color;
class FloatColor {
public:
	FloatColor() = default;
	FloatColor(float _r, float _g, float _b, float _a = 1.0f) :
		r(_r), g(_g), b(_b), a(_a) {
	}

	FloatColor(int _r, int _g, int _b, int _a = 255) { SetColor(_r, _g, _b, _a); }

	FloatColor Lerp(const FloatColor& c, float t) const;

	void SetColor(float _r, float _g, float _b, float _a = 1.0f) {
		r = _r;
		g = _g;
		b = _b;
		a = _a;
	}

	void SetColor(Color clr);

	void SetColor(int _r, int _g, int _b, int _a = 255) {
		r = static_cast<float>(_r) / 255.0f;
		g = static_cast<float>(_g) / 255.0f;
		b = static_cast<float>(_b) / 255.0f;
		a = static_cast<float>(_a) / 255.0f;
	}

	FloatColor Alpha(float alpha) {
		return FloatColor(r, g, b, alpha);
	}

	uint32_t Hex() const {
		union {
			uint32_t i;
			struct {
				uint8_t bytes[4];
			};
		} conv;

		conv.bytes[0] = static_cast<int>(r * 255.0f);
		conv.bytes[1] = static_cast<int>(g * 255.0f);
		conv.bytes[2] = static_cast<int>(b * 255.0f);
		conv.bytes[3] = static_cast<int>(a * 255.0f);

		return conv.i;
	};

	void FloatColor::to_json(nlohmann::json& j) {
		j = nlohmann::json{
			{ ("r"), r },
			{ ("g"), g },
			{ ("b"), b },
			{ ("a"), a }
		};
	}

	void FloatColor::from_json(nlohmann::json& j) {
		j.at(("r")).get_to(r);
		j.at(("g")).get_to(g);
		j.at(("b")).get_to(b);
		j.at(("a")).get_to(a);
	}

	bool operator==(const FloatColor& clr) const {
		return clr.r == r && clr.g == g && clr.b == b && clr.a == a;
	};

	bool operator!=(const FloatColor& clr) const {
		return clr.r != r || clr.g != g || clr.b != b || clr.a != a;
	};

	FloatColor operator*(float v) const {
		return FloatColor(r * v, g * v, b * v, a);
	}

	operator uint32_t() const { return Hex(); };

	operator float* () { return &r; };

	float r, g, b, a;

	static FloatColor Black;
	static FloatColor White;
	static FloatColor Gray;

	Color ToRegularColor();
};

#pragma region Config System
// best cfg system aka pizdoc na macrosax by soufiw

class CBaseGroup {
public: // ghetto fix, for skin changer options setup
	std::map< std::string, std::unique_ptr< std::any > > m_options;
	std::string m_name;
	nlohmann::json m_json;
	nlohmann::json m_json_default_cfg;
	std::vector< CBaseGroup* > m_children;

	using AllowedTypes = std::variant< int, bool, float, std::string, FloatColor >;
	template < typename T >
	using IsTypeAllowed = std::enable_if_t< std::is_constructible_v< AllowedTypes, T >, T* >;

public:
	CBaseGroup() = default;
	CBaseGroup(std::string name, CBaseGroup* parent = nullptr) {
		m_name = std::string(name);
		if (parent)
			parent->AddChild(this);
	}

	CBaseGroup(size_t idx, CBaseGroup* parent = nullptr) {
		m_name = std::string("( ") + std::to_string(idx) + std::string(" )");
		if (parent)
			parent->AddChild(this);
	};

protected:
	template < typename T, class... Types >
	auto AddOption(const char* name, Types&& ... args) -> T* {
		auto pair = m_options.try_emplace(std::string(name), std::make_unique< std::any >(std::make_any< T >(std::forward< Types >(args)...)));

		if (typeid(T).hash_code() == typeid(KeyBind_t).hash_code())
			g_keybinds.push_back(reinterpret_cast<KeyBind_t*>(pair.first->second.get()));

		return reinterpret_cast<T*>(pair.first->second.get());
	};

	auto AddChild(CBaseGroup* group) -> void { m_children.push_back(group); };
public:
	auto GetName() const -> std::string { return m_name; }

	auto GetJson() -> nlohmann::json& { return m_json; }

	auto SetName(const std::string_view& name) -> void { m_name = name; }

	virtual auto Save() -> void {
		m_json.clear();
		for (auto& [name, opt] : m_options) {
			// TODO: option class with virtual save function (is it good idea?)
			auto any = *opt.get();
			auto hash = any.type().hash_code();

			// find out, could iterate AllowedTypes
			if (typeid(int).hash_code() == hash)
				m_json[name] = std::any_cast<int>(any);
			else if (typeid(bool).hash_code() == hash)
				m_json[name] = std::any_cast<bool>(any);
			else if (typeid(float).hash_code() == hash)
				m_json[name] = std::any_cast<float>(any);
			else if (typeid(std::string).hash_code() == hash)
				m_json[name] = std::any_cast<std::string>(any);
			else if (typeid(FloatColor).hash_code() == hash)
				std::any_cast<FloatColor>(any).to_json(m_json[name]);
			else if (typeid(KeyBind_t).hash_code() == hash)
				std::any_cast<KeyBind_t>(any).to_json(m_json[name]);
		}

		for (auto& child : m_children) {
			child->Save();

			auto json = child->GetJson();
			m_json[child->GetName()] = json;
		}
	}

	virtual auto Load(nlohmann::json& js) -> void {
		m_json.clear();
		m_json = js;
		for (auto& [name, opt] : m_options) {
			// TODO: option class with virtual load function (is it good idea?)
			std::any& any = *opt.get();
			auto hash = any.type().hash_code();

			if (m_json.count(name) <= 0)
				continue;

			try {
				// find out, can iterate AllowedType? 
				if (typeid(int).hash_code() == hash)
					std::any_cast<int&>(any) = m_json[name];
				else if (typeid(bool).hash_code() == hash)
					std::any_cast<bool&>(any) = m_json[name];
				else if (typeid(float).hash_code() == hash)
					std::any_cast<float&>(any) = m_json[name];
				else if (typeid(std::string).hash_code() == hash)
					std::any_cast<std::string&>(any) = m_json[name];
				else if (typeid(FloatColor).hash_code() == hash)
					std::any_cast<FloatColor&>(any).from_json(m_json[name]);
				else if (typeid(KeyBind_t).hash_code() == hash)
					std::any_cast<KeyBind_t&>(any).from_json(m_json[name]);
			}
			catch (std::exception&) {
				continue;
			}
		}

		for (auto& child : m_children) {
			child->Load(m_json[child->GetName()]);
		}
	}
};

// TODO: std::map group
template < class ArrayImpl, class = std::enable_if_t< std::is_base_of< CBaseGroup, ArrayImpl >::value > >
class CArrayGroup : public CBaseGroup {
public:
	CArrayGroup() { }

	CArrayGroup(const std::string& name, size_t count = 0) :
		CBaseGroup(name) {
		m_children.reserve(count);
		for (auto i = 0u; i < count; ++i) {
			m_children.emplace_back(new ArrayImpl(i));
		}
	}

	auto AddEntry() -> size_t {
		size_t idx = m_children.size();
		m_children.emplace_back(new ArrayImpl(idx));
		return idx;
	}

	auto operator[](ptrdiff_t idx) -> ArrayImpl* {
		return (ArrayImpl*)m_children[idx];
	}

	auto Size() const -> size_t {
		return m_children.size();
	};

	// update only children
	virtual auto Save() -> void {
		m_json.clear();
		for (auto& child : m_children) {
			child->Save();

			auto json = child->GetJson();
			m_json[child->GetName()] = json;
		}
	}

	virtual auto Load(nlohmann::json& js) -> void {
		m_json.clear();
		m_json = js;
		for (auto& child : m_children) {
			child->Load(m_json[child->GetName()]);
		}
	}
};

#define group_begin( group_name )                                  \
                                                                   \
  class group_name : public CBaseGroup {                           \
                                                                   \
  public:                                                          \
    group_name( CBaseGroup* parent = nullptr ) :                   \
        CBaseGroup( #group_name, parent ){};                       \
    group_name( const char* name, CBaseGroup* parent = nullptr ) : \
        CBaseGroup( name, parent ){};                              \
                                                                   \
    group_name( size_t idx, CBaseGroup* parent = nullptr ) :       \
        CBaseGroup( idx, parent ) {}

#define group_end() }

#define group_end_child( group_name, var_name ) \
  }                                             \
  ;                                             \
                                                \
  group_name var_name = group_name( XorStr(#group_name), this )

#define add_child_group( group_name, var_name ) group_name var_name = group_name( XorStr(#group_name), this )
#define add_child_group_ex( group_name, var_name ) group_name var_name = group_name( XorStr(#var_name), this )
#define add_child_group_name( group_name, var_name, name ) group_name var_name = group_name( XorStr(name), this )

#define config_option( type, name, ... ) type& name = *this->AddOption< type >( XorStr(#name), __VA_ARGS__ );
#define config_option_separate( type, name, parent, ... ) type& name = *parent.AddOption< type >( XorStr(#name), __VA_ARGS__ );

#define config_keybind( name ) config_option( KeyBind_t, name )
#pragma endregion

class ConVar;

struct SpreadRandom_t {
	float flRand1;
	float flRandPi1;
	float flRand2;
	float flRandPi2;
};

class CVariables : public CBaseGroup {
public:
	typedef struct _GLOBAL {
		bool menuOpen = false;
		bool d3dinitialize = false;
		bool hackUnload = false;
		int FakeWalkWillChoke = 0;
		bool FixCycle;
		bool UnknownCycleFix;
		bool bCreatedRain;

		// cached random values used by spread, faster than RandomFloat call every hitchance tick ( also thread safe )
		bool RandomInit = false;
		SpreadRandom_t SpreadRandom[256];

		bool WasShooting = false;
		bool WasShootingInChokeCycle = false;
		bool bFinalPacket = false;

		std::vector<std::string> m_vecPaintKits;

		int BobmActivityIndex = -1;

		float flRealYaw;
		QAngle angViewangles;

		bool CorrectShootPosition = false;
		bool WasShootingInPeek = false;
		Vector AimPoint;
		Vector ShootPosition;

		bool NSFixing = false;
		bool bBombActive;
		bool bBombTicked = false;

		float MouseOverrideYaw = 0.0f;
		bool MouseOverrideEnabled = false;
		bool OverridingMinDmg = false;
		int OverrideMinDmgAmount = 0;
		bool OverridingHitscan = false;
		bool bInRagebot = false;
		QAngle PreviousViewangles;
		QAngle RegularAngles;
		float m_flLastCmdPitch = 0.f; // pitch of this packet's first command (what the server's head pose follows)
		float m_flLastLagCompMargin = 0.f; // seconds the last checked record sat inside the server's 200 ms backtrack limit

		// the ragebot's current target, for the ESP's hit chance and lethal flags
		int m_iRageTarget = -1;
		float m_flRageShotTime[65] = { }; // realtime of our last ragebot shot at each player, for the hit log
		float m_flRageTargetHitchance = 0.f;
		float m_flRageTargetDamage = 0.f;
		float m_flRageTargetTime = 0.f;
		float YawDelta = 0.0f;
		bool ResetWeapon = false;
		float LastVelocityModifier = 0.0f;
		float Realtime = 0.f;
		bool m_bInverted = false;
		bool Fakewalking = false;
		// dropping a weapon with anti-aim on, the bomb or any gun (SendNetMsg, CreateMove): 1 = the "drop" held back while
		// our real angles go out, 2 = "drop" sent again, 3 = it went out (one more real-angle tick)
		int BombDropState = 0;
		int BombDropTicks = 0;
		int BombDropStartTick = 0; // tickcount when it began: a state left behind (death, map change) times out
		int BombDropWeapon = 0;    // entity index of the weapon being dropped: the resend only drops that one
		// whether this server lets the knife be dropped (its mp_drop_knife_enable is server-only): learned from one knife
		// drop let through the plain way. KnifeDropProbe is that knife's entity index, until it's judged
		int KnifeDropProbe = 0;
		int KnifeDropProbeTick = 0;
		bool KnifeDroppable = false;
		float RageStopUntil = 0.f; // realtime: the aimbot is braking for a shot (NoteStop); fake-walk when seen stands aside
		bool PeekChoking = false; // fake lag's on-peek trigger is choking this cycle (FakeLag::AlternativeCondition)
		bool bCanWeaponFire = false;
		bool bReleaseGrenade = false;
		bool m_bAimbotShot = false;
		bool m_bOldShot = false;
		int TickbaseAmount = 0;
		int m_iNetworkedTick = 0;
		int LastChokedCommands = 0;
		int iWeaponIndex = 0;
		Vector m_vecNetworkedOrigin;
		float m_flPreviousDuckAmount = 0.0f;
		int m_iGroundTicks = 0; // predicted ticks on the ground in a row, up to the previous command
		// the last landing, for the shot report: ticks in the air before it and how fast we fell when we touched down (the
		// land animation's depth depends on both)
		int m_iAirTicks = 0, m_iLandAirTicks = 0;
		float m_flFallSpeed = 0.f, m_flLandFallSpeed = 0.f;
		float m_flViewFov = 90.f; // the view's FOV after our override (4:3 horizontal, zoom included), for screen-space spread
		bool HackIsReady = false;
		bool RenderIsReady = false;
		bool VoiceEnable = false;
		Vector LagOrigin;
		matrix3x4_t LagPosition[128];
		bool m_bUpdatingAnimations;
		bool m_bDelayingShot[65];

		int m_iResolverType[65];
		int m_iResolverType2[65];
		int m_iResolverSide[65];
		int m_iRecordPriority[65];

		int manual_aa = -1; // left, back, right
		int nOverrideEnemy = -1;

		// real bones animation 
		Vector   m_RealBonesPositions[256];
		Quaternion m_RealBonesRotations[256];

		// fake animations
		float FakeWeaponPoses[24];
		float m_flFakePoseParams[24] = { };
		bool m_bFakeInit = false;
		QAngle m_FakeAngles = QAngle(0.0f, 0.0f, 0.0f);

		float MenuAlpha = 1.0f;
		IDirect3DDevice9* m_pD3D9Device;

		int m_nPenetrationDmg = 0;
		bool m_bAimAtEnemyThruWallOrVisibleLoool = false; //sry im tired

		uint32_t m_iShotTick = { };

		struct cheat_header_t {
			char username[32];
			uint64_t sub_expiration;
			uint32_t access_token;
		};

		Vector m_vecVelocity;
		Vector m_vecUnpredictedVel;
		float m_speed;
		bool bBrokeLC = false;
		float delta;
		float	 m_lerp;

		cheat_header_t user_info;
		std::string c_login, c_password, server_adress;

		float m_flCurtime;

		int m_iServerType = 0;
		int m_iGameMode = 0;

		bool m_bNewMap = false;

		HINSTANCE hModule;

		std::vector<int> m_PredictionAnimationEventQueue; // queue of animation events to run before animating the local player
		bool m_bAllowAnimationEvents = true;
		std::string szLastHookCalled = XorStr("null");

		bool m_bLocalPlayerHarmedThisTick = false;
		bool m_bRenderingDormant[65];

		std::vector<int> cmds;
		float m_flNextCmdTime = 0.f;
		int m_iLastCommandAck = 0;

		CUserCmd* m_pCmd = nullptr;

		float m_flLastShotTime = 0.f;
		float m_flLastShotTimeInRage = 0.f;

		bool m_bInCreateMove = false;
		bool m_bInPostScreenEffects = false;

		Vector m_vecFixedEyePosition = Vector();
		// a second model of the same eye, logged beside it (not used to aim yet): the pull worked out from the pose of
		// the packet's first command, the one the server animates. Height above our origin
		float m_flPacketPoseEyeHeight = 0.f;
		float m_flLegsEyeHeight = 0.f;    // the eye as our own run of the server's legs has it (ServerPose), the same height
		float m_flHeadHeightNow = 0.f;    // head bone + 1.7 above our origin, this tick's pose
		float m_flHeadHeightPacket = 0.f; // the same at the first command of the packet the server holds
		bool m_bJumpHeld = false; // jump held with auto bunny hop, before auto jump strips it on the landing command
		int m_iLandingEyeCommand = 0; // the command the landing eye rule last set the eye on (its error is +-2.5 units)

		int m_iFiredShots = 0;
		bool m_bFirstDoubleTapShot = false;
		bool m_bSwitchJitter = false;
		std::vector<std::string> m_hitsounds; // written by the menu's refresh (render thread), read on a hit: HitsoundsLock()

		bool m_bRevolverReady = false;
		bool m_bDraggingKeyBind = false;
		bool m_bDraggingSpecList = false;

		QAngle m_StoredAngle = QAngle(0.f, 0.f, 0.f);
		QAngle m_ShotAngle = QAngle(0.f, 0.f, 0.f);
		bool m_bForceFiringAnimation = false;
		bool m_InHBP = false;

		float m_flJumpFall;
		float m_flAnimFrame;
		float m_flAnimTime;
		float m_flBody;
		float m_flServerLby = 0.f; // our LBY as the server last sent it (m_flBody is our prediction)
		bool m_bFakeLagChoking = false; // fake lag chose to choke this cycle; kept through the cycle's choked ticks
		QAngle m_angLastReal{};          // the angles the anti-aim last gave a real (choked or fake-lag-off) tick
		char esp_flag_names[11][16] = {}; // each ESP flag's nickname (EspFlags.hpp), set in the Players preview; saved by the menu
		float m_flBodyPred;
		float m_flNextLbyUpdate = 0.f; // the anti-aim's per-tick copy of the server's LBY timer (tickbase time)
		bool  m_bUpdate;
		float m_bGround;
		int m_fFlags;

		float m_flBodyPredNoob;
		float m_flAnimTimeNoob;

		std::vector<std::pair<FloatColor, std::string>> m_vecTextInfo[65];

	} GLOBAL, * PGLOBAL;

	group_begin(MENU);
	config_option(int, m_count, 0);
	config_option(int, m_selected, 0);

	config_option(FloatColor, ascent, FloatColor(0.647058824f, 0.57254902f, 0.952941176f, 1.0f));
	config_keybind(key);
	group_end();

#pragma region Skin Changer
	group_begin(skin_changer_data);
	config_option(bool, m_enabled, false);
	config_option(bool, m_filter_paint_kits, true);
	config_option(bool, m_custom, false);
	config_option(int, m_paint_kit, 0);
	config_option(int, m_paint_kit_no_filter, 0);
	config_option(float, m_seed, 0);
	config_option(float, m_stat_trak, 0);     // the kill count shown (counted up by our kills with the weapon)
	config_option(bool, m_stat_trak_on, false); // StatTrak on: a count of 0 shows 000000, not no counter
	config_option(float, m_wear, std::numeric_limits<float>::min());
	config_option(std::string, m_custom_name, "");

	// run-time data only
	//friend class Interfaces::feature::SkinChanger;
	//friend class OptionStorage;
	int m_paint_kit_index = 0;
	uint16_t m_definition_index = 0;
	bool m_executed = false;
	bool m_stat_trak_written = false; // we gave its weapon a counter: turning StatTrak off then takes one full update

	// this weapon's own viewmodel chams, saved in vintage_skins.txt; 0 in either follows the Players page's weapon chams
	int m_chams_material = 0;      // 1 + a chams material (1 is Off)
	FloatColor m_chams_color = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
	int m_chams_overlay = 0;       // 1 Off, 2 Glow, 3 Wireframe glow
	FloatColor m_overlay_color = FloatColor(1.0f, 1.0f, 1.0f, 1.0f);
	float m_overlay_strength = 50.0f; // 1..100, as the Players page's glow strength

	group_end();

	group_begin(skin_changer_global_data);
	config_option(bool, m_active, false);

	config_option(bool, m_knife_changer, false);
	config_option(int, m_knife_idx, 0);
	int m_knife_vector_idx = 0;

	config_option(bool, m_glove_changer, false);
	config_option(int, m_gloves_idx, 0);
	int m_gloves_vector_idx = 0;

	bool m_update_gloves = false;
	bool m_update_skins = false;
	bool m_kills_changed = false; // a kill counted on a StatTrak weapon: the skin menu shows and saves the new count

	group_end();
#pragma endregion

	group_begin(LEGIT_GENERAL);
	config_option(bool, active, false);
	config_option(bool, throughsmoke, false);
	config_option(bool, whileblind, false);
	config_option(bool, ignorejump, false);
	config_option(bool, snipers_only_scope, false);

	config_option(bool, autopistol, false);
	config_option(float, autopistol_delay, 0.0f);

	group_end();

	group_begin(LEGIT);
	config_option(bool, active, false);
	config_option(bool, silent, false);
	config_option(bool, kill_delay, false); // delay between kills
	config_option(bool, fsd_enabled, false); // first shot delay
	config_option(bool, rcs, false);
	config_option(bool, rcs_standalone, false);

	config_option(float, fov, 0.0f);
	config_option(float, smooth, 0.0f);
	config_option(float, rcs_x, 0.0f);
	config_option(float, rcs_y, 0.0f);
	config_option(float, first_shot_delay, 0.0f);
	config_option(float, kill_shot_delay, 0.0f);
	config_option(float, reaction_time, 0.0f);
	config_option(float, randomize, 0.0f);

	config_option(int, rcs_shots, 0);
	config_option(int, hitbox, 0); // Head/Neck/Chest/Stomach/Pelvis
	config_option(int, hitbox_selection, 0); // priority/dynamic/nearest
	config_option(int, smooth_type, 0);

	config_option(bool, auto_delay, false);

	config_option(bool, head_hitbox, false);
	config_option(bool, neck_hitbox, false);
	config_option(bool, chest_hitbox, false);
	config_option(bool, stomach_hitbox, false);
	config_option(bool, pelvis_hitbox, false);
	config_option(bool, arms_hitbox, false);
	config_option(bool, legs_hitbox, false);

	config_option(bool, trg_enabled, false);
	config_option(bool, trg_autowall, false);
	config_option(float, trg_burst, 0.0f); // 0.0-2.0
	config_option(float, trg_delay, 0.0f); // 0.0-1.0
	config_option(float, trg_hitchance, 25.0f); // 0.0-100.0

	config_keybind(trg_key);

	config_option(bool, trg_head_hitbox, false);
	config_option(bool, trg_chest_hitbox, false);
	config_option(bool, trg_stomach_hitbox, false);
	config_option(bool, trg_arms_hitbox, false);
	config_option(bool, trg_legs_hitbox, false);

	config_option(bool, pos_adjustment, false);
	config_option(float, pos_adjustment_range, 200.f);

	config_keybind(key);
	config_option(float, delay, 0);

	int item_idx = 0;

	group_end();

#pragma region Rage general group
	group_begin(RAGE_GENERAL);
	config_option(bool, enabled, false);
	config_keybind(key);
	//config_option( bool, rage_multithread, false );
	config_option(bool, team_check, false);
	//config_option( bool, experimental_resolver, false );

	config_option(bool, silent_aim, false);
	config_option(bool, auto_fire, false);
	config_option(bool, exploit, false);
	config_option(bool, double_tap_teleport, false);
	config_option(bool, double_tap_recharge_threat, false);
	config_option(bool, double_tap_adaptive, false);
	config_option(bool, double_tap_duck, false);
	config_option(int, double_tap_reserve, 2);
	config_option(int, double_tap_type, 0);

	config_keybind(double_tap_bind);
	//	config_keybind( hide_shots_bind );
	//	config_option( bool, break_lagcomp, false );

	config_keybind(prefer_body);
	config_keybind(prefer_head);
	config_keybind(prefer_safe);
	config_keybind(override_reoslver);
	config_keybind(override_reoslver_lock);
	config_option(bool, override_resolver_flicks, false);
	// shoot a record up to 100 ms back when it takes at least the damage of the newest (Ragebot::GetBestLagRecord)
	config_option(bool, prefer_backtrack, false);
	config_option(bool, retro_fire, false); // move a shot into the oldest choked command that could already take it

	// choke the aimbot's shot so the server networks the next command's anti-aim angle, not the aim (Ragebot, CreateMove)
	config_option(bool, hide_shots, false);
	// one switch for every weapon: it was per weapon, but whether it helps depends on the game, not the gun
	config_option(bool, remove_spread, false);
	// automatic hit chance, and an air stop that times the brake to the jump's best shot (SpreadPlan.hpp)
	config_option(bool, no_spread_fix, false);

	config_keybind(key_dmg_override);
	config_keybind(key_dt);
	config_keybind(override_key);
	config_keybind(force_safe_point);

	config_option(bool, force_safe_head, false);

	// debug stuff here.
#if defined(DEV) || defined(BETA_MODE) || defined(DEBUG_MODE)
	config_option(bool, visualize_safepoints, false);
	config_option(bool, visualize_basic_safepoints, false);
	config_option(bool, visualize_aimpoints, false);
	config_option(bool, visualize_resolved_angles, false);
	config_option(bool, visualize_extrap_stomach, false);
	config_option(bool, breaking_lc, false);
#endif

	group_end();

	group_begin(RAGE);
	config_option(bool, active, false);

	config_option(int, min_damage, 0);
	config_option(int, min_damage_visible, 0);
	config_option(float, hitchance, 0.0f);
	config_option(float, hitchance_noscope, 0.0f); // unscoped, on a gun with a scope; 0: the hit chance above
	config_option(float, doubletap_hitchance, 55.f);
	config_option(int, doubletap_dmg, 50);
	config_option(int, max_misses, 5);
	config_option(float, hitchance_accuracy, 0.0f);

	config_option(bool, health_override, false);
	config_option(float, health_override_amount, 0.0f);

	config_option(bool, silent_aim, false);
	config_option(bool, auto_fire, false);
	config_option(bool, aim_lock, false);
	//config_option( bool, remove_recoil, false );
	config_option(bool, compensate_spread, false);
	config_option(bool, friendly_fire, false);
	config_option(bool, exploit_enable, false);
	config_option(bool, autowall, false);
	config_option(bool, autoscope, false);
	// when auto scope may scope (defaults: on the ground, as it always did)
	config_option(bool, autoscope_stand, true);
	config_option(bool, autoscope_move, true);
	config_option(bool, autoscope_crouch, true);
	config_option(bool, autoscope_air, false);
	config_option(bool, autoscope_hc, false);
	config_option(int, target_selection, 0);
	config_option(int, autostop_modes, 1); // bit per AUTOSTOP_* in Movement.hpp; default: between shots
	config_option(bool, autostop_check, false);

	config_option(bool, always_stop, false);
	config_option(bool, early_stop, false);

	config_option(bool, ignorelimbs_ifwalking, false);
	config_option(bool, body_aim_if_lethal, true); // a head shot waits a moment for a body that kills (BodyWait.hpp)
	config_option(bool, between_shots, false);

	config_option(bool, min_damage_override, false); // old menu only: the Damage override key alone switches it now
	config_option(int, min_damage_override_amount, 0);
	// "body aim when": body before head on these targets, even when only a head shot would kill (per weapon now)
	config_option(bool, body_aim_air, false);
	config_option(bool, body_aim_unsure, false);
	config_option(bool, body_aim_missed, false);

	config_option(int, hitbox_selection, 0); // Damage, Accuracy

	config_option(bool, static_point_scale, false);
	config_option(bool, hitboxes_head, false);
	config_option(bool, hitboxes_neck, false);
	config_option(bool, hitboxes_chest, false);
	config_option(bool, hitboxes_stomach, false);
	config_option(bool, hitboxes_pelvis, false);
	config_option(bool, hitboxes_arms, false);
	config_option(bool, hitboxes_legs, false);
	config_option(bool, hitboxes_feets, false);

	config_option(float, point_scale, 40.f);
	config_option(float, body_point_scale, 60.f);

	config_option(bool, prefer_safety_basic, false);
	config_option(bool, prefer_safety_complex, false);

	config_option(bool, prefer_body, false);
	config_option(bool, prefer_body_disable_shot, false);
	config_option(bool, prefer_body_disable_resolved, false);
	config_option(bool, prefer_body_disable_safepoint_head, false);
	config_option(bool, prefer_body_disable_low_damage, false);

	config_option(bool, mp_hitboxes_head, false);
	config_option(bool, mp_hitboxes_chest, false);
	config_option(bool, mp_hitboxes_stomach, false);
	config_option(bool, mp_hitboxes_legs, false);
	config_option(bool, mp_hitboxes_feets, false);

	config_option(bool, on_shot_aa, false);
	config_option(bool, delay_shot_on_unducking, false);
	config_option(bool, delay_shot_on_peek, false);
	config_option(bool, accry_boost_on_shot, false);
	config_option(int, accry_boost_on_shot_modes, 0);

	config_option(bool, shotdelay, 0);
	config_option(bool, doubletap_pen_dmg, false);
	config_option(float, shotdelay_amount, 0.0f);

	//config_option( bool, improve_accuracy_on_shot, false );

	group_end();
#pragma endregion

#pragma region Antiaim group
	group_begin(ANTIAIM_STATE);
	config_option(bool, override_stand, false); // this condition uses its own settings, not standing's
	config_option(int, yaw_addition, 0);
	config_option(int, jitter_amount, 0); // non-zero turns jitter on (the card's Jitter slider)
	config_option(int, break_delta, 0);
	config_option(int, pitch, 0);
	config_option(int, yaw, 0);
	config_option(int, base_yaw, 0);
	config_option(int, jitter_mode, 0);
	config_option(int, fake_yaw, 0);
	config_option(float, distort_speed, 5.0f);
	config_option(float, distort_range, 45.0f);
	config_option(int, distort_mode, 0); // Off, Sway, Hop, Dodge (AntiAimMath.hpp: DistortYaw)
	config_option(float, body_lean, 0.f);
	config_option(float, inverted_body_lean, 0.f);

	config_option(bool, jitter, false);
	config_option(bool, jitter_in_air, false);
	config_option(bool, jitter_moving, false);
	config_option(bool, jitter_standing, false);
	config_option(bool, jitter_walking, false);
	config_option(int, jitter_type, 0);
	config_option(float, jitter_range, 15.0f);

	config_option(bool, inverter, false);
	config_option(bool, inverter_in_air, false);
	config_option(bool, inverter_moving, false);
	config_option(bool, inverter_standing, false);
	config_option(bool, inverter_walking, false);

	config_option(bool, spin, false);
	config_option(bool, spin_switch, false);
	config_option(float, spin_range, 30.0f);
	config_option(float, spin_speed, 4.0f);

	config_option(bool, autodirection, false);
	config_option(bool, autodirection_ignore_duck, false);

	config_option(int, desync_autodir, 0); // Off/Hide Real/Hide Fake

	group_end();

	group_begin(ANTIAIM);

	config_option(bool, enabled, false);
	config_option(bool, manual, false);
	config_option(FloatColor, manual_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, bomb_activity, false);

	config_keybind(desync_flip_bind);
	config_keybind(manual_left_bind);
	config_keybind(manual_right_bind);
	config_keybind(manual_back_bind);
	config_keybind(mouse_override);
	config_keybind(autodirection_override);

	config_option(bool, distort_manual_aa, false);
	config_option(bool, distort_twist, false);
	config_option(bool, distort_spin, false);
	config_option(bool, distort_randomize, false);
	config_option(bool, distort_lby_update, false);

	config_option(bool, freestand, false);
	config_option(bool, at_targets, false);       // base yaw from the nearest enemy, not our crosshair
	config_option(bool, last_move_decoy, false);  // turn the real away while we slow to a stop
	config_option(bool, random_break_delta, true); // a new LBY breaker delta each flick, off the brute-forced ones
	config_option(bool, misdirection, true); // standing and in air, the real drawn anew every packet: left, right or middle (AntiAimMath.hpp: DrawHeadSpot)
	config_option(bool, never_sideways, true);     // the real never 45-135 off the nearest enemy
	config_option(bool, freestand_invert, false);
	config_option(bool, freestand_lock, false);
	config_option(bool, freestand_disable_fakewalk, false);
	config_option(bool, freestand_disable_run, false);
	config_option(bool, freestand_disable_air, false);

	config_option(bool, distort, false);
	config_option(bool, distort_disable_fakewalk, false);
	config_option(bool, distort_disable_run, false);
	config_option(bool, distort_disable_air, false);

	config_option(int, break_lby, 0);
	config_option(int, yaw_addition, 8);
	config_option(int, random_jitter, 15);

	config_option(bool, hide_real_on_shot, false);
	config_keybind(desync_jitter_key);

	group_end();
#pragma endregion

#pragma region Fakelag group
	group_begin(FAKELAG);

	config_option(bool, enabled, false);
	config_option(int, choke, 2);
	config_option(int, choke_type, 0);
	config_option(float, variance, 0.f);
	config_option(int, iLagLimit, 14);
	config_option(bool, when_standing, false);
	config_option(bool, when_moving, false);
	config_option(bool, when_air, false);
	//config_option( bool, when_exploits, false );

	// alternative conditions
	config_option(bool, trigger_duck, false);
	config_option(bool, trigger_land, false);
	config_option(bool, trigger_weapon_activity, false);
	config_option(bool, trigger_shooting, false);
	config_option(bool, trigger_reloading, false);
	config_option(bool, trigger_on_peek, false);
	config_option(bool, lby_update, false);
	config_option(bool, break_lag_compensation, false);
	config_option(int, alternative_choke, 2);
	group_end();
#pragma endregion

#pragma region ESP group
	// what one chams group (enemy, local, ghost, weapon, arms, attachments) draws beside its colour, material and inner glow
	group_begin(CHAMS_LAYERS);
	config_option(bool, wireframe, false);
	// Shiny only. Enemy and local keep their older chams_*_shine and chams_*_pearlescence instead of these three
	config_option(float, shine, 100.f);
	config_option(float, reflections, 30.f);
	config_option(FloatColor, reflections_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, rim_light, 0.f);

	config_option(int, animated, 0); // 1 + ANIMATED_TEXTURES in CChams.cpp
	config_option(FloatColor, animated_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, animated_scale, 1.f); // repeats
	config_option(float, animated_angle, 0.f);
	config_option(float, animated_direction, 0.f);
	config_option(float, animated_speed, 0.5f); // repeats a second
	config_option(bool, animated_wireframe, false);

	config_option(float, glow_fill, 0.f);
	group_end();

	// TODO: separate visuals from esp
	group_begin(ESP);
	config_option(bool, esp_enable, false);
	config_option(bool, box, false);
	config_option(int, box_type, 0);
	config_option(FloatColor, box_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, health, false);
	config_option(bool, health_override, false);
	config_option(FloatColor, health_color, FloatColor(0.0f, 1.0f, 0.0f, 1.0f));
	config_option(int, health_pos, 0);
	config_option(bool, armor_bar, false);
	config_option(int, armor_pos, 0);
	config_option(FloatColor, dormant_color, FloatColor(0.58823529411f, 0.58823529411f, 0.58823529411f, 1.0f));

	config_option(bool, info, false);
	config_option(bool, draw_armor, false);
	config_option(bool, draw_bombc4, false);
	config_option(bool, draw_resolver, false);
	config_option(bool, draw_scoped, false);
	config_option(bool, draw_money, false);
	config_option(bool, draw_lethal, false);
	config_option(bool, draw_hitchance, false);
	config_option(bool, draw_distance, false);
	config_option(bool, draw_flashed, false);
	config_option(bool, draw_reloading, false);
	config_option(bool, draw_grenade_pin, false);
	config_option(bool, draw_defusing, false);
	config_option(bool, team_check, false);
	config_option(bool, draw_ammo_bar, false);
	config_option(bool, draw_lby_bar, false);
	config_option(bool, name, false);
	config_option(bool, name_bold, false);
	config_option(int, esp_scale, 100); // percent size of the ESP text
	// the ESP editor (the Players preview): each element's offset from its usual place, in pixels at 1080p, and its size
	// in percent (text and icons scale, bars get thicker). Set by dragging, scrolling and right-clicking the preview
	config_option(int, layout_name_x, 0);
	config_option(int, layout_name_y, 0);
	config_option(int, layout_name_size, 100);
	config_option(int, layout_health_x, 0);
	config_option(int, layout_health_y, 0);
	config_option(int, layout_health_size, 100);
	config_option(int, layout_ammo_x, 0);
	config_option(int, layout_ammo_y, 0);
	config_option(int, layout_ammo_size, 100);
	config_option(int, layout_lby_x, 0);
	config_option(int, layout_lby_y, 0);
	config_option(int, layout_lby_size, 100);
	config_option(int, layout_weapon_x, 0);
	config_option(int, layout_weapon_y, 0);
	config_option(int, layout_weapon_size, 100);
	config_option(int, layout_icon_x, 0);
	config_option(int, layout_icon_y, 0);
	config_option(int, layout_icon_size, 100);
	config_option(int, layout_flags_x, 0);
	config_option(int, layout_flags_y, 0);
	config_option(int, layout_flags_size, 100);
	config_option(FloatColor, name_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, weapon_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, ammo_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	// each ESP flag's colour, in Flags order (Features/Visuals/EspFlags.hpp); their nicknames are globals.esp_flag_names
	config_option(FloatColor, flag_color_zoom, FloatColor(0.000f, 0.412f, 1.000f, 1.0f)); // #0069FF
	config_option(FloatColor, flag_color_flashed, FloatColor(1.000f, 0.847f, 0.000f, 1.0f));
	config_option(FloatColor, flag_color_money, FloatColor(0.522f, 0.776f, 0.086f, 1.0f));
	config_option(FloatColor, flag_color_kevlar, FloatColor(1.000f, 1.000f, 1.000f, 1.0f));
	config_option(FloatColor, flag_color_bomb, FloatColor(0.612f, 0.780f, 0.271f, 1.0f)); // #9CC745
	config_option(FloatColor, flag_color_defusing, FloatColor(0.922f, 0.322f, 0.322f, 1.0f));
	config_option(FloatColor, flag_color_distance, FloatColor(0.353f, 0.353f, 0.353f, 1.0f)); // dark grey #5A5A5A
	config_option(FloatColor, flag_color_pin, FloatColor(1.000f, 0.000f, 0.000f, 1.0f));
	config_option(FloatColor, flag_color_resolver, FloatColor(0.000f, 1.000f, 1.000f, 1.0f));
	config_option(FloatColor, flag_color_lethal, FloatColor(1.000f, 0.000f, 0.000f, 1.0f)); // red
	config_option(FloatColor, flag_color_hitchance, FloatColor(1.000f, 1.000f, 1.000f, 1.0f));
	config_option(FloatColor, lby_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, weapon, false);
	config_option(bool, weapon_ammo, false);
	config_option(bool, weapon_icon, false);
	config_option(FloatColor, weapon_icon_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, weapon_other, false);

	config_option(bool, skeleton, false);
	config_option(FloatColor, skeleton_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, aim_points, false);
	config_option(FloatColor, aim_points_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(int, info_pos, 0);

	config_option(bool, chams_enabled, false);

	config_option(bool, chams_local, false);
	config_option(bool, chams_ghost, false);
	config_option(int, chams_ghost_mode, 0); // 0 fake (sent yaw), 1 LBY
	config_option(bool, chams_hands, false);
	config_option(bool, chams_weapon, false);
	config_option(bool, chams_attachments, false);
	config_option(bool, chams_enemy, false);
	config_option(bool, chams_teammate, false);
	//	config_option( bool, chams_death_enemy, false );
		//config_option( bool, chams_death_teammate, false );
		//config_option( bool, chams_lag, false );
	config_option(bool, chams_history, false);

	config_option(int, chams_local_mat, 0);
	// our own model's pose on our own screen (Features/Visuals/ShownPose.cpp)
	config_option(int, look_leg_slide, 0); // LooksMath::LegSlide
	config_option(bool, look_static_slow_walk, false);
	config_option(bool, look_static_air, false);
	config_option(bool, look_lean_air, false);
	config_option(bool, look_flat_landing, false);
	// our own player drawn as another model on our own screen (Features/Visuals/ShownModel.cpp): places in ShownModelMath::MODELS
	config_option(bool, agent_changer, false);
	config_option(int, agent_t, 0);
	config_option(int, agent_ct, 0);
	config_option(int, chams_desync_mat, 0);
	config_option(int, hands_chams_mat, 0);
	config_option(int, weapon_chams_mat, 0);
	config_option(int, attachments_chams_mat, 0);
	config_option(int, enemy_chams_mat, 0);
	config_option(int, team_chams_mat, 0);
	config_option(int, enemy_chams_death_mat, 0);
	config_option(int, team_chams_death_mat, 0);
	config_option(int, chams_lag_mat, 0);
	config_option(int, chams_history_mat, 0);
	config_option(int, chams_hitmatrix_mat, 0);

	config_option(bool, enemy_chams_xqz, false);
	config_option(bool, enemy_chams_vis, false);
	config_option(bool, team_chams_xqz, false);
	config_option(bool, team_chams_vis, false);
	/*config_option( bool, enemy_death_chams_xqz, false );
	config_option( bool, enemy_death_chams_vis, false );
	config_option( bool, team_death_chams_xqz, false );
	config_option( bool, team_death_chams_vis, false );*/
	config_option(bool, enemy_death_chams_history_xqz, false);
	config_option(bool, enemy_death_chams_history_vis, false);

	config_option(bool, chams_local_outline, false);
	config_option(bool, chams_local_outline_wireframe, false);

	config_option(bool, chams_ghost_outline, false);
	config_option(bool, chams_ghost_outline_wireframe, false);

	config_option(bool, chams_enemy_outline, false);
	config_option(bool, chams_enemy_outline_wireframe, false);

	config_option(bool, chams_hands_outline, false);
	config_option(bool, chams_hands_outline_wireframe, false)
		config_option(bool, chams_weapon_outline, false);
	config_option(bool, chams_weapon_outline_wireframe, false)
		config_option(bool, chams_attachments_outline, false)
		config_option(bool, chams_attachments_outline_wireframe, false)
		config_option(bool, chams_teammate_outline, false);
	/*config_option( bool, chams_enemy_death_outline, false );
	config_option( bool, chams_teammate_death_outline, false );*/
	config_option(bool, chams_history_outline, false);
	config_option(bool, chams_lag_outline, false);

	config_option(float, chams_local_outline_value, 0.f);
	config_option(float, chams_ghost_outline_value, 0.f);
	config_option(float, chams_hands_outline_value, 0.f);
	config_option(float, chams_weapon_outline_value, 0.f);
	config_option(float, chams_attachments_outline_value, 0.f);
	config_option(float, chams_enemy_outline_value, 0.f);
	config_option(float, chams_teammate_outline_value, 0.f);
	/*config_option( float, chams_enemy_death_outline_value, 0.f );
	config_option( float, chams_teammate_death_outline_value, 0.f );*/
	config_option(float, chams_history_outline_value, 0.f);
	config_option(float, chams_lag_outline_value, 0.f);

	config_option(FloatColor, chams_local_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_ghost_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_hands_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_weapon_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_enemy_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_teammate_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	/*	config_option( FloatColor, chams_enemy_death_shine_color, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );
		config_option( FloatColor, chams_teammate_death_shine_color, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );*/
	config_option(FloatColor, chams_history_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_lag_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_hitmatrix_shine_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(FloatColor, chams_local_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_ghost_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_hands_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_weapon_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_attachments_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_enemy_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_teammate_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	/*config_option( FloatColor, chams_enemy_death_outline_color, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );
	config_option( FloatColor, chams_teammate_death_outline_color, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );*/
	config_option(FloatColor, chams_history_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_lag_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(FloatColor, chams_local_pearlescence_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, chams_local_pearlescence, 0.f);
	config_option(float, chams_local_shine, 0.f);

	config_option(FloatColor, chams_enemy_pearlescence_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, chams_enemy_pearlescence, 0.f);
	config_option(float, chams_enemy_shine, 0.f);

	config_option(FloatColor, chams_local_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_desync_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, hands_chams_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, weapon_chams_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, attachments_chams_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, enemy_chams_color_vis, FloatColor(0.612f, 0.780f, 0.271f, 1.0f)); // #9CC745 green
	config_option(FloatColor, team_chams_color_vis, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, enemy_chams_color_xqz, FloatColor(0.259f, 0.478f, 0.722f, 1.0f)); // #427AB8 blue
	config_option(FloatColor, team_chams_color_xqz, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	/*config_option( FloatColor, enemy_death_chams_color_vis, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );
		config_option( FloatColor, team_death_chams_color_vis, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );
		config_option( FloatColor, enemy_death_chams_color_xqz, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );
		config_option( FloatColor, team_death_chams_color_xqz, FloatColor( 1.0f, 1.0f, 1.0f, 1.0f ) );*/
	config_option(FloatColor, chams_lag_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, chams_history_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, hitmatrix, false);
	config_option(FloatColor, hitmatrix_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, hitmatrix_time, 5.0f);

	config_option(bool, hitskeleton, false);
	config_option(FloatColor, hitskeleton_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(float, hitskeleton_time, 4.0f);

	config_option(bool, glow_team, false);
	config_option(bool, glow_enemy, false);
	config_option(bool, glow_weapons, false);
	config_option(bool, glow_grenade, false);
	config_option(FloatColor, glow_weapons_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, glow_team_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, glow_enemy_color, FloatColor(0.710f, 0.267f, 0.471f, 1.0f)); // #B54478 pink
	config_option(FloatColor, glow_grenade_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(int, glow_type, 0);

	config_option(bool, glow_local, false);
	config_option(FloatColor, glow_local_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, NadePred, false);
	config_option(bool, nade_warning, false);
	config_option(FloatColor, nade_pred_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, walls, false);
	config_option(bool, props, false);
	config_option(bool, skybox, false);

	config_option(FloatColor, wall_modulation, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, props_modulation, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, skybox_modulation, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, beam_enabled, false);
	config_option(int, beam_type, 1); // Line / Beam: 2 was past the list
	config_option(FloatColor, beam_color, FloatColor(0.3f, 0.56f, 1.0f, 1.0f));

	config_option(bool, offscren_enabled, false);
	config_option(float, offscren_size, 16);
	config_option(float, offscren_distance, 50);
	config_option(FloatColor, offscreen_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, offscreen_outline_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, remove_scope, false);
	config_option(int, remove_scope_type, 0);
	config_option(bool, remove_scope_zoom, false);
	config_option(bool, remove_scope_blur, false);
	config_option(bool, same_scope_sensitivity, true); // the mouse turns as far scoped as unscoped
	config_option(bool, viewmodel_in_scope, false); // keep the gun on screen while a sniper is scoped
	// scope effect "Gradient lines": four lines from the centre
	config_option(int, scope_line_length, 60);
	config_option(int, scope_line_gap, 10);
	config_option(int, scope_line_thickness, 1);
	config_option(int, scope_line_speed, 200);
	config_option(bool, scope_line_spread, false);
	config_option(FloatColor, scope_line_inner, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, scope_line_outer, FloatColor(1.0f, 1.0f, 1.0f, 0.0f));
	config_option(bool, wireframe_fire, false);
	config_option(bool, remove_recoil_shake, false);
	config_option(bool, remove_recoil_punch, false);
	config_option(bool, remove_flash, false);
	config_option(bool, remove_smoke, false);
	config_option(bool, remove_sleeves, false);
	config_option(bool, remove_hands, false);
	config_option(bool, remove_bob, false);

	config_option(bool, preserve_killfeed, false);
	config_option(float, preserve_killfeed_time, 1.0f);

	config_option(bool, draw_c4_bar, false);
	config_option(bool, draw_c4, false);
	config_option(FloatColor, c4_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, autowall_crosshair, false);
	config_option(float, autowall_crosshair_height, 0.f);

	config_option(bool, skip_occulusion, false);

	config_option(bool, nades, false);
	config_option(FloatColor, nades_text_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, dropped_weapons, false);
	config_option(bool, dropped_weapons_ammo, false);
	config_option(FloatColor, dropped_weapons_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, dropped_weapons_ammo_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, skeleton_history, false);
	config_option(int, skeleton_history_type, 0);
	config_option(FloatColor, skeleton_history_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(int, sky_changer, 0);

	config_option(bool, extended_esp, false);

	config_option(bool, fov_crosshair, false);
	config_option(FloatColor, fov_crosshair_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, force_sniper_crosshair, false);

	config_option(bool, event_bomb, false);
	config_option(bool, event_harm, false);
	config_option(bool, event_dmg, false);
	config_option(bool, event_buy, false);
	config_option(bool, event_resolver, false);
	config_option(bool, event_misc, false);
	config_option(bool, event_console, false);

	config_option(bool, keybind_window_enabled, false);
	config_option(float, keybind_window_x, 600.f);
	config_option(float, keybind_window_y, 120.f);

	config_option(bool, spec_window_enabled, false);
	config_option(float, spec_window_x, 200.f);
	config_option(float, spec_window_y, 120.f);

	config_option(bool, aa_indicator, false);
	config_option(int, aa_indicator_type, 0);
	config_option(FloatColor, aa_indicator_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, stat_logger, false);

	config_option(bool, vizualize_hitmarker, false);
	config_option(bool, visualize_hitmarker_world, false);
	config_option(bool, visualize_damage, false);

	config_option(bool, grenades_indicator, false);

	config_option(bool, fade_esp, false);

	config_option(bool, dynamic_scope_lines, false);

	config_option(bool, zeus_distance, false);
	config_option(FloatColor, zeus_distance_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, spectator_list, false);

	config_option(float, world_fov, 90.f);

	config_option(bool, draw_hitboxes, false);

	config_option(bool, blur_in_scoped, false);
	config_option(bool, blur_with_grenade, false);
	config_option(float, blur_in_scoped_value, 50.f); // how much of your own models is left, for both: 100 is solid

	config_option(int, event_logger_type, 0);

	config_option(bool, watermark, false);
	config_option(bool, aspect_ratio, false);
	config_option(float, aspect_ratio_value, 1.5f);

	config_option(bool, remove_blur_effect, false);
	config_option(bool, remove_post_proccesing, false);

	config_option(FloatColor, server_impacts, FloatColor(0.0f, 0.0f, 1.0f, 0.49f));
	config_option(FloatColor, client_impacts, FloatColor(1.0f, 0.0f, 0.0f, 0.49f));

	config_option(FloatColor, hitboxes_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, pulse_offscreen_alpha, false);
	config_option(bool, offscreen_outline, false);
	config_option(bool, text_indicators, false);

	config_option(bool, fullbright, false);

	config_option(float, model_brightness, 0);
	config_option(FloatColor, bloom_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(bool, night_mode, false);
	config_option(float, world_adjustement_value, 50.f);
	config_option(float, prop_adjustement_value, 50.f);
	config_option(FloatColor, world_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f)); // night mode tint for walls
	config_option(FloatColor, prop_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));  // night mode tint for props
	config_option(bool, shadow_override, false);
	config_option(float, shadow_pitch, 50.f);     // sun height above the horizon, degrees
	config_option(float, shadow_yaw, 0.f);        // sun direction, degrees
	config_option(float, shadow_distance, 800.f); // how far shadows draw, units
	config_option(float, transparent_props, 67.f);
	config_option(int, weather, 0);
	config_option(float, weather_alpha, 40.f);
	config_option(int, ragdoll_physics, 0); // Normal, Disabled, Zero gravity, Launch to space
	config_option(bool, net_info, false);
	config_option(FloatColor, net_info_color, FloatColor(0.6f, 0.8f, 1.0f, 1.0f));

	config_option(bool, indicator_side, false);
	config_option(bool, indicator_exploits, false);
	config_option(bool, indicator_dmg, false);
	config_option(bool, indicator_baim, false);
	config_option(bool, indicator_lby, false);
	config_option(bool, indicator_breaklc, false);
	config_option(bool, indicator_aimbot, false);
	config_option(bool, indicator_bomb, true);
	config_option(bool, aa_arrows, true); // the real and fake arrows round the crosshair
	config_option(FloatColor, indicator_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, chams_on_death_enemy, false);
	config_option(bool, chams_on_death_teamate, false);

	config_option(bool, fog_effect, false);
	config_option(bool, fog_blind, false);
	config_option(float, fog_density, 60.f);
	config_option(float, fog_hdr_scale, 0.f);
	config_option(int, fog_distance, 1000); // fog end
	config_option(int, fog_start, 0);
	config_option(FloatColor, fog_color, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));
	config_option(FloatColor, fog_color_secondary, FloatColor(1.0f, 1.0f, 1.0f, 1.0f));

	config_option(bool, ambient_ligtning, false);
	config_option(FloatColor, ambient_ligtning_color, FloatColor(0.06666666666, 0.06666666666, 0.090196, 1.0f));

	group_end();
#pragma endregion

#pragma region MISC group
	group_begin(MISC);

	config_option(bool, active, false);
	config_option(bool, autojump, false);
	config_option(bool, autostrafer, false);
	config_option(bool, autostrafer_wasd, false);

	config_option(bool, instant_stop, false);
	config_keybind(instant_stop_key);

	config_option(bool, fastduck, false);
	config_option(bool, doubleflick, false);
	config_option(bool, minijump, false);
	config_option(bool, edgejump, false);
	config_keybind(edgejump_bind);
	config_option(bool, air_jump, false);
	config_keybind(air_jump_bind);
	config_option(bool, duckjump, false);
	config_option(bool, quickstop, false);
	config_option(bool, accurate_walk, false);
	config_option(bool, slide_walk, false);

	config_option(bool, third_person, false);
	config_option(bool, third_person_on_grenade, false);
	config_keybind(third_person_bind);
	config_option(float, third_person_dist, 100.f);

	config_option(bool, slow_walk, false);
	config_option(int, slow_walk_type, 0);
	config_option(int, slow_walk_speed, 16);
	config_option(bool, auto_fake_walk, false); // fake-walk by itself while an enemy can hit us (moving shows the real)
	config_keybind(slow_walk_bind);
	config_option(bool, slow_walk_custom, false);

	config_option(float, viewmodel_fov, 68.f);
	config_option(bool, viewmodel_change, false);
	config_option(float, viewmodel_x, 2.f);
	config_option(float, viewmodel_y, 2.f);
	config_option(float, viewmodel_z, -2.f);

	config_option(bool, indicators_enabled, false);
	config_option(bool, indicator_lc, false);

	config_option(bool, hitsound, false);
	config_option(int, hitsound_type, 0);
	config_option(int, hitsound_custom, 0);
	config_option(float, hitsound_volume, 100.f);

	config_option(bool, print_color, false);
	config_option(FloatColor, log_color, FloatColor(0.647058824f, 0.57254902f, 0.952941176f, 1.0f));
	config_option(bool, clantag_changer, false);
	config_option(bool, resolver_debug, false); // the Debug page's master switch (saved as resolverDebug, as before)
	config_option(int, debug_output, 3);         // where debug lines go: bit 0 the in-game console, bit 1 the log files
	// which debug logs run under it
	config_option(bool, debug_shots, true);    // [shot] reports, hit learning, ruled-out yaws
	config_option(bool, debug_aimbot, true);   // [autostop], [rage] holds, [retro-fire]
	config_option(bool, debug_antiaim, true);  // [aa], [lby]
	config_option(bool, debug_exploits, true); // double tap, hide shots, [tick limit]
	config_option(bool, debug_resolver, true); // [resolver]
	// data collection, off by default: the ragebot fires through its landing eye holds so the shot report's "eye:" line
	// can measure the server's eye early in a landing (some of those shots will miss)
	config_option(bool, debug_landing_shots, false);
	config_option(bool, debug_gloves, false); // [gloves]: what the first-person arms see of our glove, every 2 seconds
	config_option(bool, debug_skins, true); // [skins]: each weapon of ours when first seen and when repainted
	config_option(bool, debug_weather, false); // [weather]: every step of the rain and snow, and the game's volume test
	config_option(int, menu_scale, 0); // 0 = 100%, 1 = 125%, 2 = 150%

	config_option(bool, chat_spammer, false);

	config_option(bool, lag_exploit, false);
	config_option(int, lag_exploit_key, 0);

	config_option(bool, autobuy_enabled, false);
	config_option(int, autobuy_first_weapon, 0);
	config_option(int, autobuy_second_weapon, 0);
	config_option(bool, autobuy_flashbang, false);
	config_option(bool, autobuy_smokegreanade, false);
	config_option(bool, autobuy_molotovgrenade, false);
	config_option(bool, autobuy_hegrenade, false);
	config_option(bool, autobuy_decoy, false);
	config_option(bool, autobuy_armor, false);
	config_option(bool, autobuy_zeus, false);
	config_option(bool, autobuy_defusekit, false);

	config_option(bool, impacts_spoof, false);
	config_option(bool, server_impacts_spoof, false);

	config_option(bool, hold_firing_animation, false);

	config_option(bool, hit_logger_frame, false);

	config_option(bool, knife_bot, false);
	config_option(int, knife_bot_type, 0);

	config_option(bool, zeus_bot, false);
	config_option(float, zeus_bot_hitchance, 80.f);


	config_option(bool, extended_backtrack, false);
	config_option(float, extended_backtrack_time, 0.2f);
	config_keybind(extended_backtrack_key);

	config_option(bool, anti_untrusted, true);

	config_option(bool, autopeek, false);
	config_option(bool, retrack_peek, false); // after an auto peek shot, choke until back at the peek spot
	config_option(bool, autopeek_visualise, false);
	config_keybind(autopeek_bind);
	config_option(FloatColor, autopeek_color, FloatColor(1.0f, 1.0f, 1.0f, 0.5f));
	config_option(bool, nade_helper, false);
	config_option(bool, nade_assist, false);
	config_keybind(nade_assist_bind); // throws the lineup you stand on while held
	config_option(bool, nade_fast, false); // Fast nades: fast throw (strength slide) and the grenade draw animation skipped
	config_option(bool, nade_record, false);
	config_option(bool, nade_only_held, true);     // spots of the grenade in hand only, else of every kind
	config_option(int, nade_draw_distance, 1500); // units
	config_option(bool, nade_tag_custom, false);  // off: each grenade's own colour on the tags
	config_option(FloatColor, nade_tag_color, FloatColor(0.3f, 0.57f, 1.0f, 1.0f));

	config_option(bool, skins_model, false);
	config_option(int, ct_model_type, 0);
	config_option(int, tt_model_type, 0);
	config_option(int, local_model_type, 0);

	config_option(bool, money_revealer, false);
	config_option(bool, auto_accept, false);


	config_option(bool, unlock_inventory, false);
	config_option(bool, auto_release_grenade, false);

	//	config_option( int, server_region, 0 );
	//	config_option( int, search_max_ping, 100 );

	config_option(bool, ingame_radar, false);
	config_option(bool, watermark, true);


#if defined(BETA_MODE) || defined(DEV)
	config_option(bool, undercover_log, false);
	config_option(bool, undercover_watermark, false);

#if defined(DEV)
	config_option(int, what_developer_is_this, 0);
#endif

#endif

	group_end();

#pragma endregion

	add_child_group_ex(MENU, menu);
	add_child_group_ex(RAGE_GENERAL, rage);

	RAGE* rage_option();

	add_child_group_ex(RAGE, rage_default);
	add_child_group_ex(RAGE, rage_pistols);
	add_child_group_ex(RAGE, rage_heavypistols);
	add_child_group_ex(RAGE, rage_rifles);
	add_child_group_ex(RAGE, rage_awp);
	add_child_group_ex(RAGE, rage_scout);
	add_child_group_ex(RAGE, rage_autosnipers);
	add_child_group_ex(RAGE, rage_smgs);
	add_child_group_ex(RAGE, rage_heavys);
	add_child_group_ex(RAGE, rage_shotguns);

	add_child_group_ex(ANTIAIM, antiaim);
	add_child_group_ex(ANTIAIM_STATE, antiaim_stand);
	add_child_group_ex(ANTIAIM_STATE, antiaim_move);
	add_child_group_ex(ANTIAIM_STATE, antiaim_air);
	add_child_group_ex(ANTIAIM_STATE, antiaim_fakewalk);
	add_child_group_ex(ANTIAIM_STATE, antiaim_crouch);
	add_child_group_ex(ANTIAIM_STATE, antiaim_air_crouch);
	add_child_group_ex(LEGIT_GENERAL, legit);
	add_child_group_ex(FAKELAG, fakelag);
	add_child_group_ex(ESP, esp);
	add_child_group_ex(CHAMS_LAYERS, chams_enemy_layers);
	add_child_group_ex(CHAMS_LAYERS, chams_local_layers);
	add_child_group_ex(CHAMS_LAYERS, chams_ghost_layers);
	add_child_group_ex(CHAMS_LAYERS, chams_weapon_layers);
	add_child_group_ex(CHAMS_LAYERS, chams_hands_layers);
	add_child_group_ex(CHAMS_LAYERS, chams_attachments_layers);
	add_child_group_ex(MISC, misc);
	add_child_group_ex(skin_changer_global_data, m_global_skin_changer);
	CArrayGroup<skin_changer_data> m_skin_changer;


	config_option(int, skins_glove_kit, 0);
	config_option(int, skins_gloves, 0);
	config_option(int, skins_knife, 0);

	add_child_group_ex(LEGIT, legit_pistols);
	add_child_group_ex(LEGIT, legit_heavypistols);
	add_child_group_ex(LEGIT, legit_rifles);
	add_child_group_ex(LEGIT, legit_snipers);
	add_child_group_ex(LEGIT, legit_autosnipers);
	add_child_group_ex(LEGIT, legit_smgs);
	add_child_group_ex(LEGIT, legit_heavys);
	add_child_group_ex(LEGIT, legit_shotguns);

	GLOBAL globals;

	// convars
	ConVar* sv_accelerate;
	ConVar* sv_airaccelerate;
	ConVar* sv_gravity;
	ConVar* sv_jump_impulse;
	ConVar* sv_penetration_type;

	ConVar* m_yaw;
	ConVar* m_pitch;
	ConVar* sensitivity;

	ConVar* cl_sidespeed;
	ConVar* cl_forwardspeed;
	ConVar* cl_upspeed;
	ConVar* cl_extrapolate;

	ConVar* sv_noclipspeed;

	ConVar* weapon_recoil_scale;
	ConVar* view_recoil_tracking;

	ConVar* r_jiggle_bones;

	ConVar* mp_friendlyfire;

	ConVar* sv_maxunlag;
	ConVar* sv_minupdaterate;
	ConVar* sv_maxupdaterate;

	ConVar* sv_client_min_interp_ratio;
	ConVar* sv_client_max_interp_ratio;

	ConVar* cl_interp_ratio;
	ConVar* cl_interp;
	ConVar* cl_updaterate;

	ConVar* game_type;
	ConVar* game_mode;

	ConVar* ff_damage_bullet_penetration;
	ConVar* ff_damage_reduction_bullets;

	ConVar* mp_damage_scale_ct_head;
	ConVar* mp_damage_scale_t_head;
	ConVar* mp_damage_scale_ct_body;
	ConVar* mp_damage_scale_t_body;

	ConVar* viewmodel_fov;
	ConVar* viewmodel_offset_x;
	ConVar* viewmodel_offset_y;
	ConVar* viewmodel_offset_z;

	ConVar* mat_ambient_light_r;
	ConVar* mat_ambient_light_g;
	ConVar* mat_ambient_light_b;

	ConVar* sv_show_impacts;

	ConVar* molotov_throw_detonate_time;
	ConVar* weapon_molotov_maxdetonateslope;
	ConVar* net_client_steamdatagram_enable_override;
	ConVar* mm_dedicated_search_maxping;
	ConVar* cl_csm_shadows;

	ConVar* developer;
	ConVar* con_enable;
	ConVar* con_filter_enable;
	ConVar* con_filter_text;
	ConVar* con_filter_text_out;
	ConVar* contimes;
	ConVar* crosshair;

	ConVar* r_drawmodelstatsoverlay;

	ConVar* sv_clockcorrection_msecs;
	ConVar* sv_max_usercmd_future_ticks;
	ConVar* sv_maxusrcmdprocessticks;
	ConVar* engine_no_focus_sleep;
	ConVar* r_3dsky;
	ConVar* fog_override, *fog_enable, *fog_start, *fog_end, *fog_maxdensity, *fog_color, *fog_hdrcolorscale;
	ConVar* cl_csm_rot_override, *cl_csm_rot_x, *cl_csm_rot_y, *cl_csm_max_shadow_dist; // cascaded sun shadows // world fog, on every map

	ConVar* host_limitlocal;

	ConVar* r_RainRadius;
	ConVar* r_rainalpha;

	void Create();
};

struct WeaponName_t {
	constexpr WeaponName_t(int32_t definition_index, const char* name) :
		definition_index(definition_index),
		name(name) {
	}

	int32_t definition_index = 0;
	const char* name = nullptr;
};

extern CVariables g_Vars;
