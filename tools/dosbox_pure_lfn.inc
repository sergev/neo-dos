// SPDX-License-Identifier: GPL-2.0-or-later
// NEO98: long file names as INT 21h AH=71h has them, for the shared folder
// (tools/dosbox_pure_share.inc, which includes this file).
#include <time.h>
#include <string>
#include <vector>

namespace
{
bool LfnSeparator(char c) { return c == '\\' || c == '/'; }

std::string LfnString(PhysPt at)
{
	std::string s;
	for (unsigned i = 0; i < 260; ++i)
	{
		const char c = (char)mem_readb(at + i);
		if (!c) break;
		s += c;
	}
	return s;
}

std::vector<std::string> LfnSplit(const char* s)
{
	std::vector<std::string> parts;
	std::string part;
	for (;; ++s)
	{
		if (!*s || LfnSeparator(*s))
		{
			if (!part.empty()) parts.push_back(part);
			part.clear();
			if (!*s) break;
			continue;
		}
		part += *s;
	}
	return parts;
}

bool LfnMatch(const char* pattern, const char* name)
{
	for (;;)
	{
		const char p = *pattern;
		if (!p) return !*name;
		if (p == '*')
		{
			while (*pattern == '*') ++pattern;
			// "*.*" and ".*" at the end also take a name without a dot.
			if (pattern[0] == '.' && pattern[1] == '*' && !pattern[2] && !strchr(name, '.')) return true;
			if (!*pattern) return true;
			for (const char* n = name; *n; ++n)
				if (LfnMatch(pattern, n)) return true;
			return LfnMatch(pattern, "");
		}
		if (!*name)
		{
			// Trailing "?" and ".*" match nothing left.
			while (*pattern == '?' || *pattern == '*') ++pattern;
			if (pattern[0] == '.' && (!pattern[1] || (pattern[1] == '*' && !pattern[2]))) return true;
			return !*pattern;
		}
		if (p != '?')
		{
			const char a = (char)((p >= 'a' && p <= 'z') ? p - 32 : p);
			const char b = (char)((*name >= 'a' && *name <= 'z') ? *name - 32 : *name);
			if (a != b) return false;
		}
		++pattern; ++name;
	}
}

std::string LfnLongOf(const Neo98DbpEntry& e) { return e.long_name[0] ? e.long_name : e.name; }

void LfnPut(PhysPt at, const std::string& s, unsigned capacity = 261)
{
	size_t i = 0;
	for (; i < s.size() && i + 1 < capacity; ++i) mem_writeb(at + (PhysPt)i, (Bit8u)s[i]);
	mem_writeb(at + (PhysPt)i, 0);
}

// 100-nanosecond units since 1601 (UTC) of a DOS date and time (local
// time), and back: Windows 98 gave 1 January 2000 0:00 UTC as 1:00 in a
// zone one hour east (71A7h).
Bit64u LfnFileTime(Bit16u date, Bit16u time, unsigned centis = 0)
{
	struct tm t = {};
	t.tm_year = 80 + (date >> 9); t.tm_mon = ((date >> 5) & 15) - 1; t.tm_mday = date & 31;
	t.tm_hour = time >> 11; t.tm_min = (time >> 5) & 63; t.tm_sec = (time & 31) * 2;
	t.tm_isdst = -1;
	if (t.tm_mon < 0) t.tm_mon = 0;
	if (t.tm_mday < 1) t.tm_mday = 1;
	const time_t when = mktime(&t);
	return ((Bit64u)((Bit64s)when + 11644473600ll)) * 10000000ull + (Bit64u)centis * 100000ull;
}

// The WIN32_FIND_DATA of DOS at `at`.
void LfnFindData(PhysPt at, const Neo98DbpEntry& e, bool dos_times)
{
	for (unsigned i = 0; i < 0x13e; ++i) mem_writeb(at + i, 0);
	mem_writed(at, e.attributes & 0x3f);
	if (dos_times)
		for (unsigned t = 0; t < 3; ++t) mem_writed(at + 4 + t * 8, (Bit32u)e.time | ((Bit32u)e.date << 16));
	else
	{
		const Bit64u ft = LfnFileTime((Bit16u)e.date, (Bit16u)e.time);
		for (unsigned t = 0; t < 3; ++t) { mem_writed(at + 4 + t * 8, (Bit32u)ft); mem_writed(at + 8 + t * 8, (Bit32u)(ft >> 32)); }
	}
	mem_writed(at + 0x20, (e.attributes & DOS_ATTR_DIRECTORY) ? 0 : e.size);
	const std::string name = LfnLongOf(e);
	for (size_t i = 0; i < name.size() && i < 259; ++i) mem_writeb(at + 0x2c + (PhysPt)i, (Bit8u)name[i]);
	// The 8.3 name only where the long one is not that name already.
	if (strcasecmp(e.name, name.c_str()))
		for (size_t i = 0; e.name[i] && i < 13; ++i) mem_writeb(at + 0x130 + (PhysPt)i, (Bit8u)e.name[i]);
}
} // namespace
