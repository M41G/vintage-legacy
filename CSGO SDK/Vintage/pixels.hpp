// Pixel work on decoded images, free of DirectX and the game so it is tested on its own (scratchpad vpk_test.cpp).
// Colour images are four bytes a pixel, alpha last, not premultiplied.

#pragma once

#include <algorithm>
#include <vector>

namespace pixels
{
	// Cuts the fully transparent border off a 32-bit image (four bytes a pixel, alpha last, not premultiplied) and
	// halves what is left, each output pixel the average of a 2x2 block. Colour is weighted by alpha: averaged
	// plainly, the see-through pixels at an edge would drag their own (usually black) colour into it as a dark rim.
	// An image with nothing opaque in it is left as it is.
	inline void TrimAndHalve(std::vector<unsigned char>& image, unsigned& width, unsigned& height)
	{
		constexpr unsigned CHANNELS = 4, ALPHA = 3;

		unsigned left = width, top = height, right = 0, bottom = 0;
		for (unsigned y = 0; y < height; ++y)
			for (unsigned x = 0; x < width; ++x)
				if (image[(size_t(y) * width + x) * CHANNELS + ALPHA]) {
					if (x < left) left = x;
					if (x > right) right = x;
					if (y < top) top = y;
					if (y > bottom) bottom = y;
				}
		if (left > right)
			return;

		// an odd span leaves half a block at the far edge: rounded up, its missing half counted as transparent
		const unsigned outWidth = (right - left + 2) / 2, outHeight = (bottom - top + 2) / 2;
		std::vector<unsigned char> out(size_t(outWidth) * outHeight * CHANNELS);
		for (unsigned outY = 0; outY < outHeight; ++outY)
			for (unsigned outX = 0; outX < outWidth; ++outX) {
				unsigned colour[ALPHA] = {}, alpha = 0;
				for (unsigned block = 0; block < 4; ++block) {
					const unsigned x = left + outX * 2 + (block & 1), y = top + outY * 2 + (block >> 1);
					if (x > right || y > bottom)
						continue;
					const unsigned char* pixel = &image[(size_t(y) * width + x) * CHANNELS];
					alpha += pixel[ALPHA];
					for (unsigned channel = 0; channel < ALPHA; ++channel)
						colour[channel] += pixel[channel] * pixel[ALPHA];
				}
				unsigned char* pixel = &out[(size_t(outY) * outWidth + outX) * CHANNELS];
				for (unsigned channel = 0; channel < ALPHA; ++channel)
					pixel[channel] = alpha ? static_cast<unsigned char>(colour[channel] / alpha) : 0;
				pixel[ALPHA] = static_cast<unsigned char>(alpha / 4);
			}
		image.swap(out);
		width  = outWidth;
		height = outHeight;
	}

	// The band just inside a shape's edge, as an alpha of its own (one byte a pixel, like `alpha`): full where the
	// shape meets the transparent around it, fading to nothing `reach` pixels in, and nothing outside the shape.
	// Drawn in a colour over the shape it is a rim of light along its outline. Each pixel is weighed by how much
	// of the square around it (`reach` each way) is transparent; the picture's border counts as transparent.
	inline std::vector<unsigned char> InnerEdge(const std::vector<unsigned char>& alpha, unsigned width, unsigned height, unsigned reach)
	{
		const unsigned window = reach * 2 + 1;
		// the mean alpha over the square, as two running sums: along the rows, then down the columns
		std::vector<float> across(alpha.size()), mean(alpha.size());
		for (unsigned y = 0; y < height; ++y) {
			float sum = 0.0f;
			for (unsigned x = 0; x < width + reach; ++x) {
				if (x < width)
					sum += alpha[size_t(y) * width + x];
				if (x >= window)
					sum -= alpha[size_t(y) * width + x - window];
				if (x >= reach)
					across[size_t(y) * width + x - reach] = sum / window;
			}
		}
		for (unsigned x = 0; x < width; ++x) {
			float sum = 0.0f;
			for (unsigned y = 0; y < height + reach; ++y) {
				if (y < height)
					sum += across[size_t(y) * width + x];
				if (y >= window)
					sum -= across[size_t(y - window) * width + x];
				if (y >= reach)
					mean[size_t(y - reach) * width + x] = sum / window;
			}
		}

		std::vector<unsigned char> band(alpha.size());
		for (size_t i = 0; i < alpha.size(); ++i) {
			// half the square transparent is a pixel on a straight edge: full strength from there out
			const float open = std::clamp(2.0f * (1.0f - mean[i] / 255.0f), 0.0f, 1.0f);
			band[i] = static_cast<unsigned char>(alpha[i] * open + 0.5f);
		}
		return band;
	}
}
