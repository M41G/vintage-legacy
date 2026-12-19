#include "TickbaseShift.hpp"
#include "../Visuals/EventLogger.hpp"
#include "../../source.hpp"
#include "../../SDK/Classes/player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../Miscellaneous/Movement.hpp"
#include "../Game/Prediction.hpp"
#include "../../Libraries/minhook-master/include/MinHook.h"
#include "../../Hooking/Hooked.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Utils/LogSystem.hpp"
#include <cstdarg>

void* g_pLocal = nullptr;

// one line to the console and to log.doubletap, under Debug -> Debug logs and Exploits
static void ExploitLog(const char* tag, const char* format, va_list args) {
	if (!g_Vars.misc.resolver_debug || !g_Vars.misc.debug_exploits)
		return;
	char body[480];
	vsnprintf(body, sizeof(body), format, args);
	char line[512];
	snprintf(line, sizeof(line), "[%s] %s", tag, body);
	PrintDebugLine(line, Color(255, 210, 120));
	ILogSystem::Get()->Log(XorStr(".doubletap"), "%s", line);
}

void DoubleTapLog(const char* format, ...) {
	va_list args;
	va_start(args, format);
	ExploitLog("doubletap", format, args);
	va_end(args);
}

void HideShotsLog(const char* format, ...) {
	va_list args;
	va_start(args, format);
	ExploitLog("hide shots", format, args);
	va_end(args);
}

void FakeDuckLog(const char* format, ...) {
	va_list args;
	va_start(args, format);
	ExploitLog("fake duck", format, args);
	va_end(args);
}
TickbaseSystem g_TickbaseController;

TickbaseShift_t::TickbaseShift_t(int _cmdnum, int _tickbase) :
	cmdnum(_cmdnum), tickbase(_tickbase)
{
	;
}

#define OFFSET_LASTOUTGOING 0x4CAC
#define OFFSET_CHOKED 0x4CB0

bool TickbaseSystem::IsTickcountValid(int nTick) {
	return nTick >= (Interfaces::m_pGlobalVars->tickcount + int(1 / Interfaces::m_pGlobalVars->interval_per_tick) + g_Vars.sv_max_usercmd_future_ticks->GetInt());
}

//lol you wish this was still here monkey, go paste supremacy dt.


void InvokeRunSimulation(void* this_, float curtime, int cmdnum, CUserCmd* cmd, size_t local) {
	__asm {
		push local
		push cmd
		push cmdnum

		movss xmm2, curtime
		mov ecx, this_

		call Hooked::RunSimulationDetor.m_pOldFunction
	}
}

void TickbaseSystem::OnRunSimulation(void* this_, int iCommandNumber, CUserCmd* pCmd, size_t local) {
	g_pLocal = (void*)local;

	float curtime;
	__asm
	{
		movss curtime, xmm2
	}

	for (int i = 0; i < (int)g_iTickbaseShifts.size(); i++)
	{
		if ((g_iTickbaseShifts[i].cmdnum < iCommandNumber - s_iNetBackup) ||
			(g_iTickbaseShifts[i].cmdnum > iCommandNumber + s_iNetBackup))
		{
			g_iTickbaseShifts.erase(g_iTickbaseShifts.begin() + i);
			i--;
		}
	}

	int tickbase = -1;
	for (size_t i = 0; i < g_iTickbaseShifts.size(); i++)
	{

		//TO:DO this is completely wrong. needs redone.
		const auto& elem = g_iTickbaseShifts[i];

		if (elem.cmdnum == iCommandNumber)
		{
			tickbase = elem.tickbase;
			break;
		}
	}

	if (tickbase != -1 && local)
	{
		((C_CSPlayer*)local)->m_nTickBase() = tickbase;
		curtime = tickbase * s_flTickInterval;
	}
	InvokeRunSimulation(this_, curtime, iCommandNumber, pCmd, local);
}

void TickbaseSystem::OnPredictionUpdate(void* prediction, void*, int startframe, bool validframe, int incoming_acknowledged, int outgoing_command) {
	typedef void(__thiscall* PredictionUpdateFn_t)(void*, int, bool, int, int);
	PredictionUpdateFn_t fn = (PredictionUpdateFn_t)Hooked::PredictionUpdateDetor.m_pOldFunction;
	fn(prediction, startframe, validframe, incoming_acknowledged, outgoing_command);

	if (s_bInMove && g_pLocal) {
		((C_CSPlayer*)g_pLocal)->m_nTickBase() = s_iMoveTickBase;
	}

	if (g_pLocal) {
		for (size_t i = 0; i < g_iTickbaseShifts.size(); i++) {
			const auto& elem = g_iTickbaseShifts[i];

			if (elem.cmdnum == (outgoing_command + 1)) {
				((C_CSPlayer*)g_pLocal)->m_nTickBase() = elem.tickbase;
				break;
			}
		}
	}
}
