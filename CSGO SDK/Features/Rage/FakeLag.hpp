#pragma once
#include "../../SDK/sdk.hpp"

namespace Interfaces
{
	class __declspec(novtable) FakeLag : public NonCopyable {
	public:
		static Encrypted_t<FakeLag> Get();
		virtual void Main(bool* bSendPacket, Encrypted_t<CUserCmd> cmd) = 0;
		virtual int GetFakelagChoke() const = 0;
		virtual int GetMaxFakelagChoke() const = 0;
		virtual bool IsPeeking(Encrypted_t<CUserCmd> cmd) = 0;
		// the nearest threat can hit our head or chest now or 2 ticks ahead (auto fake walk)
		virtual bool Exposed() = 0;
		virtual void EndCycle() = 0; // a send fake lag did not decide ended its cycle: drop its trigger latch
	protected:
		FakeLag() { };
		virtual ~FakeLag() {
		}
	};

	inline int g_peekStartCommand = 0; // the last command an on-peek choke began on
	// the shot log's "peek:" line, for a shot at `target` on `command`: could they hit us at the last spot we sent, and did an
	// on-peek choke cover the way from there
	void DescribePeek(C_CSPlayer* target, int command, char* note, size_t size);
}
