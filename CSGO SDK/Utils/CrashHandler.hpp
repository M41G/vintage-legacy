#pragma once
#include "../SDK/sdk.hpp"

class __declspec( novtable ) ICrashHandler : public NonCopyable {
public:
   static Encrypted_t<ICrashHandler> Get( );
   virtual long __stdcall OnCrashProgramm( struct _EXCEPTION_POINTERS* ) = NULL;
   
protected:
   ICrashHandler( ) {

   }
   virtual ~ICrashHandler( ) {

   }
};

// first-chance fault logger (log.crash next to the game); registered before the game's own handler can take over
long __stdcall FaultLogger(struct _EXCEPTION_POINTERS* info);
// the C runtime's own process-ending paths (bad argument, uncaught exception, pure call) write to log.crash first
void InstallFatalLoggers();
void RemoveFatalLoggers();
