#include "LogSystem.hpp"
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>

class LogSystem : public ILogSystem {
public:
   void Log( const char* file_fmt, const char* fmt, ... ) override;
private:
   std::string GetTimestamp( );

};

Encrypted_t<ILogSystem> ILogSystem::Get( ) {
   static LogSystem instance;
   return &instance;
}

void LogSystem::Log( const char* file_fmt, const char* fmt, ... ) {
   // debug logs follow Debug output's "Log files"; the crash handler's log.ams always writes
   if ( !fmt || ( !( g_Vars.misc.debug_output & 2 ) && std::strcmp( file_fmt, ".ams" ) != 0 ) ) return;

   va_list va_alist;
   char logBuf[ 4096 ] = { 0 }; // [shot] blocks run to ~1600 chars; 1024 cut them off unterminated

   va_start( va_alist, fmt );
   _vsnprintf( logBuf, sizeof( logBuf ) - 1, fmt, va_alist );
   va_end( va_alist );
   logBuf[ sizeof( logBuf ) - 1 ] = 0;

   std::ofstream file;

   file.open( std::string( XorStr( "log" ) ).append( file_fmt ), std::ios::app );

   file << GetTimestamp( ) << " " << logBuf << std::endl;
    
   file.close( );
}

std::string LogSystem::GetTimestamp( ) {
   std::time_t t = std::time( nullptr );
   std::tm tm;
   localtime_s( &tm, &t );
   std::locale loc( std::cout.getloc( ) );

   std::basic_stringstream<char> ss;
   ss.imbue( loc );
   ss << std::put_time( &tm, XorStr( "[%A %b %e %H:%M:%S %Y]" ) );

   return ss.str( );
}
