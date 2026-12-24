#pragma once
#include "ServerPoseMath.hpp"

class C_CSPlayer;
class CCSGOPlayerAnimState;
class CUserCmd;
struct SentPacket;

// A second run of our own legs, as the server animates them. While we land, un-duck or sit crouched it pulls our eye
// toward the head of that pose and shoots from there, and our client's copy can't tell where that is: every snapshot puts
// the server's legs of a round trip ago over it, and which landing animation plays only the server picks. This run keeps
// its own layers and anim state, picks the landing by the server's rule, and is held against what the server networks for
// each packet: nothing aims with it until the last few landing answers agreed (Trusted)
namespace ServerPose {
	void OnCommand(C_CSPlayer* local, bool fired);                // every command once predicted, before Update
	void Update(C_CSPlayer* local, const CUserCmd& cmd);          // a packet's first command: the one the server animates
	void OnSetUpMovement(CCSGOPlayerAnimState* state);            // inside Update: what only the server's own code does
	void OnSnapshotStart();                                       // FRAME_NET_UPDATE_START
	void OnSnapshotRead();                                        // FRAME_NET_UPDATE_POSTDATAUPDATE_START
	void OnAnswer(const SentPacket& packet);                      // the snapshot that answers it

	ServerPoseMath::Legs Current(); // for the packet about to go
	float EyeHeight(C_CSPlayer* local, int headBone, float unpulled); // above our origin, for this command's shot
	int Agreed();                   // landing answers in a row that matched
	bool Trusted();

	int DirectionKeys(C_CSPlayer* local, const CUserCmd& cmd); // the direction keys the server gets to see
}
