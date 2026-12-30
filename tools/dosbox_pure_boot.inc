// SPDX-License-Identifier: GPL-2.0-or-later
// Neo-DOS: an operating system of its own on the machine, MS-DOS 7.1 from a
// disk image, instead of a program on the DOS of the core. Included by the
// patched dosbox_pure_libretro.cpp (tools/build_dosbox_pure.py). The core's
// DOS starts as always and runs one line, BOOT, which loads the boot sector
// and is never seen again: after a restart of the guest the machine is built
// anew and boots again, after a power off it has finished.
void updateDPT(void);
static bool DBP_NeoBoots() { return DBP_Neo.active && DBP_Neo.boot_drive; }
#include "neo_share.inc"
#include "neo_vhd.h"

// The host's file as a disk of the machine. The stream has no buffer: a
// sector the guest has written is the host system's from then on, so nothing
// is lost when this process ends in any way. The core itself keeps what is
// written to a read-only image in memory and drops it at the end.
struct NeoDiskFile : rawFile
{
	NeoDiskFile(FILE* file, bool writable) : rawFile(file, writable) {}
	virtual bool Write(Bit8u* data, Bit16u* size)
	{
		if (!DBP_Neo.hold_disk_writes) return rawFile::Write(data, size);
		fseek_wrap(f, *size, SEEK_CUR); // the disk counts on the position behind what it wrote
		return true;
	}
};
// A VHD, which the core sees as the plain disk in it. The core reads VHDs too,
// but it writes a new block in an order that loses the disk when the process
// ends in between, and it would go on counting blocks while writes are held.
struct NeoVhdFile : DOS_File
{
	MsdosVhd::Disk disk;
	Bit64u at = 0;
	NeoVhdFile() { open = true; }
	virtual bool Close() { if (refCtr == 1) open = false; return true; }
	virtual Bit16u GetInformation(void) { return (OPEN_IS_WRITING(flags) ? 0x40 : 0); }
	virtual bool Read(Bit8u* data, Bit16u* size)
	{
		if (at >= disk.Size()) *size = 0;
		else if (*size > disk.Size() - at) *size = (Bit16u)(disk.Size() - at);
		if (!disk.Read(at < disk.Size() ? at : 0, data, *size)) *size = 0;
		at += *size;
		return open;
	}
	virtual bool Write(Bit8u* data, Bit16u* size)
	{
		if (!OPEN_IS_WRITING(flags)) return false;
		if (!DBP_Neo.hold_disk_writes && !disk.Write(at, data, *size)) { *size = 0; return false; }
		at += *size; // the disk counts on the position behind what it wrote
		return open;
	}
	virtual bool Seek64(Bit64u* pos, Bit32u type)
	{
		if (type == DOS_SEEK_SET) at = *pos;
		else at = (type == DOS_SEEK_END ? disk.Size() : at) + *pos;
		*pos = at;
		return open;
	}
	virtual bool Seek(Bit32u* pos, Bit32u type)
	{
		Bit64u wide = (type == DOS_SEEK_SET ? (Bit64u)*pos : (Bit64u)(Bit64s)(Bit32s)*pos);
		Seek64(&wide, type);
		*pos = (Bit32u)wide;
		return open;
	}
};
static DOS_File* DBP_NeoOpenVhd(const NeoDbpDisk& d, bool& damaged)
{
	NeoVhdFile* file = new NeoVhdFile();
	const MsdosVhd::Kind kind = file->disk.Open(d.path, !d.read_only);
	damaged = (kind == MsdosVhd::Damaged);
	if (kind != MsdosVhd::Dynamic) { delete file; return NULL; }
	if (!d.read_only) file->flags |= OPEN_READWRITE;
	return file;
}
static DOS_File* DBP_NeoOpenRaw(const NeoDbpDisk& d, Bit32u& kilobytes)
{
	FILE* file = fopen_wrap(d.path, d.read_only ? "rb" : "rb+");
	if (!file)
	{
		log_cb(RETRO_LOG_ERROR, "[Neo-DOS] cannot open the disk image %s for drive %c:\n", d.path, d.letter);
		return NULL;
	}
	setvbuf(file, NULL, _IONBF, 0);
	fseek_wrap(file, 0, SEEK_END);
	kilobytes = (Bit32u)(ftell_wrap(file) / 1024);
	return new NeoDiskFile(file, !d.read_only);
}
static imageDisk* DBP_NeoOpenDisk(const NeoDbpDisk& d)
{
	const bool floppy = d.letter < 'C';
	Bit32u kilobytes = 0;
	bool damaged = false;
	DOS_File* stream = floppy ? NULL : DBP_NeoOpenVhd(d, damaged);
	if (damaged) log_cb(RETRO_LOG_ERROR, "[Neo-DOS] the VHD %s for drive %c: is damaged or of a kind not known here\n", d.path, d.letter);
	else if (!stream) stream = DBP_NeoOpenRaw(d, kilobytes);
	if (!stream) return NULL;
	stream->AddRef();
	imageDisk* disk = new imageDisk(stream, d.path, floppy ? kilobytes : 0, !floppy);
	// A blank hard disk has no partition to take the geometry from; it gets one
	// by its size, for FDISK to work with.
	if (!floppy) disk->Set_GeometryForHardDisk();
	if (floppy ? !disk->active : !disk->cylinders)
	{
		log_cb(RETRO_LOG_ERROR, "[Neo-DOS] %s is no disk image for drive %c:\n", d.path, d.letter);
		delete disk;
		return NULL;
	}
	return disk;
}

static void DBP_NeoInsertCdrom(const NeoDbpDisk& d)
{
	const unsigned index = d.letter - 'A';
	if (Drives[index])
	{
		delete Drives[index];
		Drives[index] = NULL;
	}
	if (!d.path[0]) return;
	int error = -1;
	DBP_NeoCdromType = 1;
	DOS_Drive* disc = new isoDrive(d.letter, d.path, 0xF8, error);
	DBP_NeoCdromType = 0;
	if (error)
	{
		delete disc;
		if (MSCDEX_HasDrive(d.letter)) MSCDEX_RemoveDrive(d.letter);
		log_cb(RETRO_LOG_ERROR, "[Neo-DOS] cannot open the CD image %s (%d)\n", d.path, error);
		return;
	}
	Drives[index] = disc;
}

// The disks of the machine, and the IDE
// controllers they and the CD-ROM drive are attached to.
static void DBP_NeoBootMount()
{
	unsigned hard_disks = 0;
	for (const NeoDbpDisk& d : DBP_Neo.disks)
	{
		if (!d.letter || !d.path[0]) continue;
		if (d.cdrom) DBP_NeoInsertCdrom(d);
		else if (d.letter >= 'A' && d.letter < 'A' + MAX_DISK_IMAGES) 
		{
			// A disk that cannot be used is no drive the guest silently lacks:
			// the machine ends, and the host tells the person why.
			if (!(imageDiskList[d.letter - 'A'] = DBP_NeoOpenDisk(d)) && !DBP_Neo.crashed)
			{
				DBP_Neo.crashed = true;
				snprintf(DBP_Neo.crash_message, sizeof(DBP_Neo.crash_message), "The disk image of drive %c: cannot be used.", d.letter);
			}
			if (d.letter >= 'C' && imageDiskList[d.letter - 'A']) hard_disks++;
		}
	}
	mem_writeb(BIOS_HARDDISK_COUNT, (Bit8u)hard_disks);
	// The core changes to its drive C: before it runs the line.
	if (!Drives['C'-'A']) Drives['C'-'A'] = new memoryDrive();
	IDE_SetupControllers(true);
	updateDPT();
	DBP_NeoShareInstall();
	if (DBP_Neo.network_card) NET_SetupEthernet();
}

static void DBP_NeoBootLine(std::string& data)
{
	if (DBP_Neo.crashed)
	{
		data += "exit\n";
		return;
	}
	data += "Z:BOOT -l ";
	data += DBP_Neo.boot_drive;
	data += '\n';
}

// Another disk in a floppy or CD-ROM drive, at a frame boundary while the
// thread of the machine stands. DOS notices a floppy by its serial number.
static void DBP_NeoChangeDisks()
{
	if (!DBP_Neo.disks_changed) return;
	DBP_Neo.disks_changed = false;
	if (!DBP_NeoBoots()) return;
	for (NeoDbpDisk& d : DBP_Neo.disks)
	{
		if (!d.letter || !d.changed) continue;
		d.changed = false;
		if (d.cdrom)
		{
			DBP_NeoInsertCdrom(d);
			IDE_RefreshCDROMs();
		}
		else if (d.letter < 'C')
		{
			imageDisk* disk = d.path[0] ? DBP_NeoOpenDisk(d) : NULL;
			delete imageDiskList[d.letter - 'A']; // takes itself off the list
			imageDiskList[d.letter - 'A'] = disk;
		}
	}
}

// What a state holds beside the parts of the core (patch_serialize).
void DBP_NeoCardSerialize(DBPArchive& ar); // src/dbp_network.cpp
void DBPSerialize_Neo(DBPArchive& ar)
{
	DBP_NeoShareSerialize(ar);
	DBP_NeoCardSerialize(ar);
}
