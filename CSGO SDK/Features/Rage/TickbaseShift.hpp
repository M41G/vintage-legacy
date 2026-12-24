#pragma once
#include "CommandLimit.hpp"
#include "../Miscellaneous/ServerPoseMath.hpp"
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

	// The commands right after a release. Skipped extras spend none of the server's command credit, so it is still full:
	// choke now and the server runs our last command again every tick, and the shot leaves 27 to 35 units from where we
	// aimed (logs 2026-12-20, three second shots with retrack peek). So nothing chokes on purpose in here
	// (after traceShotCommand too: a reconnect starts the command numbers over, and an old window must not hold for minutes)
	// shortcut: the credit stays full past the window. The peek chokes ask it (CommandCredit::RoomToChoke); fake lag's
	// first long choke with double tap switched off doesn't, and still repeats once: only that choke empties it. With Hide
	// shots on no long choke comes: double tap switched off after a shot, before it recharged, leaves every on-peek choke at
	// 1 command until the next life or a handed-back charge
	bool JustReleased(int command) const { return command > traceShotCommand && command <= traceUntilCommand; }

	Engine::CommandCredit server; // what the server can still run of ours, for the shot report; a new life starts it over
};
inline DoubleTap_t g_DoubleTap;

// the last command that fired and was choked (0: none). Fake lag then kept choking to the end of its cycle and the shot
// reached the server up to 14 ticks late (logs: "server answered 235-267 ms", latency 16 ms): an enemy shooting in that
// window fired first. Movement sends the next command, before the anti-aim picks its angle for a send
inline int g_chokedShotCommand = 0;

// the last sent packets: their last command and when they went out (realtime), so the shot report can tell how long a
// shot waited on our side before the server could see it
// The rest is the shot report's "origin:" line: what we predicted on that command and what the server had there
struct SentPacket {
	int command = 0;
	float time = 0.f;
	int commands = 0;      // it carried
	float sinceLast = 0.f; // seconds after the packet before it
	Engine::CommandCredit server; // the server's estimated credit as it went out, and the movement it held until then
	Vector origin, velocity;
	ServerPoseMath::Legs legs; // as our own run had them (ServerPose), held against the server's in that snapshot
	int tickbase = 0; // our predicted one, on its last command
	bool answered = false; // a snapshot acknowledged exactly this command (FrameStageNotify)
	float answeredAt = 0.f; // realtime
	Vector error;          // the server's origin in it minus ours
	float modifier = 1.f;  // and its velocity modifier: under 1, a hit is slowing us
};
inline SentPacket g_sentPackets[64];
inline int g_sentPacketNext = 0;
inline float g_lastSendTime = 0.f; // charge commands too, which g_sentPackets leaves out

// the last hits on us, as they reached us (realtime)
struct HitOnUs { float time = 0.f; int damage = 0; };
inline HitOnUs g_hitsOnUs[4];
inline int g_hitsOnUsNext = 0;

// one [doubletap] trace line to the console and log.doubletap; only with Misc > Resolver debug log on
void DoubleTapLog(const char* format, ...);
void HideShotsLog(const char* format, ...);
