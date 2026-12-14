#include "source.hpp"
#include "Utils/InputSys.hpp"
#include "Utils/defs.hpp"
#include "Utils/InsecureGuard.hpp"

#pragma disable(warning:4099)


#include "Utils/Threading/threading.h"
#include "Utils/Threading/shared_mutex.h"
#include "SDK/displacement.hpp"
#include "SDK/CVariables.hpp"
#include "Utils/CrashHandler.hpp"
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

DWORD WINAPI Entry( DllArguments* pArgs ) {
	// VINTAGE_INSECURE_GUARD (see Utils/InsecureGuard.hpp and CLAUDE.md): insecure, HvH servers only
	if( !LaunchedInsecure( ) ) {
		MessageBoxA( nullptr, "Launch CS:GO with -insecure.", "Vintage", MB_ICONERROR );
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

	if( Interfaces::Create( pArgs->lpReserved ) ) {
		Interfaces::m_pInputSystem->EnableInput( true );

		for( auto& child : g_Vars.m_children ) {
			child->Save( );

			auto json = child->GetJson( );
			g_Vars.m_json_default_cfg[ child->GetName( ) ] = ( json );
		}


#ifndef DEV
		while( true ) {
			std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
		}
#endif // !DEV
	}

#ifdef DEV
	while( !g_Vars.globals.hackUnload ) {
		Sleep( 100 );
	}

	Interfaces::Destroy( );

	Sleep( 500 );

	Threading::FinishQueue( );

	DispatchToAllThreads<decltype( FreeThreadIDWrapper ), FreeThreadIDWrapper>( nullptr );

	Threading::EndThreads( );

	fclose( ( FILE* )stdin );
	fclose( ( FILE* )stdout );
	FreeConsole( );

	FreeLibraryAndExitThread( pArgs->hModule, EXIT_SUCCESS );

	delete pArgs;
#else
	return FALSE;
#endif
}

LONG WINAPI CrashHandlerWrapper( struct _EXCEPTION_POINTERS* exception ) {
	auto ret = ICrashHandler::Get( )->OnCrashProgramm( exception );
	return ret;
}

BOOL APIENTRY DllMain( HMODULE hModule, DWORD dwReason, LPVOID lpReserved ) {
	if( dwReason == DLL_PROCESS_ATTACH ) {
		DllArguments* args = new DllArguments( );
		args->hModule = hModule;
		args->lpReserved = lpReserved;

		SetUnhandledExceptionFilter( CrashHandlerWrapper );
		//AddVectoredExceptionHandler( 1, CrashHandlerWrapper );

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