// Win32 file calls over Emscripten's in-memory file system. Saved configs last until the page is closed.
#include <windows.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <emscripten.h>
#include <algorithm>
#include <vector>

namespace
{
	std::string Slashes(std::string path)
	{
		std::replace(path.begin(), path.end(), '\\', '/');
		return path;
	}

	std::string Narrow(const WCHAR* text)
	{
		char out[MAX_PATH * 4] = "";
		WideCharToMultiByte(CP_UTF8, 0, text, -1, out, sizeof(out), nullptr, nullptr);
		return Slashes(out);
	}

	struct Search { std::vector<std::string> files; size_t next = 0; };
}

// every fopen of the build comes here (-Wl,--wrap=fopen): the menu's own paths have backslashes
extern "C" FILE* __real_fopen(const char* path, const char* mode);
extern "C" FILE* __wrap_fopen(const char* path, const char* mode) { return __real_fopen(Slashes(path).c_str(), mode); }

DWORD GetModuleFileNameW(HMODULE, WCHAR* out, DWORD size)
{
	return DWORD(swprintf(out, size, L"/app\\vintage.exe"));
}

UINT GetWindowsDirectoryW(WCHAR* out, UINT size) { return UINT(swprintf(out, size, L"/app")); }

DWORD GetFileAttributesW(const WCHAR* path)
{
	struct stat info;
	if (stat(Narrow(path).c_str(), &info) != 0)
		return INVALID_FILE_ATTRIBUTES;
	return S_ISDIR(info.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
}

BOOL DeleteFileW(const WCHAR* path) { return unlink(Narrow(path).c_str()) == 0; }
BOOL MoveFileExW(const WCHAR* from, const WCHAR* to, DWORD) { return rename(Narrow(from).c_str(), Narrow(to).c_str()) == 0; }
BOOL MoveFileExA(const char* from, const char* to, DWORD) { return rename(Slashes(from).c_str(), Slashes(to).c_str()) == 0; }
int _wremove(const WCHAR* path) { return unlink(Narrow(path).c_str()); }

errno_t fopen_s(FILE** file, const char* path, const char* mode)
{
	*file = fopen(path, mode);
	return *file ? 0 : 1;
}
errno_t _wfopen_s(FILE** file, const WCHAR* path, const WCHAR* mode) { return fopen_s(file, Narrow(path).c_str(), Narrow(mode).c_str()); }

// only ever asked for "<folder>*.cfg"; the caller checks the extension itself
HANDLE FindFirstFileW(const WCHAR* pattern, WIN32_FIND_DATAW* found)
{
	const std::string path = Narrow(pattern), folder = path.substr(0, path.rfind('/') + 1);
	auto search = new Search;
	if (DIR* open = opendir(folder.c_str())) {
		while (const dirent* entry = readdir(open))
			search->files.push_back(folder + entry->d_name);
		closedir(open);
	}
	if (FindNextFileW(search, found))
		return search;
	delete search;
	return INVALID_HANDLE_VALUE;
}

BOOL FindNextFileW(HANDLE handle, WIN32_FIND_DATAW* found)
{
	auto& search = *static_cast<Search*>(handle);
	if (search.next >= search.files.size())
		return FALSE;
	const std::string& path = search.files[search.next++];
	struct stat info {};
	stat(path.c_str(), &info);
	*found = {};
	found->dwFileAttributes = S_ISDIR(info.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
	found->nFileSizeLow = DWORD(info.st_size);
	found->ftLastWriteTime.dwLowDateTime = DWORD(info.st_mtime);
	MultiByteToWideChar(CP_UTF8, 0, path.c_str() + path.rfind('/') + 1, -1, found->cFileName, MAX_PATH);
	return TRUE;
}

BOOL FindClose(HANDLE search)
{
	delete static_cast<Search*>(search);
	return TRUE;
}

BOOL FileTimeToLocalFileTime(const FILETIME* in, FILETIME* out)
{
	*out = *in; // FileTimeToSystemTime gives local time
	return TRUE;
}

BOOL FileTimeToSystemTime(const FILETIME* in, SYSTEMTIME* out)
{
	const time_t when = in->dwLowDateTime;
	tm local{};
	localtime_r(&when, &local);
	*out = { WORD(local.tm_year + 1900), WORD(local.tm_mon + 1), WORD(local.tm_wday), WORD(local.tm_mday),
	         WORD(local.tm_hour), WORD(local.tm_min), WORD(local.tm_sec), 0 };
	return TRUE;
}

void GetLocalTime(SYSTEMTIME* out)
{
	const FILETIME now = { DWORD(time(nullptr)), 0 };
	FileTimeToSystemTime(&now, out);
}

int GetSystemMetrics(int) { return 1080; }
ULONGLONG GetTickCount64() { return ULONGLONG(emscripten_get_now()); }

int MultiByteToWideChar(UINT, DWORD, const char* text, int length, WCHAR* out, int size)
{
	const std::string in = length < 0 ? std::string(text) : std::string(text, length);
	std::wstring wide;
	for (size_t i = 0; i < in.size();) {
		const unsigned char lead = in[i];
		const int extra = lead < 0x80 ? 0 : (lead & 0xE0) == 0xC0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : (lead & 0xF8) == 0xF0 ? 3 : -1;
		if (extra < 0 || i + extra >= in.size())
			return 0;
		wchar_t code = extra ? lead & (0x3F >> extra) : lead;
		for (int k = 1; k <= extra; ++k) {
			if ((in[i + k] & 0xC0) != 0x80)
				return 0;
			code = code << 6 | (in[i + k] & 0x3F);
		}
		wide += code;
		i += extra + 1;
	}
	const int needed = int(wide.size()) + (length < 0);
	if (!size)
		return needed;
	if (needed > size)
		return 0;
	std::copy_n(wide.c_str(), needed, out);
	return needed;
}

int WideCharToMultiByte(UINT, DWORD, const WCHAR* text, int length, char* out, int size, const char*, BOOL*)
{
	std::string narrow;
	for (int i = 0; length < 0 ? text[i] != 0 : i < length; ++i) {
		const unsigned code = text[i];
		if (code < 0x80)
			narrow += char(code);
		else if (code < 0x800)
			narrow += { char(0xC0 | code >> 6), char(0x80 | (code & 0x3F)) };
		else if (code < 0x10000)
			narrow += { char(0xE0 | code >> 12), char(0x80 | (code >> 6 & 0x3F)), char(0x80 | (code & 0x3F)) };
		else
			narrow += { char(0xF0 | code >> 18), char(0x80 | (code >> 12 & 0x3F)), char(0x80 | (code >> 6 & 0x3F)), char(0x80 | (code & 0x3F)) };
	}
	const int needed = int(narrow.size()) + (length < 0);
	if (!size)
		return needed;
	if (needed > size)
		return 0;
	std::copy_n(narrow.c_str(), needed, out);
	return needed;
}
