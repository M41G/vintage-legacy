#include "BulletBeamTracer.hpp"
#include "../../source.hpp"
#include "../../SDK/CVariables.hpp"
#include "../../SDK/Classes/Player.hpp"
#include "../../SDK/Classes/weapon.hpp"
#include "../Rage/ShotInformation.hpp"

class CBulletBeamTracer : public IBulletBeamTracer {
public:
	void Main() override;
	void PushBeamInfo(BulletImpactInfo beam_info) override;
	void NoteLocalEye(const Vector& eye) override;
	void NoteLocalShot() override { ++m_shotSerial; }
	void PushLocalImpact(const Vector& hit) override;
private:
	void DrawBeam();
	std::vector<BulletImpactInfo> bulletImpactInfo;

	struct EyeSample { float time; Vector eye; bool shotgun; };
	static constexpr int EYE_SAMPLES = 128; // two seconds of commands: more than any round trip we play at
	EyeSample m_eyes[EYE_SAMPLES] = { };
	int m_eyeHead = 0;
	int m_shotSerial = 0;
};

Encrypted_t<IBulletBeamTracer> IBulletBeamTracer::Get() {
	static CBulletBeamTracer instance;
	return &instance;
}

void CBulletBeamTracer::Main() {
	DrawBeam();
}

void CBulletBeamTracer::PushBeamInfo(BulletImpactInfo beam_info) {
	bulletImpactInfo.emplace_back(beam_info);
}

void CBulletBeamTracer::NoteLocalEye(const Vector& eye) {
	m_eyeHead = (m_eyeHead + 1) % EYE_SAMPLES;
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	auto* gun = local ? (C_WeaponCSBaseGun*)local->m_hActiveWeapon().Get() : nullptr;
	const bool shotgun = gun && gun->GetCSWeaponData().IsValid()
		&& gun->GetCSWeaponData()->m_iWeaponType == WEAPONTYPE_SHOTGUN;
	m_eyes[m_eyeHead] = { Interfaces::m_pGlobalVars->realtime, eye, shotgun };
}

void CBulletBeamTracer::PushLocalImpact(const Vector& hit) {
	C_CSPlayer* local = C_CSPlayer::GetLocalPlayer();
	if (!local)
		return;

	// the impact reaches us one round trip after the command that fired it: the eye sample from then
	auto channel = Interfaces::m_pEngine->GetNetChannelInfo();
	const float shotTime = Interfaces::m_pGlobalVars->realtime
		- (channel ? channel->GetLatency(FLOW_OUTGOING) + channel->GetLatency(FLOW_INCOMING) : 0.f);
	Vector eye = local->GetEyePosition();
	bool shotgun = false;
	for (int back = 0; back < EYE_SAMPLES; ++back) {
		const EyeSample& sample = m_eyes[(m_eyeHead - back + EYE_SAMPLES) % EYE_SAMPLES];
		if (sample.time <= 0.f)
			break; // never filled
		eye = sample.eye;
		shotgun = sample.shotgun;
		if (sample.time <= shotTime)
			break;
	}
	// all of a shotgun's pellets come under one weapon_fire: a serial each, or only the last one's tracer stays
	if (shotgun)
		++m_shotSerial;
	bulletImpactInfo.push_back({ Interfaces::m_pGlobalVars->curtime, eye, hit, Color(), local->EntIndex(), m_shotSerial });
}

const unsigned short INVALID_STRING_INDEX = (unsigned short)-1;
bool PrecacheModel(const char* szModelName)
{
	INetworkStringTable* m_pModelPrecacheTable = Interfaces::g_pClientStringTableContainer->FindTable("modelprecache");

	if (m_pModelPrecacheTable)
	{
		Interfaces::m_pModelInfo->FindOrLoadModel(szModelName);
		int idx = m_pModelPrecacheTable->AddString(false, szModelName);
		if (idx == INVALID_STRING_INDEX)
			return false;
	}
	return true;
}

void CBulletBeamTracer::DrawBeam() {
	C_CSPlayer* LocalPlayer = C_CSPlayer::GetLocalPlayer();
	if (!LocalPlayer || LocalPlayer->IsDead())
		return;

	float time = Interfaces::m_pGlobalVars->curtime;
	// A bullet reports every surface it passes: of our own shots only each one's last impact stays (same shot
	// serial as the next entry = not the last). Expired ones go too. The index only moves on when nothing was
	// erased: the old loop erased and stepped, skipping an entry and reading the one it had just removed.
	for (size_t i = 0; i < bulletImpactInfo.size();) {
		const auto& tr = bulletImpactInfo[i];
		const bool passedThrough = tr.m_nIndex == LocalPlayer->EntIndex() && i + 1 < bulletImpactInfo.size()
			&& tr.m_nTickbase == bulletImpactInfo[i + 1].m_nTickbase;
		if (passedThrough || time - tr.m_flExpTime > 1.0f || time < tr.m_flExpTime - 5.0f) // last: an older map's clock
			bulletImpactInfo.erase(bulletImpactInfo.begin() + i);
		else
			++i;
	}

	if (!bulletImpactInfo.empty()) {
		for (auto& it : bulletImpactInfo) {
			float delta = time - it.m_flExpTime;
			Color col = it.m_nIndex == LocalPlayer->EntIndex()
				? g_Vars.esp.beam_color.ToRegularColor()
				: Color(255, 15, 46);
			col.SetAlpha(static_cast<int>(col.a() * std::max(0.f, 1.0f - delta)));
			Vector2D w2s_start, w2s_end;
			bool a = WorldToScreen(it.m_vecStartPos, w2s_start);
			bool b = WorldToScreen(it.m_vecHitPos, w2s_end);

			switch (g_Vars.esp.beam_type) {
			case 0:
				if (a && b)
					Render::Engine::Line(w2s_start, w2s_end, col);
				break;
			case 1:
				// once per impact: this runs twice a frame, and a fresh 0.09 s beam each time drained the beam pool
				if (it.m_bBeamCreated || !PrecacheModel(XorStr("materials/sprites/laserbeam.vmt"))) {
					break;
				}
				it.m_bBeamCreated = true;

				BeamInfo_t beam_info;

				beam_info.m_nType = 0;
				beam_info.m_pszModelName = XorStr("materials/sprites/laserbeam.vmt");
				beam_info.m_nModelIndex = Interfaces::m_pModelInfo->GetModelIndex(XorStr("materials/sprites/laserbeam.vmt"));
				beam_info.m_flHaloScale = 0.0f;
				beam_info.m_flLife = std::max(1.0f - delta, 0.05f);
				beam_info.m_flWidth = .6f;
				beam_info.m_flEndWidth = .75f;
				beam_info.m_flFadeLength = 3.0f;
				beam_info.m_flAmplitude = 0.f;
				beam_info.m_flBrightness = col.a() * 0.8f;
				beam_info.m_flSpeed = 1.f;
				beam_info.m_nStartFrame = 1;
				beam_info.m_flFrameRate = 60;
				beam_info.m_flRed = col.r();
				beam_info.m_flGreen = col.g();
				beam_info.m_flBlue = col.b();
				beam_info.m_nSegments = 4;
				beam_info.m_bRenderable = true;
				beam_info.m_nFlags = 0;

				beam_info.m_vecStart = it.m_vecStartPos;
				beam_info.m_vecEnd = it.m_vecHitPos;

				Beam_t* beam = Interfaces::m_pRenderBeams->CreateBeamPoints(beam_info);

				if (beam) {
					Interfaces::m_pRenderBeams->DrawBeam(beam);
				}

				break;
			}
		}
	}
}
