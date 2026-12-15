#pragma once
#include "../../SDK/sdk.hpp"

class __declspec(novtable) IAutoBuy : public NonCopyable {
public:
	static Encrypted_t<IAutoBuy> Get();
	virtual void Main() = NULL;  // round start: open the buying window
	virtual void Think() = NULL; // every tick: buy what's still missing while the window is open
protected:
	IAutoBuy() {

	}
	virtual ~IAutoBuy() {

	}
};
