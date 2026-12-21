#pragma once
#include "CommandLimit.hpp"
#include "../../SDK/sdk.hpp"

struct TickbaseShift_t {
	TickbaseShift_t() = delete;
	TickbaseShift_t(int _cmdnum, int _tickbase);
	~TickbaseShift_t() = default;

	int cmdnum, tickbase;
};

class TickbaseSystem {
public:
	size_t s_nSpeed = 14;

	size_t s_nTickRate = 64;
	float s_flTickInterval = 1.f / (float)s_nTickRate;

	// an unreplicated convar: sv_clockcorrection_msecs
	float s_flClockCorrectionSeconds = 30.f / 1000.f;

	int s_iClockCorrectionTicks = (int)(s_flClockCorrectionSeconds * s_flTickInterval + 0.5f);
	int s_iNetBackup = 64;

	bool s_bFreshFrame = false;
	bool s_bAckedBuild = true;

	bool m_bSupressRecharge = false;

	float s_flTimeRequired = 0.4f;
	size_t s_nTicksRequired = (int)(s_flTimeRequired / s_flTickInterval + 0.5f);
	size_t s_nTicksDelay = 32u;

	bool s_bInMove = false;
	int s_iMoveTickBase = 0;
	size_t s_nTicksSinceUse = 0u;
	size_t s_nTicksSinceStarted = 0u;

	int s_iServerIdealTick = 0;
	bool s_bBuilding = false;

	int iCommandsToShift = 0;

	size_t s_nExtraProcessingTicks = 0;
	std::vector<TickbaseShift_t> g_iTickbaseShifts;

	bool IsTickcountValid(int nTick);

	void OnRunSimulation(void* this_, int iCommandNumber, CUserCmd* pCmd, size_t local);
	void OnPredictionUpdate(void* prediction, void*, int startframe, bool validframe, int incoming_acknowledged, int outgoing_command);
};

extern TickbaseSystem g_TickbaseController;

// Double tap, stage 1. Recharge: send commands the server drops (tick_count INT_MAX), so its
// tickbase falls one tick behind per command. Shift: on a shot, write that many extra commands
// into one move message; the server runs them all in one tick and its tickbase jumps forward.
struct DoubleTap_t {
	// sv_maxusrcmdprocessticks defaults to 16: room for the real command and one spare
	static constexpr int MAX_CHARGE = 14;
	// the charge to build on this server: less on one that runs fewer commands per packet (CommandLimit.hpp)
	static int ChargeLimit() { return (std::min)(MAX_CHARGE, Engine::MaxChoke()); }
	static constexpr int MAX_NEW_COMMANDS = 16;

	int charged = 0;      // ticks the server owes us
	int lastChargeCommand = 0; // newest dropped command: until the server acks it, our predicted origin runs ahead of where it holds us
	bool weaponOk = false; // held gun can use the charge (for the indicator)
	bool teleport = false; // slow gun: the charge moves us after the shot instead of a second shot
	bool idealTick = false; // teleport goes toward auto peek start instead of current movement
	bool airJump = false;   // the extras run our movement and press jump every other one: land and jump again
	bool handBack = false;  // double tap switched off while charged: the extras run with no input, so the server just catches up
	bool fastThrow = false; // nade helper: the extras run on the spot with the lineup's throw buttons held, for its strength slide
	int handBackJump = 0;   // hand-back while bunny hopping: the extra (1-based) that starts on the ground presses jump; 0 none
	int idealPushTicks = 0; // ideal tick: extras that push toward the spot; the rest coast so we stop on it

	// the player's own movement this tick, before auto stop or anti-aim touch the command;
	// teleport copies use it so the shift carries us where we were heading
	float inputForward = 0.f;
	float inputSide = 0.f;
	QAngle inputAngles;
	int shiftAmount = 0;  // set on the shot, consumed by the next move message

	// stage 2: the shot the charge was spent behind, so prediction can follow the server's jump
	int shotCommand = 0;
	int shotTickbase = 0;
	Vector shotOrigin; // teleport check: how far the server moved us

	// debug check: the tickbase the server should network once it has processed the shift
	bool checkPending = false;
	bool checkAirJump = false; // the shift being checked was an air jump
	bool checkRan = false;     // its extras ran (teleport, ideal tick, air jump); the weapon may have changed since
	int checkCommand = 0;
	int checkTickbase = 0;

	// trace state (Resolver debug log): when the charge began, why it last waited, and how long
	// after a shot every command is still traced
	float chargeStart = 0.f;
	int chargeStartTickbase = 0;
	const char* lastWait = nullptr;
	int traceShotCommand = 0;
	int traceUntilCommand = 0;
	bool followUp = false; // a fast gun's charged shot went out: its second shot is due inside the trace window
};
inline DoubleTap_t g_DoubleTap;

// the last command that fired and was choked (0: none). Fake lag then kept choking to the end of its cycle and the shot
// reached the server up to 14 ticks late (logs: "server answered 235-267 ms", latency 16 ms): an enemy shooting in that
// window fired first. Movement sends the next command, before the anti-aim picks its angle for a send
inline int g_chokedShotCommand = 0;

// the last sent packets: their last command and when they went out (realtime), so the shot report can tell how long a
// shot waited on our side before the server could see it
struct SentPacket { int command = 0; float time = 0.f; };
inline SentPacket g_sentPackets[64];
inline int g_sentPacketNext = 0;

// one [doubletap] trace line to the console and log.doubletap; only with Misc > Resolver debug log on
void DoubleTapLog(const char* format, ...);
void HideShotsLog(const char* format, ...);
