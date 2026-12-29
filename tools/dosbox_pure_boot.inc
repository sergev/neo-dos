// SPDX-License-Identifier: GPL-2.0-or-later
// NEO98: an operating system of its own on the machine, MS-DOS 7.1 from a
// disk image, instead of a program on the DOS of the core. Included by the
// patched dosbox_pure_libretro.cpp (tools/build_dosbox_pure.py). The core's
// DOS starts as always and runs one line, BOOT, which loads the boot sector
// and is never seen again: after a restart of the guest the machine is built
// anew and boots again, after a power off it has finished.
void updateDPT(void);
static bool DBP_Neo98Boots() { return DBP_Neo98.active && DBP_Neo98.boot_drive; }
#include "neo98_share.inc"

// The host's file as a disk of the machine. The stream has no buffer: a
// sector the guest has written is the host system's from then on, so nothing
// is lost when this process ends in any way. The core itself keeps what is
// written to a read-only image in memory and drops it at the end.
struct Neo98DiskFile : rawFile
{
	Neo98DiskFile(FILE* file, bool writable) : rawFile(file, writable) {}
	virtual bool Write(Bit8u* data, Bit16u* size)
	{
		if (!DBP_Neo98.hold_disk_writes) return rawFile::Write(data, size);
		fseek_wrap(f, *size, SEEK_CUR); // the disk counts on the position behind what it wrote
		return true;
	}
};
static imageDisk* DBP_Neo98OpenDisk(const Neo98DbpDisk& d)
{
	FILE* file = fopen_wrap(d.path, d.read_only ? "rb" : "rb+");
	if (!file)
	{
		log_cb(RETRO_LOG_ERROR, "[NEO98] cannot open the disk image %s for drive %c:\n", d.path, d.letter);
		return NULL;
	}
	setvbuf(file, NULL, _IONBF, 0);
	fseek_wrap(file, 0, SEEK_END);
	const Bit32u kilobytes = (Bit32u)(ftell_wrap(file) / 1024);
	const bool floppy = d.letter < 'C';
	DOS_File* stream = new Neo98DiskFile(file, !d.read_only);
	stream->AddRef();
	imageDisk* disk = new imageDisk(stream, d.path, floppy ? kilobytes : 0, !floppy);
	// A blank hard disk has no partition to take the geometry from; it gets one
	// by its size, for FDISK to work with.
	if (!floppy) disk->Set_GeometryForHardDisk();
	if (floppy ? !disk->active : !disk->cylinders)
	{
		log_cb(RETRO_LOG_ERROR, "[NEO98] %s is no disk image for drive %c:\n", d.path, d.letter);
		delete disk;
		return NULL;
	}
	return disk;
}

static void DBP_Neo98InsertCdrom(const Neo98DbpDisk& d)
{
	const unsigned index = d.letter - 'A';
	if (Drives[index])
	{
		delete Drives[index];
		Drives[index] = NULL;
	}
	if (!d.path[0]) return;
	int error = -1;
	DBP_Neo98CdromType = 1;
	DOS_Drive* disc = new isoDrive(d.letter, d.path, 0xF8, error);
	DBP_Neo98CdromType = 0;
	if (error)
	{
		delete disc;
		if (MSCDEX_HasDrive(d.letter)) MSCDEX_RemoveDrive(d.letter);
		log_cb(RETRO_LOG_ERROR, "[NEO98] cannot open the CD image %s (%d)\n", d.path, error);
		return;
	}
	Drives[index] = disc;
}

// In the place of the drives of a DOS box: the disks, and the IDE
// controllers they and the CD-ROM drive are attached to.
static void DBP_Neo98BootMount()
{
	unsigned hard_disks = 0;
	for (const Neo98DbpDisk& d : DBP_Neo98.disks)
	{
		if (!d.letter || !d.path[0]) continue;
		if (d.cdrom) DBP_Neo98InsertCdrom(d);
		else if (d.letter >= 'A' && d.letter < 'A' + MAX_DISK_IMAGES) 
		{
			// A disk that cannot be used is no drive the guest silently lacks:
			// the machine ends, and the host tells the person why.
			if (!(imageDiskList[d.letter - 'A'] = DBP_Neo98OpenDisk(d)) && !DBP_Neo98.crashed)
			{
				DBP_Neo98.crashed = true;
				snprintf(DBP_Neo98.crash_message, sizeof(DBP_Neo98.crash_message), "The disk image of drive %c: cannot be used.", d.letter);
			}
			if (d.letter >= 'C' && imageDiskList[d.letter - 'A']) hard_disks++;
		}
	}
	mem_writeb(BIOS_HARDDISK_COUNT, (Bit8u)hard_disks);
	// The core changes to its drive C: before it runs the line.
	if (!Drives['C'-'A']) Drives['C'-'A'] = new memoryDrive();
	IDE_SetupControllers(true);
	updateDPT();
	DBP_Neo98ShareInstall();
	if (DBP_Neo98.network_card) NET_SetupEthernet();
}

static void DBP_Neo98BootLine(std::string& data)
{
	if (DBP_Neo98.crashed)
	{
		data += "exit\n";
		return;
	}
	data += "Z:BOOT -l ";
	data += DBP_Neo98.boot_drive;
	data += '\n';
}

// Another disk in a floppy or CD-ROM drive, at a frame boundary while the
// thread of the machine stands. DOS notices a floppy by its serial number.
static void DBP_Neo98ChangeDisks()
{
	if (!DBP_Neo98.disks_changed) return;
	DBP_Neo98.disks_changed = false;
	if (!DBP_Neo98Boots()) return;
	for (Neo98DbpDisk& d : DBP_Neo98.disks)
	{
		if (!d.letter || !d.changed) continue;
		d.changed = false;
		if (d.cdrom)
		{
			DBP_Neo98InsertCdrom(d);
			IDE_RefreshCDROMs();
		}
		else if (d.letter < 'C')
		{
			imageDisk* disk = d.path[0] ? DBP_Neo98OpenDisk(d) : NULL;
			delete imageDiskList[d.letter - 'A']; // takes itself off the list
			imageDiskList[d.letter - 'A'] = disk;
		}
	}
}
