#include "AutoBuy.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include <vector>

// Round start opens a buying window; until it closes, every half second we buy only what we still lack. One burst of
// buys at round start could reach the server before it lets us buy (high ping, a late spawn) and then never came again.
class CAutoBuy : public IAutoBuy {
public:
	void Main() override;
	void Think() override;
private:
	float until = 0.f, next = 0.f;
	int moneyAtLastTry = -1; // money when we last sent buys
	int refusedTries = 0;    // tries in a row that left our money unchanged
};

Encrypted_t<IAutoBuy> IAutoBuy::Get() {
	static CAutoBuy instance;
	return &instance;
}

void CAutoBuy::Main() {
	if (!g_Vars.misc.autobuy_enabled)
		return;
	until = Interfaces::m_pGlobalVars->realtime + 6.f;
	next = 0.f;
	moneyAtLastTry = -1;
	refusedTries = 0;
	// the first buys go now, with the event, not on the next command: up to a tick sooner. The retries stay on Think
	Think();
}

void CAutoBuy::Think() {
	const float now = Interfaces::m_pGlobalVars->realtime;
	if (!g_Vars.misc.autobuy_enabled || now > until || now < next)
		return;
	next = now + 0.5f;

	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!local || local->IsDead())
		return;

	// shortcut: reads the first 48 weapon slots, the ones the game fills first; raise it if a buy repeats on a full inventory
	std::vector<int> owned;
	for (int i = 0; i < 48; ++i) {
		auto weapon = (C_WeaponCSBaseGun*)Interfaces::m_pEntList->GetClientEntityFromHandle(local->m_hMyWeapons()[i]);
		if (weapon)
			owned.push_back(weapon->m_iItemDefinitionIndex());
	}
	const auto has = [&](int id) { return std::find(owned.begin(), owned.end(), id) != owned.end(); };
	const bool terrorist = local->m_iTeamNum() == TEAM_TT;

	std::vector<const char*> missing;
	switch (g_Vars.misc.autobuy_first_weapon) {
	case 1: // scar20 / g3sg1
		if (!has(terrorist ? WEAPON_G3SG1 : WEAPON_SCAR20))
			missing.push_back(terrorist ? XorStr("buy g3sg1") : XorStr("buy scar20"));
		break;
	case 2:
		if (!has(WEAPON_SSG08))
			missing.push_back(XorStr("buy ssg08"));
		break;
	case 3:
		if (!has(WEAPON_AWP))
			missing.push_back(XorStr("buy awp"));
		break;
	default:
		break;
	}
	switch (g_Vars.misc.autobuy_second_weapon) {
	case 1:
		if (!has(WEAPON_ELITE))
			missing.push_back(XorStr("buy elite"));
		break;
	case 2: // deagle, or the revolver in its slot
		if (!has(WEAPON_DEAGLE) && !has(WEAPON_REVOLVER))
			missing.push_back(XorStr("buy deagle"));
		break;
	default:
		break;
	}
	if (g_Vars.misc.autobuy_armor) {
		if (local->m_ArmorValue() < 100)
			missing.push_back(XorStr("buy vest"));
		if (!local->m_bHasHelmet())
			missing.push_back(XorStr("buy vesthelm"));
	}
	if (g_Vars.misc.autobuy_hegrenade && !has(WEAPON_HEGRENADE))
		missing.push_back(XorStr("buy hegrenade"));
	if (g_Vars.misc.autobuy_molotovgrenade && !has(terrorist ? WEAPON_MOLOTOV : WEAPON_FIREBOMB))
		missing.push_back(terrorist ? XorStr("buy molotov") : XorStr("buy incgrenade"));
	if (g_Vars.misc.autobuy_smokegreanade && !has(WEAPON_SMOKE))
		missing.push_back(XorStr("buy smokegrenade"));
	if (g_Vars.misc.autobuy_flashbang && !has(WEAPON_FLASHBANG))
		missing.push_back(XorStr("buy flashbang"));
	if (g_Vars.misc.autobuy_zeus && !has(WEAPON_ZEUS))
		missing.push_back(XorStr("buy taser"));
	if (g_Vars.misc.autobuy_defusekit && !terrorist && !local->m_bHasDefuser())
		missing.push_back(XorStr("buy defuser"));
	if (g_Vars.misc.autobuy_decoy && !has(WEAPON_DECOY))
		missing.push_back(XorStr("buy decoy"));

	if (missing.empty()) {
		until = 0.f; // everything's bought
		return;
	}
	// our money didn't move after 3 tries (1.5 s): the server is refusing them (no money, outside the buy zone,
	// buy time over), so stop instead of resending for the whole window. Not after one: at high ping the first
	// tries can land before buying opens, which is why this retries at all
	refusedTries = moneyAtLastTry >= 0 && local->m_iAccount() == moneyAtLastTry ? refusedTries + 1 : 0;
	if (refusedTries >= 3) {
		until = 0.f;
		return;
	}
	moneyAtLastTry = local->m_iAccount();
	for (const char* command : missing)
		Interfaces::m_pEngine->ClientCmd(command);
}
