#include "../Hooked.hpp"
#include "../../SDK/Displacement.hpp"
#include "../../Features/Rage/TickbaseShift.hpp"
#include "../../Features/Miscellaneous/Movement.hpp"

void WriteUsercmdD(bf_write* buf, CUserCmd* incmd, CUserCmd* outcmd) {
	__asm
	{
		mov     ecx, buf
		mov     edx, incmd
		push    outcmd
		call    Engine::Displacement.Function.m_WriteUsercmd
		add     esp, 4
	}
}

// IBaseClientDLL slot 23 (verified in the 1.36.2.9 client.dll: it forwards to CInput::WriteUsercmdDeltaToBuffer).
// The engine calls it once per command in a move message; the first call has from == -1.
bool __fastcall Hooked::WriteUsercmdDeltaToBuffer(void* ECX, void* EDX, int nSlot, void* buffer, int o_from, int o_to, bool isnewcommand) {
	static bool messageWritten = false;

	if (o_from == -1)
		messageWritten = false;

	// this message was written in full on its first call
	if (messageWritten)
		return true;

	if (o_from != -1 || g_DoubleTap.shiftAmount <= 0)
		return oWriteUsercmdDeltaToBuffer(ECX, nSlot, buffer, o_from, o_to, isnewcommand);

	// CCLCMsg_Move: the bit buffer sits 0x3C into the message, after the two command counts
	int* backupCommands = (int*)((uintptr_t)buffer - 0x30);
	int* newCommands = (int*)((uintptr_t)buffer - 0x2C);

	const int realCommands = *newCommands;
	const int requested = g_DoubleTap.shiftAmount;
	const int backupBefore = *backupCommands;
	const int newestCommand = Interfaces::m_pClientState->m_nLastOutgoingCommand() + Interfaces::m_pClientState->m_nChokedCommands() + 1;
	// the extras are copies of it: without it none get written, so none may be counted
	CUserCmd* newest = Interfaces::m_pInput->GetUserCmd(nSlot, newestCommand);

	// the server's measured limit, not the default 16: on a 12-command server a full shift went over and was cut (audit)
	// (never a negative bound: a limit measured down under the commands already choked made the shift negative)
	const int shift = newest ? std::clamp(g_DoubleTap.shiftAmount, 0, (std::max)(0, Engine::g_serverCommandLimit - realCommands)) : 0;
	g_DoubleTap.shiftAmount = 0;

	*backupCommands = 0;
	*newCommands = realCommands + shift;

	// the real commands, as the engine would have written them
	int from = -1;
	for (int to = newestCommand - realCommands + 1; to <= newestCommand; ++to) {
		if (!oWriteUsercmdDeltaToBuffer(ECX, nSlot, buffer, from, to, true))
			return false;
		from = to;
	}
	messageWritten = true;

	// a shift's one-off modes are spent here even when no extras went out, or a later double tap ran with them
	const bool fastThrow = g_DoubleTap.fastThrow;
	g_DoubleTap.fastThrow = false;
	if (shift <= 0)
		return true;

	// doubletap: the server's tickbase lands `shift` ticks past what we predicted; pin the next
	// command's tickbase to that so CanShoot sees the jump right away. Teleport: the extras run, and
	// the server clock-corrects the tickbase back to its own clock, so pinning would put prediction
	// `shift` ticks ahead and rubber-band us
	// air jump runs its extras like a teleport
	const bool handBack = g_DoubleTap.handBack;
	const int handBackJump = handBack ? g_DoubleTap.handBackJump : 0;
	g_DoubleTap.handBackJump = 0;
	const bool runExtras = g_DoubleTap.teleport || g_DoubleTap.airJump || handBack || fastThrow;
	const bool airJump = g_DoubleTap.airJump;
	g_DoubleTap.airJump = false;
	g_DoubleTap.handBack = false;
	const int nextTickbase = g_DoubleTap.shotTickbase + (newestCommand - g_DoubleTap.shotCommand) + 1 + (runExtras ? 0 : shift);
	if (!runExtras)
		g_TickbaseController.g_iTickbaseShifts.emplace_back(newestCommand + 1, nextTickbase);

	g_DoubleTap.checkPending = true;
	g_DoubleTap.checkAirJump = airJump;
	g_DoubleTap.checkRan = runExtras;
	g_DoubleTap.checkCommand = newestCommand + 1;
	g_DoubleTap.checkTickbase = nextTickbase;

	DoubleTapLog("SHIFT packet: %d real + %d extra commands (asked %d, cap %d), backup %d -> 0, newest cmd %d, extras %s; "
		"%s tickbase %d for cmd %d (shot tickbase %d on cmd %d)", realCommands, shift, requested, DoubleTap_t::MAX_NEW_COMMANDS,
		backupBefore, newestCommand, g_DoubleTap.idealTick ? "run (ideal tick, toward peek start)" : fastThrow ? "run (fast throw, throw buttons held, no input)" : handBack ? "run (hand-back, no input)" : airJump ? "run (air jump, jump every other one)" : g_DoubleTap.teleport ? "run (teleport, our movement)" : "tick_count in the future (counted, skipped)",
		runExtras ? "expect" : "pinned", nextTickbase, newestCommand + 1, g_DoubleTap.shotTickbase, g_DoubleTap.shotCommand);
	if (shift < requested)
		DoubleTapLog("  %d of the charge lost: %d real commands left room for only %d extras", requested - shift, realCommands, shift);

	// the extra commands: the newest one again, minus anything that acts
	CUserCmd fromCmd = *newest;
	CUserCmd toCmd = *newest;
	// fast throw keeps the throw buttons: a release in the extras would throw the grenade there
	toCmd.buttons &= ~((fastThrow ? 0 : IN_ATTACK | IN_ATTACK2) | IN_USE | IN_JUMP | IN_RELOAD);

	// The server's DetermineSimulationTicks counts every command in the message (numcmds) and
	// shifts the timebase by that much, but RunCommand skips any command whose tick_count is past
	// tickcount + sv_max_usercmd_future_ticks. So a doubletap only needs the fakes COUNTED, not run:
	// push their tick_count far ahead and the tickbase jumps without replaying our movement.
	// Teleport is the exception: it WANTS the fakes to run, carrying our own movement forward.
	// well past the limit (the reference uses +200): the server's tick runs our ping ahead of tick_count, so +2 let
	// the first ~5 fakes run at 190 ms (phantom movement, tickbase off the pinned value)
	const int futureSkip = g_Vars.sv_max_usercmd_future_ticks->GetInt() + 200;

	// skipped extras: the last one is the command the server repeats while it waits for our next packet, movement included
	if (!runExtras || handBack || fastThrow) { // fast throw stands on the lineup's spot: its extras only run the slide
		toCmd.forwardmove = toCmd.sidemove = 0.f;
	}
	else {
		// ideal tick releases on the shot command itself: copied as is, every extra would run with the aimbot's
		// angles and, moving, update our LBY to face the enemy. They carry our anti-aim's last real instead
		// (RegularAngles is the shot command's own angles when nothing was choked before it)
		if (g_DoubleTap.idealTick)
		{
			// the anti-aim's last real, once it has recorded one (zero angles: it hasn't run yet this session)
			const QAngle& real = g_Vars.globals.m_angLastReal;
			const bool haveReal = g_Vars.antiaim.enabled && (real.x != 0.f || real.y != 0.f);
			toCmd.viewangles = haveReal ? real : g_Vars.globals.RegularAngles;
		}
		toCmd.forwardmove = g_DoubleTap.inputForward;
		toCmd.sidemove = g_DoubleTap.inputSide;
		RotateMovement(&toCmd, g_DoubleTap.inputAngles, toCmd.viewangles);
	}

	for (int i = 0; i < shift; ++i) {
		// ideal tick: stop pushing once friction alone carries us to the peek spot
		if (g_DoubleTap.idealTick && i == g_DoubleTap.idealPushTicks)
			toCmd.forwardmove = toCmd.sidemove = 0.f;
		++toCmd.command_number;
		// ideal tick: the last extra is what gets networked, and all of them carrying the real showed it to everyone
		// until the next packet. It ends on the fake, as any other packet does
		if (g_DoubleTap.idealTick && i == shift - 1 && g_Vars.antiaim.enabled
			&& (g_Vars.globals.m_FakeAngles.x != 0.f || g_Vars.globals.m_FakeAngles.y != 0.f)) {
			toCmd.viewangles = g_Vars.globals.m_FakeAngles;
			if (i < g_DoubleTap.idealPushTicks) { // still pushing toward the peek spot: the same push under the new view
				toCmd.forwardmove = g_DoubleTap.inputForward;
				toCmd.sidemove = g_DoubleTap.inputSide;
				RotateMovement(&toCmd, g_DoubleTap.inputAngles, toCmd.viewangles);
			}
		}
		// teleport: the shot's own tick, so all run (+1 per extra would pass sv_max_usercmd_future_ticks
		// after ~8 and the rest get skipped). doubletap: far future (counted, skipped, no movement)
		toCmd.tick_count = runExtras ? newest->tick_count : newest->tick_count + futureSkip + i;
		// a held button never jumps twice: alternate it, so we jump the tick we land or the one after
		if (airJump)
			toCmd.buttons = (i % 2 == 0) ? (toCmd.buttons | IN_JUMP) : (toCmd.buttons & ~IN_JUMP);
		// hand-back while bunny hopping: jump on the extra that starts on the ground, then every other one after it
		// in case the landing came a tick late (a held button never jumps twice)
		if (handBackJump > 0) {
			const int sinceLanding = i + 1 - handBackJump;
			toCmd.buttons = (sinceLanding >= 0 && sinceLanding % 2 == 0) ? (toCmd.buttons | IN_JUMP) : (toCmd.buttons & ~IN_JUMP);
		}
		WriteUsercmdD((bf_write*)buffer, &toCmd, &fromCmd);
		fromCmd = toCmd;
	}

	if (runExtras)
		g_DoubleTap.server.Spend(shift);
	g_DoubleTap.server.forward = toCmd.forwardmove;
	g_DoubleTap.server.side = toCmd.sidemove;
	return true;
}
