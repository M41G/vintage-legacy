#include "CrashHandler.hpp"
#include "LogSystem.hpp"
#include <cstdlib>
#include <stdlib.h>

class CrashHandler : public ICrashHandler {
public:
   long __stdcall OnCrashProgramm( struct _EXCEPTION_POINTERS* ) override;

private:
};

Encrypted_t<ICrashHandler> ICrashHandler::Get( ) {
   static CrashHandler instance;
   return &instance;
}

long __stdcall CrashHandler::OnCrashProgramm( struct _EXCEPTION_POINTERS* ExceptionInfo ) {
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "---------------------------------" ) );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "base: 0x%p" ), g_Vars.globals.hModule );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "exception at: 0x%p, magic: %s" ), ExceptionInfo->ExceptionRecord->ExceptionAddress, g_Vars.globals.szLastHookCalled.c_str( ) );

   int m_ExceptionCode = ExceptionInfo->ExceptionRecord->ExceptionCode;
   int m_exceptionInfo_0 = ExceptionInfo->ExceptionRecord->ExceptionInformation[ 0 ];
   int m_exceptionInfo_1 = ExceptionInfo->ExceptionRecord->ExceptionInformation[ 1 ];
   int m_exceptionInfo_2 = ExceptionInfo->ExceptionRecord->ExceptionInformation[ 2 ];

   switch ( m_ExceptionCode ) {
	  case EXCEPTION_ACCESS_VIOLATION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_ACCESS_VIOLATION" ) );
	  if ( m_exceptionInfo_0 == 0 ) {
		 // bad read
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Attempted to read from: 0x%08x" ), m_exceptionInfo_1 );
	  } else if ( m_exceptionInfo_0 == 1 ) {
		 // bad write
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Attempted to write to: 0x%08x" ), m_exceptionInfo_1 );
	  } else if ( m_exceptionInfo_0 == 8 ) {
		 // user-mode data execution prevention (DEP)
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Data Execution Prevention (DEP) at: 0x%08x" ), m_exceptionInfo_1 );
	  } else {
		 // unknown, shouldn't happen
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Unknown access violation at: 0x%08x" ), m_exceptionInfo_1 );
	  }
	  break;

	  case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_ARRAY_BOUNDS_EXCEEDED" ) );
	  break;

	  case EXCEPTION_BREAKPOINT:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_BREAKPOINT" ) );
	  break;

	  case EXCEPTION_DATATYPE_MISALIGNMENT:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_DATATYPE_MISALIGNMENT" ) );
	  break;

	  case EXCEPTION_FLT_DENORMAL_OPERAND:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_DENORMAL_OPERAND" ) );
	  break;

	  case EXCEPTION_FLT_DIVIDE_BY_ZERO:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_DIVIDE_BY_ZERO" ) );
	  break;

	  case EXCEPTION_FLT_INEXACT_RESULT:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_INEXACT_RESULT" ) );
	  break;

	  case EXCEPTION_FLT_INVALID_OPERATION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_INVALID_OPERATION" ) );
	  break;

	  case EXCEPTION_FLT_OVERFLOW:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_OVERFLOW" ) );
	  break;

	  case EXCEPTION_FLT_STACK_CHECK:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_STACK_CHECK" ) );
	  break;

	  case EXCEPTION_FLT_UNDERFLOW:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_FLT_UNDERFLOW" ) );
	  break;

	  case EXCEPTION_ILLEGAL_INSTRUCTION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_ILLEGAL_INSTRUCTION" ) );
	  break;

	  case EXCEPTION_IN_PAGE_ERROR:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_IN_PAGE_ERROR" ) );
	  if ( m_exceptionInfo_0 == 0 ) {
		 // bad read
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Attempted to read from: 0x%08x" ), m_exceptionInfo_1 );
	  } else if ( m_exceptionInfo_0 == 1 ) {
		 // bad write
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Attempted to write to: 0x%08x" ), m_exceptionInfo_1 );
	  } else if ( m_exceptionInfo_0 == 8 ) {
		 // user-mode data execution prevention (DEP)
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Data Execution Prevention (DEP) at: 0x%08x" ), m_exceptionInfo_1 );
	  } else {
		 // unknown, shouldn't happen
		 ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "Unknown access violation at: 0x%08x" ), m_exceptionInfo_1 );
	  }

	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "NTSTATUS: 0x%08x" ), m_exceptionInfo_2 );
	  break;

	  case EXCEPTION_INT_DIVIDE_BY_ZERO:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_INT_DIVIDE_BY_ZERO" ) );
	  break;

	  case EXCEPTION_INT_OVERFLOW:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_INT_OVERFLOW" ) );
	  break;

	  case EXCEPTION_INVALID_DISPOSITION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_INVALID_DISPOSITION" ) );
	  break;

	  case EXCEPTION_NONCONTINUABLE_EXCEPTION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_NONCONTINUABLE_EXCEPTION" ) );
	  break;

	  case EXCEPTION_PRIV_INSTRUCTION:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_PRIV_INSTRUCTION" ) );
	  break;

	  case EXCEPTION_SINGLE_STEP:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_SINGLE_STEP" ) );
	  break;

	  case EXCEPTION_STACK_OVERFLOW:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: EXCEPTION_STACK_OVERFLOW" ) );
	  break;

	  case DBG_CONTROL_C:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: DBG_CONTROL_C" ) );
	  break;

	  default:
	  ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "CODE: %08x" ), m_ExceptionCode );
   }

   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "---------------------------------" ) );

   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "asm registers:" ) );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "eax: 0x%08x | esi: 0x%08x" ), ExceptionInfo->ContextRecord->Eax, ExceptionInfo->ContextRecord->Esi );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "ebx: 0x%08x | edi: 0x%08x" ), ExceptionInfo->ContextRecord->Ebx, ExceptionInfo->ContextRecord->Edi );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "ecx: 0x%08x | ebp: 0x%08x" ), ExceptionInfo->ContextRecord->Ecx, ExceptionInfo->ContextRecord->Ebp );
   ILogSystem::Get( )->Log( XorStr( ".ams" ), XorStr( "edx: 0x%08x | esp: 0x%08x" ), ExceptionInfo->ContextRecord->Edx, ExceptionInfo->ContextRecord->Esp );

   return EXCEPTION_CONTINUE_SEARCH;
}

// A fault in our code, heap corruption or a stack overflow goes to log.crash in the game folder, with the offsets of
// our functions found on the stack (read them against Vintage.map.live), then carries on as it would have. First
// chance, because the game installs its own crash handler over ours. Stack buffers and plain file calls only, as the
// heap may be the thing that broke; CreateFileW still takes a little of it, so a heap-corruption entry can be lost.
long __stdcall FaultLogger(struct _EXCEPTION_POINTERS* info) {
	constexpr DWORD HEAP_CORRUPTION = 0xC0000374;
	const DWORD code = info->ExceptionRecord->ExceptionCode;
	// not stack overflows: this runs on the overflowed stack, with too little left for its buffers, and faulting
	// again there ends the game on the spot with no dump at all. Left alone, Windows and the game can dump it
	if (code != EXCEPTION_ACCESS_VIOLATION && code != HEAP_CORRUPTION)
		return EXCEPTION_CONTINUE_SEARCH;

	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&FaultLogger), &self);
	const uintptr_t base = uintptr_t(self);
	const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
	uintptr_t codeStart = base, codeEnd = base + nt->OptionalHeader.SizeOfImage;
	const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
		if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
			codeStart = base + section->VirtualAddress;
			codeEnd = codeStart + section->Misc.VirtualSize;
			break;
		}

	// access violations elsewhere are the game's own business (it probes memory under SEH), but for a jump to a bad
	// address: that is never a probe, and the game dying on one left no trace here (logs: a call through a freed HUD
	// panel on a server switch, found only in Steam's dump)
	const uintptr_t at = uintptr_t(info->ExceptionRecord->ExceptionAddress);
	const bool ours = at >= codeStart && at < codeEnd;
	constexpr ULONG_PTR EXECUTE = 8;
	const bool wildJump = code == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->ExceptionInformation[0] == EXECUTE;
	// a few entries a run, not one: the first fault logged is not always the one that ends the game
	// a fault in the game's code still counts when one of ours called it (a bad pointer passed in, or a game function
	// called from a hook): the game ending mid-round left nothing here (logs: no log.crash entry, no Windows report).
	// Only the innermost frames: deep in the stack, every game frame sits above some hook of ours
	const auto tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
	const auto top = reinterpret_cast<const uintptr_t*>(info->ContextRecord->Esp), end = static_cast<const uintptr_t*>(tib->StackBase);
	const bool stackReadable = top >= static_cast<const uintptr_t*>(tib->StackLimit) && top < end;
	bool weCalledIt = false;
	if (stackReadable)
		for (auto p = top; p + 1 <= end && p < top + 64 && !weCalledIt; ++p)
			weCalledIt = *p >= codeStart && *p < codeEnd;
	if (code == EXCEPTION_ACCESS_VIOLATION && !ours && !wildJump && !weCalledIt)
		return EXCEPTION_CONTINUE_SEARCH;
	// two budgets: faults in game code we only called (the game's own memory probes, which it catches, mostly) get their
	// own, or four of them used up the entries and the real crash after left none (audit)
	static volatile LONG logged = 0, loggedCalled = 0;
	constexpr LONG MOST_ENTRIES = 4, MOST_CALLED_ENTRIES = 3;
	const bool calledOnly = code == EXCEPTION_ACCESS_VIOLATION && !ours && !wildJump;
	if (calledOnly ? InterlockedIncrement(&loggedCalled) > MOST_CALLED_ENTRIES : InterlockedIncrement(&logged) > MOST_ENTRIES)
		return EXCEPTION_CONTINUE_SEARCH;

	char text[1536];
	int length = 0;
	const auto add = [&](const char* format, auto... args) {
		if (length < int(sizeof(text)))
			length += snprintf(text + length, sizeof(text) - length, format, args...);
		length = std::min(length, int(sizeof(text)) - 1);
	};
	add("fault 0x%08lX at %s 0x%X, build %08lX, last hook %s\r\n", code, ours ? "Vintage+" : "outside, address",
		unsigned(ours ? at - base : at), nt->FileHeader.TimeDateStamp, g_Vars.globals.szLastHookCalled.c_str());
	if (code == EXCEPTION_ACCESS_VIOLATION)
		add("  %s 0x%08X\r\n", wildJump ? "jump to" : info->ExceptionRecord->ExceptionInformation[0] ? "write to" : "read from",
			unsigned(info->ExceptionRecord->ExceptionInformation[1]));
	add("  our return addresses on the stack, innermost first:");
	int found = 0;
	// a wild jump can leave esp anywhere: only this thread's own stack is safe to read in here
	if (stackReadable)
		for (auto p = top; p + 1 <= end && found < 40; ++p)
			if (*p >= codeStart && *p < codeEnd) {
				add(" +0x%X", unsigned(*p - base));
				++found;
			}
	add("\r\n");

	wchar_t path[MAX_PATH];
	DWORD size = GetModuleFileNameW(nullptr, path, MAX_PATH);
	while (size > 0 && path[size - 1] != L'\\')
		--size;
	if (size + 10 < MAX_PATH) {
		wcscpy_s(path + size, MAX_PATH - size, L"log.crash");
		const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written;
			WriteFile(file, text, DWORD(length), &written, nullptr);
			CloseHandle(file);
		}
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

// The C runtime ends the process on its own, past every exception handler, for a bad argument to a safe function
// (strcat_s, strcpy_s past the buffer), an uncaught C++ exception, or a pure virtual call: no log.crash entry and no
// Windows report. These write one line first, with the last hook and our return addresses, then let it end as before
namespace {
	void LogFatal(const char* what) {
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCWSTR>(&LogFatal), &self);
		const uintptr_t base = uintptr_t(self);
		const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
		char text[768];
		int length = snprintf(text, sizeof(text), "fatal: %s, build %08lX, last hook %s\r\n  our return addresses, innermost first:",
			what, nt->FileHeader.TimeDateStamp, g_Vars.globals.szLastHookCalled.c_str());
		void* frames[24];
		const USHORT count = RtlCaptureStackBackTrace(1, 24, frames, nullptr);
		for (USHORT i = 0; i < count && length < int(sizeof(text)) - 16; ++i)
			if (uintptr_t(frames[i]) >= base && uintptr_t(frames[i]) < base + nt->OptionalHeader.SizeOfImage)
				length += snprintf(text + length, sizeof(text) - length, " +0x%X", unsigned(uintptr_t(frames[i]) - base));
		length += snprintf(text + length, sizeof(text) - length, "\r\n");
		wchar_t path[MAX_PATH];
		DWORD size = GetModuleFileNameW(nullptr, path, MAX_PATH);
		while (size > 0 && path[size - 1] != L'\\')
			--size;
		if (size + 10 >= MAX_PATH)
			return;
		wcscpy_s(path + size, MAX_PATH - size, L"log.crash");
		const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written;
			WriteFile(file, text, DWORD(length), &written, nullptr);
			CloseHandle(file);
		}
	}
	_invalid_parameter_handler s_previousInvalidParameter = nullptr;
	void __cdecl OnInvalidParameter(const wchar_t* expression, const wchar_t* function, const wchar_t* file, unsigned line, uintptr_t reserved) {
		LogFatal("bad argument to a C runtime function (strcat_s, strcpy_s or similar)");
		if (s_previousInvalidParameter)
			s_previousInvalidParameter(expression, function, file, line, reserved);
		else // with none set the runtime ends the process here; returning let it run on with an emptied buffer (audit)
			__fastfail(FAST_FAIL_INVALID_ARG);
	}
	_purecall_handler s_previousPurecall = nullptr;
	void __cdecl OnPurecall() {
		LogFatal("pure virtual function call");
		if (s_previousPurecall)
			s_previousPurecall();
	}
}

void InstallFatalLoggers() {
	s_previousInvalidParameter = _set_invalid_parameter_handler(OnInvalidParameter);
	// no std::set_terminate: the runtime keeps it per thread, so set from here it only ever covered the loader thread,
	// and one set on the game's threads would point into unloaded code after an unload (audit).
	// shortcut: an uncaught C++ exception on a game thread leaves no log.crash line (Windows' dump has it); add a
	// terminate logger per hook thread, removed before unload, if one turns up
	s_previousPurecall = _set_purecall_handler(OnPurecall);
}

void RemoveFatalLoggers() {
	_set_invalid_parameter_handler(s_previousInvalidParameter);
	_set_purecall_handler(s_previousPurecall);
}
