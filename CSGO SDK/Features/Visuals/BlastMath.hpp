#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// blast damage after armor (armor ratio 0.5, as HE grenades and the bomb use)
inline float CSGO_Armor(float flDamage, int ArmorValue) {
	float flArmorRatio = 0.5f;
	float flArmorBonus = 0.5f;
	if (ArmorValue > 0) {
		float flNew = flDamage * flArmorRatio;
		float flArmor = (flDamage - flNew) * flArmorBonus;

		if (flArmor > static_cast<float>(ArmorValue)) {
			flArmor = static_cast<float>(ArmorValue) * (1.f / flArmorBonus);
			flNew = flDamage - flArmor;
		}

		flDamage = flNew;
	}
	return flDamage;
}

// HE damage before armor at a distance from the blast (the fitted falloff the throw prediction uses)
inline float HeDamage(float distance) {
	const float d = (distance - 25.f) / 140.f;
	return 105.f * std::exp(-d * d);
}

// how far from the blast an HE still deals `damage` before armor; the inverse of HeDamage
inline float HeRadiusFor(float damage) {
	return 25.f + 140.f * std::sqrt(std::log(105.f / damage));
}

struct Point2 { float x, y; };

// convex hull, counter-clockwise, no repeated end point (Andrew's monotone chain)
inline std::vector<Point2> ConvexHull(std::vector<Point2> points) {
	if (points.size() < 3)
		return points;
	std::sort(points.begin(), points.end(), [](const Point2& a, const Point2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
	const auto cross = [](const Point2& o, const Point2& a, const Point2& b) {
		return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
	};
	std::vector<Point2> hull(points.size() * 2);
	size_t k = 0;
	for (size_t i = 0; i < points.size(); ++i) {
		while (k >= 2 && cross(hull[k - 2], hull[k - 1], points[i]) <= 0.f)
			--k;
		hull[k++] = points[i];
	}
	for (size_t i = points.size() - 1, lower = k + 1; i-- > 0;) {
		while (k >= lower && cross(hull[k - 2], hull[k - 1], points[i]) <= 0.f)
			--k;
		hull[k++] = points[i];
	}
	hull.resize(k - 1);
	return hull;
}
