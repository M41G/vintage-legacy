#pragma once
// A skin painted onto the plain weapon picture, for the Skins tab: the 2018 client ships no picture per skin (it
// fetched them from Steam), but it does ship each skin's pattern texture and, in scripts/items/items_game.txt, the
// pattern's name, its paint style and colours. The weapon picture is filled with that pattern in those colours and
// keeps its own shading. An approximation: the game wraps the pattern round the model, this lays it flat.
//
// Free of DirectX and the game, so it is tested on its own against the real files (scratchpad paint_test.cpp).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace paint
{
	/* ---- the game's texture files (VTF) ---- */

	namespace detail
	{
		inline void Rgb565(uint16_t c, unsigned char out[3])
		{
			out[0] = static_cast<unsigned char>(((c >> 11) & 31) * 255 / 31);
			out[1] = static_cast<unsigned char>(((c >> 5) & 63) * 255 / 63);
			out[2] = static_cast<unsigned char>((c & 31) * 255 / 31);
		}

		// one 4x4 colour block of DXT1 (and the colour half of DXT3/5); alpha written only for DXT1's 1-bit case
		inline void ColourBlock(const unsigned char* block, unsigned char out[16][4], bool dxt1)
		{
			const uint16_t c0 = uint16_t(block[0] | block[1] << 8), c1 = uint16_t(block[2] | block[3] << 8);
			unsigned char palette[4][4] = {};
			Rgb565(c0, palette[0]);
			Rgb565(c1, palette[1]);
			palette[0][3] = palette[1][3] = 255;
			for (int i = 0; i < 3; ++i) {
				if (!dxt1 || c0 > c1) {
					palette[2][i] = static_cast<unsigned char>((2 * palette[0][i] + palette[1][i]) / 3);
					palette[3][i] = static_cast<unsigned char>((palette[0][i] + 2 * palette[1][i]) / 3);
				}
				else {
					palette[2][i] = static_cast<unsigned char>((palette[0][i] + palette[1][i]) / 2);
					palette[3][i] = 0;
				}
			}
			palette[2][3] = 255;
			palette[3][3] = (!dxt1 || c0 > c1) ? 255 : 0;
			const uint32_t bits = uint32_t(block[4]) | uint32_t(block[5]) << 8 | uint32_t(block[6]) << 16 | uint32_t(block[7]) << 24;
			for (int p = 0; p < 16; ++p)
				std::memcpy(out[p], palette[(bits >> (2 * p)) & 3], 4);
		}
	}

	// The image formats a paint texture uses (VTF's IMAGE_FORMAT numbers)
	enum Format { RGBA8888 = 0, ABGR8888 = 1, RGB888 = 2, BGR888 = 3, I8 = 5, ARGB8888 = 11, BGRA8888 = 12, DXT1 = 13, DXT3 = 14, DXT5 = 15, BGRX8888 = 16 };

	inline unsigned BytesFor(int format, unsigned w, unsigned h)
	{
		const unsigned blocks = ((w + 3) / 4) * ((h + 3) / 4);
		switch (format) {
		case DXT1: return blocks * 8;
		case DXT3: case DXT5: return blocks * 16;
		case RGBA8888: case ABGR8888: case ARGB8888: case BGRA8888: case BGRX8888: return w * h * 4;
		case RGB888: case BGR888: return w * h * 3;
		case I8: return w * h;
		default: return 0;
		}
	}

	// Decodes a VTF's largest mip level no wider or taller than maxSide into RGBA. False for a file it can't read
	inline bool DecodeVtf(const std::vector<unsigned char>& file, unsigned maxSide, std::vector<unsigned char>& rgba, unsigned& width, unsigned& height)
	{
		if (file.size() < 80 || std::memcmp(file.data(), "VTF\0", 4) != 0)
			return false;
		const auto u16 = [&](size_t at) { return unsigned(file[at] | file[at + 1] << 8); };
		const auto u32 = [&](size_t at) { return uint32_t(file[at]) | uint32_t(file[at + 1]) << 8 | uint32_t(file[at + 2]) << 16 | uint32_t(file[at + 3]) << 24; };
		const unsigned minor = u32(8), headerSize = u32(12);
		const unsigned fullW = u16(16), fullH = u16(18), frames = (std::max)(1u, u16(24));
		const int      format = int(u32(52));
		const unsigned mips = file[56];
		const int      lowFormat = int(u32(57));
		const unsigned lowW = file[61], lowH = file[62];
		const unsigned depth = minor >= 2 ? (std::max)(1u, u16(63)) : 1u;
		if (!BytesFor(format, 4, 4) || fullW == 0 || fullH == 0 || mips == 0)
			return false;

		// where the image data starts: after the header and the small thumbnail, or where 7.3's resource list says
		size_t data = headerSize + (lowFormat >= 0 ? BytesFor(lowFormat, lowW, lowH) : 0);
		if (minor >= 3) {
			const unsigned resources = u32(68);
			for (unsigned r = 0; r < resources && 80 + r * 8 + 8 <= file.size(); ++r)
				if ((u32(80 + r * 8) & 0x00FFFFFF) == 0x30) // the high-res image
					data = u32(80 + r * 8 + 4);
		}

		// mips are stored smallest first: walk to the largest level that fits maxSide
		unsigned level = 0;
		while (level + 1 < mips && ((fullW >> level) > maxSide || (fullH >> level) > maxSide))
			++level;
		for (unsigned m = mips - 1; m > level; --m)
			data += size_t(BytesFor(format, (std::max)(1u, fullW >> m), (std::max)(1u, fullH >> m))) * frames * depth;
		width = (std::max)(1u, fullW >> level);
		height = (std::max)(1u, fullH >> level);
		const size_t bytes = BytesFor(format, width, height);
		if (data > file.size() || bytes > file.size() - data)
			return false;

		const unsigned char* src = file.data() + data;
		rgba.assign(size_t(width) * height * 4, 255);
		if (format == DXT1 || format == DXT3 || format == DXT5) {
			const unsigned blockSize = format == DXT1 ? 8 : 16;
			for (unsigned by = 0; by < (height + 3) / 4; ++by)
				for (unsigned bx = 0; bx < (width + 3) / 4; ++bx) {
					const unsigned char* block = src + (size_t(by) * ((width + 3) / 4) + bx) * blockSize;
					unsigned char px[16][4];
					detail::ColourBlock(block + (format == DXT1 ? 0 : 8), px, format == DXT1);
					if (format == DXT3)
						for (int p = 0; p < 16; ++p)
							px[p][3] = static_cast<unsigned char>(((block[p / 2] >> (4 * (p & 1))) & 15) * 17);
					else if (format == DXT5) {
						unsigned char a[8] = { block[0], block[1] };
						for (int i = 2; i < 8; ++i)
							a[i] = a[0] > a[1] ? static_cast<unsigned char>(((8 - i) * a[0] + (i - 1) * a[1]) / 7)
							                   : i < 6 ? static_cast<unsigned char>(((6 - i) * a[0] + (i - 1) * a[1]) / 5) : (i == 6 ? 0 : 255);
						uint64_t bits = 0;
						for (int i = 0; i < 6; ++i)
							bits |= uint64_t(block[2 + i]) << (8 * i);
						for (int p = 0; p < 16; ++p)
							px[p][3] = a[(bits >> (3 * p)) & 7];
					}
					for (int p = 0; p < 16; ++p) {
						const unsigned x = bx * 4 + p % 4, y = by * 4 + p / 4;
						if (x < width && y < height)
							std::memcpy(&rgba[(size_t(y) * width + x) * 4], px[p], 4);
					}
				}
			return true;
		}
		for (size_t i = 0; i < size_t(width) * height; ++i) {
			unsigned char* out = &rgba[i * 4];
			const unsigned char* in = src + i * (BytesFor(format, 1, 1));
			switch (format) {
			case RGBA8888: std::memcpy(out, in, 4); break;
			case ABGR8888: out[0] = in[3]; out[1] = in[2]; out[2] = in[1]; out[3] = in[0]; break;
			case ARGB8888: out[0] = in[1]; out[1] = in[2]; out[2] = in[3]; out[3] = in[0]; break;
			case BGRA8888: out[0] = in[2]; out[1] = in[1]; out[2] = in[0]; out[3] = in[3]; break;
			case BGRX8888: out[0] = in[2]; out[1] = in[1]; out[2] = in[0]; break;
			case RGB888:   out[0] = in[0]; out[1] = in[1]; out[2] = in[2]; break;
			case BGR888:   out[0] = in[2]; out[1] = in[1]; out[2] = in[0]; break;
			case I8:       out[0] = out[1] = out[2] = in[0]; break;
			default: return false;
			}
		}
		return true;
	}

	/* ---- the skins in items_game.txt ---- */

	struct Kit
	{
		std::string pattern;              // the pattern texture's name, empty for a plain colour finish
		int         style = 0;            // 1 solid, 2 hydrographic, 3 spray, 4 anodized, 5 anodized multicolour,
		                                  // 6 anodized airbrushed, 7 custom paint, 8 patina, 9 gunsmith
		unsigned char colors[4][3] = {};  // color0..3
		float       scale = 1.0f;         // pattern_scale
	};

	// Every "paint_kits" block's kits by id. Plain text KeyValues; only the fields a Kit holds are read
	inline std::map<int, Kit> ParsePaintKits(const std::string& text)
	{
		std::map<int, Kit> kits;
		std::vector<std::string> path; // the open blocks' names
		std::string pending;           // the last bare string, the name of the block a "{" opens
		Kit* current = nullptr;
		size_t at = 0;
		const auto token = [&](std::string& out) {
			while (at < text.size()) {
				const char c = text[at];
				if (c == '/' && at + 1 < text.size() && text[at + 1] == '/') {
					while (at < text.size() && text[at] != '\n')
						++at;
				}
				else if (std::isspace(static_cast<unsigned char>(c)))
					++at;
				else
					break;
			}
			if (at >= text.size())
				return false;
			if (text[at] == '{' || text[at] == '}') {
				out.assign(1, text[at++]);
				return true;
			}
			if (text[at] == '"') {
				const size_t end = text.find('"', at + 1);
				out = text.substr(at + 1, (end == std::string::npos ? text.size() : end) - at - 1);
				at = end == std::string::npos ? text.size() : end + 1;
				return true;
			}
			const size_t start = at;
			while (at < text.size() && !std::isspace(static_cast<unsigned char>(text[at])) && text[at] != '{' && text[at] != '}')
				++at;
			out = text.substr(start, at - start);
			return true;
		};

		std::string word, key;
		bool haveKey = false;
		while (token(word)) {
			if (word == "{") {
				path.push_back(haveKey ? key : "");
				haveKey = false;
				// a numbered block straight inside "paint_kits" is one kit
				current = nullptr;
				if (path.size() >= 2 && path[path.size() - 2] == "paint_kits" && !path.back().empty()
					&& std::all_of(path.back().begin(), path.back().end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
					current = &kits[std::atoi(path.back().c_str())];
			}
			else if (word == "}") {
				if (!path.empty())
					path.pop_back();
				current = nullptr;
				haveKey = false;
			}
			else if (!haveKey) {
				key = word;
				haveKey = true;
			}
			else {
				haveKey = false;
				if (!current)
					continue;
				if (key == "pattern")
					current->pattern = word;
				else if (key == "style")
					current->style = std::atoi(word.c_str());
				else if (key == "pattern_scale")
					current->scale = static_cast<float>(std::atof(word.c_str()));
				else if (key.size() == 6 && key.compare(0, 5, "color") == 0 && key[5] >= '0' && key[5] <= '3') {
					int r = 0, g = 0, b = 0;
					if (std::sscanf(word.c_str(), "%d %d %d", &r, &g, &b) == 3) {
						unsigned char* c = current->colors[key[5] - '0'];
						c[0] = static_cast<unsigned char>(std::clamp(r, 0, 255));
						c[1] = static_cast<unsigned char>(std::clamp(g, 0, 255));
						c[2] = static_cast<unsigned char>(std::clamp(b, 0, 255));
					}
				}
			}
		}
		return kits;
	}

	// Where a style's pattern textures sit in the pak, under materials/models/weapons/customization/paints/
	inline const char* StyleFolder(int style)
	{
		switch (style) {
		case 2: return "hydrographic";
		case 3: return "spray";
		case 5: return "anodized_multi";
		case 6: return "anodized_air";
		case 7: return "custom";
		case 8: return "antiqued";
		case 9: return "gunsmith";
		default: return nullptr;
		}
	}

	// A style whose pattern is a picture in its own colours, not a mask for the kit's colours
	inline bool FullColour(int style) { return style == 7 || style == 8 || style == 9; }

	/* ---- the painting ---- */

	// Paints a weapon picture (BGRA, as host.cpp decodes and uploads them; its alpha the weapon's shape) with a kit: the pattern tiled across it (pattern_scale
	// times along its width), coloured by the kit (or in its own colours for custom, patina and gunsmith finishes),
	// shaded by the picture's own brightness. No pattern: the kit's colours as a soft gradient
	inline void Paint(std::vector<unsigned char>& picture, unsigned width, unsigned height, const Kit& kit,
	                  const std::vector<unsigned char>* pattern = nullptr, unsigned patternW = 0, unsigned patternH = 0)
	{
		if (width == 0 || height == 0 || picture.size() < size_t(width) * height * 4)
			return;
		const bool  havePattern = pattern && patternW && patternH && pattern->size() >= size_t(patternW) * patternH * 4;
		// the picture's average brightness: its shading is taken relative to it, so a dark render (the Glock) still
		// shows the paint's real colours instead of darkening them
		double lightSum = 0.0, weightSum = 0.0;
		for (size_t i = 0; i < size_t(width) * height; ++i) {
			const unsigned char* px = &picture[i * 4];
			lightSum += (0.299 * px[2] + 0.587 * px[1] + 0.114 * px[0]) * px[3];
			weightSum += 255.0 * px[3];
		}
		const float averageLight = weightSum > 0.0 ? (std::max)(float(lightSum / weightSum), 0.04f) : 0.5f;
		const float repeats = std::clamp(kit.scale, 0.25f, 8.0f);
		const auto  mix = [](float a, float b, float t) { return a + (b - a) * t; };

		for (unsigned y = 0; y < height; ++y)
			for (unsigned x = 0; x < width; ++x) {
				unsigned char* px = &picture[(size_t(y) * width + x) * 4];
				if (px[3] == 0)
					continue;
				float color[3];
				if (havePattern) {
					// the same scale both ways, so the pattern keeps its shape
					const float u = float(x) / width * repeats, v = float(y) / width * repeats;
					const unsigned sx = unsigned(u * patternW) % patternW, sy = unsigned(v * patternW) % patternH;
					const unsigned char* p = &(*pattern)[(size_t(sy) * patternW + sx) * 4];
					if (FullColour(kit.style))
						for (int i = 0; i < 3; ++i)
							color[i] = p[i];
					else // the pattern's channels pick color1..3 over color0
						for (int i = 0; i < 3; ++i) {
							float c = kit.colors[0][i];
							c = mix(c, kit.colors[1][i], p[0] / 255.0f);
							c = mix(c, kit.colors[2][i], p[1] / 255.0f);
							c = mix(c, kit.colors[3][i], p[2] / 255.0f);
							color[i] = c;
						}
				}
				else // a plain finish: color0 into color1 along the weapon
					for (int i = 0; i < 3; ++i)
						color[i] = mix(kit.colors[0][i], kit.colors[1][i], float(x) / width);

				// the picture's own light and shade over the paint
				const float light = (0.299f * px[2] + 0.587f * px[1] + 0.114f * px[0]) / 255.0f;
				const float shade = std::clamp(0.45f + 0.55f * light / averageLight, 0.15f, 1.6f);
				for (int i = 0; i < 3; ++i) // color is RGB, the picture BGRA
					px[2 - i] = static_cast<unsigned char>(std::clamp(color[i] * shade, 0.0f, 255.0f));
			}
	}
}
