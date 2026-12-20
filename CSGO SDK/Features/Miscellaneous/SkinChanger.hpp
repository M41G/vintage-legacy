#pragma once
#include "../../SDK/sdk.hpp"

class __declspec(novtable) ISkinChanger : public NonCopyable {
public:
	static ISkinChanger* Get();
	virtual void Create() = NULL;
	virtual void Destroy() = NULL;
	virtual void OnNetworkUpdate(bool start = true) = NULL;
	// Every frame: at render start it notes where we look; after the network update, for a moment after a skin
	// change, it puts that view back if the full update moved it (to the angle the server holds: our anti-aim's)
	virtual void HoldView(bool renderStart) = NULL;
	// We killed `victim` (entity index) with `weapon` (the event's name, "ssg08"): count it on the held weapon's StatTrak
	// if that's the weapon and it has one (client-side only)
	virtual void OnKill(const char* weapon, int victim) = NULL;
	// After the whole network update: the repaints of changed and newly skinned weapons, and StatTrak counters
	virtual void OnNetUpdateEnd() = NULL;
	// Not connected: drops the last server's pending work
	virtual void Reset() = NULL;
	// Our glove on the third-person model: at render start it shows the glove in thirdperson and hides the player
	// model's own gloves for the frame; at render end it gives the player model its value back
	virtual void ThirdPersonGloves(bool renderStart) = NULL;
	// Unloading, on the game's thread: our client-only gloves go, or they stay in the game until the map changes
	virtual void ReleaseGloves() = NULL;
protected:
	ISkinChanger() { };
	virtual ~ISkinChanger() { };
};
