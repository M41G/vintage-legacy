// Reads single files out of a Valve pak (VPK version 1 or 2), such as the game's csgo/pak01_dir.vpk.
//
// A pak is a directory file (..._dir.vpk) naming every file it holds, and numbered archives (..._000.vpk,
// ..._001.vpk) holding the bytes. The directory is a tree of NUL-terminated strings, extension first, then
// folder, then file name, each name followed by an 18-byte record saying which archive the bytes are in.
//
// Header-only and free of the game's headers, so it is tested on its own against the real pak
// (scratchpad vpk_test.cpp). Everything read is bounds-checked: the file comes from disk, not from this code.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace vpk
{
	struct Directory
	{
		std::vector<unsigned char> bytes; // the whole directory file; empty until Open succeeds
		size_t treeStart = 0, treeEnd = 0;
		std::string archivePrefix;        // the directory's path without "dir.vpk"
		// "folder/name.ext" -> where its record starts, built by the first Read: walking the whole tree for every file
		// read stalled a frame for each lookup (a painted skin looks in up to 16 places)
		mutable std::unordered_map<std::string, size_t> records;

		// `path` ends in "dir.vpk"
		bool Open(const std::string& path)
		{
			constexpr uint32_t SIGNATURE = 0x55AA1234;
			constexpr size_t   HEADER_V1 = 12, HEADER_V2 = 28;
			constexpr char     SUFFIX[] = "dir.vpk";
			constexpr size_t   SUFFIX_LENGTH = sizeof(SUFFIX) - 1;

			bytes.clear();
			records.clear();
			if (path.size() < SUFFIX_LENGTH || path.compare(path.size() - SUFFIX_LENGTH, SUFFIX_LENGTH, SUFFIX) != 0)
				return false;

			std::FILE* file = std::fopen(path.c_str(), "rb");
			if (!file)
				return false;
			std::fseek(file, 0, SEEK_END);
			const long size = std::ftell(file);
			std::fseek(file, 0, SEEK_SET);
			std::vector<unsigned char> read(size > 0 ? size_t(size) : 0);
			const bool whole = !read.empty() && std::fread(read.data(), 1, read.size(), file) == read.size();
			std::fclose(file);
			if (!whole || read.size() < HEADER_V2)
				return false;

			uint32_t signature, version, treeSize;
			std::memcpy(&signature, &read[0], 4);
			std::memcpy(&version, &read[4], 4);
			std::memcpy(&treeSize, &read[8], 4);
			if (signature != SIGNATURE || (version != 1 && version != 2))
				return false;
			treeStart = version == 2 ? HEADER_V2 : HEADER_V1;
			if (treeSize > read.size() - treeStart) // compared before adding, so a huge size can't wrap past the check
				return false;
			treeEnd = treeStart + treeSize;

			archivePrefix = path.substr(0, path.size() - SUFFIX_LENGTH);
			bytes = std::move(read);
			return true;
		}

		// `file` is the full path inside the pak, lower case with forward slashes: "resource/flash/x.png".
		// False when the pak does not hold it or its bytes cannot be read; `out` is then left empty.
		bool Read(const std::string& file, std::vector<unsigned char>& out) const
		{
			constexpr size_t   RECORD_SIZE = 18;            // crc u32, preload u16, archive u16, offset u32, length u32, end u16
			constexpr uint16_t IN_DIRECTORY = 0x7FFF;       // the bytes follow the tree instead of sitting in an archive
			constexpr uint32_t LARGEST_FILE = 64u << 20;    // nothing read here is near this; a corrupt length is

			out.clear();
			if (bytes.empty())
				return false;
			if (records.empty())
				Index(RECORD_SIZE);
			const auto found = records.find(file);
			if (found == records.end())
				return false;

			const size_t at = found->second; // Index checked the record and its preload lie inside the tree
			uint16_t preload, archive;
			uint32_t offset, length;
			std::memcpy(&preload, &bytes[at + 4], 2);
			std::memcpy(&archive, &bytes[at + 6], 2);
			std::memcpy(&offset, &bytes[at + 8], 4);
			std::memcpy(&length, &bytes[at + 12], 4);
			const size_t preloadAt = at + RECORD_SIZE;

			if (length > LARGEST_FILE)
				return false;
			out.assign(bytes.begin() + preloadAt, bytes.begin() + preloadAt + preload); // a file's first bytes can sit in the tree
			if (length == 0)
				return true;
			// the file's place is checked before its room is made: a corrupt record mustn't cost a 64 MB allocation
			bool read = false;
			if (archive == IN_DIRECTORY) {
				const size_t data = bytes.size() - treeEnd;
				read = offset <= data && length <= data - offset;
				if (read) {
					out.resize(preload + size_t(length));
					std::memcpy(&out[preload], &bytes[treeEnd + offset], length);
				}
			}
			else {
				char number[16];
				std::snprintf(number, sizeof(number), "%03u.vpk", unsigned(archive));
				if (std::FILE* archiveFile = std::fopen((archivePrefix + number).c_str(), "rb")) {
					const bool fits = std::fseek(archiveFile, 0, SEEK_END) == 0 && std::ftell(archiveFile) >= 0 &&
					                  uint64_t(offset) + length <= uint64_t(std::ftell(archiveFile));
					if (fits && std::fseek(archiveFile, long(offset), SEEK_SET) == 0) {
						out.resize(preload + size_t(length));
						read = std::fread(&out[preload], 1, length, archiveFile) == length;
					}
					std::fclose(archiveFile);
				}
			}
			if (!read)
				out.clear();
			return read;
		}

	private:
		// one walk of the tree: three nested lists (extension, folder, name), each ended by an empty string
		void Index(size_t recordSize) const
		{
			size_t at = treeStart;
			// the string at `at`, stepping past its NUL; null when the tree ends first
			const auto text = [&]() -> const char* {
				const void* end = at < treeEnd ? std::memchr(&bytes[at], 0, treeEnd - at) : nullptr;
				if (!end)
					return nullptr;
				const char* start = reinterpret_cast<const char*>(&bytes[at]);
				at = size_t(static_cast<const unsigned char*>(end) - bytes.data()) + 1;
				return start;
			};
			for (const char* extension = text(); extension && *extension; extension = text())
				for (const char* folder = text(); folder && *folder; folder = text())
					for (const char* name = text(); name && *name; name = text()) {
						if (at + recordSize > treeEnd)
							return;
						uint16_t preload;
						std::memcpy(&preload, &bytes[at + 4], 2);
						if (at + recordSize + preload > treeEnd)
							return;
						records.emplace(std::string(folder) + "/" + name + "." + extension, at);
						at += recordSize + preload;
					}
		}
	};

	// A game file by its path ("models/weapons/w_rif_ak47_dropped.mdl"): from the game's pak, opened on first use
	// into `pak`, else loose in the game's folder (items_game.txt is not in the pak). Paths are relative to the
	// game's folder, like the config files. `pakMissing` remembers a pak that would not open.
	inline bool ReadGameFile(Directory& pak, bool& pakMissing, const std::string& path, std::vector<unsigned char>& out)
	{
		if (pak.bytes.empty() && !pakMissing && !pak.Open("csgo/pak01_dir.vpk"))
			pakMissing = true;
		if (!pak.bytes.empty() && pak.Read(path, out))
			return true;
		std::ifstream file("csgo/" + path, std::ios::binary);
		if (!file)
			return false;
		out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		return !out.empty();
	}
}
