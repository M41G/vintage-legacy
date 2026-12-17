#pragma once
// Which bomb site is A and which is B, from the letters painted on the map.
//
// The game names its sites from the nav mesh: the bomb target whose nav area is called "BombsiteA" becomes A. A map
// whose nav file has no place names (de_dust2_old) gets A for whichever target the server found first, so the game's
// own letters, and its radar, can be the wrong way round. The letters painted on the walls are overlays in the map
// file with the materials decals/bombsite_letter_a and _b; they are what a player reads, so they decide.
//
// No SDK types, so it is self-tested on real map files outside the game.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

namespace bombsites
{
	struct Letter { char letter; float x, y, z; };

	// the painted site letters in a .bsp's bytes; false when the file isn't a readable Source map
	inline bool ParseLetters(const std::vector<unsigned char>& bsp, std::vector<Letter>& out) {
		constexpr size_t HEADER = 8, LUMP = 16, LUMPS = 64;
		constexpr int TEXDATA = 2, TEXINFO = 6, STRING_DATA = 43, STRING_TABLE = 44, OVERLAYS = 45;
		constexpr size_t OVERLAY_SIZE = 352, OVERLAY_TEXINFO = 4, OVERLAY_ORIGIN = 328; // doverlay_t
		constexpr size_t TEXINFO_SIZE = 72, TEXINFO_TEXDATA = 68;                       // texinfo_t
		constexpr size_t TEXDATA_SIZE = 32, TEXDATA_NAME = 12;                          // dtexdata_t
		out.clear();
		if (bsp.size() < HEADER + LUMP * LUMPS || std::memcmp(bsp.data(), "VBSP", 4) != 0)
			return false;

		const auto read = [&](size_t at, void* to, size_t size) {
			if (at > bsp.size() || size > bsp.size() - at)
				return false;
			std::memcpy(to, bsp.data() + at, size);
			return true;
		};
		struct Span { int32_t offset = 0, length = 0; };
		const auto lump = [&](int index) {
			Span span;
			read(HEADER + LUMP * index, &span, sizeof(span));
			if (span.offset < 0 || span.length < 0 || size_t(span.offset) > bsp.size() || size_t(span.length) > bsp.size() - size_t(span.offset))
				span = Span{};
			return span;
		};
		const Span overlays = lump(OVERLAYS), texinfo = lump(TEXINFO), texdata = lump(TEXDATA), table = lump(STRING_TABLE), strings = lump(STRING_DATA);

		for (size_t i = 0; i < size_t(overlays.length) / OVERLAY_SIZE; ++i) {
			const size_t at = size_t(overlays.offset) + i * OVERLAY_SIZE;
			int16_t info = 0;
			int32_t data = 0, nameIndex = 0, nameOffset = 0;
			float origin[3];
			if (!read(at + OVERLAY_TEXINFO, &info, sizeof(info)) || !read(at + OVERLAY_ORIGIN, origin, sizeof(origin)))
				return false;
			if (info < 0 || size_t(info) >= size_t(texinfo.length) / TEXINFO_SIZE
				|| !read(size_t(texinfo.offset) + size_t(info) * TEXINFO_SIZE + TEXINFO_TEXDATA, &data, sizeof(data))
				|| data < 0 || size_t(data) >= size_t(texdata.length) / TEXDATA_SIZE
				|| !read(size_t(texdata.offset) + size_t(data) * TEXDATA_SIZE + TEXDATA_NAME, &nameIndex, sizeof(nameIndex))
				|| nameIndex < 0 || size_t(nameIndex) >= size_t(table.length) / sizeof(int32_t)
				|| !read(size_t(table.offset) + size_t(nameIndex) * sizeof(int32_t), &nameOffset, sizeof(nameOffset))
				|| nameOffset < 0 || nameOffset >= strings.length)
				continue;

			// "decals/bombsite_letter_a" in any case, ended by the string's null inside the lump
			static const char WANTED[] = "decals/bombsite_letter_";
			const char* name = reinterpret_cast<const char*>(bsp.data()) + strings.offset + nameOffset;
			const size_t room = size_t(strings.length - nameOffset);
			if (room < sizeof(WANTED) + 1)
				continue;
			bool match = true;
			const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c == '\\' ? '/' : c; };
			for (size_t c = 0; c < sizeof(WANTED) - 1 && match; ++c)
				match = lower(name[c]) == WANTED[c];
			const char letter = char(lower(name[sizeof(WANTED) - 1]) - 32);
			if (match && (letter == 'A' || letter == 'B') && name[sizeof(WANTED)] == '\0')
				out.push_back({ letter, origin[0], origin[1], origin[2] });
		}
		return true;
	}

	// The five lumps of a map file ParseLetters reads (texture names and overlays), packed behind a copy of its header
	// with their offsets rewritten: a few hundred KB instead of the whole 40 MB map. Empty when the file can't be read
	inline std::vector<unsigned char> ReadLumps(const std::string& path) {
		constexpr size_t HEADER = 8 + 16 * 64;
		constexpr int32_t LARGEST = 8 * 1024 * 1024;
		std::ifstream file(path, std::ios::binary);
		std::vector<unsigned char> out(HEADER);
		if (!file.read(reinterpret_cast<char*>(out.data()), HEADER))
			return {};
		for (int index : { 2, 6, 43, 44, 45 }) {
			int32_t span[2]; // offset, length
			std::memcpy(span, out.data() + 8 + 16 * index, sizeof(span));
			if (span[0] < 0 || span[1] <= 0 || span[1] > LARGEST)
				return {};
			const size_t at = out.size();
			out.resize(at + size_t(span[1]));
			if (!file.seekg(span[0]) || !file.read(reinterpret_cast<char*>(out.data() + at), span[1]))
				return {};
			span[0] = int32_t(at);
			std::memcpy(out.data() + 8 + 16 * index, span, sizeof(span));
		}
		return out;
	}

	// The files a map carries inside itself (its pak lump, a zip): lower-case paths with forward slashes, such as
	// "materials/xmas26s/wbbe8/prodgrassa.vmt". Only the zip's directory is read, not the files. False when the map
	// or its pak can't be read; `out` is then empty.
	inline bool PakFiles(const std::string& path, std::vector<std::string>& out) {
		constexpr int PAKFILE = 40;
		constexpr unsigned char END_RECORD[4] = { 'P', 'K', 5, 6 }, ENTRY[4] = { 'P', 'K', 1, 2 };
		constexpr size_t END_SIZE = 22, ENTRY_SIZE = 46, LONGEST_COMMENT = 65535;
		constexpr uint32_t LARGEST_DIRECTORY = 16u * 1024 * 1024;
		out.clear();
		std::ifstream file(path, std::ios::binary);
		int32_t span[2]; // offset, length
		if (!file.seekg(8 + 16 * PAKFILE) || !file.read(reinterpret_cast<char*>(span), sizeof(span))
			|| span[0] <= 0 || span[1] < int32_t(END_SIZE))
			return false;

		// the end record closes the zip, behind it only its comment: search back from the lump's end
		const size_t tailSize = size_t(span[1]) < END_SIZE + LONGEST_COMMENT ? size_t(span[1]) : END_SIZE + LONGEST_COMMENT;
		std::vector<unsigned char> tail(tailSize);
		if (!file.seekg(std::streamoff(span[0]) + span[1] - std::streamoff(tailSize))
			|| !file.read(reinterpret_cast<char*>(tail.data()), std::streamsize(tailSize)))
			return false;
		size_t end = tailSize;
		for (size_t at = tailSize - END_SIZE + 1; at-- > 0;)
			if (std::memcmp(tail.data() + at, END_RECORD, 4) == 0) {
				end = at;
				break;
			}
		if (end == tailSize)
			return false;
		uint32_t directorySize = 0, directoryOffset = 0;
		std::memcpy(&directorySize, tail.data() + end + 12, 4);
		std::memcpy(&directoryOffset, tail.data() + end + 16, 4);
		if (directorySize > LARGEST_DIRECTORY || directoryOffset > uint32_t(span[1]) || directorySize > uint32_t(span[1]) - directoryOffset)
			return false;

		std::vector<unsigned char> directory(directorySize);
		if (!file.seekg(std::streamoff(span[0]) + directoryOffset)
			|| !file.read(reinterpret_cast<char*>(directory.data()), std::streamsize(directorySize)))
			return false;
		for (size_t at = 0; at + ENTRY_SIZE <= directory.size() && std::memcmp(directory.data() + at, ENTRY, 4) == 0;) {
			uint16_t nameLength = 0, extraLength = 0, commentLength = 0;
			std::memcpy(&nameLength, directory.data() + at + 28, 2);
			std::memcpy(&extraLength, directory.data() + at + 30, 2);
			std::memcpy(&commentLength, directory.data() + at + 32, 2);
			if (at + ENTRY_SIZE + nameLength > directory.size())
				break;
			std::string name(reinterpret_cast<const char*>(directory.data()) + at + ENTRY_SIZE, nameLength);
			for (char& c : name)
				c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
			out.push_back(std::move(name));
			at += ENTRY_SIZE + nameLength + extraLength + commentLength;
		}
		return true;
	}

	// The "maps/<folder>/" folders a map's own world materials live in (the env_cubemap copies the compiler makes),
	// lower case. The folder is the name the map was compiled under, which a renamed copy keeps: de_dust2_old's
	// is de_dust2_se, de_dust2_old2's is de_dust2. Empty when the file isn't a readable map (ReadLumps' output).
	inline std::vector<std::string> MaterialFolders(const std::vector<unsigned char>& bsp) {
		constexpr int STRING_DATA = 43;
		std::vector<std::string> folders;
		if (bsp.size() < 8 + 16 * 64 || std::memcmp(bsp.data(), "VBSP", 4) != 0)
			return folders;
		int32_t span[2]; // offset, length
		std::memcpy(span, bsp.data() + 8 + 16 * STRING_DATA, sizeof(span));
		if (span[0] < 0 || span[1] < 0 || size_t(span[0]) > bsp.size() || size_t(span[1]) > bsp.size() - size_t(span[0]))
			return folders;
		const char* text = reinterpret_cast<const char*>(bsp.data()) + span[0];
		for (size_t at = 0; at < size_t(span[1]);) {
			const size_t length = strnlen(text + at, size_t(span[1]) - at);
			std::string name(text + at, length);
			at += length + 1;
			for (char& c : name)
				c = char(std::tolower(static_cast<unsigned char>(c)));
			const size_t slash = name.find('/', 5);
			if (name.compare(0, 5, "maps/") != 0 || slash == std::string::npos)
				continue;
			const std::string folder = name.substr(5, slash - 5);
			bool known = false;
			for (const auto& f : folders)
				known |= f == folder;
			if (!known)
				folders.push_back(folder);
		}
		return folders;
	}

	// True when the painted letters say the game's site A is really B (and its B really A). The letter painted on a
	// site is the one nearest its centre; direction signs elsewhere on the map sit far from both. Both ways of
	// pairing the centres with the letters are scored, and the nearer pairing wins. No letters of either kind:
	// nothing to go by, so the game's own naming stands.
	inline bool Swapped(const std::vector<Letter>& letters, const float centreA[3], const float centreB[3]) {
		const auto nearest = [&](const float centre[3], char letter) {
			float best = -1.f;
			for (const Letter& l : letters) {
				if (l.letter != letter)
					continue;
				const float dx = l.x - centre[0], dy = l.y - centre[1], dz = l.z - centre[2];
				const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
				if (best < 0.f || distance < best)
					best = distance;
			}
			return best;
		};
		const float aToA = nearest(centreA, 'A'), bToB = nearest(centreB, 'B');
		const float aToB = nearest(centreA, 'B'), bToA = nearest(centreB, 'A');
		if (aToA < 0.f || bToB < 0.f) // a letter missing: either pairing uses both
			return false;
		return aToB + bToA < aToA + bToB;
	}
}
