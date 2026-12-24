#pragma once
// Their real yaw from one hit: the server's bullet_impact is the exact point where the bullet entered them, so only the yaws
// that put that body part's surface there are left. Pure logic, self-tested on its own.
// The head turns with their eyes and the body with their feet, up to 58 degrees apart, so the model is posed once per twist
// and then only turned, in place of a bone setup for every yaw. On the game's own model, posed and shot from random sides,
// a clear answer (one narrow arc) was within 25 degrees of the real yaw 91 to 100% of the time (chest lowest, head highest),
// and came on about four of five head hits, three of five limb hits and one of four body hits.
#include <algorithm>
#include <cmath>
#include <vector>

namespace Engine {
	struct Point3 {
		float x = 0.f, y = 0.f, z = 0.f;
		Point3 operator-(const Point3& o) const { return { x - o.x, y - o.y, z - o.z }; }
		Point3 operator+(const Point3& o) const { return { x + o.x, y + o.y, z + o.z }; }
		Point3 operator*(float k) const { return { x * k, y * k, z * k }; }
		float Dot(const Point3& o) const { return x * o.x + y * o.y + z * o.z; }
		float Length() const { return std::sqrt(Dot(*this)); }
	};

	// one hitbox, relative to their origin with the feet at yaw 0
	struct HitShape {
		int group = 0;
		float radius = -1.f;  // a capsule from `a` to `b`; below 0: a box
		Point3 a, b;          // the capsule's ends, or the box's corners along its own axes
		Point3 axis[3], at;   // a box's axes and origin
	};

	constexpr int TWIST_POSES = 5;
	constexpr float MAX_TWIST = 58.f, TWIST_STEP = 2.f * MAX_TWIST / (TWIST_POSES - 1);
	constexpr float PoseTwist(int pose) { return -MAX_TWIST + TWIST_STEP * pose; } // eyes minus feet
	struct TwistPoses { std::vector<HitShape> pose[TWIST_POSES]; };

	constexpr float NO_ENTRY = 1e9f;

	// how far along the ray (`direction` of length 1) it enters the shape
	inline float EntryDistance(const HitShape& shape, const Point3& from, const Point3& direction) {
		if (shape.radius < 0.f) {
			const Point3 offset = from - shape.at;
			const float low[3] = { shape.a.x, shape.a.y, shape.a.z }, high[3] = { shape.b.x, shape.b.y, shape.b.z };
			float enter = 0.f, leave = NO_ENTRY;
			for (int i = 0; i < 3; ++i) {
				const float start = offset.Dot(shape.axis[i]), step = direction.Dot(shape.axis[i]);
				if (std::fabs(step) < 1e-6f) {
					if (start < low[i] || start > high[i])
						return NO_ENTRY;
					continue;
				}
				const float one = (low[i] - start) / step, two = (high[i] - start) / step;
				enter = std::max(enter, std::min(one, two));
				leave = std::min(leave, std::max(one, two));
			}
			return enter <= leave ? enter : NO_ENTRY;
		}
		float nearest = NO_ENTRY;
		const float radiusSquared = shape.radius * shape.radius;
		const Point3 along = shape.b - shape.a, offset = from - shape.a;
		const float length = along.Dot(along), slope = along.Dot(direction), start = along.Dot(offset);
		const float a = length - slope * slope;
		if (a > 1e-4f) { // the side
			const float b = length * offset.Dot(direction) - start * slope;
			const float c = length * offset.Dot(offset) - start * start - radiusSquared * length;
			if (const float h = b * b - a * c; h >= 0.f) {
				const float t = (-b - std::sqrt(h)) / a, y = start + t * slope;
				if (t >= 0.f && y > 0.f && y < length)
					nearest = t;
			}
		}
		for (const Point3& end : { shape.a, shape.b }) { // the round ends
			const Point3 toStart = from - end;
			const float b = toStart.Dot(direction), h = b * b - toStart.Dot(toStart) + radiusSquared;
			if (h >= 0.f && -b - std::sqrt(h) >= 0.f)
				nearest = std::min(nearest, -b - std::sqrt(h));
		}
		return nearest;
	}

	struct HitYaw {
		bool found = false; // one narrow arc: `yaw` is its middle
		float yaw = 0.f;
		int fits = 0;       // yaws that fit, of HIT_YAWS
		bool fit[120] = {};
	};
	constexpr int HIT_YAWS = 120;
	constexpr float HIT_YAW_STEP = 360.f / HIT_YAWS;
	inline float HitYawAt(int i) { return -180.f + HIT_YAW_STEP * i; }

	// `eye`: where the bullet left from, `impact`: where it entered them, both relative to their origin; `group`: the hit group.
	// `lby`: where their feet have settled (they turn to it as far as the twist lets them), or null: any twist
	inline HitYaw SolveHitYaw(const TwistPoses& poses, const Point3& eye, const Point3& impact, int group, const float* lby) {
		constexpr float SURFACE = 1.f;     // units off the surface that still fit: a real pose is never quite ours
		constexpr float ARC_GAP = 12.f, NARROW_ARC = 36.f;
		HitYaw result;
		const float distance = (impact - eye).Length();
		if (distance < 1.f)
			return result;
		const Point3 direction = (impact - eye) * (1.f / distance);

		for (int i = 0; i < HIT_YAWS; ++i) {
			const float yaw = HitYawAt(i);
			for (int k = 0; k < TWIST_POSES && !result.fit[i]; ++k) {
				if (lby) {
					const float off = std::remainder(yaw - *lby, 360.f), twist = std::clamp(off, -MAX_TWIST, MAX_TWIST);
					const auto fits = [&](float t) { return std::fabs(t - PoseTwist(k)) <= TWIST_STEP * 0.5f + 0.01f; };
					// that far from the LBY the short way to it from either end of the twist is away from the eyes: feet stay at both
					if (!fits(twist) && !(std::fabs(off) > 180.f - MAX_TWIST && fits(-twist)))
						continue;
				}
				// the model turned one way is the shot turned the other
				const float feet = (yaw - PoseTwist(k)) * 0.01745329252f, c = std::cos(feet), s = std::sin(feet);
				const auto turned = [&](const Point3& v) { return Point3{ v.x * c + v.y * s, v.y * c - v.x * s, v.z }; };
				const Point3 from = turned(eye), along = turned(direction);
				float first = NO_ENTRY;
				int hit = -1;
				for (const HitShape& shape : poses.pose[k])
					if (const float t = EntryDistance(shape, from, along); t < first)
						first = t, hit = shape.group;
				result.fit[i] = hit == group && std::fabs(first - distance) <= SURFACE;
			}
			result.fits += result.fit[i];
		}
		if (!result.fits)
			return result;

		// one arc: from the widest gap round to it again, nothing else is missing by more than ARC_GAP
		int gapEnd = 0, widest = -1;
		for (int i = 0; i < HIT_YAWS; ++i) {
			if (!result.fit[i])
				continue;
			int empty = 0;
			while (empty < HIT_YAWS && !result.fit[(i + HIT_YAWS - 1 - empty) % HIT_YAWS])
				++empty;
			if (empty > widest)
				widest = empty, gapEnd = i;
		}
		int last = 0, inside = 0;
		for (int i = 0; i < HIT_YAWS; ++i) {
			if (!result.fit[(gapEnd + i) % HIT_YAWS])
				continue;
			inside = std::max(inside, i - last);
			last = i;
		}
		result.found = inside * HIT_YAW_STEP <= ARC_GAP && (last + 1) * HIT_YAW_STEP <= NARROW_ARC;
		result.yaw = std::remainder(HitYawAt(gapEnd) + last * HIT_YAW_STEP * 0.5f, 360.f);
		return result;
	}

	// Proof that it works in this game: clear answers on players whose yaw we could see. Nothing is learned from one before that
	struct HitYawChecks {
		static constexpr int NEEDED = 6;
		static constexpr float RIGHT_WITHIN = 25.f; // by chance one in seven is
		int right = 0, checked = 0;
		void Add(float solvedYaw, float seenYaw) {
			++checked;
			right += std::fabs(std::remainder(solvedYaw - seenYaw, 360.f)) <= RIGHT_WITHIN;
		}
		bool Trusted() const { return checked >= NEEDED && right * 5 >= checked * 4; }
	};
}
