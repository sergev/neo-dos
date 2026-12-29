// SPDX-License-Identifier: GPL-2.0-or-later
// NEO98: an operating system of its own on the machine, MS-DOS 7.1 from a
// disk image, instead of a program on the DOS of the core. Included by the
// patched dosbox_pure_libretro.cpp (tools/build_dosbox_pure.py). The core's
// DOS starts as always and runs one line, BOOT, which loads the boot sector
// and is never seen again: after a restart of the guest the machine is built
// anew and boots again, after a power off it has finished.
void updateDPT(void);
static bool DBP_Neo98Boots() { return DBP_Neo98.active && DBP_Neo98.boot_drive; }

// The host's file as a disk of the machine. The stream has no buffer: a
// sector the guest has written is the host system's from then on, so nothing
// is lost when this process ends in any way. The core itself keeps what is
// written to a read-only image in memory and drops it at the end.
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
	DOS_File* stream = new rawFile(file, !d.read_only);
	stream->AddRef();
	imageDisk* disk = new imageDisk(stream, d.path, floppy ? kilobytes : 0, !floppy);
	if (floppy ? !disk->active : disk->Set_GeometryForHardDisk() != 0)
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
	for (const Neo98DbpDisk& d : DBP_Neo98.disks)
	{
		if (!d.letter || !d.path[0]) continue;
		if (d.cdrom) DBP_Neo98InsertCdrom(d);
		else if (d.letter >= 'A' && d.letter < 'A' + MAX_DISK_IMAGES) imageDiskList[d.letter - 'A'] = DBP_Neo98OpenDisk(d);
	}
	// The core changes to its drive C: before it runs the line.
	if (!Drives['C'-'A']) Drives['C'-'A'] = new memoryDrive();
	IDE_SetupControllers(true);
	updateDPT();
}

static void DBP_Neo98BootLine(std::string& data)
{
	if (!imageDiskList[DBP_Neo98.boot_drive - 'A'])
	{
		// BOOT would only print its usage. The machine ends at once, and the
		// host tells the person why.
		DBP_Neo98.crashed = true;
		safe_strncpy(DBP_Neo98.crash_message, "The disk to start from cannot be used.", sizeof(DBP_Neo98.crash_message));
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
