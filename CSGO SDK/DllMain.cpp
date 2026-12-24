#include "source.hpp"
#include "Utils/InputSys.hpp"
#include "Utils/InsecureGuard.hpp"

#pragma disable(warning:4099)


#include "Utils/Threading/threading.h"
#include "Utils/Threading/shared_mutex.h"
#include "SDK/displacement.hpp"
#include "SDK/CVariables.hpp"
#include "Utils/CrashHandler.hpp"
#include "Vintage/host.hpp"

// undone on unload, or the next exception would land in the freed DLL
static PVOID faultLogger = nullptr;
static LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;
LONG WINAPI CrashHandlerWrapper( struct _EXCEPTION_POINTERS* exception );
#include "Libraries/minhook-master/include/MinHook.h"
#include <thread>

#include "Features/Rage/TickbaseShift.hpp"

#include <iomanip> 

static Semaphore dispatchSem;
static SharedMutex smtx;

using ThreadIDFn = int( _cdecl* )( );

ThreadIDFn AllocateThreadID;
ThreadIDFn FreeThreadID;

int AllocateThreadIDWrapper( ) {
	return AllocateThreadID( );
}

int FreeThreadIDWrapper( ) {
	return FreeThreadID( );
}

template<typename T, T& Fn>
static void AllThreadsStub( void* ) {
	dispatchSem.Post( );
	smtx.rlock( );
	smtx.runlock( );
	Fn( );
}


// TODO: Build this into the threading library
template<typename T, T& Fn>
static void DispatchToAllThreads( void* data ) {
	smtx.wlock( );

	for( size_t i = 0; i < Threading::numThreads; i++ )
		Threading::QueueJobRef( AllThreadsStub<T, Fn>, data );

	for( size_t i = 0; i < Threading::numThreads; i++ )
		dispatchSem.Wait( );

	smtx.wunlock( );

	Threading::FinishQueue( false );
}

struct DllArguments {
	HMODULE hModule;
	LPVOID lpReserved;
};

LONG WINAPI CrashHandlerWrapper( struct _EXCEPTION_POINTERS* exception );

// before the DLL frees itself: a handler left registered would point the game's next exception into unmapped code
static void RemoveCrashHandlers( ) {
	RemoveVectoredExceptionHandler( faultLogger );
	RemoveFatalLoggers( );
	// the game installs its own crash filter over ours; only put the old one back if ours is still on top
	const LPTOP_LEVEL_EXCEPTION_FILTER current = SetUnhandledExceptionFilter( previousFilter );
	if( current != CrashHandlerWrapper )
		SetUnhandledExceptionFilter( current );
}

// the last of an unload or a failed setup: worker threads, crash handlers, then the DLL itself
[[noreturn]] static void FreeSelf( DllArguments* pArgs, DWORD exitCode ) {
	Threading::FinishQueue( );
	DispatchToAllThreads<decltype( FreeThreadIDWrapper ), FreeThreadIDWrapper>( nullptr );
	Threading::EndThreads( );

	RemoveCrashHandlers( );

	const HMODULE module = pArgs->hModule;
	delete pArgs;
	FreeLibraryAndExitThread( module, exitCode );
}

// The game can be closing while this runs (quit within seconds of its start): client.dll was unloaded under a signature
// scan and the game crashed on its way out (2026-12-20 and 23). Nothing is left to start then, so this thread just ends
static bool CreateInterfaces( void* reserved ) {
	__try {
		return Interfaces::Create( reserved );
	}
	__except( GetModuleHandleA( "server.dll" ) && GetModuleHandleA( "client.dll" ) ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER ) {
		ExitThread( EXIT_FAILURE );
	}
}

DWORD WINAPI Entry( DllArguments* pArgs ) {
	// VINTAGE_INSECURE_GUARD (see Utils/InsecureGuard.hpp and CLAUDE.md): insecure, HvH servers only
	if( !LaunchedInsecure( ) ) {
		MessageBoxA( nullptr, "Launch CS:GO with -insecure.", "Vintage", MB_ICONERROR );
		RemoveCrashHandlers( );
		FreeLibraryAndExitThread( pArgs->hModule, EXIT_FAILURE );
	}

	g_Vars.globals.user_info = *( CVariables::GLOBAL::cheat_header_t* )pArgs->hModule;
	g_Vars.globals.c_login = reinterpret_cast< const char* >( pArgs->hModule );
	g_Vars.globals.hModule = pArgs->hModule;

	auto tier0 = GetModuleHandleA( XorStr( "tier0.dll" ) );

	AllocateThreadID = ( ThreadIDFn )GetProcAddress( tier0, XorStr( "AllocateThreadID" ) );
	FreeThreadID = ( ThreadIDFn )GetProcAddress( tier0, XorStr( "FreeThreadID" ) );

	Threading::InitThreads( );

	DispatchToAllThreads<decltype( AllocateThreadIDWrapper ), AllocateThreadIDWrapper>( nullptr );

	// b1g fart.
	static bool bDownloaded = false;
	if( !bDownloaded ) {
		// XDDXD
		g_Vars.menu.key.key = VK_INSERT;
		// xd v2 :D
		g_Vars.rage.key.cond = 2;
		bDownloaded = true;
	}

	// Create fails only before its first change to the game, so there is nothing to unhook: free the DLL, or it
	// stayed loaded without a menu and the launcher refused every retry as "already loaded"
	if( !CreateInterfaces( pArgs->lpReserved ) ) {
		MessageBoxA( nullptr, "Vintage couldn't start: the game hasn't finished loading, or isn't build 1.36.2.9.\n"
			"Inject again from the main menu.", "Vintage", MB_ICONERROR );
		FreeSelf( pArgs, EXIT_FAILURE );
	}

	Interfaces::m_pInputSystem->EnableInput( true );

	for( auto& child : g_Vars.m_children ) {
		child->Save( );

		auto json = child->GetJson( );
		g_Vars.m_json_default_cfg[ child->GetName( ) ] = ( json );
	}

	// unload (the menu's footer button): the menu lets go of DirectX on the game's next frames, the hooks come
	// out, calls already inside them get time to return, and the DLL frees itself so it can be injected again
	while( !g_Vars.globals.hackUnload )
		Sleep( 100 );
	// until the menu and renderer have let go of DirectX, however long the game sits minimised (no Present then):
	// giving up after 2 s left default-pool textures alive, and the next Reset failed
	// and until a render frame has taken the game-side overrides off (weather entity, fog, shadows, rain alpha): the
	// hooks came out after Present's two frames, which at low fps could be before that frame ran
	while( !vintage::host::renderReleased || !vintage::host::gameRestored )
		Sleep( 50 );

	Interfaces::Destroy( );
	Sleep( 500 );

	FreeSelf( pArgs, EXIT_SUCCESS );
}

LONG WINAPI CrashHandlerWrapper( struct _EXCEPTION_POINTERS* exception ) {
	auto ret = ICrashHandler::Get( )->OnCrashProgramm( exception );
	return ret;
}

BOOL APIENTRY DllMain( HMODULE hModule, DWORD dwReason, LPVOID lpReserved ) {
	// runs before the CRT destroys our statics; a non-null lpReserved means the whole process is going away
	if( dwReason == DLL_PROCESS_DETACH && lpReserved )
		g_bProcessExiting = true;

	if( dwReason == DLL_PROCESS_ATTACH ) {
		DllArguments* args = new DllArguments( );
		args->hModule = hModule;
		args->lpReserved = lpReserved;

		previousFilter = SetUnhandledExceptionFilter( CrashHandlerWrapper );
		faultLogger = AddVectoredExceptionHandler( 1, FaultLogger );
		InstallFatalLoggers( );

		auto thread = CreateThread( nullptr, NULL, LPTHREAD_START_ROUTINE( Entry ), args, NULL, nullptr );
		if( thread ) {
			strcpy( g_Vars.globals.user_info.username, XorStr( "admin" ) );
			g_Vars.globals.user_info.sub_expiration = 99999999999999999; // sencible date

			CloseHandle( thread );

			return TRUE;
		}
	}

	return FALSE;
}