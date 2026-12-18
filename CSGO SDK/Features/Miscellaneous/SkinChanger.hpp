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
protected:
	ISkinChanger() { };
	virtual ~ISkinChanger() { };
};
