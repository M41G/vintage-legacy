#pragma once
#include "../../SDK/sdk.hpp"

class __declspec(novtable) IExtendedEsp : public NonCopyable {
public:
	static Encrypted_t<IExtendedEsp> Get();
	virtual void Start() = NULL;
	virtual void Finish() = NULL;
	// between Start and Finish: this player is dormant and only shown because we just heard them (Start clears
	// their dormant flag for the paint, so IsDormant() reads false then)
	virtual bool Heard(int index) const = NULL;
protected:
	IExtendedEsp() {

	}

	virtual ~IExtendedEsp() {

	}
};