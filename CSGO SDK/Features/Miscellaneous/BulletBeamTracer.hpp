#pragma once
#include "../../SDK/sdk.hpp"

class __declspec(novtable) IBulletBeamTracer : public NonCopyable {
public:
	struct BulletImpactInfo
	{
		float m_flExpTime;
		Vector m_vecStartPos;
		Vector m_vecHitPos;
		Color m_cColor;
		int m_nIndex;
		int m_nTickbase; // local impacts: the shot's serial (see NoteLocalShot), so one bullet's impacts group; -1 for others
		bool ignore[64];
		bool m_bBeamCreated = false; // beam type: one beam per impact, living out the impact's second
	};

	static Encrypted_t<IBulletBeamTracer> Get();
	virtual void Main() = NULL;
	virtual void PushBeamInfo(BulletImpactInfo beam_info) = NULL;
	// Our own beams start where we shot from, not where we stand when the server's impact arrives a round trip
	// later (at 190 ms a peek-and-retreat drew the beam out of cover).
	virtual void NoteLocalEye(const Vector& eye) = NULL;  // once per command: the eye a shot would leave from
	virtual void NoteLocalShot() = NULL;                  // the server's weapon_fire for us: the next impacts are a new bullet
	virtual void PushLocalImpact(const Vector& hit) = NULL;
protected:
	IBulletBeamTracer() { };
	virtual ~IBulletBeamTracer() { };
};
