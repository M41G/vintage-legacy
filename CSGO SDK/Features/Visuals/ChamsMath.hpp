#pragma once
#include <algorithm>
#include <cmath>

// The chams layers' maths, apart from the game so it can be tested alone
namespace ChamsMath {
	inline float Radians(float degrees) { return degrees * 3.14159265f / 180.0f; }

	// 0 up to, never at, 1: the scroll stays this small however long the game runs, so it keeps its precision
	inline float Wrap(float value) {
		const float wrapped = value - std::floor(value);
		return wrapped < 1.0f ? wrapped : 0.0f; // a tiny negative rounds up to 1
	}

	struct ScrollOffset { float u = 0.0f, v = 0.0f; };

	// moves the picture `speed` repeats a second along `direction`, a turn on the model: the picture itself is turned by
	// `angle`, and moves against its offset. Added up per frame, so changing any of them never jumps
	inline void Scroll(ScrollOffset& offset, float direction, float angle, float speed, float seconds) {
		const float turn = Radians(direction + angle);
		offset.u = Wrap(offset.u - std::cos(turn) * speed * seconds);
		offset.v = Wrap(offset.v - std::sin(turn) * speed * seconds);
	}

	// for a picture that repeats along v only: the turn, of the two along it, nearer the one asked for
	inline float LengthwiseTurn(float direction, float angle) { return std::sin(Radians(direction + angle)) < -0.001f ? 270.0f : 90.0f; }

	// $basetexturetransform: scaled (repeats) and turned about the texture's centre, then scrolled
	inline void TextureTransform(float (&m)[4][4], float scale, float angle, const ScrollOffset& scroll) {
		const float c = std::cos(Radians(angle)) * scale, s = std::sin(Radians(angle)) * scale;
		const float rows[4][4] = {
			{ c,   -s,   0.0f, 0.5f - 0.5f * (c - s) + scroll.u },
			{ s,    c,   0.0f, 0.5f - 0.5f * (s + c) + scroll.v },
			{ 0.0f, 0.0f, 1.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 1.0f },
		};
		std::copy(&rows[0][0], &rows[0][0] + 16, &m[0][0]);
	}

	// Glow strength (0..100) as the rim's falloff: 1 the widest, 20 the thinnest
	inline float GlowExponent(float strength) { return std::clamp((100.0f - strength) * 0.2f, 1.0f, 20.0f); }

	// $envmapfresnelminmaxexp: the shader draws min + (max - min) * (1 - N.V)^exponent, so min is the glow in the middle of
	// the body and max the glow at the rim. fill 0..100; 0 is the rim alone
	struct GlowRange { float min, max; };
	inline GlowRange GlowFill(float fill) { return { std::clamp(fill / 100.0f, 0.0f, 1.0f), 1.0f }; }

	// one frame of a 0..1 fade that takes `duration` seconds end to end
	inline float FadeStep(float fade, bool in, float seconds, float duration) {
		return std::clamp(fade + (in ? seconds : -seconds) / duration, 0.0f, 1.0f);
	}
}
