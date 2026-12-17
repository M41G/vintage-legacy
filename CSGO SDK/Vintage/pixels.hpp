// Pixel work on decoded images, free of DirectX and the game so it is tested on its own (scratchpad vpk_test.cpp).

#pragma once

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
}
