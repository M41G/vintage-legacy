#include "../hooked.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/Exploits.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Features/Rage/ExtendedBactrack.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../../Utils/LogSystem.hpp"
#include <cstring>
#include <cstdlib>
#include "../../Features/Rage/TickbaseShift.hpp"

struct CIncomingSequence {
	int InSequence;
	int ReliableState;
};

std::vector<CIncomingSequence> IncomingSequences;

void WriteUsercmd(bf_write* buf, CUserCmd* incmd, CUserCmd* outcmd) {
	__asm
	{
		mov     ecx, buf
		mov     edx, incmd
		push    outcmd
		call    Engine::Displacement.Function.m_WriteUsercmd
		add     esp, 4
	}
}

void BypassChokeLimit(CCLCMsg_Move_t* CL_Move, INetChannel* pNetChan) {
	// not shifting or dont need do extra fakelag
	if (CL_Move->m_nNewCommands != 15 || Interfaces::m_pClientState->m_nChokedCommands() <= 14)
		return;

	using assign_lol = std::string& (__thiscall*)(void*, uint8_t*, size_t);
	auto assign_std_autistic_string = (assign_lol)Engine::Displacement.Function.m_StdStringAssign;

	// rebuild CL_SendMove
	uint8_t data[4000];
	bf_write buf;
	buf.m_nDataBytes = 4000;
	buf.m_nDataBits = 32000;
	buf.m_pData = data;
	buf.m_iCurBit = false;
	buf.m_bOverflow = false;
	buf.m_bAssertOnOverflow = false;
	buf.m_pDebugName = false;
	int numCmd = Interfaces::m_pClientState->m_nChokedCommands() + 1;
	int nextCmdNr = Interfaces::m_pClientState->m_nLastOutgoingCommand() + numCmd;
	if (numCmd > 62)
		numCmd = 62;

	bool bOk = true;

	auto to = nextCmdNr - numCmd + 1;
	auto from = -1;
	if (to <= nextCmdNr) {
		int newcmdnr = to >= (nextCmdNr - numCmd + 1);
		do {
			bOk = bOk && Interfaces::m_pInput->WriteUsercmdDeltaToBuffer(0, &buf, from, to, to >= newcmdnr);
			from = to++;
		} while (to <= nextCmdNr);
	}

	if (bOk) {
		if (g_TickbaseController.iCommandsToShift > 0) {
			CUserCmd from_cmd, to_cmd;
			from_cmd = Interfaces::m_pInput->m_pCommands[nextCmdNr % MULTIPLAYER_BACKUP];
			to_cmd = from_cmd;
			to_cmd.tick_count = INT_MAX;

			do {
				if (numCmd >= 62) {
					g_TickbaseController.iCommandsToShift = 0;
					break;
				}

				to_cmd.command_number++;
				WriteUsercmd(&buf, &to_cmd, &from_cmd);

				g_TickbaseController.iCommandsToShift--;
				numCmd++;
			} while (g_TickbaseController.iCommandsToShift > 0);
		}
		else {
			g_TickbaseController.iCommandsToShift = 0;
		}

		// bypass choke limit
		CL_Move->m_nNewCommands = numCmd;
		CL_Move->m_nBackupCommands = 0;

		int curbit = (buf.m_iCurBit + 7) >> 3;
		assign_std_autistic_string(CL_Move->m_data, buf.m_pData, curbit);
	}
}

// The virtual keys for a Source key name (the second for a keypad key with Num Lock off). Letters and digits are their
// own codes; symbols are named after their US keys ("/" is VK_OEM_2 whatever the layout: VkKeyScan mapped by the current
// layout and watched the wrong key); the rest by Source's names. 0 for one that can't be held (the mouse wheel)
struct DropKey { int key = 0, alt = 0; };
static DropKey VirtualKeyForName(const char* name) {
	if (!name[1]) {
		const char c = name[0];
		if (c >= 'a' && c <= 'z')
			return { c - 'a' + 'A' };
		if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
			return { c };
		switch (c) {
		case ',': return { VK_OEM_COMMA };
		case '.': return { VK_OEM_PERIOD };
		case '/': return { VK_OEM_2 };
		case '\'': return { VK_OEM_7 };
		case '[': return { VK_OEM_4 };
		case ']': return { VK_OEM_6 };
		case '\\': return { VK_OEM_5 };
		case '-': return { VK_OEM_MINUS };
		case '=': return { VK_OEM_PLUS };
		case '`': return { VK_OEM_3 };
		}
		return {};
	}
	if ((name[0] == 'F' || name[0] == 'f') && name[1] >= '1' && name[1] <= '9') {
		const int number = std::atoi(name + 1);
		if (number >= 1 && number <= 12)
			return { VK_F1 + number - 1 };
	}
	static const struct { const char* name; int key, alt; } NAMED[] = {
		{ "SEMICOLON", VK_OEM_1, 0 }, { "SPACE", VK_SPACE, 0 }, { "TAB", VK_TAB, 0 }, { "ENTER", VK_RETURN, 0 },
		{ "BACKSPACE", VK_BACK, 0 }, { "CAPSLOCK", VK_CAPITAL, 0 }, { "SHIFT", VK_LSHIFT, 0 }, { "RSHIFT", VK_RSHIFT, 0 },
		{ "CTRL", VK_LCONTROL, 0 }, { "RCTRL", VK_RCONTROL, 0 }, { "ALT", VK_LMENU, 0 }, { "RALT", VK_RMENU, 0 },
		{ "INS", VK_INSERT, 0 }, { "DEL", VK_DELETE, 0 }, { "HOME", VK_HOME, 0 }, { "END", VK_END, 0 },
		{ "PGUP", VK_PRIOR, 0 }, { "PGDN", VK_NEXT, 0 }, { "UPARROW", VK_UP, 0 }, { "DOWNARROW", VK_DOWN, 0 },
		{ "LEFTARROW", VK_LEFT, 0 }, { "RIGHTARROW", VK_RIGHT, 0 },
		{ "MOUSE3", VK_MBUTTON, 0 }, { "MOUSE4", VK_XBUTTON1, 0 }, { "MOUSE5", VK_XBUTTON2, 0 },
		{ "KP_INS", VK_NUMPAD0, VK_INSERT }, { "KP_END", VK_NUMPAD1, VK_END }, { "KP_DOWNARROW", VK_NUMPAD2, VK_DOWN },
		{ "KP_PGDN", VK_NUMPAD3, VK_NEXT }, { "KP_LEFTARROW", VK_NUMPAD4, VK_LEFT }, { "KP_5", VK_NUMPAD5, VK_CLEAR },
		{ "KP_RIGHTARROW", VK_NUMPAD6, VK_RIGHT }, { "KP_HOME", VK_NUMPAD7, VK_HOME }, { "KP_UPARROW", VK_NUMPAD8, VK_UP },
		{ "KP_PGUP", VK_NUMPAD9, VK_PRIOR }, { "KP_DEL", VK_DECIMAL, VK_DELETE }, { "KP_SLASH", VK_DIVIDE, 0 },
		{ "KP_MULTIPLY", VK_MULTIPLY, 0 }, { "KP_MINUS", VK_SUBTRACT, 0 }, { "KP_PLUS", VK_ADD, 0 }, { "KP_ENTER", VK_RETURN, 0 },
	};
	for (const auto& entry : NAMED)
		if (!_stricmp(name, entry.name))
			return { entry.key, entry.alt };
	return {};
}

// Is the key bound to "drop" down, pressed in the game? Its name from the engine's binds (IVEngineClient::
// Key_LookupBinding, slot 21), read by VirtualKeyForName, looked up again every 2 seconds so a rebind is picked up.
// Not while chat or the console is open or another window has focus: a "g" typed there isn't a drop, and the string
// command that went out then (autobuy's buy) was swallowed and a gun dropped
static bool DropKeyDown() {
	static DropKey key;
	static DWORD lookedUp = 0;
	DWORD foregroundProcess = 0;
	GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcess);
	if (foregroundProcess != GetCurrentProcessId() || Interfaces::m_pEngine->Con_IsVisible() || Interfaces::m_pClient->IsChatRaised())
		return false;
	if (GetTickCount() - lookedUp > 2000) {
		lookedUp = GetTickCount();
		const char* name = Interfaces::m_pEngine->Key_LookupBinding(XorStr("drop"));
		key = name && *name ? VirtualKeyForName(name) : DropKey{};
	}
	const auto down = [](int code) { return code && (GetAsyncKeyState(code) & 0x8000); };
	return down(key.key) || down(key.alt);
}

bool __fastcall Hooked::SendNetMsg(INetChannel* pNetChan, void* edx, INetMessage& msg, bool bForceReliable, bool bVoice) {
	g_Vars.globals.szLastHookCalled = XorStr("33");
	if (pNetChan != Interfaces::m_pEngine->GetNetChannelInfo() || !g_Vars.globals.HackIsReady)
		return oSendNetMsg(pNetChan, msg, bForceReliable, bVoice);

	// "drop" with a weapon in hand (the bomb, a gun): the server throws it along the last angles it got from us, the
	// anti-aim's (down, backwards), so it fell at our feet. Held back here while CreateMove sends our real view angles, then sent again
	// (ServerCmd). Told apart by the key bound to drop being down as a string command (type 5) goes out: reading the
	// message's text (its ToString) crashed the game outright, before anything was logged
	constexpr int NET_STRINGCMD = 5;
	if (msg.GetType() == NET_STRINGCMD) {
		int& state = g_Vars.globals.BombDropState;
		if (state == 2) {
			state = 3; // ours, sent again: let it through
			g_Vars.globals.BombDropTicks = 0;
			if (g_Vars.misc.resolver_debug)
				ILogSystem::Get()->Log(XorStr(".resolver"), "[drop] sent again");
		}
		else if ((state == 1 || state == 3) && DropKeyDown())
			return true; // a second press while ours runs
		else if (state == 0 && g_Vars.antiaim.enabled && DropKeyDown()) {
			auto local = C_CSPlayer::GetLocalPlayer();
			auto weapon = local && !local->IsDead() ? (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get() : nullptr;
			// not the Zeus, nor the knife unless this server lets it be dropped (learned: the first knife drop goes the
			// plain way and CreateMove looks whether it left our hands): held, our real angles went out for nothing
			bool droppable = false;
			if (weapon)
				if (auto weaponInfo = weapon->GetCSWeaponData(); weaponInfo.IsValid()) {
					const bool knife = weaponInfo->m_iWeaponType == WEAPONTYPE_KNIFE && weapon->m_iItemDefinitionIndex() != WEAPON_ZEUS;
					droppable = weaponInfo->m_iWeaponType != WEAPONTYPE_KNIFE || (knife && g_Vars.globals.KnifeDroppable);
					if (knife && !g_Vars.globals.KnifeDroppable && !g_Vars.globals.KnifeDropProbe) {
						g_Vars.globals.KnifeDropProbe = weapon->EntIndex();
						g_Vars.globals.KnifeDropProbeTick = Interfaces::m_pGlobalVars->tickcount;
					}
				}
			if (droppable) {
				state = 1;
				g_Vars.globals.BombDropTicks = 0;
				g_Vars.globals.BombDropStartTick = Interfaces::m_pGlobalVars->tickcount;
				g_Vars.globals.BombDropWeapon = weapon->EntIndex();
				if (g_Vars.misc.resolver_debug)
					ILogSystem::Get()->Log(XorStr(".resolver"), "[drop] holding the drop back (weapon %d)", weapon->m_iItemDefinitionIndex());
				return true;
			}
		}
	}

	/*
	if( msg.GetGroup( ) == 11 ) {
		BypassChokeLimit( ( CCLCMsg_Move_t* )&msg, pNetChan );
	}
	else*/ if (msg.GetGroup() == 9) { // group 9 is VoiceData
	// Fixing fakelag with voice
		bVoice = true;
		g_Vars.globals.VoiceEnable = true;
	}
	else
	g_Vars.globals.VoiceEnable = false;

	return oSendNetMsg(pNetChan, msg, bForceReliable, bVoice);
}

#define NET_FRAMES_BACKUP 64 // must be power of 2. 
#define NET_FRAMES_MASK ( NET_FRAMES_BACKUP - 1 )
int __fastcall Hooked::SendDatagram(INetChannel* pNetChan, void* edx, void* buf) {
	g_Vars.globals.szLastHookCalled = XorStr("33");
	if (pNetChan != Interfaces::m_pEngine->GetNetChannelInfo() || !g_Vars.globals.HackIsReady || !g_Vars.misc.extended_backtrack || !g_Vars.misc.extended_backtrack_key.enabled)
		return oSendDatagram(pNetChan, buf);

	// Not on a local server: loopback packets don't come one per tick, so the sequence we'd claim rarely has a recorded
	// reliable state, and the server then rejects our packets, shots included ("loopback:reliable state invalid", logs)
	if (pNetChan->IsLoopback())
		return oSendDatagram(pNetChan, buf);

	auto v10 = pNetChan->m_nInSequenceNr;
	auto v16 = pNetChan->m_nInReliableState;
	auto v17 = pNetChan->GetLatency(FLOW_OUTGOING);
	// the server rewinds 200 ms at most: a longer fake ping only delays us and backtracks records it won't accept
	const float target = std::min(g_Vars.misc.extended_backtrack_time, 0.2f);
	if (v17 < target) {
		auto v13 = pNetChan->m_nInSequenceNr - TIME_TO_TICKS(target - v17);
		// only with that sequence's own reliable state: claiming the sequence with today's state is what the server
		// rejects as invalid, so with none recorded the packet goes out unchanged
		for (auto& seq : IncomingSequences) {
			if (seq.InSequence != v13)
				continue;
			pNetChan->m_nInSequenceNr = v13;
			pNetChan->m_nInReliableState = seq.ReliableState;
			break;
		}
	}

	auto result = oSendDatagram(pNetChan, buf);
	pNetChan->m_nInSequenceNr = v10;
	pNetChan->m_nInReliableState = v16;
	return result;
}

void __fastcall Hooked::ProcessPacket(INetChannel* pNetChan, void* edx, void* packet, bool header) {
	g_Vars.globals.szLastHookCalled = XorStr("34");
	oProcessPacket(pNetChan, packet, header);

	IncomingSequences.push_back(CIncomingSequence{ pNetChan->m_nInSequenceNr, pNetChan->m_nInReliableState });
	for (auto it = IncomingSequences.begin(); it != IncomingSequences.end();) {
		if (abs(pNetChan->m_nInSequenceNr - it->InSequence) > 128)
			it = IncomingSequences.erase(it);
		else
			++it;
	}

	// The event-delay walk that was here read CClientState+0x4DEC and followed CEventInfo::m_next (+0x38).
	// On 1.36.2.9 the queue lives at +0x4DE0 as blocks of 60-byte slots, and +0x38 is the engine's free-slot
	// link, so the walk wrote into memory the engine owns and, over long sessions, ended in
	// "CUtlLinkedList overflow! (exhausted index range)". Verified against engine.dll; do not reintroduce.

	// game events are actually fired in OnRenderStart which is WAY later after they are received
	// effective delay by lerp time, now we call them right after theyre received (all receive proxies are invoked without delay).
	Interfaces::m_pEngine->FireEvents();
}

void __fastcall Hooked::Shutdown(INetChannel* pNetChan, void* EDX, const char* reason) {
	g_Vars.globals.szLastHookCalled = XorStr("35");
	return oShutdown(pNetChan, reason);
}
