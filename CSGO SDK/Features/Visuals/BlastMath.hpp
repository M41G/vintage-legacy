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

// one value per direction all the way round, each eased toward its neighbours, `passes` times
inline void SmoothRing(std::vector<float>& values, int passes) {
	const int count = int(values.size());
	for (int pass = 0; pass < passes; ++pass) {
		std::vector<float> smoothed(count);
		for (int i = 0; i < count; ++i)
			smoothed[i] = values[(i + count - 1) % count] * 0.25f + values[i] * 0.5f + values[(i + 1) % count] * 0.25f;
		values.swap(smoothed);
	}
}

// The outline of a set of discs (a fire's flames, each reaching `radius`) as seen from `middle`: one distance per
// direction, `directions` of them evenly round the circle, the first along +x, counter-clockwise. Each is how far
// the furthest disc reaches that way, never under half a radius; the ring is then averaged with its neighbours
// `passes` times, which rounds off the notches where two discs meet. Unlike a convex hull it follows a bent fire
// inward instead of bridging it. `owners`, when given, gets the disc that set each direction (-1 for none).
inline std::vector<float> BlobOutline(const std::vector<Point2>& discs, Point2 middle, float radius, int directions, int passes,
	std::vector<int>* owners = nullptr) {
	constexpr float TWO_PI = 6.28318530718f;
	std::vector<float> reach(directions, radius * 0.5f);
	if (owners)
		owners->assign(directions, -1);
	for (int direction = 0; direction < directions; ++direction) {
		const float angle = TWO_PI * direction / directions, dx = std::cos(angle), dy = std::sin(angle);
		for (size_t disc = 0; disc < discs.size(); ++disc) {
			// where the ray from the middle leaves this disc: the far root of |middle + t * d - disc| = radius
			const float toX = discs[disc].x - middle.x, toY = discs[disc].y - middle.y;
			const float along = toX * dx + toY * dy;
			const float inside = along * along - (toX * toX + toY * toY - radius * radius);
			if (inside < 0.f)
				continue;
			const float exit = along + std::sqrt(inside);
			if (exit > reach[direction]) {
				reach[direction] = exit;
				if (owners)
					(*owners)[direction] = int(disc);
			}
		}
	}
	SmoothRing(reach, passes);
	return reach;
}
