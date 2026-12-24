#include "CClientState.hpp"
#include "../Displacement.hpp"

int& CClientState::m_nDeltaTick( ) {
   return *( int* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_nDeltaTick );
}

int& CClientState::m_nLastOutgoingCommand( ) {
   return *( int* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_nLastOutgoingCommand );
}

int& CClientState::m_nChokedCommands( ) {
   return *( int* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_nChokedCommands );
}

int& CClientState::m_nLastCommandAck( ) {
   return *( int* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_nLastCommandAck );
}

int CClientState::m_nCommandAck( ) {
   // engine.dll 1.36.2.9: PacketStart (0x1025de00) writes it, PacketEnd (0x1025de20) copies it to the last one, 8 bytes before
   return *( int* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_nLastCommandAck + 8 );
}

int& CClientState::m_nMaxClients( ) {
   return *( int* ) ( ( uintptr_t ) this + 0x0310 );
}

bool& CClientState::m_bIsHLTV( ) {
   return *( bool* ) ( ( uintptr_t ) this + Engine::Displacement.CClientState.m_bIsHLTV );
}

CEventInfo* CClientState::m_pEvents( ) {
   return *( CEventInfo** ) ( ( uintptr_t ) this + 0x4DEC );
}

