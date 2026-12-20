#include "EventLogger.hpp"
#include "../../source.hpp"
#include "../../Vintage/host.hpp"
#include <cctype>
#include <cstring>

namespace {
	Color RunColor(char code) {
		switch (code) {
		case 2: return g_Vars.misc.print_color ? g_Vars.misc.log_color.ToRegularColor() : g_Vars.menu.ascent.ToRegularColor();
		case 3: return Color(255, 108, 108);
		case 4: return Color(255, 255, 255);
		case 5: return Color(135, 140, 152);
		case 6: return Color(120, 222, 140);
		case 7: return Color(255, 190, 95);
		default: return Color(215, 219, 226);
		}
	}

	void Print(Color color, const std::string& text) {
		if (!text.empty())
			Interfaces::m_pCvar->ConsoleColorPrintf(color, "%s", text.c_str()); // names may hold '%': never the format
	}
}

class CLogger : public ILoggerEvent {
public:
	void PushEvent(std::string msg, bool visualise = true) override;
};

Encrypted_t<ILoggerEvent> ILoggerEvent::Get() {
	static CLogger instance;
	return &instance;
}

void CLogger::PushEvent(std::string msg, bool visualise) {
	if (visualise)
		vintage::host::PushLog(msg.c_str());

	Print(RunColor(2), XorStr("[Vintage] "));
	char code = 1;
	std::string run;
	for (const char ch : msg) {
		if ((ch >= 1 && ch <= 7) || ch == '\n') {
			Print(RunColor(code), run);
			run.clear();
			if (ch == '\n')
				Print(RunColor(5), XorStr("\n   > "));
			else
				code = ch;
			continue;
		}
		run += ch;
	}
	Print(RunColor(code), run);
	Interfaces::m_pCvar->ConsoleColorPrintf(Color(255, 255, 255), "\n");
}

void PrintDebugLine(const char* line, Color tagColor) {
	if (!(g_Vars.misc.debug_output & 1)) // Debug output: console off
		return;
	// a block (the [shot] report): each of its lines on its own, so every "label:" is found
	if (const char* newline = std::strchr(line, '\n')) {
		PrintDebugLine(std::string(line, newline).c_str(), tagColor);
		if (newline[1])
			PrintDebugLine(newline + 1, tagColor);
		return;
	}
	const Color text(185, 190, 200), number(245, 245, 245), good(120, 222, 140), bad(255, 108, 108);
	const char* p = line;

	// "[tag]" first, then an indented "label:" (the [shot] block's lines)
	if (*p == '[') {
		const char* end = std::strchr(p, ']');
		if (end) {
			Print(tagColor, std::string(p, end + 1));
			p = end + 1;
		}
	}
	else {
		const char* q = p;
		while (*q == ' ')
			++q;
		const char* word = q;
		while (std::isalpha(static_cast<unsigned char>(*q)) || *q == ' ' && q - word < 12 && std::isalpha(static_cast<unsigned char>(q[1])))
			++q;
		if (*q == ':' && q > word) {
			Print(tagColor, std::string(p, q + 1));
			p = q + 1;
		}
	}

	std::string run;
	Color runColor = text;
	const auto flush = [&](Color next) {
		if (next.RGBA[0] != runColor.RGBA[0] || next.RGBA[1] != runColor.RGBA[1] || next.RGBA[2] != runColor.RGBA[2]) {
			Print(runColor, run);
			run.clear();
			runColor = next;
		}
	};
	const auto word = [](const char* at, const char* w) {
		const size_t n = std::strlen(w);
		return std::strncmp(at, w, n) == 0 && !std::isalnum(static_cast<unsigned char>(at[n]));
	};
	for (const char* c = p; *c;) {
		const bool boundary = c == line || !std::isalnum(static_cast<unsigned char>(c[-1]));
		if (boundary && (word(c, "HIT") || word(c, "OK") || word(c, "MISS"))) {
			const size_t n = c[0] == 'M' ? 4 : c[0] == 'H' ? 3 : 2;
			flush(c[0] == 'M' ? bad : good);
			run.append(c, n);
			c += n;
			continue;
		}
		// a number: digits with a sign, point or percent, not part of a word (p18, x2)
		const bool signedDigit = (*c == '-' || *c == '+') && std::isdigit(static_cast<unsigned char>(c[1]));
		if (boundary && (std::isdigit(static_cast<unsigned char>(*c)) || signedDigit)) {
			flush(number);
			do run += *c++; while (std::isdigit(static_cast<unsigned char>(*c)) || (*c == '.' && std::isdigit(static_cast<unsigned char>(c[1]))) || *c == '%');
			continue;
		}
		flush(text);
		run += *c++;
	}
	Print(runColor, run);
	Interfaces::m_pCvar->ConsoleColorPrintf(text, "\n");
}
