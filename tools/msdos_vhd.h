// SPDX-License-Identifier: MIT
// A hard disk in a dynamic VHD file: a disk of a fixed size of which the file
// has only the blocks that were written. For the setup (tools/msdos_fat.h) and
// for the machine (tools/dosbox_pure_boot.inc), hence C++11 and no exceptions.
//
// From vhd.cpp of tiltti, https://github.com/sergev/tiltti
//
// Copyright (c) 2026 Serge Vakulenko
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// The file, all numbers big-endian:
//   0      a copy of the footer
//   512    the dynamic header
//   1536   the table: for each block its first sector in the file, or ffffffff
//   ...    the blocks, each with a bitmap of its used sectors before it
//   end    the footer
// A process may end between any two writes. A new block therefore enters the
// table last, when the file is already whole with it.
#pragma once
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#ifndef MSDOS_VHD_PWRITE // a test ends the process between two writes
#define MSDOS_VHD_PWRITE pwrite
#endif

namespace MsdosVhd
{
enum Kind
{
    Raw,     // no VHD, or one of fixed size: the disk begins at offset 0
    Dynamic, // open
    Damaged, // a VHD that cannot be used
    Missing  // see errno
};
enum : uint32_t { SectorBytes = 512, HeaderBytes = 1024, NoBlock = 0xffffffff, NewBlockBytes = 0x200000 };

inline uint32_t Get32(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint64_t Get64(const uint8_t *p) { return uint64_t(Get32(p)) << 32 | Get32(p + 4); }
inline void Put32(uint8_t *p, uint32_t value)
{
    for (int i = 0; i < 4; ++i) p[i] = uint8_t(value >> (24 - 8 * i));
}
inline void Put64(uint8_t *p, uint64_t value)
{
    Put32(p, uint32_t(value >> 32));
    Put32(p + 4, uint32_t(value));
}
// The complement of the sum of all bytes but those of the checksum itself.
inline uint32_t Checksum(const uint8_t *data, size_t size, size_t place)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < size; ++i)
        if (i < place || i >= place + 4) sum += data[i];
    return ~sum;
}
inline bool AllZero(const uint8_t *data, size_t size) { return !size || (!data[0] && !memcmp(data, data + 1, size - 1)); }

class Disk
{
  public:
    Disk() {}
    ~Disk() { Close(); }
    Disk(const Disk &) = delete;
    Disk &operator=(const Disk &) = delete;

    Kind Open(const char *path, bool write)
    {
        Close();
        file = open(path, (write ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        if (file < 0) return Missing;
        const Kind kind = Look();
        if (kind != Dynamic) Close();
        writable = write;
        return kind;
    }
    void Close()
    {
        if (file >= 0) close(file);
        file = -1;
        table.clear();
        whole.clear();
    }
    uint64_t Size() const { return size; }

    bool Read(uint64_t at, void *data, size_t count) const
    {
        if (file < 0 || at > size || count > size - at) return false;
        uint8_t *to = static_cast<uint8_t *>(data);
        while (count)
        {
            const size_t part = Part(at, count);
            const uint32_t first = table[size_t(at / block)];
            if (first == NoBlock) memset(to, 0, part);
            else if (!ReadFile(Place(first, at), to, part)) return false;
            at += part, to += part, count -= part;
        }
        return true;
    }
    bool Write(uint64_t at, const void *data, size_t count)
    {
        if (file < 0 || !writable || at > size || count > size - at) return false;
        const uint8_t *from = static_cast<const uint8_t *>(data);
        while (count)
        {
            const size_t part = Part(at, count), index = size_t(at / block);
            // Zeros need no block: what is not there reads as zeros.
            if (table[index] != NoBlock || !AllZero(from, part))
            {
                if (!(table[index] == NoBlock ? Add(index) : MarkUsed(index)) || !WriteFile(Place(table[index], at), from, part)) return false;
            }
            at += part, from += part, count -= part;
        }
        return true;
    }

    // An empty disk; replaces the file.
    static bool Create(const char *path, uint64_t bytes)
    {
        const uint64_t entries = (bytes + NewBlockBytes - 1) / NewBlockBytes;
        std::vector<uint8_t> start(SectorBytes + HeaderBytes, 0);
        uint8_t *footer = start.data(), *header = footer + SectorBytes;
        memcpy(footer, "conectix", 8);
        Put32(footer + 8, 2);
        Put32(footer + 12, 0x00010000);
        Put64(footer + 16, SectorBytes);
        Put32(footer + 24, uint32_t(time(nullptr) - 946684800)); // since the year 2000
        // QEMU takes the size of the disk from the geometry, which is rounded,
        // unless it knows that the program writes the exact one.
        memcpy(footer + 28, "win ", 4);
        Put32(footer + 32, 0x00060001);
        memcpy(footer + 36, "Wi2k", 4);
        Put64(footer + 40, bytes);
        Put64(footer + 48, bytes);
        Put32(footer + 56, Geometry(bytes / SectorBytes));
        Put32(footer + 60, 3);
        const int random = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        const bool unique = random >= 0 && read(random, footer + 68, 16) == 16;
        if (random >= 0) close(random);
        Put32(footer + 64, Checksum(footer, SectorBytes, 64));
        memcpy(header, "cxsparse", 8);
        Put64(header + 8, ~uint64_t(0));
        Put64(header + 16, SectorBytes + HeaderBytes);
        Put32(header + 24, 0x00010000);
        Put32(header + 28, uint32_t(entries));
        Put32(header + 32, NewBlockBytes);
        Put32(header + 36, Checksum(header, HeaderBytes, 36));
        const std::vector<uint8_t> end(footer, footer + SectorBytes);
        start.resize(start.size() + size_t(RoundUp(entries * 4)), 0xff);
        start.insert(start.end(), end.begin(), end.end());

        Disk disk;
        disk.file = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        return unique && disk.file >= 0 && disk.WriteFile(0, start.data(), start.size());
    }

  private:
    static uint64_t RoundUp(uint64_t bytes) { return (bytes + SectorBytes - 1) / SectorBytes * SectorBytes; }
    // Cylinders, heads and sectors as the specification computes them.
    static uint32_t Geometry(uint64_t sectors)
    {
        sectors = std::min<uint64_t>(sectors, 65535 * 16 * 255);
        uint32_t track = 17, heads, rest;
        if (sectors >= 65535 * 16 * 63) track = 255, heads = 16, rest = uint32_t(sectors / track);
        else
        {
            rest = uint32_t(sectors / track);
            heads = std::max<uint32_t>((rest + 1023) / 1024, 4);
            if (rest >= heads * 1024 || heads > 16) track = 31, heads = 16, rest = uint32_t(sectors / track);
            if (rest >= heads * 1024) track = 63, heads = 16, rest = uint32_t(sectors / track);
        }
        return rest / heads << 16 | heads << 8 | track;
    }
    static bool GoodFooter(const uint8_t *data) { return !memcmp(data, "conectix", 8) && Get32(data + 64) == Checksum(data, SectorBytes, 64); }

    Kind Look()
    {
        struct stat info;
        if (fstat(file, &info)) return Missing;
        length = uint64_t(info.st_size);
        uint8_t first[SectorBytes], last[SectorBytes], header[HeaderBytes];
        if (length < SectorBytes || !ReadFile(0, first, sizeof first) || !ReadFile(length - SectorBytes, last, sizeof last)) return Raw;
        // One of fixed size has no footer at its start.
        if (memcmp(first, "conectix", 8) && (!GoodFooter(last) || Get32(last + 60) == 2)) return Raw;
        // The one at the end counts; the copy is for a file whose end is damaged.
        if (!GoodFooter(last) && !GoodFooter(first)) return Damaged;
        memcpy(footer, GoodFooter(last) ? last : first, sizeof footer);
        const uint64_t place = Get64(footer + 16);
        size = Get64(footer + 48);
        if (Get32(footer + 12) >> 16 != 1 || Get32(footer + 60) != 3 || !size || size % SectorBytes || size > uint64_t(2040) << 30 ||
            place % SectorBytes || place > length || !ReadFile(place, header, sizeof header) || memcmp(header, "cxsparse", 8) ||
            Get32(header + 24) >> 16 != 1 || Get32(header + 36) != Checksum(header, sizeof header, 36))
            return Damaged;
        table_place = Get64(header + 16);
        block = Get32(header + 32);
        if (block < 0x10000 || block > 0x10000000 || block & (block - 1)) return Damaged;
        bitmap = uint32_t(RoundUp(block / SectorBytes / 8));
        const uint64_t entries = (size + block - 1) / block;
        if (entries > Get32(header + 28) || table_place % SectorBytes || table_place > length || entries * 4 > length - table_place) return Damaged;
        std::vector<uint8_t> bytes(size_t(entries) * 4);
        if (!ReadFile(table_place, bytes.data(), bytes.size())) return Damaged;
        next = std::max<uint64_t>(place + HeaderBytes, table_place + RoundUp(uint64_t(Get32(header + 28)) * 4));
        std::vector<uint32_t> used;
        for (size_t i = 0; i < entries; ++i)
        {
            table.push_back(Get32(&bytes[i * 4]));
            if (table[i] != NoBlock) used.push_back(table[i]);
        }
        whole.assign(table.size(), false);
        std::sort(used.begin(), used.end());
        for (const uint32_t one : used)
        {
            const uint64_t begin = uint64_t(one) * SectorBytes;
            if (begin < next) return Damaged; // in another block or in the table
            next = begin + bitmap + block;
            if (next > length) return Damaged;
        }
        return Dynamic;
    }

    size_t Part(uint64_t at, size_t count) const { return size_t(std::min<uint64_t>(count, block - at % block)); }
    uint64_t Place(uint32_t first, uint64_t at) const { return uint64_t(first) * SectorBytes + bitmap + at % block; }

    // A new block, of zeros. Its data stays a hole of the file.
    bool Add(size_t index)
    {
        if (length != next + SectorBytes)
        {
            // Behind the last block is something else than the footer alone.
            if (!WriteFile(next, footer, sizeof footer) || ftruncate(file, off_t(next + SectorBytes))) return false;
            length = next + SectorBytes;
        }
        const uint64_t end = next + bitmap + block;
        if (end / SectorBytes >= NoBlock) return false;
        const std::vector<uint8_t> ones(bitmap, 0xff);
        uint8_t entry[4];
        Put32(entry, uint32_t(next / SectorBytes));
        length = 0; // unknown, should one of these fail
        if (!WriteFile(end, footer, sizeof footer) || !WriteFile(next, ones.data(), ones.size()) ||
            !WriteFile(table_place + index * 4, entry, sizeof entry))
            return false;
        table[index] = Get32(entry);
        whole[index] = true;
        next = end;
        length = end + SectorBytes;
        return true;
    }
    // Another program may have marked only the sectors it wrote.
    bool MarkUsed(size_t index)
    {
        if (whole[index]) return true;
        const uint64_t place = uint64_t(table[index]) * SectorBytes;
        std::vector<uint8_t> bits(bitmap);
        const std::vector<uint8_t> ones(bitmap, 0xff);
        if (!ReadFile(place, bits.data(), bits.size()) || (bits != ones && !WriteFile(place, ones.data(), ones.size()))) return false;
        return whole[index] = true;
    }

    bool ReadFile(uint64_t at, uint8_t *data, size_t count) const
    {
        while (count)
        {
            const ssize_t got = pread(file, data, count, off_t(at));
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) return false;
            at += uint64_t(got), data += got, count -= size_t(got);
        }
        return true;
    }
    bool WriteFile(uint64_t at, const uint8_t *data, size_t count)
    {
        while (count)
        {
            const ssize_t put = MSDOS_VHD_PWRITE(file, data, count, off_t(at));
            if (put < 0 && errno == EINTR) continue;
            if (put <= 0) return false;
            at += uint64_t(put), data += put, count -= size_t(put);
        }
        return true;
    }

    int file = -1;
    bool writable = false;
    uint64_t size = 0, length = 0;          // of the disk, of the file
    uint64_t table_place = 0, next = 0;     // `next`: where the next block goes
    uint32_t block = 0, bitmap = 0;         // bytes
    uint8_t footer[SectorBytes] = {};
    std::vector<uint32_t> table;
    std::vector<bool> whole;                // the bitmap is known to be all ones
};
} // namespace MsdosVhd
