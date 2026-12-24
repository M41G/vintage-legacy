#pragma once
// The few Win32 names the menu code uses, over Emscripten's in-memory file system. Paths keep their backslashes up to
// fopen, which the link step wraps (platform.cpp).
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <string>
#include <strings.h>

using BOOL = int;
using BYTE = unsigned char;
using WORD = unsigned short;
using DWORD = uint32_t;
using UINT = unsigned;
using LONG = int32_t;
using ULONGLONG = uint64_t;
using HRESULT = int32_t;
using WCHAR = wchar_t;
using LPCWSTR = const wchar_t*;
using LRESULT = intptr_t;
using LPARAM = intptr_t;
using WPARAM = uintptr_t;
using HANDLE = void*;
using HWND = struct HWND__*;
using HMODULE = void*;
using HINSTANCE = void*;
using errno_t = int;

#define __forceinline inline
#define WINAPI
#define TRUE 1
#define FALSE 0
constexpr int MAX_PATH = 260;
constexpr UINT CP_UTF8 = 65001;
constexpr DWORD MB_ERR_INVALID_CHARS = 8, WC_ERR_INVALID_CHARS = 128;
constexpr DWORD MOVEFILE_REPLACE_EXISTING = 1, MOVEFILE_WRITE_THROUGH = 8;
constexpr DWORD FILE_ATTRIBUTE_DIRECTORY = 16, INVALID_FILE_ATTRIBUTES = 0xFFFFFFFF;
constexpr int SM_CYSCREEN = 1;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)

struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; }; // here: seconds since 1970
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
struct WIN32_FIND_DATAW {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow;
	WCHAR cFileName[MAX_PATH];
};

DWORD GetModuleFileNameW(HMODULE, WCHAR* out, DWORD size);
UINT GetWindowsDirectoryW(WCHAR* out, UINT size);
DWORD GetFileAttributesW(const WCHAR* path);
BOOL DeleteFileW(const WCHAR* path);
BOOL MoveFileExW(const WCHAR* from, const WCHAR* to, DWORD flags);
BOOL MoveFileExA(const char* from, const char* to, DWORD flags);
HANDLE FindFirstFileW(const WCHAR* pattern, WIN32_FIND_DATAW* found);
BOOL FindNextFileW(HANDLE search, WIN32_FIND_DATAW* found);
BOOL FindClose(HANDLE search);
BOOL FileTimeToLocalFileTime(const FILETIME* in, FILETIME* out);
BOOL FileTimeToSystemTime(const FILETIME* in, SYSTEMTIME* out);
void GetLocalTime(SYSTEMTIME* out);
int GetSystemMetrics(int index);
ULONGLONG GetTickCount64();
int MultiByteToWideChar(UINT, DWORD, const char* text, int length, WCHAR* out, int size);
int WideCharToMultiByte(UINT, DWORD, const WCHAR* text, int length, char* out, int size, const char*, BOOL*);

errno_t _wfopen_s(FILE** file, const WCHAR* path, const WCHAR* mode);
errno_t fopen_s(FILE** file, const char* path, const char* mode);
int _wremove(const WCHAR* path);
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }
inline int _wcsicmp(const WCHAR* a, const WCHAR* b) { return wcscasecmp(a, b); }
inline errno_t localtime_s(tm* out, const time_t* when) { return localtime_r(when, out) ? 0 : 1; }
inline char* strtok_s(char* text, const char* separators, char** next) { return strtok_r(text, separators, next); }
template <size_t N> errno_t strcat_s(char (&out)[N], const char* text) { strncat(out, text, N - 1 - strlen(out)); return 0; }
template <size_t N> errno_t strcpy_s(char (&out)[N], const char* text) { snprintf(out, N, "%s", text); return 0; }
#define sprintf_s snprintf
