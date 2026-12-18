#include "../hooked.hpp"
#include "../../Utils/InputSys.hpp"
#include "../../SDK/Classes/Exploits.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Features/Rage/ExtendedBactrack.hpp"
#include "../../SDK/Classes/Player.hpp"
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

bool __fastcall Hooked::SendNetMsg(INetChannel* pNetChan, void* edx, INetMessage& msg, bool bForceReliable, bool bVoice) {
	g_Vars.globals.szLastHookCalled = XorStr("33");
	if (pNetChan != Interfaces::m_pEngine->GetNetChannelInfo() || !g_Vars.globals.HackIsReady)
		return oSendNetMsg(pNetChan, msg, bForceReliable, bVoice);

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
