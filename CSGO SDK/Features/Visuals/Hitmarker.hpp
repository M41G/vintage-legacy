#pragma once
#include "../../SDK/sdk.hpp"
#include <mutex>

namespace Hitmarkers {
	// for world hitmarkers
	struct Hitmarkers_t {
		float m_flTime = 0.0f;
		float m_flAlpha = 0.0f;
		float m_flDamage = 0.0f;

		float m_flRandomRotation = 0.0f;
		float m_flRandomEnlargement = 0.0f;

		Color m_uColor = { };

		float m_flPosX = std::numeric_limits<float>::min();
		float m_flPosY = std::numeric_limits<float>::min();
		float m_flPosZ = std::numeric_limits<float>::min();
	};
	extern std::vector<Hitmarkers_t> m_vecWorldHitmarkers;
	// Present draws (and erases) on the render thread while hits are added on the main thread
	inline std::mutex m_hitmarkerLock;


	// Each world marker carries its own damage number (m_flDamage, m_uColor). The position comes from the hit
	// report and the damage from player_hurt, in either order: whichever arrives second completes the pair.
	// Before, one number was shared, so two double tap hits showed a single figure.
	struct PendingDamage { float time; float damage; Color color; };
	inline std::vector<PendingDamage> m_pendingDamage; // under m_hitmarkerLock
	constexpr float PAIR_WINDOW = 0.25f;                // seconds apart the two halves of one hit may arrive
	void AddDamage(int damage, Color color);

	void AddWorldHitmarker(float flPosX = -1.f, float flPosY = -1.f, float flPosZ = -1.f);

	// for screen hitmarkers
	inline float m_flMarkerAlpha;
	inline float m_flRandomRotation;
	inline float m_flRandomEnlargement;
	inline bool m_bFirstMarker;
	inline Color m_uMarkerColor;
	void AddScreenHitmarker(Color uColor);

	void RenderWorldHitmarkers();
	void RenderScreenHitmarkers();
	void RenderHitmarkers();
}