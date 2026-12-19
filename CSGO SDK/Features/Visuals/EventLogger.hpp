#pragma once
#include "../../SDK/sdk.hpp"

// colour runs inside an event message: each starts a run that lasts to the next. Adjacent literals keep a following
// hex digit out of the escape: LOG_NAME "abc", never "\x02abc". A '\n' starts the indented second line
#define LOG_TEXT  "\x01"
#define LOG_NAME  "\x02" // player names, in the accent
#define LOG_BAD   "\x03" // hit groups, harm, misses
#define LOG_VALUE "\x04" // numbers
#define LOG_MUTED "\x05" // details
#define LOG_GOOD  "\x06"
#define LOG_WARN  "\x07" // reasons

// a player name for an event message: control bytes (our colour runs, a line break) taken out, so a name can't recolour
// or split the line it's in
inline std::string LogName(const char* name) {
	std::string clean;
	for (const char* c = name; c && *c; ++c)
		if (static_cast<unsigned char>(*c) >= 0x20)
			clean += *c;
	return clean;
}

class __declspec(novtable) ILoggerEvent : NonCopyable {
public:
	static Encrypted_t<ILoggerEvent> Get();
	// on screen (when visualise) and in the console, both coloured by the LOG_* runs in msg
	virtual void PushEvent(std::string msg, bool visualise = true) = NULL;
protected:
	ILoggerEvent() { };
	virtual ~ILoggerEvent() { };
};

// a debug line ("[autostop] ...", the [shot] block) to the console: its [tag] and any "label:" at the start in
// tagColor, numbers bright, HIT/OK green, MISS red, the rest light grey
void PrintDebugLine(const char* line, Color tagColor);
