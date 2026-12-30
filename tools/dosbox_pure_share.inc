// SPDX-License-Identifier: GPL-2.0-or-later
// NEO98: the host's end of NEOSHARE.COM (tools/dos_guest/neoshare.asm), a
// folder of the host as a drive of an MS-DOS that was started from a disk.
// Included by dosbox_pure_boot.inc. The resident program hands every
// INT 2Fh AH=11h to ShareCall, which stands for the network of a redirector:
// it reads the names and the search from DOS's swappable data area (SDA),
// keeps the open file in DOS's system file table (SFT), and asks
// Neo98DbpFiles for the rest. All guest memory goes through the page tables,
// as EMM386 runs DOS in virtual 8086 mode.
#include "neo98_lfn.inc"
#include "include/pic.h"
#include <map>
static struct Neo98Share
{
	struct Search { std::vector<Neo98DbpEntry> found; size_t next; };
	Bit32u sda;               // linear address, 0 before the program is loaded
	Bit8u drive;
	bool trace;
	std::vector<std::string> open; // path of the file of an SFT entry, by number less one; empty: free
	std::map<Bit16u, Search> searches;
	Bit16u last_search;
	// Long names (INT 21h AH=71h). Handles are above those of DOSLFN, which
	// has the calls about all other drives.
	struct LongSearch { std::vector<Neo98DbpEntry> found; Bit32u next; Bit8u allowed, required; };
	enum { LongFirst = 0xFE00, LongLast = 0xFEFF };
	std::map<Bit16u, LongSearch> long_searches;
	Bit16u last_long;
	Bit32u cds;               // linear address of DOS's current directory structure of the drive
	Bit16u name_buffer;       // offset of the 8.3 name for DOS in NEOSHARE.COM
	std::string new_name;     // the file DOS is about to make under Placeholder(): its 8.3 folder and long name
	double idle_time;         // of the last idle call, in milliseconds of the machine
	unsigned idle_calls;      // that came one right after the other

	void Reset() { sda = 0; open.clear(); searches.clear(); last_search = 0; long_searches.clear(); last_long = LongFirst; cds = 0; name_buffer = 0; new_name.clear(); idle_time = 0; idle_calls = 0; trace = getenv("NEO98_SHARE_TRACE") != NULL; }
	const Neo98DbpFiles& Files() const { return *DBP_Neo98.share; }

	// Offsets in the SDA of DOS 4 to 7.
	enum { SDA_DTA = 0x0C, SDA_NAME1 = 0x9E, SDA_NAME2 = 0x11E, SDA_SEARCH = 0x19E, SDA_SEARCH_ATTR = 0x24D, SDA_OPEN_MODE = 0x24E,
	       SDA_EXT_ACTION = 0x2DD, SDA_EXT_MODE = 0x2E1 };
	enum { SFT_COUNT = 0x00, SFT_MODE = 0x02, SFT_ATTR = 0x04, SFT_INFO = 0x05, SFT_DRIVER = 0x07, SFT_FILE = 0x0B, SFT_TIME = 0x0D,
	       SFT_DATE = 0x0F, SFT_SIZE = 0x11, SFT_POSITION = 0x15, SFT_NAME = 0x20 };

	static std::string Text(Bit32u at)
	{
		std::string s;
		for (Bit8u c; s.size() < 127 && (c = mem_readb(at + (Bit32u)s.size())) != 0;) s += (char)c;
		return s;
	}
	bool Ours(const std::string& name) const { return name.size() > 1 && name[1] == ':' && (name[0] & 0x5F) == 'A' + drive; }
	static std::string Path(const std::string& name) { return name.size() > 3 ? name.substr(3) : std::string(); }
	static std::string Folder(const std::string& path)
	{
		const size_t slash = path.rfind('\\');
		return slash == std::string::npos ? std::string() : path.substr(0, slash);
	}
	static std::string Join(const std::string& folder, const char* name) { return folder.empty() ? std::string(name) : folder + '\\' + name; }
	static std::string Last(const std::string& path)
	{
		const size_t slash = path.rfind('\\');
		return slash == std::string::npos ? path : path.substr(slash + 1);
	}
	// "READ*.TX?" as the eleven characters of a directory entry.
	static void Eleven(const std::string& name, char out[11])
	{
		memset(out, ' ', 11);
		if (name == "." || name == "..") { memcpy(out, name.c_str(), name.size()); return; }
		int at = 0, end = 8;
		for (size_t i = 0; i < name.size(); i++)
		{
			const char c = name[i];
			if (c == '.') { at = 8; end = 11; }
			else if (c == '*') while (at < end) out[at++] = '?';
			else if (at < end) out[at++] = (char)toupper((Bit8u)c);
		}
	}
	static std::string Dotted(const char eleven[11])
	{
		std::string s(eleven, 8), e(eleven + 8, 3);
		s.erase(s.find_last_not_of(' ') + 1);
		e.erase(e.find_last_not_of(' ') + 1);
		return e.empty() ? s : s + '.' + e;
	}
	static bool Matches(const char mask[11], const char name[11])
	{
		for (int i = 0; i != 11; i++) if (mask[i] != '?' && mask[i] != name[i]) return false;
		return true;
	}
	std::vector<Neo98DbpEntry> Match(const std::string& path, unsigned attributes) const
	{
		std::vector<Neo98DbpEntry> found;
		const std::string folder = Folder(path);
		char mask[11], name[11];
		Eleven(Last(path), mask);
		Neo98DbpEntry e;
		if (attributes == 8) // the name of the disk, nothing else
		{
			snprintf(e.name, sizeof(e.name), "%s", Files().label);
			e.attributes = 8;
			found.push_back(e);
			return found;
		}
		if (!folder.empty() && (attributes & 0x10))
			for (const char* dots : { ".", ".." })
			{
				Eleven(dots, name);
				if (!Matches(mask, name) || !Files().find(Files().owner, folder.c_str(), e)) continue;
				snprintf(e.name, sizeof(e.name), "%s", dots);
				e.long_name[0] = 0;
				found.push_back(e);
			}
		for (unsigned i = 0; Files().child(Files().owner, folder.c_str(), i, e); i++)
		{
			if (!e.name[0] || (e.attributes & ~attributes & 0x16)) continue;
			Eleven(e.name, name);
			if (Matches(mask, name)) found.push_back(e);
		}
		return found;
	}

	// --- The system file table -------------------------------------------
	std::string* File(Bit32u sft)
	{
		const Bit16u number = mem_readw(sft + SFT_FILE);
		return number && number <= open.size() && !open[number - 1].empty() ? &open[number - 1] : NULL;
	}
	void Opened(Bit32u sft, const std::string& path, const Neo98DbpEntry& e, Bit16u mode)
	{
		size_t number = 0;
		while (number < open.size() && !open[number].empty()) number++;
		if (number == open.size()) open.push_back(std::string());
		open[number] = path;
		Files().retain(Files().owner, path.c_str());
		char name[11];
		Eleven(e.name, name);
		mem_writew(sft + SFT_MODE, (Bit16u)((mem_readw(sft + SFT_MODE) & 0x8000) | (mode & 0x7F)));
		mem_writeb(sft + SFT_ATTR, (Bit8u)e.attributes);
		mem_writew(sft + SFT_INFO, (Bit16u)(0x8040 | drive)); // a file of a network, not written yet
		mem_writed(sft + SFT_DRIVER, 0);
		mem_writew(sft + SFT_FILE, (Bit16u)(number + 1));
		mem_writew(sft + SFT_TIME, (Bit16u)e.time);
		mem_writew(sft + SFT_DATE, (Bit16u)e.date);
		mem_writed(sft + SFT_SIZE, e.size);
		mem_writed(sft + SFT_POSITION, 0);
		for (int i = 0; i != 11; i++) mem_writeb(sft + SFT_NAME + i, (Bit8u)name[i]);
	}
	unsigned Open(Bit32u sft, const std::string& path, Bit16u mode)
	{
		Neo98DbpEntry e;
		if (!Files().find(Files().owner, path.c_str(), e)) return Missing(path);
		if ((e.attributes & 0x10) || ((mode & 3) && (e.attributes & 1))) return 5;
		Opened(sft, path, e, mode);
		return 0;
	}
	unsigned Create(Bit32u sft, const std::string& path, Bit16u attributes, Bit16u mode)
	{
		Neo98DbpEntry e;
		if (attributes & 0x18) return 5;
		if (Files().find(Files().owner, path.c_str(), e) && (e.attributes & 0x11)) return 5;
		if (const unsigned error = Files().create(Files().owner, path.c_str(), attributes, false)) return error;
		if (!Files().find(Files().owner, path.c_str(), e)) return 5;
		Opened(sft, Join(Folder(path), e.name), e, mode); // `path` may end in a long name
		return 0;
	}
	unsigned Missing(const std::string& path) const
	{
		Neo98DbpEntry e;
		const std::string folder = Folder(path);
		return folder.empty() || Files().find(Files().owner, folder.c_str(), e) ? 2 : 3;
	}
	unsigned Close(Bit32u sft)
	{
		Bit16u count = mem_readw(sft + SFT_COUNT);
		if (count) mem_writew(sft + SFT_COUNT, --count);
		if (count) return 0;
		std::string* path = File(sft);
		if (!path) return 6;
		// The program set the time of the file (INT 21h AX=5701h).
		if (mem_readw(sft + SFT_INFO) & 0x4000)
			Files().set_time(Files().owner, path->c_str(), mem_readw(sft + SFT_DATE), mem_readw(sft + SFT_TIME));
		Files().release(Files().owner, path->c_str());
		path->clear();
		return 0;
	}
	unsigned Transfer(Bit32u sft, bool write)
	{
		const std::string* path = File(sft);
		if (!path) return 6;
		if ((mem_readw(sft + SFT_MODE) & 3) == (write ? 0 : 1)) return 5;
		const Bit32u dta = Real2Phys(mem_readd(sda + SDA_DTA)), at = mem_readd(sft + SFT_POSITION);
		Bit32u size = mem_readd(sft + SFT_SIZE);
		std::vector<Bit8u> data(reg_cx + 1u);
		unsigned done = 0, error = 0;
		if (!write)
		{
			error = Files().read(Files().owner, path->c_str(), at, &data[0], reg_cx, done);
			if (!error && done) MEM_BlockWrite(dta, &data[0], done);
		}
		else if (reg_cx)
		{
			MEM_BlockRead(dta, &data[0], reg_cx);
			error = Files().write(Files().owner, path->c_str(), at, &data[0], reg_cx, done);
			if (at + done > size) size = at + done;
		}
		else if (!(error = Files().resize(Files().owner, path->c_str(), at))) size = at; // no bytes: the file ends here
		if (error) return error;
		if (write)
		{
			mem_writew(sft + SFT_INFO, (Bit16u)(mem_readw(sft + SFT_INFO) & ~0x40));
			mem_writed(sft + SFT_SIZE, size);
		}
		mem_writed(sft + SFT_POSITION, at + done);
		reg_cx = (Bit16u)done;
		return 0;
	}

	// --- The search ------------------------------------------------------
	// The number of the search and of the file stand where a FAT drive keeps
	// the cluster and the entry of the directory. The files are listed once,
	// so a program may delete them as it finds them.
	// It all goes into the search record of DOS, 21 bytes and the entry of the
	// file behind them; DOS fills the shorter record of the program from it.
	unsigned Next()
	{
		const Bit32u record = sda + SDA_SEARCH;
		const Bit16u number = mem_readw(record + 0x0F);
		std::map<Bit16u, Search>::iterator it = searches.find(number);
		if (it == searches.end()) return 18;
		if (it->second.next == it->second.found.size()) { searches.erase(it); return 18; }
		const Neo98DbpEntry& e = it->second.found[it->second.next++];
		mem_writew(record + 0x0D, (Bit16u)it->second.next);
		char name[11];
		Eleven(e.name, name);
		if (e.attributes == 8) { memset(name, ' ', 11); memcpy(name, e.name, strlen(e.name) < 11 ? strlen(e.name) : 11); }
		const Bit32u entry = record + 0x15;
		for (int i = 0; i != 32; i++) mem_writeb(entry + i, i < 11 ? (Bit8u)name[i] : 0);
		mem_writeb(entry + 0x0B, (Bit8u)e.attributes);
		mem_writew(entry + 0x16, (Bit16u)e.time);
		mem_writew(entry + 0x18, (Bit16u)e.date);
		mem_writed(entry + 0x1C, e.size);
		return 0;
	}
	unsigned First(const std::string& path)
	{
		const Bit32u record = sda + SDA_SEARCH;
		const Bit8u attributes = mem_readb(sda + SDA_SEARCH_ATTR);
		Neo98DbpEntry e;
		const std::string folder = Folder(path);
		if (!folder.empty() && !Files().find(Files().owner, folder.c_str(), e)) return 3;
		Search search = { Match(path, attributes), 0 };
		if (search.found.empty()) return 18;
		// A program need not finish a search: the oldest make room.
		do { last_search++; } while (!last_search || searches.count(last_search));
		if (searches.size() >= 256)
		{
			std::map<Bit16u, Search>::iterator old = searches.upper_bound(last_search);
			searches.erase(old == searches.end() ? searches.begin() : old);
		}
		searches[last_search] = search;
		char mask[11];
		Eleven(Last(path), mask);
		mem_writeb(record, (Bit8u)(0x80 | drive));
		for (int i = 0; i != 11; i++) mem_writeb(record + 1 + i, (Bit8u)mask[i]);
		mem_writeb(record + 0x0C, attributes);
		mem_writew(record + 0x0D, 0);
		mem_writew(record + 0x0F, last_search);
		return Next();
	}

	// --- Names with wildcards, as DOS hands them on for DEL and REN --------
	unsigned Delete(const std::string& path)
	{
		const std::vector<Neo98DbpEntry> found = Match(path, 0x07);
		if (found.empty()) return Missing(path);
		for (const Neo98DbpEntry& e : found)
			if (const unsigned error = Files().remove(Files().owner, Join(Folder(path), e.name).c_str(), false)) return error;
		return 0;
	}
	unsigned Rename(const std::string& from, const std::string& to)
	{
		const std::vector<Neo98DbpEntry> found = Match(from, 0x17);
		if (found.empty()) return Missing(from);
		char mask[11], name[11];
		Eleven(Last(to), mask);
		for (const Neo98DbpEntry& e : found)
		{
			if (e.name[0] == '.') continue;
			Eleven(e.name, name);
			for (int i = 0; i != 11; i++) if (mask[i] != '?') name[i] = mask[i];
			if (const unsigned error = Files().rename(Files().owner, Join(Folder(from), e.name).c_str(),
			                                          Join(Folder(to), Dotted(name).c_str()).c_str())) return error;
		}
		return 0;
	}

	// NEOSHARE.COM starts: AL 0 the drive is there, 1 no folder, 2 no such drive.
	Bit8u Install()
	{
		if (!DBP_Neo98.share) return 1;
		const Bit32u lists = SegPhys(es) + reg_di;
		if (reg_dl >= mem_readb(lists + 0x21)) return 2;
		cds = Real2Phys(mem_readd(lists + 0x16)) + reg_dl * 0x58;
		name_buffer = reg_bx;
		if (mem_readw(cds + 0x43)) return 2;
		sda = SegPhys(ds) + reg_si;
		drive = reg_dl;
		const char root[] = { (char)('A' + drive), ':', '\\', 0 };
		for (int i = 0; i != 0x58; i++) mem_writeb(cds + i, i < 4 ? (Bit8u)root[i] : 0);
		mem_writew(cds + 0x43, 0xC000); // a drive of a network
		mem_writed(cds + 0x45, 0xFFFFFFFF);
		mem_writew(cds + 0x4F, 2);
		return 0;
	}

	// A program says it is idle. It is when it does so again and again with
	// next to nothing in between; one that works between two calls goes on.
	Bit8u Idle()
	{
		const double now = PIC_FullIndex(), instructions = (now - idle_time) * CPU_CycleMax;
		if (trace) fprintf(stderr, "NEOSHARE idle gap=%.0f\n", instructions);
		idle_time = now;
		idle_calls = instructions >= 0 && instructions < IdleGap ? idle_calls + 1 : 0;
		return idle_calls >= 32;
	}
	// Measured: the prompt and EDIT leave at most 1200 instructions between two
	// calls, SCANDISK at work 3100.
	enum { IdleGap = 2000 };

	// What a saved state holds of the drive, behind everything else.
	void Serialize(DBPArchive& ar)
	{
		Bit16u files = (Bit16u)open.size(), count = (Bit16u)searches.size();
		ar << sda << drive << last_search << files << count << last_long << cds << name_buffer;
		char made[400] = { 0 };
		if (ar.mode != DBPArchive::MODE_LOAD) safe_strncpy(made, new_name.c_str(), sizeof(made));
		ar.SerializeBytes(made, sizeof(made));
		made[sizeof(made) - 1] = 0;
		new_name = made;
		const bool load = ar.mode == DBPArchive::MODE_LOAD;
		if (load) { open.assign(files, std::string()); searches.clear(); idle_time = 0; idle_calls = 0; }
		for (Bit16u i = 0; i != files; i++)
		{
			char path[128] = { 0 };
			if (!load) safe_strncpy(path, open[i].c_str(), sizeof(path));
			ar.SerializeBytes(path, sizeof(path));
			path[127] = 0;
			if (!load) continue;
			open[i] = path;
			if (path[0] && DBP_Neo98.share) Files().retain(Files().owner, path);
		}
		std::map<Bit16u, Search>::iterator it = searches.begin();
		for (Bit16u i = 0; i != count; i++)
		{
			Bit16u number = 0; Bit32u entries = 0, next = 0;
			if (!load) { number = it->first; entries = (Bit32u)it->second.found.size(); next = (Bit32u)it->second.next; }
			ar << number << entries << next;
			if (load && (entries > 0x10000 || next > entries)) { ar.had_error = DBPArchive::ERR_LAYOUT; return; }
			Search& search = load ? searches[number] : it->second;
			if (load) { search.found.resize(entries); search.next = next; }
			else ++it;
			if (entries) ar.SerializeBytes(&search.found[0], entries * sizeof(Neo98DbpEntry));
		}
		count = (Bit16u)long_searches.size();
		ar << count;
		if (load) long_searches.clear();
		std::map<Bit16u, LongSearch>::iterator at = long_searches.begin();
		for (Bit16u i = 0; i != count; i++)
		{
			LongSearch search = LongSearch();
			Bit16u number = 0;
			if (!load) { number = at->first; search = at->second; ++at; }
			Bit32u entries = (Bit32u)search.found.size();
			ar << number << entries << search.next << search.allowed << search.required;
			if (entries > 0x10000 || search.next > entries) { ar.had_error = DBPArchive::ERR_LAYOUT; return; }
			search.found.resize(entries);
			if (entries) ar.SerializeBytes(&search.found[0], entries * sizeof(Neo98DbpEntry));
			if (load) long_searches[number] = search;
		}
	}

	// --- Long names --------------------------------------------------------
	static const char* Placeholder() { return "NEOLFN~0"; }
	struct Long
	{
		std::string shorts, longs; // below the root; `shorts` ends at the folder of a file that is not there
		std::string last;          // the last name as it was given
		Neo98DbpEntry entry;       // of the root: a folder
		bool exists;
	};
	// Is a name of a program about the drive? It then becomes its parts below the root.
	bool Mine(const std::string& given, std::vector<std::string>& parts) const
	{
		const bool letter = given.size() > 1 && given[1] == ':';
		if (letter ? !Ours(given) : mem_readb(sda + 0x16) != drive) return false;
		if (given.size() > 1 && LfnSeparator(given[0]) && LfnSeparator(given[1])) return false;
		const char* s = given.c_str() + (letter ? 2 : 0);
		parts.clear();
		if (!LfnSeparator(*s)) parts = LfnSplit(Path(Text(cds)).c_str());
		const std::vector<std::string> more = LfnSplit(s);
		for (size_t i = 0; i != more.size(); i++)
		{
			std::string part = more[i];
			if (part == "..") { if (!parts.empty()) parts.pop_back(); continue; }
			// Dots and blanks at the end are no part of a name.
			part.erase(part.find_last_not_of(". ") + 1);
			if (!part.empty()) parts.push_back(part);
		}
		return true;
	}
	// Zero, or 2 when only the last name is not there, or 3.
	unsigned Look(const std::vector<std::string>& parts, Long& out) const
	{
		out = Long();
		out.entry.attributes = 0x10;
		out.exists = true;
		for (size_t i = 0; i != parts.size(); i++)
		{
			out.last = parts[i];
			Neo98DbpEntry e;
			if (!(out.entry.attributes & 0x10)) { out.exists = false; return 3; }
			if (!Files().find(Files().owner, Join(out.shorts, parts[i].c_str()).c_str(), e))
			{
				out.exists = false;
				return i + 1 == parts.size() ? 2 : 3;
			}
			out.entry = e;
			out.shorts = Join(out.shorts, e.name);
			out.longs = Join(out.longs, LfnLongOf(e).c_str());
		}
		return 0;
	}
	std::string Whole(const std::string& path) const { return std::string(1, (char)('A' + drive)) + ":\\" + path; }
	// DOS shall do it, with this name.
	unsigned Again(Bit16u function, const std::string& path)
	{
		const std::string name = Whole(path);
		if (name.size() > 127) return 3;
		LfnPut(((Bit32u)mem_readw(SegPhys(ss) + reg_sp + 2) << 4) + name_buffer, name, 128);
		reg_ax = function;
		return 0;
	}
	bool NextLong(LongSearch& search, Bit32u at)
	{
		while (search.next < search.found.size())
		{
			const Neo98DbpEntry& e = search.found[search.next++];
			if ((e.attributes & ~search.allowed & 0x16) || (search.required & ~e.attributes & 0x3F)) continue;
			// Times as DOSLFN gives them whatever SI asks for: DOS's date and
			// time in the high half. Its own function 71A7h, which programs
			// convert them with, takes no others.
			LfnFindData(at, e, true);
			for (int i = 0; i != 3; i++) { mem_writed(at + 8 + i * 8, mem_readd(at + 4 + i * 8)); mem_writed(at + 4 + i * 8, 0); }
			reg_cx = 0;
			return true;
		}
		return false;
	}
	std::vector<Neo98DbpEntry> MatchLong(const std::string& folder, const std::string& mask) const
	{
		std::vector<Neo98DbpEntry> found, all = Match(Join(folder, "*.*"), 0x37);
		for (size_t i = 0; i != all.size(); i++)
			if (LfnMatch(mask.c_str(), LfnLongOf(all[i]).c_str()) || LfnMatch(mask.c_str(), all[i].name)) found.push_back(all[i]);
		return found;
	}
	enum Answer { Other, Done, AskDos };
	// One INT 21h AH=71h.
	Answer CallLong(unsigned& error)
	{
		error = 0;
		new_name.clear();
		if (!sda || !cds || !DBP_Neo98.share) return Other;
		const Bit32u ds_dx = SegPhys(ds) + reg_dx, ds_si = SegPhys(ds) + reg_si, es_di = SegPhys(es) + reg_di;
		const Bit8u function = reg_al;
		std::vector<std::string> parts, target;
		std::string mask, given;
		Long file, to;
		switch (function)
		{
		case 0x39: case 0x3A: case 0x3B: case 0x43: case 0xA0:
			if (!Mine(given = LfnString(ds_dx), parts)) return Other;
			break;
		case 0x60: case 0x6C:
			if (!Mine(given = LfnString(ds_si), parts)) return Other;
			break;
		case 0x41: case 0x4E: // perhaps with wildcards
			given = LfnString(ds_dx);
			if (function == 0x4E || reg_si == 1)
			{
				const size_t cut = given.find_last_of("\\/:");
				mask = cut == std::string::npos ? given : given.substr(cut + 1);
				given.erase(cut == std::string::npos ? 0 : cut + 1);
			}
			if (!Mine(given, parts)) return Other;
			break;
		case 0x47:
			if ((reg_dl ? reg_dl - 1 : mem_readb(sda + 0x16)) != drive) return Other;
			Mine(Whole(Path(Text(cds))), parts);
			break;
		case 0x4F: case 0xA1:
			if (reg_bx < LongFirst || reg_bx > LongLast) return Other;
			break;
		case 0x56:
		{
			const bool from = Mine(LfnString(ds_dx), parts), into = Mine(LfnString(es_di), target);
			if (!from && !into) return Other;
			if (!from || !into) { error = 17; return Done; }
			break;
		}
		default: return Other; // nothing about a drive, or nothing DOSLFN has either
		}
		const unsigned missing = Look(parts, file);
		switch (function)
		{
		case 0x39:
			if (missing != 2) { error = missing ? missing : 5; break; }
			error = Files().create(Files().owner, Join(file.shorts, file.last.c_str()).c_str(), 0x10, true);
			break;
		case 0x3A: case 0x3B:
			if (missing || !(file.entry.attributes & 0x10)) { error = 3; break; }
			if ((error = Again((Bit16u)(function << 8), file.shorts))) break;
			return AskDos;
		case 0x41:
			if (mask.empty())
			{
				if (missing) { error = missing; break; }
				error = file.entry.attributes & 0x10 ? 5 : Files().remove(Files().owner, file.shorts.c_str(), false);
				break;
			}
			{
				if (missing) { error = 3; break; }
				const std::vector<Neo98DbpEntry> found = MatchLong(file.shorts, mask);
				bool any = false;
				for (size_t i = 0; i != found.size() && !error; i++)
				{
					const unsigned a = found[i].attributes;
					if ((a & 0x10) || (a & ~reg_cl & 0x06) || (reg_ch & ~a & 0x2F)) continue;
					any = true;
					error = Files().remove(Files().owner, Join(file.shorts, found[i].name).c_str(), false);
				}
				if (!any) error = 2;
			}
			break;
		case 0x43:
			if (missing) { error = missing; break; }
			switch (reg_bl)
			{
			case 0: reg_ax = reg_cx = (Bit16u)file.entry.attributes; break;
			case 1: error = Files().set_attributes(Files().owner, file.shorts.c_str(), reg_cx); break;
			case 2: reg_ax = (Bit16u)file.entry.size; reg_dx = (Bit16u)(file.entry.size >> 16); break;
			case 3: error = Files().set_time(Files().owner, file.shorts.c_str(), reg_di, reg_cx); break;
			case 5: case 7: break; // the host keeps the other two times
			case 4: case 6: case 8:
				reg_di = (Bit16u)file.entry.date;
				if (reg_bl != 6) reg_cx = (Bit16u)file.entry.time;
				if (reg_bl == 8) reg_si = 0;
				break;
			default: error = 1;
			}
			break;
		case 0x47: LfnPut(ds_si, missing ? Path(Text(cds)) : file.longs); break;
		case 0x4E:
		{
			if (missing || !(file.entry.attributes & 0x10)) { error = 3; break; }
			LongSearch search = { std::vector<Neo98DbpEntry>(), 0, reg_cl, reg_ch };
			if ((reg_cl & 0x3F) == 8 || (reg_ch & 8)) // the name of the disk
			{
				search.found = Match("*.*", 8);
				search.required &= 8;
			}
			else search.found = MatchLong(file.shorts, mask);
			if (!NextLong(search, es_di)) { error = mask.find_first_of("*?") == std::string::npos ? 2 : 18; break; }
			// A program need not finish a search: the oldest makes room.
			if (++last_long > LongLast || last_long < LongFirst) last_long = LongFirst;
			long_searches[last_long] = search;
			reg_ax = last_long;
			break;
		}
		case 0x4F: case 0xA1:
		{
			std::map<Bit16u, LongSearch>::iterator it = long_searches.find(reg_bx);
			if (it == long_searches.end()) error = 6;
			else if (function == 0xA1) long_searches.erase(it);
			else if (!NextLong(it->second, es_di)) error = 18;
			break;
		}
		case 0x56:
		{
			const unsigned gone = Look(target, to);
			if (missing || parts.empty()) { error = missing ? missing : 5; break; }
			if (gone == 3 || target.empty()) { error = 3; break; }
			if (to.exists && to.shorts != file.shorts) { error = 5; break; } // the same file: another spelling
			error = Files().rename(Files().owner, file.shorts.c_str(), Join(to.exists ? Folder(to.shorts) : to.shorts, to.last.c_str()).c_str());
			break;
		}
		case 0x60:
		{
			std::string name;
			if (reg_cl > 2) { error = 1; break; }
			if (reg_cl && missing) { error = missing; break; }
			for (size_t i = 0; i != parts.size(); i++) name = Join(name, parts[i].c_str());
			LfnPut(es_di, Whole(reg_cl == 1 ? file.shorts : reg_cl == 2 ? file.longs : name));
			break;
		}
		case 0x6C:
			if (missing == 3) { error = 3; break; }
			if (!missing && (file.entry.attributes & 0x10)) { error = 5; break; }
			if (missing && (reg_dx & 0xF0) != 0x10) { error = 2; break; }
			if ((error = Again(0x6C00, missing ? Join(file.shorts, Placeholder()) : file.shorts))) break;
			if (missing) new_name = Join(file.shorts, file.last.c_str());
			return AskDos;
		case 0xA0:
			for (unsigned i = 0; i != 6 && i != reg_cx; i++) mem_writeb(es_di + i, (Bit8u)"FAT32"[i]);
			reg_ax = 0;
			reg_bx = 0x4002; // the case of a name is kept, and long names
			reg_cx = 255;
			reg_dx = 260;
			break;
		}
		return Done;
	}

	// One INT 2Fh AH=11h. False when it is not about the drive.
	bool Call(unsigned& error)
	{
		error = 0;
		if (reg_ax == 0x1168 && reg_bx == 0x4E39) { reg_bx = 0x394E; return true; }
		if (!sda || !DBP_Neo98.share) return false;
		const Bit32u es_di = SegPhys(es) + reg_di;
		const Bit16u argument = mem_readw(SegPhys(ss) + reg_sp + 10); // what DOS pushed before the INT
		std::string path;
		switch (reg_al)
		{
		case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21: // an open file
			if ((mem_readw(es_di + SFT_INFO) & 0x801F) != (0x8000 | drive)) return false;
			break;
		case 0x0C: // a drive
			if (!Ours(Text(es_di))) return false;
			break;
		case 0x1C: // a search
			if (mem_readb(sda + SDA_SEARCH) != (0x80 | drive)) return false;
			break;
		case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
		case 0x16: case 0x17: case 0x18: case 0x1B: case 0x2E: // a name
			path = Text(sda + SDA_NAME1);
			if (!Ours(path)) return false;
			path = Path(path);
			break;
		default: return false;
		}
		Neo98DbpEntry e;
		switch (reg_al)
		{
		case 0x01: case 0x02: error = Files().remove(Files().owner, path.c_str(), true); if (error == 145) error = 5; break;
		case 0x03: case 0x04: error = Files().create(Files().owner, path.c_str(), 0x10, true); break;
		case 0x05:
			if (!path.empty() && (!Files().find(Files().owner, path.c_str(), e) || !(e.attributes & 0x10))) error = 3;
			break;
		case 0x06: error = Close(es_di); break;
		case 0x07: break; // nothing waits here
		case 0x08: error = Transfer(es_di, false); break;
		case 0x09: error = Transfer(es_di, true); break;
		case 0x0A: case 0x0B: break; // one machine: every lock is granted
		case 0x0C:
		{
			unsigned long long total = 0, available = 0;
			Files().space(Files().owner, total, available);
			total /= 32768; available /= 32768;
			reg_ax = 64;  // sectors of a cluster of 32 KB
			reg_cx = 512;
			reg_bx = (Bit16u)(total > 65524 ? 65524 : total); // 2 GB, what DOS can say
			reg_dx = (Bit16u)(available > 65524 ? 65524 : available);
			break;
		}
		case 0x0E: error = Files().set_attributes(Files().owner, path.c_str(), argument); break;
		case 0x0F:
			if (path.empty()) error = 2;
			else if (!Files().find(Files().owner, path.c_str(), e)) error = Missing(path);
			else
			{
				reg_ax = (Bit16u)e.attributes;
				reg_bx = (Bit16u)(e.size >> 16);
				reg_di = (Bit16u)e.size;
				reg_cx = (Bit16u)e.time;
				reg_dx = (Bit16u)e.date;
			}
			break;
		case 0x11:
		{
			const std::string to = Text(sda + SDA_NAME2);
			error = Ours(to) ? Rename(path, Path(to)) : 17; // not the same device
			break;
		}
		case 0x13: error = Delete(path); break;
		case 0x16: error = Open(es_di, path, mem_readb(sda + SDA_OPEN_MODE)); break;
		case 0x17: case 0x18: error = Create(es_di, path, argument & 0xFF, 2); break;
		case 0x1B: error = First(path); break;
		case 0x1C: error = Next(); break;
		case 0x21:
		{
			const Bit32u at = mem_readd(es_di + SFT_SIZE) + (((Bit32u)reg_cx << 16) | reg_dx);
			reg_dx = (Bit16u)(at >> 16);
			reg_ax = (Bit16u)at;
			break;
		}
		case 0x2E: // INT 21h AX=6C00h: open, replace or create
		{
			const Bit16u action = mem_readw(sda + SDA_EXT_ACTION), mode = mem_readw(sda + SDA_EXT_MODE);
			if (!new_name.empty() && path == Join(Folder(new_name), Placeholder()))
			{
				error = Create(es_di, new_name, argument & 0xFF, mode);
				reg_cx = 2;
				new_name.clear();
			}
			else if (Files().find(Files().owner, path.c_str(), e))
			{
				if ((action & 15) == 1) { error = Open(es_di, path, mode); reg_cx = 1; }
				else if ((action & 15) == 2) { error = Create(es_di, path, argument & 0xFF, mode); reg_cx = 3; }
				else error = 80;
			}
			else if ((action & 0xF0) == 0x10) { error = Create(es_di, path, argument & 0xFF, mode); reg_cx = 2; }
			else error = Missing(path);
			break;
		}
		}
		return true;
	}
} neo98_share;
static void DBP_Neo98ShareSerialize(DBPArchive& ar) { neo98_share.Serialize(ar); }

// The routine NEOSHARE.COM calls, by a far call: on the stack its return
// address, and for an INT 2Fh behind it that of DOS and the flags.
static Bitu DBP_Neo98ShareCall()
{
	const Bit32u stack = SegPhys(ss) + reg_sp;
	if (reg_ax == 0x4E00) { reg_al = neo98_share.Install(); return CBRET_NONE; }
	if (reg_ax == 0x4E01) { reg_al = neo98_share.Idle(); return CBRET_NONE; }
	const Bit16u function = reg_ax;
	unsigned error = 0;
	if (reg_ah == 0x71)
	{
		const Neo98Share::Answer answer = neo98_share.CallLong(error);
		if (neo98_share.trace) fprintf(stderr, "NEOSHARE %04X %s error=%u ax=%04X\n", function,
			answer == Neo98Share::Other ? "other" : answer == Neo98Share::Done ? "ours" : "dos", error, reg_ax);
		// NEOSHARE.COM says what follows its call.
		if (answer != Neo98Share::Done) { mem_writew(stack, (Bit16u)(mem_readw(stack) + (answer == Neo98Share::Other ? 1 : 6))); return CBRET_NONE; }
		if (error)
		{
			reg_ax = (Bit16u)error;
			// COMMAND.COM asks INT 21h AH=59h for the reason.
			mem_writew(neo98_share.sda + 4, (Bit16u)error);
			mem_writeb(neo98_share.sda + 6, 3); // ask the person for another name
			mem_writeb(neo98_share.sda + 7, error == 5 ? 3 : 8); // no right, or not found
			mem_writeb(neo98_share.sda + 3, 3); // the network
		}
		const Bit16u flags = mem_readw(stack + 8);
		mem_writew(stack + 8, (Bit16u)(error ? flags | FLAG_CF : flags & ~FLAG_CF));
		return CBRET_NONE;
	}
	const bool ours = neo98_share.Call(error);
	if (neo98_share.trace && neo98_share.sda)
		fprintf(stderr, "NEOSHARE %04X %s error=%u ax=%04X cx=%04X name=%s\n", function, ours ? "ours" : "other", error, reg_ax, reg_cx,
		        Neo98Share::Text(neo98_share.sda + Neo98Share::SDA_NAME1).c_str());
	if (!ours) { mem_writew(stack, (Bit16u)(mem_readw(stack) + 1)); return CBRET_NONE; }
	if (error) reg_ax = (Bit16u)error;
	const Bit16u flags = mem_readw(stack + 8);
	mem_writew(stack + 8, (Bit16u)(error ? flags | FLAG_CF : flags & ~FLAG_CF));
	return CBRET_NONE;
}

// The routine and the mark by which the program finds it, in a part of the
// BIOS that is empty.
static void DBP_Neo98ShareInstall()
{
	neo98_share.Reset();
	const Bitu callback = CALLBACK_Allocate();
	CALLBACK_Setup(callback, DBP_Neo98ShareCall, CB_RETF, "NEO98 shared folder");
	for (PhysPt at = 0xFC000; at != 0xFE000; at += 16)
	{
		bool empty = true;
		for (int i = 0; i != 16; i++) empty &= phys_readb(at + i) == 0;
		if (!empty) continue;
		for (int i = 0; i != 8; i++) phys_writeb(at + i, (Bit8u)"NEO98DOS"[i]);
		phys_writed(at + 8, CALLBACK_RealPointer(callback));
		return;
	}
	log_cb(RETRO_LOG_ERROR, "[NEO98] no room in the BIOS for the shared folder\n");
}
