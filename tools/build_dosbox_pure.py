#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the pinned DOSBox Pure core for the ARM64 host as a static library.

DOSBox Pure is the DOS runtime of Neo-DOS: an original DOS program runs in it,
and the core is compiled natively for ARM64 and linked into the host runners.
This script follows tools/build_unicorn_host.py. The pinned tree under
`third_party/dosbox-pure` is never edited; it is cloned into
`build/dosbox-pure-host/source`, the Neo-DOS patches are written into the clone,
and every translation unit of the upstream Makefile is compiled into
`build/dosbox-pure-host/lib/libdosbox-pure.a`. tools/dosbox_pure_host.h is
copied into the clone as neo_dbp.h; it is the interface the patches add.


The build is skipped when the stamp matches: same patched sources, same
interface header, same compiler, same flags, same import manifest.

    python3 tools/build_dosbox_pure.py [--force] [--jobs N]
"""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'third_party/dosbox-pure'
OUT = ROOT / 'build/dosbox-pure-host'
INTERFACE = ROOT / 'tools/dosbox_pure_host.h'
# Copied into the clone beside the interface.
EXTRA = {'neo_adc.inc': ROOT / 'tools/dosbox_pure_adc.inc',
         'neo_serial.inc': ROOT / 'tools/dosbox_pure_serial.inc',
         'neo_paste.inc': ROOT / 'tools/dosbox_pure_paste.inc',
         'neo_boot.inc': ROOT / 'tools/dosbox_pure_boot.inc',
         'neo_share.inc': ROOT / 'tools/dosbox_pure_share.inc',
         'neo_lfn.inc': ROOT / 'tools/dosbox_pure_lfn.inc',
         'neo_vhd.h': ROOT / 'tools/msdos_vhd.h'}
# An extra file only one translation unit includes: a change compiles that unit alone.
INCLUDED_BY = {'neo_adc.inc': 'src/hardware/sblaster.cpp',
               'neo_serial.inc': 'src/hardware/serialport/serialport.cpp',
               'neo_paste.inc': 'dosbox_pure_libretro.cpp',
               'neo_boot.inc': 'dosbox_pure_libretro.cpp',
               'neo_share.inc': 'dosbox_pure_libretro.cpp',
               'neo_lfn.inc': 'dosbox_pure_libretro.cpp',
               'neo_vhd.h': 'dosbox_pure_libretro.cpp'}
LIBRARY_NAME = 'libdosbox-pure.a'
# What the programs use. On macOS the same objects as a dynamic library that
# exports the libretro entry points and the shared state alone; the host loads
# one copy of it per DOS session, because the core keeps its machine in
# globals. On Linux one object of native code, which is linked into every
# program: the link-time optimization is done here, once, and only the entry
# points stay visible.
PRODUCT_NAME = 'dosbox-pure.o' if sys.platform.startswith('linux') else 'libdosbox-pure.dylib'
EXPORTS = ['_retro_set_environment', '_retro_set_video_refresh', '_retro_set_audio_sample',
           '_retro_set_audio_sample_batch', '_retro_set_input_poll', '_retro_set_input_state', '_retro_init',
           '_retro_deinit', '_retro_load_game', '_retro_unload_game', '_retro_run', '_retro_get_system_av_info',
           '_retro_serialize_size', '_retro_serialize', '_retro_unserialize', # saved states
           '__Z12DBP_NeoStatev']  # NeoDbpState *DBP_NeoState, C++ linkage
# The flags of the upstream Makefile for a macOS build, without the shared
# library bits. The dynamic recompiler for ARM64 is built (C_DYNREC with
# risc_armv8le.h, include/config.h); its code cache lives in MAP_JIT memory
# (patch_dyn_cache below), and the core option "core" chooses it.
# -flto: measured on 24 September 2026 with tools/bench_dos_vm.py, the
# interpreter at cycles=max runs 13 percent faster (median of seven runs,
# 5.17 s against 5.93 s), the recompiler is unchanged; -O3 did not measurably
# help, and -mcpu=apple-m1 is the default of the arm64 macOS target already
# (the library is byte for byte the same).
# The compiler of the system (Xcode or the Command Line Tools), not the first
# clang++ on PATH. Every object is LLVM bitcode (-flto), and the system linker
# reads it with the libLTO of the system; the Homebrew clang that
# build_env.tool_environment puts first on PATH writes a newer bitcode that this
# linker rejects ("Unknown attribute kind"), so the core failed to link in the
# host suite while it built from a plain shell.
CXX = '/usr/bin/clang++'
FLAGS = ['-std=gnu++11', '-O2', '-flto', '-DNDEBUG', '-fomit-frame-pointer', '-fexceptions',
         '-Wno-address-of-packed-member', '-Wno-format', '-Wno-switch', '-Wno-psabi',
         '-Wno-unknown-warning-option', '-Wno-deprecated-declarations', '-Wno-deprecated',
         '-D__LIBRETRO__', '-D_FILE_OFFSET_BITS=64', '-pthread',
         '-fno-ident', '-ffunction-sections']
if sys.platform.startswith('linux'):
    sys.path.insert(0, str(ROOT / 'tools'))
    import build_env
    CXX = shutil.which('clang++', path=build_env.tool_environment()['PATH'])
    FLAGS += ['-fPIC']


def replace_once(text, marker, replacement):
    assert text.count(marker) == 1, 'marker not found exactly once: ' + marker[:60]
    return text.replace(marker, replacement)


def patch_libretro(text):
    """The Neo-DOS hooks in the libretro core.

    1. The interface header and the shared state.
    2. The disks instead of the content path, and BOOT as the only line of the
       autoexec (tools/dosbox_pure_boot.inc).
    3. A look of the host between two frames: paste, the text screen, changed disks.
    4. The end: when the machine has stopped the core reports it to the host
       instead of opening its own menu or asking the frontend to shut down.
    """
    text = replace_once(text, '#include "core_options.h"\n', '''#include "core_options.h"
#include "include/dos_inc.h"
#include "neo_dbp.h"
// Neo-DOS: the state the host shares with the core.
static NeoDbpState DBP_Neo;
NeoDbpState* DBP_NeoState() { return &DBP_Neo; }
bool DBP_NeoActive() { return DBP_Neo.active; }
''')
    text = replace_once(text, 'static void init_dosbox_load_dosboxconf(', '''// Neo-DOS: between two frames, while the machine's thread stands. Paste types
// the queued text (neo_paste.inc). The screen feeds Mark/Copy.
#include "neo_paste.inc"
static void DBP_NeoScreenHook()
{
	// While a 3dfx Voodoo has the monitor, the text mode of the VGA behind
	// it is not what the screen shows.
	extern bool voodoo_is_active();
	if (voodoo_is_active() || !DBP_NeoTextScreen(&DBP_Neo.text_columns, &DBP_Neo.text_rows, DBP_Neo.text_cells, sizeof(DBP_Neo.text_cells) / 2))
		DBP_Neo.text_columns = DBP_Neo.text_rows = 0;
}
void DBP_NeoFrameHook()
{
	if (!DBP_Neo.active) return;
	DBP_NeoPasteFrame();
	DBP_NeoScreenHook();
}

// The host already knows the medium. Only during these constructors,
// bypass DOSBox Pure's search for images on guest drives.
int DBP_NeoCdromType = 0;
// Neo-DOS: a machine that starts from a disk image (neo_boot.inc).
#include "neo_boot.inc"
static void init_dosbox_load_dosboxconf(''')
    text = replace_once(text, '''	for (int i = 0; i != ('Z'-'A'); i++)
		if (Drives[i])
			DriveFileIterator(Drives[i], Local::FileIter, i,''', '''	for (int i = 0; i != ('Z'-'A'); i++)
		if (Drives[i] && !(DBP_Neo.active && MSCDEX_HasDrive(char('A' + i)))) // Neo-DOS: do not scan inserted discs
			DriveFileIterator(Drives[i], Local::FileIter, i,''')
    text = replace_once(text, '''	check_variables();
	dbp_boot_time = time_cb();
	control->Init();''', '''	check_variables();
	if (DBP_Neo.active)
	{
		// Neo-DOS: BOOT takes XMS and EMS away again before the boot sector runs.
		if (Section* dos = control->GetSection("dos"))
		{
			dos->HandleInputline("xms=true");
			dos->HandleInputline("ems=true");
			dos->HandleInputline("umb=false");
		}
		// The processor upstream gives an operating system it boots.
		if (DBP_NeoBoots())
			if (Section* cpu = control->GetSection("cpu")) cpu->HandleInputline("cputype=pentium_mmx");
	}
	dbp_boot_time = time_cb();
	control->Init();''')
    text = replace_once(text, '''	extern const char* RunningProgram;
	bool was_game_running = dbp_game_running;''', '''	extern const char* RunningProgram;
	safe_strncpy(DBP_Neo.running_program, RunningProgram, sizeof(DBP_Neo.running_program)); // Neo-DOS: whether BOOT runs yet
	bool was_game_running = dbp_game_running;''')
    text = replace_once(text, '''	if (!dbp_skip_c_mount)
	{
		dbp_legacy_save = false;
		std::string save_file = DBP_GetSaveFile(SFT_GAMESAVE); // this can set dbp_legacy_save to true, needed by DBP_Mount
''', '''	if (!dbp_skip_c_mount && DBP_Neo.active)
	{
		DBP_NeoBootMount();
	}
	else if (!dbp_skip_c_mount)
	{
		dbp_legacy_save = false;
		std::string save_file = DBP_GetSaveFile(SFT_GAMESAVE); // this can set dbp_legacy_save to true, needed by DBP_Mount
''')
    text = replace_once(text, '''		bool auto_mount = true;
		autoexec->ExecuteDestroy();
		if (!force_puremenu && dbp_menu_time != (signed char)-1 && path_extlen == 3 &&''', '''		bool auto_mount = true;
		autoexec->ExecuteDestroy();
		if (DBP_Neo.active)
		{
			std::string& data = static_cast<Section_line*>(autoexec)->data;
			data += "@echo off\\n";
			DBP_NeoBootLine(data);
		}
		else if (!force_puremenu && dbp_menu_time != (signed char)-1 && path_extlen == 3 &&''')
    # The machine runs on in its own thread from one TCM_NEXT_FRAME to the next
    # TCM_FINISH_FRAME, so the hook belongs between them. At the top of
    # retro_run it looked at the BIOS keyboard buffer through the TLB while the
    # machine rebuilt it: "No byte handler for read from 1048", a machine that
    # crashed after some minutes (Arachne, which maps its EMS pages all the time).
    # NEODOS_FRAME_HOOKS repeats it for tools/test_dos_frame_hook.py.
    text = replace_once(text, '''	DBP_ThreadControl(skip_emulate ? TCM_RESUME_FRAME : TCM_NEXT_FRAME);
''', '''	static const int neo_hooks = getenv("NEODOS_FRAME_HOOKS") ? atoi(getenv("NEODOS_FRAME_HOOKS")) : 1;
	DBP_NeoChangeDisks();
	for (int i = 0; i < neo_hooks; i++) DBP_NeoFrameHook(); // Neo-DOS: paste keys, the text screen

	DBP_ThreadControl(skip_emulate ? TCM_RESUME_FRAME : TCM_NEXT_FRAME);
''')
    text = replace_once(text, '''			handle_state_exited:
			DBP_Buffer& buf = dbp_buffers[buffer_active];
			if (!dbp_crash_message.empty()) // unexpected shutdown
				DBP_Shutdown();
''', '''			handle_state_exited:
			DBP_Buffer& buf = dbp_buffers[buffer_active];
			if (DBP_NeoBoots() && dbp_crash_message.empty() && dbp_biosreboot && !dbp_biospoweroff)
			{
				DBP_ForceReset(); // Neo-DOS: the guest restarts the machine
				return;
			}
			if (DBP_Neo.active)
			{
				// Neo-DOS: the machine has stopped. Report it and keep showing
				// the last picture; the host decides what happens to the window.
				if (dbp_state == DBPSTATE_EXITED) DBP_NeoScreenHook(); // what the last frame left on the screen
				if (!dbp_crash_message.empty())
				{
					DBP_Neo.crashed = true;
					safe_strncpy(DBP_Neo.crash_message, dbp_crash_message.c_str(), sizeof(DBP_Neo.crash_message));
					DBP_Shutdown();
				}
				DBP_Neo.finished = true;
				if (buf.video) video_cb(buf.video, buf.width, buf.height, buf.width * 4);
				return;
			}
			if (!dbp_crash_message.empty()) // unexpected shutdown
				DBP_Shutdown();
''')
    text = replace_once(text, '''	DBP_ThreadControl(TCM_FINISH_FRAME);
	if (dbp_biosreboot || dbp_state == DBPSTATE_EXITED)
	{''', '''	DBP_ThreadControl(TCM_FINISH_FRAME);
	if ((dbp_biosreboot && !(DBP_NeoBoots() && dbp_biospoweroff)) || // Neo-DOS: a power off is no restart
		(!dbp_biosreboot && dbp_state == DBPSTATE_EXITED))
	{''')
    # 5. A second machine in the same process. RetroArch unloads the core's
    # library between two games, so upstream frees the picture buffers in
    # retro_deinit and never looks at their capacity again. Here the core
    # stays linked in: the next retro_init must see an empty buffer, or the
    # scaler writes its first frame through the null pointer.
    text = replace_once(text, '''	for (DBP_Buffer& buf : dbp_buffers) { if (buf.video) { free(buf.video); buf.video = NULL; } }
}''', '''	for (DBP_Buffer& buf : dbp_buffers) { if (buf.video) { free(buf.video); buf.video = NULL; } buf.cap = buf.width = buf.height = 0; } // Neo-DOS: the capacity too
}''')
    # 6. Saved states. The host calls retro_serialize and
    # retro_unserialize itself, between two frames; what the archive said
    # goes to the shared state, so the host can tell the person why a
    # state was refused instead of pointing at a log line.
    text = replace_once(text, '''	if (dbp_game_running && ar.mode == DBPArchive::MODE_LOAD) dbp_lastmenuticks = DBP_GetTicks(); // force show menu on immediate emulation crash
''', '''	if (dbp_game_running && ar.mode == DBPArchive::MODE_LOAD) dbp_lastmenuticks = DBP_GetTicks(); // force show menu on immediate emulation crash
	if (ar.mode == DBPArchive::MODE_LOAD || ar.mode == DBPArchive::MODE_SAVE) { DBP_Neo.state_error = ar.had_error; DBP_Neo.state_error_info = ar.error_info; DBP_Neo.state_warnings = ar.warnings; } // Neo-DOS
''')
    return text


def patch_paging_busy(text):
    """Whether the machine is inside a page fault that a call of DOS or of
    the BIOS ran into (PageFaultCore runs the program's handler on the host
    stack of that call). """
    return text + """
// Neo-DOS: a state is not taken while a host call waits for the program's page fault handler.
bool PAGING_NEODOS_InFault(void) { return pf_queue.used != 0; }
"""


def patch_callback_busy(text):
    """The same for a real-mode interrupt or routine the host called and
    waits for (CALLBACK_RunRealInt, CALLBACK_RunRealFar)."""
    text = replace_once(text, """void CALLBACK_RunRealFar(Bit16u seg,Bit16u off) {""", """int neo_nested_runs = 0; // Neo-DOS: calls of the host into the program that have not returned
void CALLBACK_RunRealFar(Bit16u seg,Bit16u off) {""")
    text = replace_once(text, """	reg_eip=off;
	SegSet16(cs,seg);
	DOSBOX_RunMachine();
""", """	reg_eip=off;
	SegSet16(cs,seg);
	neo_nested_runs++;
	DOSBOX_RunMachine();
	neo_nested_runs--;
""")
    return replace_once(text, """	SegSet16(cs,CB_SEG);
	DOSBOX_RunMachine();
""", """	SegSet16(cs,CB_SEG);
	neo_nested_runs++;
	DOSBOX_RunMachine();
	neo_nested_runs--;
""")


def patch_exception_trace(text):
    """NEODOS_STATE_TRACE=1: the exceptions of the processor after a state
    was put in go to the log (the first 400), to see what a program that
    fails after a load ran into. """
    return replace_once(text, """void CPU_Exception(Bitu which,Bitu error ) {
//	LOG_MSG("Exception %d error %x",which,error);
""", """int neo_exception_log = 0; // Neo-DOS: set by DBPSerialize_All after a load
void CPU_Exception(Bitu which,Bitu error ) {
//	LOG_MSG("Exception %d error %x",which,error);
	if (neo_exception_log > 0) { neo_exception_log--; fprintf(stderr, "DOSVM exception %u error %x at %04x:%08x cr2 %08x esp %08x\\n", (unsigned)which, (unsigned)error, (unsigned)SegValue(cs), (unsigned)reg_eip, (unsigned)paging.cr2, (unsigned)reg_esp); }
""")


def patch_serialize(text):
    """The shared folder and the network card are part of a state
    (DBPSerialize_Neo in tools/dosbox_pure_boot.inc). """
    text = replace_once(text, '''			case __LINE__: DBPSERIALIZE_GET_FVER(DBPSerialize_IDE,     >=8); break;
''', '''			case __LINE__: DBPSERIALIZE_GET_FVER(DBPSerialize_IDE,     >=8); break;
			case __LINE__: DBPSERIALIZE_GET_FUNC(DBPSerialize_Neo       ); break; // Neo-DOS
''')
    # NEODOS_STATE_SECTIONS=1 prints where each part of a state begins, to find
    # what differs between two states.
    text = replace_once(text, '''	void (*func)(DBPArchive& ar); //const char* func_name;
	#define DBPSERIALIZE_GET_FUNC(FUNC) void FUNC(DBPArchive& ar); func = FUNC; //func_name = #FUNC
''', '''	void (*func)(DBPArchive& ar); const char* func_name = ""; // Neo-DOS
	static const bool neo_sections = (getenv("NEODOS_STATE_SECTIONS") != NULL);
	#define DBPSERIALIZE_GET_FUNC(FUNC) void FUNC(DBPArchive& ar); func = FUNC; func_name = #FUNC
''')
    text = replace_once(text, '''		//size_t old_off = ar.GetOffset();
		func(ar);
''', '''		if (neo_sections && ar.mode == DBPArchive::MODE_SAVE) fprintf(stderr, "DOSVM state section %s at %u\\n", func_name, (unsigned)ar.GetOffset()); // Neo-DOS
		func(ar);
''')
    text = replace_once(text, """void DBPSerialize_All(DBPArchive& ar, bool dos_running, bool game_running)
{
""", """extern int neo_exception_log; // Neo-DOS: src/cpu/cpu.cpp
extern int neo_nested_runs;   // Neo-DOS: src/cpu/callback.cpp
bool PAGING_NEODOS_InFault(void); // Neo-DOS: src/cpu/paging.cpp
#include "neo_dbp.h" // Neo-DOS
void DBPSerialize_All(DBPArchive& ar, bool dos_running, bool game_running)
{
	if (ar.mode == DBPArchive::MODE_LOAD && getenv("NEODOS_STATE_TRACE")) neo_exception_log = 400;
	// Neo-DOS: no state while a call of the host waits for the program on its own stack.
	if (ar.mode == DBPArchive::MODE_SAVE || ar.mode == DBPArchive::MODE_SIZE)
	{
		// (The shell runs a program through CALLBACK_RunRealInt, so one such
		// call is open as long as any program runs; neo_nested_runs is
		// counted for the one who looks, and is no reason by itself.)
		(void)neo_nested_runs;
		DBP_NeoState()->state_busy = PAGING_NEODOS_InFault() ? 1 : 0;
		if (DBP_NeoState()->state_busy) { ar.had_error = DBPArchive::ERR_GAMENOTRUNNING; return; }
	}
""")
    return replace_once(text, '#include <stdio.h>\n', '#include <stdio.h>\n#include <stdlib.h> /* getenv, Neo-DOS */\n')


def patch_shell(text):
    """No DOSBox banner: the first thing on the screen is what the boot sector shows."""
    text = replace_once(text, '''	if (cmd->FindString("/INIT",line,true)) {
		WriteOut(MSG_Get("SHELL_STARTUP_BEGIN"),VERSION);
''', '''	if (cmd->FindString("/INIT",line,true)) {
		extern bool DBP_NeoActive();
		if (!DBP_NeoActive()) { // Neo-DOS: no banner
		WriteOut(MSG_Get("SHELL_STARTUP_BEGIN"),VERSION);
''')
    text = replace_once(text, '''		WriteOut(MSG_Get("SHELL_STARTUP_END"));

		strcpy(input_line,line.c_str());''', '''		WriteOut(MSG_Get("SHELL_STARTUP_END"));
		}

		strcpy(input_line,line.c_str());''')
    return text


def patch_int10(text):
    """The text screen of page 0 for the host: Copy of the window reads the
    characters, not the pixels."""
    return text + '''
#include "vga.h"

// Neo-DOS: the text screen of page 0, or false in a graphics mode.
bool DBP_NeoTextScreen(unsigned *columns, unsigned *rows, unsigned short *cells, unsigned capacity)
{
	if (!CurMode || CurMode->type != M_TEXT || !CurMode->twidth || !CurMode->theight) return false;
	unsigned w = (unsigned)CurMode->twidth, h = (unsigned)CurMode->theight;
	// The rows the BIOS counts: 43 or 50 after an 8x8 font was loaded.
	const unsigned bios_rows = (unsigned)phys_readb(PhysMake(BIOSMEM_SEG, BIOSMEM_NB_ROWS)) + 1;
	if (bios_rows > h && bios_rows <= 60) h = bios_rows;
	if (w * h > capacity) return false;
	// This is a host inspection, not a guest virtual-memory access. DPMI
	// may have paging enabled and a transient VGA mapping while Glide starts.
	// Read the VGA backing store directly; mem_readw(B8000h) instead follows
	// the guest page tables and could invoke a handler without byte reads.
	const Bitu base = vga.svga.bank_read_full;
	for (unsigned i = 0; i < w * h; i++) {
		const Bitu offset = (base + i * 2) & (vga.vmemwrap - 1);
		cells[i] = host_readw(vga.mem.linear + offset);
	}
	*columns = w; *rows = h;
	return true;
}
'''


def patch_drives(text):
    # cdromDrive::UnMount needs MSCDEX too. After MSCDEX_ShutDown it
    # cannot unregister, leaving a stale drive in the DOS destructor.
    return replace_once(text, 'dynamic_cast<isoDrive*>(Drives[i])) && Drives[i]->UnMount()',
                        'dynamic_cast<isoDrive*>(Drives[i]) || dynamic_cast<cdromDrive*>(Drives[i])) && Drives[i]->UnMount()')


def patch_mscdex(text):
    # A host directory can open for reading like a file on Unix. Tell
    # MSCDEX which interface to use instead of probing it as an image.
    text = replace_once(text, 'switch (CDROM_GetMountType(physicalPath,forceCD)) {',
                        '''extern int DBP_NeoCdromType;
	switch (DBP_NeoCdromType ? DBP_NeoCdromType : CDROM_GetMountType(physicalPath,forceCD)) {''')
    # A failed SetDevice is not counted in numDrives, so neither
    # RemoveDrive nor the MSCDEX destructor will release the interface.
    return replace_once(text, 'if (!cdrom[numDrives]->SetDevice(physicalPath,forceCD)) {',
                        '''if (!cdrom[numDrives]->SetDevice(physicalPath,forceCD)) {
		if (DBP_NeoCdromType == 1) { // Neo-DOS
			delete cdrom[numDrives];
			cdrom[numDrives] = NULL;
			CDROM_Interface_Image::images[numDrives] = NULL;
		}''')


def patch_cdrom_image(text):
    # Open exactly the host ISO, never a similarly named guest file or
    # a cue sheet referring to other files.
    text = replace_once(text, '\tdos_file = FindAndOpenDosFile(filename, NULL, NULL, relative_to);',
                        '''	extern int DBP_NeoCdromType;
	if (DBP_NeoCdromType == 1) { // Neo-DOS
		dos_file = rawFile::TryOpen(filename);
		if (dos_file) dos_file->AddRef();
	} else dos_file = FindAndOpenDosFile(filename, NULL, NULL, relative_to);''')
    return replace_once(text, '\tif (LoadCueSheet(path)) return true;',
                        '''	extern int DBP_NeoCdromType;
	if (DBP_NeoCdromType == 1) return LoadIsoFile(path); // Neo-DOS
	if (LoadCueSheet(path)) return true;''')


# The dynamic recompiler on Apple silicon. A page there is either writable or
# executable for a thread, never both: memory from mmap with MAP_JIT may hold
# code, and pthread_jit_write_protect_np switches the calling thread between
# writing and executing it. The switch is per thread. DOSBox Pure writes code
# on the thread that runs the machine (a block when it is translated) and on
# the thread that applies the core options (the default blocks of cache_init
# and of the cache reset); each of these places switches to writing before and
# back to executing after, so the resting state of every thread stays
# "execute". Linking and invalidating blocks write no code in the dynrec core:
# a block jumps to its successor through the pointer link[n].to of its
# CacheBlockDynRec, and invalidation only clears those records. After writing,
# sys_icache_invalidate makes the instruction cache see the new code. The
# approach follows dosbox-staging (src/cpu/dyn_cache.h: MAP_JIT in cache_init,
# dyn_mem_write, dyn_mem_execute and dyn_cache_invalidate;
# src/cpu/core_dynrec/decoder.h: the calls around CreateCacheBlock),
# GPL-2.0-or-later like DOSBox Pure.
JIT_HELPERS = '''
// Neo-DOS: executable memory on Apple silicon, after dosbox-staging's
// dyn_mem_write, dyn_mem_execute and dyn_cache_invalidate
// (src/cpu/dyn_cache.h, GPL-2.0-or-later). tools/build_dosbox_pure.py.
#if defined(__APPLE__) && defined(__aarch64__)
#define DBP_NEODOS_MAP_JIT 1
#include <sys/mman.h>
#include <pthread.h>
#include <libkern/OSCacheControl.h>
static inline void dyn_mem_write(void) { pthread_jit_write_protect_np(0); }
static inline void dyn_mem_execute(void) { pthread_jit_write_protect_np(1); }
static inline void dyn_cache_invalidate(const void *start, size_t size) { sys_icache_invalidate(const_cast<void *>(start), size); }
#else
static inline void dyn_mem_write(void) {}
static inline void dyn_mem_execute(void) {}
static inline void dyn_cache_invalidate(const void *start, size_t size) { __builtin___clear_cache((char *)start, (char *)start + size); }
#endif
'''


def patch_dyn_cache(text):
    """The code cache in MAP_JIT memory, and the switches around the code that
    cache_init and the cache reset write (see JIT_HELPERS)."""
    text = replace_once(text, 'class CodePageHandlerDynRec;\t// forward\n', JIT_HELPERS + '\nclass CodePageHandlerDynRec;\t// forward\n')
    text = replace_once(text, '''#else
			cache_code_start_ptr=(Bit8u*)malloc(CACHE_TOTAL+CACHE_MAXSIZE+PAGESIZE_TEMP-1+PAGESIZE_TEMP);
#endif
			if(!cache_code_start_ptr) E_Exit("Allocating dynamic cache failed");''', '''#elif defined(DBP_NEODOS_MAP_JIT)
			cache_code_start_ptr=(Bit8u*)mmap(NULL, CACHE_TOTAL+CACHE_MAXSIZE+PAGESIZE_TEMP-1+PAGESIZE_TEMP,
				PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANON|MAP_JIT, -1, 0);
			if (cache_code_start_ptr == (Bit8u*)MAP_FAILED) cache_code_start_ptr = NULL;
#else
			cache_code_start_ptr=(Bit8u*)malloc(CACHE_TOTAL+CACHE_MAXSIZE+PAGESIZE_TEMP-1+PAGESIZE_TEMP);
#endif
			if(!cache_code_start_ptr) E_Exit("Allocating dynamic cache failed");''')
    text = replace_once(text, '''#if (C_HAVE_MPROTECT)
			if(mprotect(''', '''#if (C_HAVE_MPROTECT) && !defined(DBP_NEODOS_MAP_JIT)
			if(mprotect(''')
    # cache_init: the default blocks for the block links and the run code.
    text = replace_once(text, '''		// setup the default blocks for block linkage returns
		cache.pos=&cache_code_link_blocks[0];
#ifndef WORDS_BIGENDIAN''', '''		// setup the default blocks for block linkage returns
		dyn_mem_write(); // Neo-DOS
		cache.pos=&cache_code_link_blocks[0];
#ifndef WORDS_BIGENDIAN''')
    text = replace_once(text, '''		cache_block_closing(link_blocks[1].cache.start, cache.pos-link_blocks[1].cache.start);
#endif

		cache.free_pages=0;''', '''		cache_block_closing(link_blocks[1].cache.start, cache.pos-link_blocks[1].cache.start);
#endif
		dyn_mem_execute(); // Neo-DOS
		dyn_cache_invalidate(cache_code_link_blocks, PAGESIZE_TEMP);

		cache.free_pages=0;''')
    text = replace_once(text, '''#elif defined(WIIU)
#else
		free(cache_code_start_ptr);
#endif''', '''#elif defined(WIIU)
#elif defined(DBP_NEODOS_MAP_JIT)
		munmap(cache_code_start_ptr, CACHE_TOTAL+CACHE_MAXSIZE+PAGESIZE_TEMP-1+PAGESIZE_TEMP);
#else
		free(cache_code_start_ptr);
#endif''')
    return replace_once(text, '''		/* Setup the default blocks for block linkage returns */
		cache.pos=&cache_code_link_blocks[0];
		link_blocks[0].cache.start=cache.pos;
		dyn_return(BR_Link1,false);
		cache.pos=&cache_code_link_blocks[32];
		link_blocks[1].cache.start=cache.pos;
		dyn_return(BR_Link2,false);''', '''		/* Setup the default blocks for block linkage returns */
		dyn_mem_write(); // Neo-DOS
		cache.pos=&cache_code_link_blocks[0];
		link_blocks[0].cache.start=cache.pos;
		dyn_return(BR_Link1,false);
		cache.pos=&cache_code_link_blocks[32];
		link_blocks[1].cache.start=cache.pos;
		dyn_return(BR_Link2,false);
		dyn_mem_execute(); // Neo-DOS
		dyn_cache_invalidate(cache_code_link_blocks, 64);''')


def patch_decoder(text):
    """A block is translated with the thread switched to writing and runs only
    after the switch back and the invalidation of everything written, which
    may reach past the size of the block into the reserve at the end of the
    cache (see JIT_HELPERS)."""
    text = replace_once(text, '''	codepage->AddCacheBlock(decode.block);

	InitFlagsOptimization();''', '''	codepage->AddCacheBlock(decode.block);
	dyn_mem_write(); // Neo-DOS

	InitFlagsOptimization();''')
    return replace_once(text, '''	decode.active_block->page.end=(Bit16u)decode.page.index;
//	LOG_MSG''', '''	decode.active_block->page.end=(Bit16u)decode.page.index;
	dyn_mem_execute(); // Neo-DOS
	{
		const Bitu written=(Bitu)(cache.pos-decode.block->cache.start);
		dyn_cache_invalidate(decode.block->cache.start, written>decode.block->cache.size ? written : decode.block->cache.size);
	}
//	LOG_MSG''')


def patch_armv8(text):
    """The instruction cache after each block through the call of macOS; the
    DC CIVAC/IC IVAU loop of the backend is written for Linux."""
    return replace_once(text, '''static void cache_block_closing(const Bit8u* block_start,Bitu block_size) {
	//flush cache
	cache_flush((char *)block_start, (char *)(block_start+block_size));
}''', '''static void cache_block_closing(const Bit8u* block_start,Bitu block_size) {
	//flush cache
#if defined(DBP_NEODOS_MAP_JIT)
	dyn_cache_invalidate(block_start, block_size); // Neo-DOS
#else
	cache_flush((char *)block_start, (char *)(block_start+block_size));
#endif
}''')


# The conditions of Jcc, SETcc and CMOVcc in the order of their low nibble.
CONDITIONS = ['O', 'NO', 'B', 'NB', 'Z', 'NZ', 'BE', 'NBE', 'S', 'NS', 'P', 'NP', 'L', 'NL', 'LE', 'NLE']


def patch_cmov_normal(text, width):
    """CMOVcc Gv,Ev (0F 40 to 0F 4F) in the interpreter. Upstream stops at
    the Pentium MMX; a program built for the Pentium Pro (gcc -march=i686)
    ended as an illegal opcode. The source operand is read whether or not the
    condition holds, as the processor does, so a bad address faults either way."""
    case, reg, ea, load, kind = (('CASE_0F_W', 'rmrw', 'earw', 'LoadMw', 'Bit16u') if width == 16 else
                                 ('CASE_0F_D', 'rmrd', 'eard', 'LoadMd', 'Bit32u'))
    get_reg, get_ea = ('GetRMrw', 'GetEArw') if width == 16 else ('GetRMrd', 'GetEArd')
    lines = ''.join(
        f"\t{case}(0x{0x40 + i:02x})\t\t\t\t\t\t\t\t\t\t\t\t/* CMOV{name} (Neo-DOS) */\n"
        f"\t\t{{\n\t\t\t{get_reg};\n"
        f"\t\t\tif (rm >= 0xc0) {{{get_ea};if (TFLG_{name}) *{reg}=*{ea};}}\n"
        f"\t\t\telse {{GetEAa;const {kind} neo_value={load}(eaa);if (TFLG_{name}) *{reg}=neo_value;}}\n"
        f"\t\t\tbreak;\n\t\t}}\n" for i, name in enumerate(CONDITIONS))
    marker = f"\t{case}(0x80)\t\t\t\t\t\t\t\t\t\t\t\t/* JO */\n"
    return replace_once(text, marker, lines + marker)


def patch_fpu(text):
    """The x87 instructions of the Pentium Pro: FCMOVcc (DA C0 to DA DF,
    DB C0 to DB DF) and FCOMI, FUCOMI, FCOMIP, FUCOMIP (DB E8 to DB F7,
    DF E8 to DF F7), which compare into the flags of the processor."""
    text = replace_once(text, '#include "fpu_instructions.h"\n', """#include "fpu_instructions.h"
// Neo-DOS: the comparisons of the Pentium Pro set ZF, PF and CF as FCOM sets
// C3, C2 and C0, clear OF, SF and AF, and leave the status word alone.
#include "../cpu/lazyflags.h"
static void FPU_NEODOS_FCOMI(Bitu st, Bitu other, bool unordered) {
	const Bit16u saved = fpu.sw;
	if (unordered) FPU_FUCOM(st, other); else FPU_FCOM(st, other);
	const Bit16u compared = fpu.sw;
	fpu.sw = saved;
	FillFlags();
	SETFLAGBIT(ZF, compared & 0x4000);
	SETFLAGBIT(PF, compared & 0x0400);
	SETFLAGBIT(CF, compared & 0x0100);
	SETFLAGBIT(OF, false);
	SETFLAGBIT(SF, false);
	SETFLAGBIT(AF, false);
}
""")
    text = replace_once(text, """	switch(group){
	case 0x05:
		switch(sub){
		case 0x01:		/* FUCOMPP */""", """	switch(group){
	case 0x00: if (TFLG_B) FPU_FST(STV(sub),TOP); break;	/* FCMOVB (Neo-DOS) */
	case 0x01: if (TFLG_Z) FPU_FST(STV(sub),TOP); break;	/* FCMOVE */
	case 0x02: if (TFLG_BE) FPU_FST(STV(sub),TOP); break;	/* FCMOVBE */
	case 0x03: if (TFLG_P) FPU_FST(STV(sub),TOP); break;	/* FCMOVU */
	case 0x05:
		switch(sub){
		case 0x01:		/* FUCOMPP */""")
    text = replace_once(text, """	switch (group) {
	case 0x04:
		switch (sub) {
		case 0x00:				//FNENI""", """	switch (group) {
	case 0x00: if (TFLG_NB) FPU_FST(STV(sub),TOP); break;	/* FCMOVNB (Neo-DOS) */
	case 0x01: if (TFLG_NZ) FPU_FST(STV(sub),TOP); break;	/* FCMOVNE */
	case 0x02: if (TFLG_NBE) FPU_FST(STV(sub),TOP); break;	/* FCMOVNBE */
	case 0x03: if (TFLG_NP) FPU_FST(STV(sub),TOP); break;	/* FCMOVNU */
	case 0x05: FPU_NEODOS_FCOMI(TOP,STV(sub),true); break;	/* FUCOMI */
	case 0x06: FPU_NEODOS_FCOMI(TOP,STV(sub),false); break;	/* FCOMI */
	case 0x04:
		switch (sub) {
		case 0x00:				//FNENI""")
    text = replace_once(text, """	case 0x04:
		switch(sub){
			case 0x00:     /* FNSTSW AX*/""", """	case 0x05: FPU_NEODOS_FCOMI(TOP,STV(sub),true); FPU_FPOP(); break;	/* FUCOMIP (Neo-DOS) */
	case 0x06: FPU_NEODOS_FCOMI(TOP,STV(sub),false); FPU_FPOP(); break;	/* FCOMIP */
	case 0x04:
		switch(sub){
			case 0x00:     /* FNSTSW AX*/""")
    return text


def patch_dyn_fpu(text):
    """The same x87 instructions in the recompiler: the handlers of the
    interpreter, called with the flags of the instructions before kept."""
    for number, condition in (('2', 'decode.modrm.reg < 4'),
                              ('3', '(decode.modrm.reg < 4 || decode.modrm.reg == 5 || decode.modrm.reg == 6)'),
                              ('7', '(decode.modrm.reg == 5 || decode.modrm.reg == 6)')):
        text = replace_once(text, f"static void dyn_fpu_esc{number}(){{\n\tdyn_get_modrm();  \n", f"""static void dyn_fpu_esc{number}(){{
	dyn_get_modrm();
	if (decode.modrm.mod == 3 && {condition}) {{ // Neo-DOS: FCMOVcc, FCOMI and their kin
		AcquireFlags(FMASK_TEST);
		gen_call_function_I((void*)&FPU_ESC{number}_Normal,decode.modrm.val);
		return;
	}}
""")
    return text


def patch_dyn_opcodes(text):
    """CMOVcc in the recompiler: the condition as for a conditional jump,
    and the move skipped when it does not hold."""
    return replace_once(text, "static void dyn_loop(LoopTypes type) {\n", """// Neo-DOS: CMOVcc Gv,Ev
static void dyn_cmov(BranchTypes btype) {
	dyn_get_modrm();
	AcquireFlags(FMASK_TEST);
	dyn_branchflag_to_reg(btype);
	const Bit8u* skip=gen_create_branch_on_zero(FC_RETOP,true);
	if (decode.modrm.mod<3) {
		dyn_fill_ea(FC_ADDR);
		dyn_read_word(FC_ADDR,FC_OP1,decode.big_op);
	} else {
		MOV_REG_WORD_TO_HOST_REG(FC_OP1,decode.modrm.rm,decode.big_op);
	}
	MOV_REG_WORD_FROM_HOST_REG(FC_OP1,decode.modrm.reg,decode.big_op);
	gen_fill_branch(skip);
}

static void dyn_loop(LoopTypes type) {
""")


def patch_dyn_decoder_cmov(text):
    marker = ("\t\t\t\t// short conditional jumps\n"
              "\t\t\t\tcase 0x80:case 0x81:case 0x82:case 0x83:case 0x84:case 0x85:case 0x86:case 0x87:\t\n")
    return replace_once(text, marker, """				// Neo-DOS: conditional moves
				case 0x40:case 0x41:case 0x42:case 0x43:case 0x44:case 0x45:case 0x46:case 0x47:
				case 0x48:case 0x49:case 0x4a:case 0x4b:case 0x4c:case 0x4d:case 0x4e:case 0x4f:
					dyn_cmov((BranchTypes)(dual_code&0xf));
					break;

""" + marker)


def patch_cpu_type(name):
    """The processor types pentium_pro and pentium_ii: what a program asks
    CPUID for before it uses the instructions above. Family 6 with FPU, time
    stamp counter and CMOV, the Pentium II with MMX as well (patch_config);
    memory privilege checks as the Pentium."""
    def cpu_h(text):
        return replace_once(text, "#define CPU_ARCHTYPE_PENTIUMSLOW	0x50\n",
                            "#define CPU_ARCHTYPE_PENTIUMSLOW	0x50\n#define CPU_ARCHTYPE_PENTIUM_PRO		0x60 // Neo-DOS\n"
                            "#define CPU_ARCHTYPE_PENTIUM_II		0x65 // Neo-DOS\n")

    def cpu_cpp(text):
        text = replace_once(text, """			reg_edx=0x00000011;	/* FPU+TimeStamp/RDTSC */
""", """			reg_edx=0x00000011;	/* FPU+TimeStamp/RDTSC */
		} else if (CPU_ArchitectureType==CPU_ARCHTYPE_PENTIUM_PRO) { // Neo-DOS
			reg_eax=0x611;		/* intel pentium pro */
			reg_ebx=0;			/* Not Supported */
			reg_ecx=0;			/* No features */
			reg_edx=0x00008011;	/* FPU+TimeStamp/RDTSC+CMOV */
		} else if (CPU_ArchitectureType==CPU_ARCHTYPE_PENTIUM_II) { // Neo-DOS
			reg_eax=0x633;		/* intel pentium ii */
			reg_ebx=0;			/* Not Supported */
			reg_ecx=0;			/* No features */
			reg_edx=0x00808011;	/* FPU+TimeStamp/RDTSC+CMOV+MMX */
""")
        text = replace_once(text, """			CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUMSLOW;
""", """			CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUMSLOW;
		} else if (cputype == "pentium_pro") { // Neo-DOS
			CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUM_PRO;
		} else if (cputype == "pentium_ii") { // Neo-DOS
			CPU_ArchitectureType = CPU_ARCHTYPE_PENTIUM_II;
""")
        # The reset value of DR6 is the Pentium's from the Pentium on.
        return replace_once(text, """		if (CPU_ArchitectureType==CPU_ARCHTYPE_PENTIUMSLOW) {
#else""", """		if (CPU_ArchitectureType>=CPU_ARCHTYPE_PENTIUMSLOW) { // Neo-DOS: the Pentium Pro too
#else""")

    def paging(text):
        marker = "case CPU_ARCHTYPE_PENTIUMSLOW:\n"
        assert text.count(marker) == 3, 'the Pentium cases of paging.cpp'
        return text.replace(marker, marker.rstrip('\n') + " case CPU_ARCHTYPE_PENTIUM_PRO: case CPU_ARCHTYPE_PENTIUM_II: // Neo-DOS\n")

    def dosbox(text):
        marker = '"pentium_slow", "'
        assert text.count(marker) == 2, 'the processor types of dosbox.cpp'
        return text.replace(marker, '"pentium_slow", "pentium_pro", "pentium_ii", "')

    def options(text):
        return replace_once(text, """			{ "pentium_slow", "Pentium (slow) - 586 instruction set with memory privilege checks" },
""", """			{ "pentium_slow", "Pentium (slow) - 586 instruction set with memory privilege checks" },
			{ "pentium_pro", "Pentium Pro (slow) - 686 instruction set with CMOV" },
			{ "pentium_ii", "Pentium II (slow) - 686 instruction set with CMOV and MMX" },
""")
    return {'cpu_h': cpu_h, 'cpu_cpp': cpu_cpp, 'paging': paging, 'dosbox': dosbox, 'options': options}[name]


def chain(*functions):
    def run(text):
        for function in functions:
            text = function(text)
        return text
    return run


def patch_config(text):
    """MMX on. Upstream ships the instructions (core_normal/prefix_0f_mmx.h,
    core_dynrec/dyn_mmx.h) and builds them only where it tested them."""
    return replace_once(text, "#define C_MMX 0 ", "#define C_MMX 1 ")


PATCHES = {
    'include/config.h': patch_config,
    'src/cpu/core_normal/prefix_0f.h': lambda text: patch_cmov_normal(text, 16),
    'src/cpu/core_normal/prefix_66_0f.h': lambda text: patch_cmov_normal(text, 32),
    'src/fpu/fpu.cpp': patch_fpu,
    'src/cpu/core_dynrec/dyn_fpu.h': patch_dyn_fpu,
    'src/cpu/core_dynrec/decoder_opcodes.h': patch_dyn_opcodes,
    'include/cpu.h': patch_cpu_type('cpu_h'),
    'src/cpu/cpu.cpp': chain(patch_cpu_type('cpu_cpp'), patch_exception_trace),
    'src/cpu/paging.cpp': chain(patch_cpu_type('paging'), patch_paging_busy),
    'src/cpu/callback.cpp': patch_callback_busy,
    'src/dosbox.cpp': patch_cpu_type('dosbox'),
    'core_options.h': patch_cpu_type('options'),
    'src/cpu/dyn_cache.h': patch_dyn_cache,
    'src/cpu/core_dynrec/decoder.h': chain(patch_decoder, patch_dyn_decoder_cmov),
    'src/cpu/core_dynrec/risc_armv8le.h': patch_armv8,
    'dosbox_pure_libretro.cpp': patch_libretro,
    'src/shell/shell.cpp': patch_shell,
    'src/ints/int10.cpp': patch_int10,
    'src/dos/drives.cpp': patch_drives,
    'src/dos/dos_mscdex.cpp': patch_mscdex,
    'src/dos/cdrom_image.cpp': patch_cdrom_image,
    'src/dbp_serialize.cpp': patch_serialize,
}


def patch_mouse(text):
    # A Voodoo game keeps VGA in text mode but sets its own INT33 range.
    # Respect that range independent of which CPU mode dispatches the event.
    text = replace_once(text, 'Bit16s min_x,max_x,min_y,max_y;',
                        'Bit16s min_x,max_x,min_y,max_y;\n\tbool neo_absolute_range;')
    text = replace_once(text, 'CurMode && CurMode->type == M_TEXT && AllowINT33RMAccess()',
                        'CurMode && CurMode->type == M_TEXT && !mouse.neo_absolute_range')
    text = replace_once(text, 'x*real_readw(BIOSMEM_SEG,BIOSMEM_NB_COLS)*8',
                        'x*phys_readw(PhysMake(BIOSMEM_SEG,BIOSMEM_NB_COLS))*8')
    text = replace_once(text, 'y*(IS_EGAVGA_ARCH?(real_readb(BIOSMEM_SEG,BIOSMEM_NB_ROWS)+1):25)*8',
                        'y*(IS_EGAVGA_ARCH?(phys_readb(PhysMake(BIOSMEM_SEG,BIOSMEM_NB_ROWS))+1):25)*8')
    text = replace_once(text, 'mouse.mode = mode;',
                        'mouse.mode = mode;\n\tmouse.neo_absolute_range = false;')
    # The alternate event handlers of 0018h and 0019h, as the driver of
    # Windows 98 keeps them: one
    # for Shift (20h), one for Ctrl (40h), one for Alt (80h), a later one of
    # the same key in its place (22h after 24h, 30h after 22h, 84h after
    # 81h); a mask without one of them or with all three (E1h) fails (AX
    # FFFFh); 0019h finds the handler of the key in CX (BX:DX, CX its mask:
    # 24h found 22h) or answers AX FFFFh and zeros; a reset keeps them. An
    # event with that key down calls its handler where its mask takes the
    # event. No handler is set at the start (0014h answered 0000:0000, where
    # DOSBox's driver had 6362:0000).
    text = replace_once(text, '\tBit16u sub_mask;\n', '\tBit16u sub_mask;\n\tBit16u neo_alt_mask[8], neo_alt_seg[8], neo_alt_ofs[8]; // Neo-DOS\n')
    text = replace_once(text, 'mouse.sub_seg=0x6362;	// magic value', 'mouse.sub_seg=0; // Neo-DOS: none, as Windows 98 answers')
    # The driver of Windows 98 says version 8.30 (0024h BX 0830h).
    text = replace_once(text, 'reg_bx=0x805;	//Version 8.05 woohoo', 'reg_bx=0x830; // Neo-DOS: 8.30, as Windows 98\'s')
    text = replace_once(text, '''	case 0x31: /* Get Current Minimum/Maximum virtual coordinates */''', '''	case 0x18: /* Neo-DOS: Set alternate event handler */
		{
			const unsigned keys = (reg_cx >> 5) & 7;
			if (keys != 1 && keys != 2 && keys != 4) { reg_ax = 0xffff; break; }
		}
		mouse.neo_alt_mask[(reg_cx >> 5) & 7] = reg_cx;
		mouse.neo_alt_seg[(reg_cx >> 5) & 7] = SegValue(es);
		mouse.neo_alt_ofs[(reg_cx >> 5) & 7] = reg_dx;
		Mouse_Used();
		break;
	case 0x19: /* Neo-DOS: Get user alternate event handler */
		{
			const unsigned at = (reg_cx >> 5) & 7;
			if ((at != 1 && at != 2 && at != 4) || !mouse.neo_alt_mask[at]) { reg_ax = 0xffff; reg_bx = reg_cx = reg_dx = 0; break; }
			reg_cx = mouse.neo_alt_mask[at];
			reg_bx = mouse.neo_alt_seg[at];
			reg_dx = mouse.neo_alt_ofs[at];
		}
		break;
	case 0x31: /* Get Current Minimum/Maximum virtual coordinates */''')
    text = replace_once(text, '''		if ((mouse.sub_mask & mouse.event_queue[mouse.events].type) && AllowINT33RMAccess()) {''', '''		// Neo-DOS: with Shift, Ctrl or Alt down the handler of that combination.
		Bit16u neo_mask = mouse.sub_mask, neo_seg = mouse.sub_seg, neo_ofs = mouse.sub_ofs;
		{
			const Bit8u keys = mem_readb(0x417);
			const unsigned at = ((keys & 3) ? 1 : 0) | ((keys & 4) ? 2 : 0) | ((keys & 8) ? 4 : 0);
			if (at && (mouse.neo_alt_mask[at] & mouse.event_queue[mouse.events].type & 0x1f))
			{
				neo_mask = mouse.neo_alt_mask[at];
				neo_seg = mouse.neo_alt_seg[at];
				neo_ofs = mouse.neo_alt_ofs[at];
			}
		}
		if ((neo_mask & mouse.event_queue[mouse.events].type) && AllowINT33RMAccess()) {''')
    text = replace_once(text, '''			CPU_Push16(mouse.sub_seg);
			CPU_Push16(mouse.sub_ofs);''', '''			CPU_Push16(neo_seg);
			CPU_Push16(neo_ofs);''')
    for axis in ('x', 'y'):
        text = replace_once(text, 'mouse.min_%s=min;' % axis,
                            'mouse.neo_absolute_range = true;\n\t\t\tmouse.min_%s=min;' % axis)
    return text


PATCHES['src/ints/mouse.cpp'] = patch_mouse


def patch_timer(text):
    """Timer 0's counter goes round together with its interrupt. The counter
    is worked out from the time, the interrupt is an event; the dynamic core
    takes a block's cycles at its start, so a read of the counter inside a
    block can find the period over while the event still waits for the end of
    the block. A program that keeps the time by its interrupts plus the
    counter (DJGPP's uclock, games with a fast timer) then sees it go back by
    a whole period, and a wait for the retrace that is timed that way ends at
    once. A latch that finds the period over raises the interrupt there and
    puts the next one where the period ends."""
    text = replace_once(text, '''static void counter_latch(Bitu counter) {
	/* Fill the read_latch of the selected counter with current count */
	PIT_Block * p=&pit[counter];
	p->go_read_latch=false;
''', '''// Neo-DOS: timer 0's period over at a latch, its event not yet run (patch_timer).
static void neo_pit0_due(void) {
	if ((pit[0].mode != 2 && pit[0].mode != 3) || pit[0].new_mode) return;
	if (PIC_FullIndex() - pit[0].start < pit[0].delay) return;
	PIC_RemoveEvents(PIT0_Event);
	do {
		PIC_ActivateIRQ(0);
		pit[0].start += pit[0].delay;
		if (GCC_UNLIKELY(pit[0].update_count)) {
			pit[0].delay=(1000.0f/((float)PIT_TICK_RATE/(float)pit[0].cntr));
			pit[0].update_count=false;
		}
	} while (PIC_FullIndex() - pit[0].start >= pit[0].delay);
	PIC_AddEvent(PIT0_Event, (float)(pit[0].start + pit[0].delay - PIC_FullIndex()));
}

static void counter_latch(Bitu counter) {
	/* Fill the read_latch of the selected counter with current count */
	PIT_Block * p=&pit[counter];
	p->go_read_latch=false;
	if (counter == 0) neo_pit0_due(); // Neo-DOS
''')
    return text


PATCHES['src/hardware/timer.cpp'] = patch_timer


def patch_dynrec_irq_basic(text):
    """The dynamic recompiler of the hosts other than x86 (Apple silicon) let
    an interrupt that came while interrupts were off wait after STI or a POPF
    that turned them on again, until the block chain ran out of cycles: a
    millisecond and more. The recompiler of x86 hosts and the interpreter take
    it at the next instruction. A program that turns interrupts off for a
    moment, as one reading the timer's counter does, got its timer interrupt
    late (music by the timer stumbled) and saw its time go back by a period.
    The block now leaves after STI and such a POPF when an interrupt waits, as
    dyn_check_irqrequest of core_dyn_x86 does."""
    text = replace_once(text, 'enum save_info_type {db_exception, cycle_check, string_break, trap};',
                        'enum save_info_type {db_exception, cycle_check, string_break, trap, irq_request}; // Neo-DOS: irq_request')
    text = replace_once(text, '''				dyn_return(BR_Trap);
				break;
		}
	}
	used_save_info_dynrec=0;''', '''				dyn_return(BR_Trap);
				break;
			case irq_request: // Neo-DOS: an interrupt waits after STI or POPF (patch_dynrec_irq_basic)
				decode.cycles=save_info_dynrec[sct].cycles;
				dyn_reduce_cycles();
				gen_add_direct_word(&reg_eip,save_info_dynrec[sct].eip_change,decode.big_op);
				dyn_return(BR_Cycles);
				break;
		}
	}
	used_save_info_dynrec=0;''')
    return replace_once(text, '''bool DRC_CALL_CONV mem_readb_checked_drc(PhysPt address) DRC_FC;''', '''// Neo-DOS: leave the block when an interrupt waits (patch_dynrec_irq_basic)
static void dyn_check_irqrequest(void) {
	gen_mov_word_to_reg(FC_OP1,(void*)&PIC_IRQCheck,true);
	save_info_dynrec[used_save_info_dynrec].branch_pos=gen_create_branch_long_nonzero(FC_OP1,true);
	if (!decode.cycles) decode.cycles++;
	save_info_dynrec[used_save_info_dynrec].cycles=decode.cycles;
	save_info_dynrec[used_save_info_dynrec].eip_change=decode.code-decode.code_start;
	if (!cpu.code.big) save_info_dynrec[used_save_info_dynrec].eip_change&=0xffff;
	save_info_dynrec[used_save_info_dynrec].type=irq_request;
	used_save_info_dynrec++;
}

bool DRC_CALL_CONV mem_readb_checked_drc(PhysPt address) DRC_FC;''')


def patch_dynrec_irq_decoder(text):
    """STI and POPF check for a waiting interrupt (patch_dynrec_irq_basic)."""
    text = replace_once(text, '''			gen_call_function_I((void *)&CPU_POPF,decode.big_op);
			dyn_check_exception(FC_RETOP);
			dyn_check_trapflag();
''', '''			gen_call_function_I((void *)&CPU_POPF,decode.big_op);
			dyn_check_exception(FC_RETOP);
			dyn_check_trapflag();
			dyn_check_irqrequest(); // Neo-DOS
''')
    return replace_once(text, '''			gen_call_function_raw((void *)&CPU_STI);
			dyn_check_exception(FC_RETOP);
''', '''			gen_call_function_raw((void *)&CPU_STI);
			dyn_check_exception(FC_RETOP);
			dyn_check_irqrequest(); // Neo-DOS
''')


PATCHES['src/cpu/core_dynrec/decoder_basic.h'] = patch_dynrec_irq_basic
PATCHES['src/cpu/core_dynrec/decoder.h'] = chain(PATCHES['src/cpu/core_dynrec/decoder.h'], patch_dynrec_irq_decoder)


def patch_serial(text):
    """A 16550 whose line is the host's (tools/dosbox_pure_serial.inc) for
    every port the host is attached to, whatever the core's own setting for
    it says, and a notice to it on every register write: that is when the
    machine takes the port. """
    text = replace_once(text, '#include "nullmodem.h"\n', '#include "nullmodem.h"\n#include "neo_serial.inc" // Neo-DOS\n')
    text = replace_once(text, """	if(serialports[i]==0) return;
	
#if SERIAL_DEBUG
		const char* const dbgtext[]={"THR","IER","FCR",""", """	if(serialports[i]==0) return;
	DBP_NeoSerialTouched(i); // Neo-DOS
	
#if SERIAL_DEBUG
		const char* const dbgtext[]={"THR","IER","FCR",""")
    return replace_once(text, """			if (type=="dummy") {
				serialports[i] = new CSerialDummy (i, &cmd);""", """			NeoDbpState* neo = DBP_NeoState(); // Neo-DOS
			if (neo->serial_attached && neo->serial_attached(neo->serial_owner, (unsigned)i)) {
				serialports[i] = new CSerialNeo (i, &cmd);
			}
			else if (type=="dummy") {
				serialports[i] = new CSerialDummy (i, &cmd);""")


PATCHES['src/hardware/serialport/serialport.cpp'] = patch_serial


def patch_bios_names(text):
    """The identification of the system BIOS a DOS program reads
    and (MSD, a game's setup): the machine is Neo-DOS's. The
    words "IBM COMPATIBLE" stay; programs look for them."""
    text = replace_once(text, '"IBM COMPATIBLE 486 BIOS COPYRIGHT The DOSBox Team."',
                        '"IBM COMPATIBLE 486 BIOS COPYRIGHT Neo-DOS." /* Neo-DOS */')
    return replace_once(text, '"DOSBox FakeBIOS v1.0"', '"Neo-DOS BIOS v1.0" /* Neo-DOS */')


def patch_vesa_names(text):
    """The vendor, product and revision VBE function 4F00h reports. The OEM
    string stays: it names the chip the core is (S3 Trio64), and programs
    choose their driver by it."""
    text = replace_once(text, 'string_vendorname[]="DOSBox Development Team"', 'string_vendorname[]="Neo-DOS" /* Neo-DOS */')
    text = replace_once(text, 'string_productname[]="DOSBox - The DOS Emulator"',
                        'string_productname[]="Neo-DOS Display Adapter" /* Neo-DOS */')
    return replace_once(text, 'string_productrev[]="DOSBox " VERSION', 'string_productrev[]="Neo-DOS 1.0" /* Neo-DOS */')


PATCHES['src/ints/bios.cpp'] = patch_bios_names
PATCHES['src/ints/int10_vesa.cpp'] = patch_vesa_names


EXTRA['neo_resume.h'] = ROOT / 'tools/dosbox_pure_resume.h'
EXTRA['neo_resume.inc'] = ROOT / 'tools/dosbox_pure_resume.inc'
INCLUDED_BY['neo_resume.inc'] = 'src/cpu/callback.cpp'
EXTRA['neo_dynrec_unwind.h'] = ROOT / 'tools/dosbox_pure_dynrec_unwind.h'
INCLUDED_BY['neo_dynrec_unwind.h'] = 'src/cpu/core_dynrec.cpp'
EXPORTS += ['_DBP_NeoResumeSize', '_DBP_NeoResumeSave', '_DBP_NeoResumeLoad']


def patch_callback_resume(text):
    text = replace_once(text, '#include "callback.h"\n', '#include "callback.h"\n#include "neo_resume.h"\n')
    # Each native callback restores its own return address after its guest
    # routine returns. Those addresses must belong to the saved call chain.
    for function, tag in (('CALLBACK_Idle', '0x300'), ('CALLBACK_RunRealFar', '0x200'), ('CALLBACK_RunRealInt', '0x100 + intnum')):
        start = text.index('void ' + function + '(')
        end = text.index('\n}', start)
        part = text[start:end]
        anchor = 'Bit32u oldeip=reg_eip;' if function == 'CALLBACK_Idle' else 'Bit16u oldcs=SegValue(cs);'
        fields = 'auto cs = oldcs; auto ip = oldeip; '
        if function == 'CALLBACK_Idle':
            fields += 'auto flags = oldIF; ar << cs << ip << flags; if (apply && !ar.had_error) oldIF = flags; '
        else:
            fields += 'ar << cs << ip; '
        fields += 'if (apply && !ar.had_error) { oldcs = cs; oldeip = ip; }'
        part = replace_once(part, anchor, anchor + '\n\tNeoResumeFrame neo_frame(' + tag + ', [&](DBPArchive& ar, bool apply) { ' + fields + ' });')
        text = text[:start] + part + text[end:]
    text = text.replace('neo_nested_runs++;\n\tDOSBOX_RunMachine();\n\tneo_nested_runs--;',
                        'NeoNestedRun neo_run(neo_nested_runs);\n\tDOSBOX_RunMachine();')
    return text + '\n#include "neo_resume.inc"\n'


def patch_shutdown_resume(text):
    text = replace_once(text, '#include "shell.h"\n', '#include "shell.h"\n#include "neo_resume.h"\n')
    text = replace_once(text, '\tlooprecursion++;\n', '\tNeoScopeCount<Bit32u> neo_depth(looprecursion);\n')
    text = replace_once(text, '\tif (--looprecursion == 0)\n', '\tif (looprecursion == 1)\n')
    text = replace_once(text, '\t} while (!ret);\n\tPAGE_FAULT_CATCH', '''\t} while (!ret);
\t// A forced stop did not complete pending guest callbacks or faults.
\t// Unwind their native callers instead of running their remaining work.
\tif (loop == DBP_ShutdownCPU::Loop && first_shell && first_shell->exit)
\t\tthrow NeoDosShutdown();
\tPAGE_FAULT_CATCH''')
    return text + '''
void DOSBOX_NEODOS_Shutdown()
{
#ifdef C_DBP_PAGE_FAULT_QUEUE_WIPE
    DBP_FreePageFaultWipe();
    DOSBOX_IsWipingPageFaultQueue = false;
#endif
}
'''


def patch_shell_shutdown(text):
    text = replace_once(text, '#include "shell.h"\n', '#include "shell.h"\n#include "neo_resume.h"\n')
    return replace_once(text, '\tfirst_shell->Run();\n\tdelete first_shell;',
                        '\ttry { first_shell->Run(); }\n\tcatch (const NeoDosShutdown&) { PAGING_NEODOS_Shutdown(); DOSBOX_NEODOS_Shutdown(); }\n\tdelete first_shell;')


def patch_paging_shutdown(text):
    return text + '''
// The guest is stopped and all native fault callers have unwound.
void PAGING_NEODOS_Shutdown()
{
    pf_queue.used = 0;
    paging_prevent_exception_jump = false;
}
'''


def patch_dynrec_shutdown(text):
    # The FDE is valid for this reviewed emitter ABI only. A new register
    # allocation or prologue must be reviewed with its unwind description.
    architecture = PATCHES['src/cpu/core_dynrec/risc_armv8le.h'](
        (SOURCE / 'src/cpu/core_dynrec/risc_armv8le.h').read_text())
    for required in ('#define FC_ADDR HOST_r19', '#define FC_REGS_ADDR HOST_r20',
                     '#define FC_SEGS_ADDR HOST_r21', '#define readdata_addr HOST_r22',
                     'cache_addd( 0xa9bd7bfd )', 'cache_addd( 0x910003fd )',
                     'STP64_IMM(FC_ADDR, FC_REGS_ADDR, HOST_sp, 16)',
                     'STP64_IMM(FC_SEGS_ADDR, readdata_addr, HOST_sp, 32)',
                     'LDP64_IMM(FC_ADDR, FC_REGS_ADDR, HOST_sp, 16)',
                     'LDP64_IMM(FC_SEGS_ADDR, readdata_addr, HOST_sp, 32)',
                     'cache_addd( 0xa8c37bfd )'):
        assert required in architecture, 'ARM64 dynrec unwind ABI changed: ' + required
    start = architecture.index('static void gen_run_code(void)')
    end = architecture.index('#ifdef DRC_FLAGS_INVALIDATION', start)
    assert hashlib.sha256(architecture[start:end].encode()).hexdigest() == \
        '69733f87a3ec3cac32ea4ce6872cb31c78151264e3f2ee78f23ae427a4a642f0', \
        'ARM64 dynrec unwind ABI changed: complete entry/return emitters'
    text = replace_once(text, '#include "dyn_cache.h"',
                        '#include "dyn_cache.h"\n#include "neo_dynrec_unwind.h"\nstatic NeoDynrecUnwind neo_dynrec_unwind;')
    text = replace_once(text, 'else if (!enable_cache && cache_initialized) cache_close();',
                        'else if (!enable_cache && cache_initialized) { neo_dynrec_unwind.Reset(); cache_close(); }')
    return replace_once(text,
        '\n}\n\n//void CPU_Core_Dynrec_Cache_Close',
        '\n\tif (cache_initialized) neo_dynrec_unwind.Set(cache_code, CACHE_TOTAL + CACHE_MAXSIZE);\n}\n\n//void CPU_Core_Dynrec_Cache_Close')


def patch_vesa_resume(text):
    text = replace_once(text, '#include "dosbox.h"\n', '#include "dosbox.h"\n#include "neo_resume.h"\n')
    text = replace_once(text, 'Bit8u VESA_SetPalette(PhysPt data,Bitu index,Bitu count,bool wait) {', '''Bit8u VESA_SetPalette(PhysPt data,Bitu index,Bitu count,bool wait) {
    NeoResumeFrame neo_frame(0x700, [&](DBPArchive& ar, bool apply) {
        auto address = data; auto first = index; auto amount = count;
        ar << address << first << amount;
        if (first > 255 || amount > 256 - first) ar.had_error = DBPArchive::ERR_LAYOUT;
        if (apply && !ar.had_error) { data = address; index = first; count = amount; }
    });
''')
    return replace_once(text, 'Bit8u VESA_SetDisplayStart(Bit16u x,Bit16u y,bool wait) {', '''Bit8u VESA_SetDisplayStart(Bit16u x,Bit16u y,bool wait) {
    // The only work after waiting for retrace is returning VESA_SUCCESS.
    NeoResumeFrame neo_frame(0x701, [](DBPArchive&, bool) {});
''')


def patch_bios_resume(text):
    text = replace_once(text, '#include "dosbox.h"\n', '#include "dosbox.h"\n#include "neo_resume.h"\n')
    return replace_once(text, '\t\t\tdouble timeout=PIC_FullIndex()+((double)count/1000.0)+1.0;\n', '''\t\t\tdouble timeout=PIC_FullIndex()+((double)count/1000.0)+1.0;
            NeoResumeFrame neo_frame(0x800, [&](DBPArchive& ar, bool apply) {
                auto deadline = timeout; ar << deadline;
                if (!(deadline >= 0 && deadline < 1e15)) ar.had_error = DBPArchive::ERR_LAYOUT;
                if (apply && !ar.had_error) timeout = deadline;
            });
''')


def patch_resume_busy(text):
    text = replace_once(text, '#include "neo_dbp.h" // Neo-DOS\n', '#include "neo_dbp.h" // Neo-DOS\n#include "neo_resume.h"\n')
    return replace_once(text, 'PAGING_NEODOS_InFault() ? 1 : 0;', '(PAGING_NEODOS_InFault() || !NeoResumeSafe()) ? 1 : 0;')


def patch_paste_bios(text):
    return text + """
// `frame`: asked by the host between two frames, not by the machine itself.
// That is an inspection of the memory, as the text screen's: it goes past the
// TLB and the page tables of a program with paging, whose page fault nobody
// could handle there.
static INLINE Bit8u BIOS_NeoByte(PhysPt at, bool frame) { return frame ? phys_readb(at) : mem_readb(at); }
static INLINE Bit16u BIOS_NeoWord(PhysPt at, bool frame) { return frame ? phys_readw(at) : mem_readw(at); }
unsigned BIOS_NeoPasteRoom(bool frame)
{
    // Pause (Ctrl+NumLock) drops the keys BIOS_AddKeyToBuffer gets.
    if (BIOS_NeoByte(BIOS_KEYBOARD_FLAGS2, frame) & 8) return 0;
    const unsigned start = machine == MCH_PCJR ? 0x1e : BIOS_NeoWord(BIOS_KEYBOARD_BUFFER_START, frame);
    const unsigned end = machine == MCH_PCJR ? 0x3e : BIOS_NeoWord(BIOS_KEYBOARD_BUFFER_END, frame);
    const unsigned head = BIOS_NeoWord(BIOS_KEYBOARD_BUFFER_HEAD, frame), tail = BIOS_NeoWord(BIOS_KEYBOARD_BUFFER_TAIL, frame);
    if (end <= start || head < start || head >= end || tail < start || tail >= end) return 0;
    return ((head + end - start - tail - 2) % (end - start)) / 2;
}
// A key of the text, for which BIOS_NeoPasteRoom found room.
bool BIOS_NeoAddKey(Bit16u code, bool frame)
{
    if (!frame) return BIOS_AddKeyToBuffer(code);
    const Bit16u start = machine == MCH_PCJR ? 0x1e : phys_readw(BIOS_KEYBOARD_BUFFER_START);
    const Bit16u end = machine == MCH_PCJR ? 0x3e : phys_readw(BIOS_KEYBOARD_BUFFER_END), tail = phys_readw(BIOS_KEYBOARD_BUFFER_TAIL);
    phys_writew(0x400 + tail, code);
    phys_writew(BIOS_KEYBOARD_BUFFER_TAIL, tail + 2 >= end ? start : (Bit16u)(tail + 2));
    return true;
}
"""


def patch_paste_int16(text):
    # Fast pasting fills the BIOS buffer whenever a program asks INT 16h for
    # a key, so the text comes at the pace the program reads it.
    text = patch_paste_bios(text)
    return replace_once(text, 'static Bitu INT16_Handler(void) {\n\tBit16u temp=0;\n',
                        'void DBP_NeoPasteAsked();\nstatic Bitu INT16_Handler(void) {\n\tBit16u temp=0;\n'
                        '\tif (reg_ah == 0x00 || reg_ah == 0x01 || reg_ah == 0x10 || reg_ah == 0x11) DBP_NeoPasteAsked();\n')


PATCHES['src/ints/bios_keyboard.cpp'] = patch_paste_int16
PATCHES['src/cpu/callback.cpp'] = chain(PATCHES['src/cpu/callback.cpp'], patch_callback_resume)
PATCHES['src/dbp_serialize.cpp'] = chain(PATCHES['src/dbp_serialize.cpp'], patch_resume_busy)
PATCHES['src/ints/int10_vesa.cpp'] = chain(PATCHES['src/ints/int10_vesa.cpp'], patch_vesa_resume)
PATCHES['src/ints/bios.cpp'] = chain(PATCHES['src/ints/bios.cpp'], patch_bios_resume)
PATCHES['src/dosbox.cpp'] = chain(PATCHES['src/dosbox.cpp'], patch_shutdown_resume)
PATCHES['src/shell/shell.cpp'] = chain(PATCHES['src/shell/shell.cpp'], patch_shell_shutdown)
PATCHES['src/cpu/paging.cpp'] = chain(PATCHES['src/cpu/paging.cpp'], patch_paging_shutdown)
PATCHES['src/cpu/core_dynrec.cpp'] = patch_dynrec_shutdown

def patch_adc(text):
    text = replace_once(text, 'struct SB_INFO {', 'struct SB_INFO {\n    struct { bool active, paused, autoinit; Bitu left, block, batch; } adc;')
    text = replace_once(text, 'static SB_INFO sb;', 'static SB_INFO sb;\nstatic void DSP_ADC_Stop();')
    text = replace_once(text, 'static void DSP_Reset(void) {', 'static void DSP_Reset(void) {\n\tDSP_ADC_Stop();')
    start=text.index('static void DSP_ADC_CallBack(')
    end=text.index('static void DSP_ChangeRate(',start)
    text=text[:start]+'#include "neo_adc.inc"\n\n'+text[end:]
    start=text.index('\tcase 0x24:\t/* Singe Cycle 8-Bit DMA ADC */')
    end=text.index('\tcase 0x14:',start)
    text=text[:start]+'\tcase 0x24: /* Single-cycle ADC, count is length minus one. */\n        DSP_ADC_Start(1+sb.dsp.in.data[0]+(sb.dsp.in.data[1]<<8),false);\n        break;\n    case 0x2c: /* Auto-init ADC uses the block size set by 48h. */\n        DSP_SB2_ABOVE;\n        DSP_ADC_Start(sb.dma.autosize ? sb.dma.autosize : 65536,true);\n        break;\n'+text[end:]
    text=replace_once(text, 'DSP_AddData(0x7f);   // fake silent input for Creative parrot','DSP_AddData(DSP_ADC_Direct());')
    text=replace_once(text, '\tcase 0x2c:\n\tcase 0x98:', '\tcase 0x98:')
    text=replace_once(text, '\tcase 0xd0:\t/* Halt 8-bit DMA */', '\tcase 0xd0:\t/* Halt 8-bit DMA */\n        if(sb.adc.active){sb.adc.paused=true;PIC_RemoveEvents(DSP_ADC_Event);break;}')
    text=replace_once(text, '\tcase 0xd4:\t/* Continue DMA 8-bit*/', '\tcase 0xd4:\t/* Continue DMA 8-bit*/\n        if(sb.adc.active){sb.adc.paused=false;DSP_ADC_Schedule();break;}')
    text=replace_once(text, '\t\tsb.dma.autoinit=false;\t\t//Should stop itself', '\t\tsb.dma.autoinit=false;\t\t//Should stop itself\n        sb.adc.autoinit=false;')
    text=replace_once(text, 'DSP_FinishReset, DSP_RaiseIRQEvent);', 'DSP_FinishReset, DSP_RaiseIRQEvent, DSP_ADC_Event);')
    # A DAC command cancels an ADC transfer, as a DSP reset does.
    for name in ('DSP_PrepareDMA_Old', 'DSP_PrepareDMA_New'):
        begin=text.index('static void '+name+'(');brace=text.index('{',begin)
        text=text[:brace+1]+'\n    DSP_ADC_Stop();'+text[brace+1:]
    return text

PATCHES['src/hardware/sblaster.cpp'] = patch_adc




def patch_boot_drive(text):
    """DL names the drive a boot sector was loaded from, 80h for the first
    hard disk, as every BIOS does. The boot record GDISK writes reads the rest
    of the disk by it; upstream gives zero, the floppy, for any drive."""
    return replace_once(text, 'reg_edx = 0; //Head 0 drive 0',
                        "reg_edx = (drive >= 'C' ? 0x80 + (drive - 'C') : drive - 'A'); // Neo-DOS: the drive, head 0")


PATCHES['src/dos/dos_programs.cpp'] = patch_boot_drive


def patch_network_card(text):
    """The NE2000 of a machine started from a disk (tools/dosbox_pure_boot.inc)
    is wired to the host (NeoDbpState::packet_send and packet_receive), not
    to the network play of a libretro frontend, and the host's router answers
    DHCP. Frames wait at the host until the card has room for them."""
    text = replace_once(text, '#include <stdarg.h> /* va_list */\n', '#include <stdarg.h> /* va_list */\n#include "dbp_serialize.h" // Neo-DOS\n')
    text = replace_once(text, 'struct EthernetHeader { Bit8u dest_mac[6]', '''#include "neo_dbp.h" // Neo-DOS
static bool DBP_NeoCard() { const NeoDbpState* n = DBP_NeoState(); return n->active && n->network_card && n->packet_send && n->packet_receive; }

struct EthernetHeader { Bit8u dest_mac[6]''')
    text = replace_once(text, '		memcpy(s.physaddr, dbp_net_addr.mac, 6);\n',
                        '		memcpy(s.physaddr, (DBP_NeoCard() ? DBP_NeoState()->packet_mac : dbp_net_addr.mac), 6); // Neo-DOS\n')
    text = replace_once(text, '''			// Send the packet to the system driver
			if (dbp_net_connected) {''', '''			// Send the packet to the system driver
			if (DBP_NeoCard()) // Neo-DOS
			{
				// The program names page and length: only what lies in the memory of the card.
				const Bit32u from = s.tx_page_start * 256u;
				if (from >= BX_NE2K_MEMSTART && from + s.tx_bytes <= BX_NE2K_MEMEND)
					DBP_NeoState()->packet_send(DBP_NeoState()->packet_owner, &s.mem[from - BX_NE2K_MEMSTART], s.tx_bytes);
			}
			else if (dbp_net_connected) {''')
    text = replace_once(text, '			if (s.tx_bytes >= sizeof(DHCPPacket)\n', '			if (!DBP_NeoCard() && s.tx_bytes >= sizeof(DHCPPacket) // Neo-DOS\n')
    text = replace_once(text, '''	static void dosbox_tick_handler(void)
	{
''', '''	// Neo-DOS: whether the ring has room for a frame of the full length.
	bool neo_room() const
	{
		if (s.CR.stop || !s.CR.start || s.page_stop <= s.page_start || !s.DCR.loop || s.TCR.loop_cntl) return false;
		return (s.curr_page < s.bound_ptr ? s.bound_ptr - s.curr_page : (s.page_stop - s.page_start) - (s.curr_page - s.bound_ptr)) > 7;
	}
	static void neo_tick()
	{
		Bit8u frame[1600];
		NeoDbpState* n = DBP_NeoState();
		for (int i = 0; i != 8 && self->neo_room(); i++)
		{
			const unsigned length = n->packet_receive(n->packet_owner, frame, sizeof(frame));
			if (!length) return;
			self->rx_frame(frame, length);
		}
	}
	// The card in a saved state. The end of a sending frame is an event of
	// the machine, which upstream leaves out of its states.
	void neo_serialize(DBPArchive& ar)
	{
		ar.SerializeBytes(&s, sizeof(s));
		if (ar.mode != DBPArchive::MODE_LOAD) return;
		PIC_RemoveEvents(dosbox_tx_event);
		if (s.tx_timer_active) PIC_AddEvent(dosbox_tx_event, 0.1f, 0);
	}

	static void dosbox_tick_handler(void)
	{
		if (DBP_NeoCard()) { neo_tick(); return; } // Neo-DOS
''')
    return replace_once(text, 'NE2K* NE2K::self;\n', '''NE2K* NE2K::self;
void DBP_NeoCardSerialize(DBPArchive& ar) // Neo-DOS
{
	const Bit8u here = (NE2K::self ? 1 : 0);
	Bit8u there = here;
	ar << there;
	if (there != here) { ar.had_error = DBPArchive::ERR_LAYOUT; return; }
	if (there) NE2K::self->neo_serialize(ar);
}
''')


PATCHES['src/dbp_network.cpp'] = patch_network_card

def patched_sources():
    return {name: function((SOURCE / name).read_text()) for name, function in PATCHES.items()}


def sources():
    """The translation units of the upstream Makefile: *.cpp, src/*.cpp,
    src/*/*.cpp and src/*/*/*.cpp, relative to the tree."""
    names = []
    for pattern in ('*.cpp', 'src/*.cpp', 'src/*/*.cpp', 'src/*/*/*.cpp'):
        names += [str(p.relative_to(SOURCE)) for p in SOURCE.glob(pattern)]
    return sorted(names)


def identity(patched):
    digest = hashlib.sha256()
    for name in sorted(patched):
        digest.update(name.encode())
        digest.update(hashlib.sha256(patched[name].encode()).digest())
    digest.update(INTERFACE.read_bytes())
    for name in sorted(EXTRA):
        digest.update(EXTRA[name].read_bytes())
    digest.update(json.dumps(FLAGS).encode())
    digest.update(json.dumps(sources()).encode())
    try:
        digest.update(subprocess.check_output([CXX, '--version'], text=True, stderr=subprocess.DEVNULL).encode())
    except Exception:
        digest.update(b'unknown clang++')
    digest.update((SOURCE / 'neo-dos-import.json').read_bytes())
    return digest.hexdigest()


def state_identity():
    """What a saved state of the machine depends on: the patched sources, the
    interface and the files built into it, the flags and the import, not the
    compiler's version. Twelve hex digits; the host is compiled with them
    (tools/native_app.py) and writes them into every state. A change of any of
    them makes older states unloadable."""
    patched = patched_sources()
    digest = hashlib.sha256()
    for name in sorted(patched):
        digest.update(name.encode())
        digest.update(hashlib.sha256(patched[name].encode()).digest())
    digest.update(INTERFACE.read_bytes())
    for name in sorted(EXTRA):
        digest.update(EXTRA[name].read_bytes())
    digest.update(json.dumps(FLAGS).encode())
    digest.update(json.dumps(sources()).encode())
    digest.update((SOURCE / 'neo-dos-import.json').read_bytes())
    return digest.hexdigest()[:12]


def clone_tree(target):
    shutil.rmtree(target, ignore_errors=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    # The resolved path: where third_party/dosbox-pure is a link (a worktree
    # that shares main's imports), cp -R would copy the link, and the patches
    # would then be written into the pinned source itself.
    origin = SOURCE.resolve()
    if subprocess.run(['cp', '-Rc', str(origin), str(target)], capture_output=True).returncode:
        subprocess.run(['cp', '-R', str(origin), str(target)], check=True, capture_output=True)
    if target.is_symlink() or target.resolve() == origin:
        raise SystemExit(f'{target} is not a copy of {origin}; refusing to patch the pinned source')


def compile_one(source, objects, environment):
    """One translation unit. The object is named after the text it was
    compiled from, so a change to one patched file recompiles that file alone
    and the rest is reused from the previous build."""
    relative = source
    digest = hashlib.sha256()
    digest.update(json.dumps(FLAGS).encode())
    digest.update((OUT / 'source' / relative).read_bytes())
    for name in PATCHES:
        if name.endswith('.h') or name == 'dosbox_pure_libretro.cpp':
            digest.update((OUT / 'source' / name).read_bytes())
    digest.update((OUT / 'source/neo_dbp.h').read_bytes())
    for name in sorted(EXTRA):
        # The code of the Voodoo is included by one file alone.
        if name in INCLUDED_BY and relative != INCLUDED_BY[name]:
            continue
        digest.update((OUT / 'source' / name).read_bytes())
    target = objects / (relative.replace('/', '~') + '.' + digest.hexdigest()[:16] + '.o')
    if target.exists():
        return relative, 0, '', target
    command = [CXX, *FLAGS, '-I' + str(OUT / 'source/include'), '-I' + str(OUT / 'source'),
               '-c', str(OUT / 'source' / relative), '-o', str(target)]
    result = subprocess.run(command, capture_output=True, text=True, env=environment, cwd=OUT / 'source')
    return relative, result.returncode, result.stderr, target


def library(force=False, jobs=None):
    """The built archive, rebuilt when the stamp no longer matches."""
    from dependencies import ensure
    ensure('dosbox-pure')
    patched = patched_sources()
    stamp_path, result = OUT / 'stamp.json', OUT / 'lib' / LIBRARY_NAME
    want = identity(patched)
    if not force and result.exists() and (OUT / 'lib' / PRODUCT_NAME).exists():
        try:
            if json.loads(stamp_path.read_text())['identity'] == want:
                return result
        except (OSError, ValueError, KeyError):
            pass
    source, objects = OUT / 'source', OUT / 'objects'
    clone_tree(source)
    for name, text in patched.items():
        (source / name).write_text(text)
    shutil.copy2(INTERFACE, source / 'neo_dbp.h')
    for name, origin in EXTRA.items():
        shutil.copy2(origin, source / name)
    objects.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    # Indirect host builds need the same control as the --jobs entry point.
    workers = max(1, jobs or int(os.environ.get('NEODOS_DOSBOX_JOBS', min(4, os.cpu_count() or 1))))
    failed = []
    built = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        for relative, code, stderr, target in pool.map(lambda s: compile_one(s, objects, environment), sources()):
            if code:
                failed.append((relative, stderr))
            else:
                built.append(target)
    if failed:
        for relative, stderr in failed:
            print(f'--- {relative}\n{stderr}', file=sys.stderr)
        raise SystemExit(f'{len(failed)} translation units of DOSBox Pure failed')
    result.parent.mkdir(parents=True, exist_ok=True)
    if result.exists():
        result.unlink()
    archiver = 'llvm-ar' if sys.platform.startswith('linux') else 'ar'
    subprocess.run([archiver, 'rcs', str(result), *map(str, built)], check=True,
                   env=build_env.tool_environment() if sys.platform.startswith('linux') else environment)
    product = OUT / 'lib' / PRODUCT_NAME
    temporary = product.with_suffix(f'.{os.getpid()}{product.suffix}')
    if sys.platform.startswith('linux'):
        # Not `clang++ -r -flto`: that keeps every function visible, and the
        # interpreter ran 5 percent slower. llvm-lto belongs to the compiler
        # that wrote the bitcode.
        optimizer = Path(CXX).resolve().parent / 'llvm-lto'
        if not optimizer.is_file():
            raise RuntimeError(f'Missing {optimizer}. On Ubuntu it is in the package llvm of the version of clang.')
        subprocess.run([str(optimizer), '-O2', '--relocation-model=pic', '--function-sections', '--data-sections',
                        *(f'--exported-symbol={name[1:]}' for name in EXPORTS), '-o', str(temporary), *map(str, built)], check=True)
    else:
        exports = OUT / 'lib' / 'exports.txt'
        exports.write_text('\n'.join(EXPORTS) + '\n')
        subprocess.run([CXX, '-dynamiclib', '-Wl,-exported_symbols_list,' + str(exports), '-install_name', '@rpath/' + PRODUCT_NAME,
                        '-pthread', '-flto', '-O2', *map(str, built), '-o', str(temporary)], check=True, env=environment)
    os.replace(temporary, product)
    stamp_path.write_text(json.dumps({'identity': want,
                                      'version': json.loads((SOURCE / 'neo-dos-import.json').read_text())['version'],
                                      'patched': sorted(patched), 'objects': len(built)}, indent=1) + '\n')
    return result


def core_dylib(force=False, jobs=None):
    """macOS: the dynamic library of the core, built with the archive."""
    library(force=force, jobs=jobs)
    return OUT / 'lib' / PRODUCT_NAME


def core_object(force=False, jobs=None):
    """Linux: the core as one object to link, built with the archive."""
    library(force=force, jobs=jobs)
    return OUT / 'lib' / PRODUCT_NAME


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--force', action='store_true', help='rebuild even when the stamp matches')
    parser.add_argument('--jobs', type=int, default=None,
                        help='parallel compilers, NEODOS_DOSBOX_JOBS or at most four by default')
    arguments = parser.parse_args()
    print(library(force=arguments.force, jobs=arguments.jobs))
