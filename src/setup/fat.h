// SPDX-License-Identifier: GPL-2.0-or-later
// Files on a FAT disk image, for the setup of MS-DOS: a floppy (FAT12) or a
// hard disk partition (FAT32), with names in the 8.3 form only.
#pragma once
#include "machine/vhd.h"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <set>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace MsdosFat
{
constexpr size_t Sector = 512;
enum Attribute : unsigned { ReadOnly = 1, Hidden = 2, System = 4, Label = 8, Folder = 16, Archive = 32 };

inline uint32_t Get(const void *data, size_t at, unsigned bytes)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= uint32_t(static_cast<const unsigned char *>(data)[at + i]) << (8 * i);
    return value;
}
inline void Put(void *data, size_t at, unsigned bytes, uint32_t value)
{
    for (unsigned i = 0; i < bytes; ++i) static_cast<unsigned char *>(data)[at + i] = (unsigned char)(value >> (8 * i));
}

// The bytes of a disk, from a raw image or a VHD.
class Image
{
  public:
    Image(const std::string &path, bool write) : name(path)
    {
        const auto kind = disk.Open(path.c_str(), write);
        if (kind == MsdosVhd::Damaged) Fail("the VHD is damaged or of a kind not known here");
        vhd = kind == MsdosVhd::Dynamic;
        if (!vhd && (file = open(path.c_str(), (write ? O_RDWR : O_RDONLY) | O_CLOEXEC)) < 0) Fail(strerror(errno));
    }
    ~Image()
    {
        if (file >= 0) close(file);
    }
    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;
    [[noreturn]] void Fail(const std::string &reason) const { throw std::runtime_error(name + ": " + reason); }
    void Read(uint64_t at, void *data, size_t size) const
    {
        if (vhd)
        {
            if (!disk.Read(at, data, size)) Fail("the image cannot be read there");
            return;
        }
        for (size_t done = 0; done < size;)
        {
            const ssize_t got = pread(file, static_cast<char *>(data) + done, size - done, (off_t)(at + done));
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) Fail(got ? strerror(errno) : "the image is cut off");
            done += (size_t)got;
        }
    }
    void Write(uint64_t at, const void *data, size_t size)
    {
        if (vhd)
        {
            if (!disk.Write(at, data, size)) Fail("the image cannot be written there");
            return;
        }
        for (size_t done = 0; done < size;)
        {
            const ssize_t put = pwrite(file, static_cast<const char *>(data) + done, size - done, (off_t)(at + done));
            if (put < 0 && errno == EINTR) continue;
            if (put <= 0) Fail(strerror(errno));
            done += (size_t)put;
        }
    }

  private:
    std::string name;
    MsdosVhd::Disk disk;
    bool vhd = false;
    int file = -1;
};

struct Item
{
    std::string name; // "IO.SYS"
    unsigned attributes = 0;
    uint32_t cluster = 0, size = 0;
    uint64_t place = 0; // of its entry in the image
};

class Volume
{
  public:
    // `offset`: where the partition begins, in bytes.
    Volume(const std::string &path, uint64_t offset = 0, bool write = false) : image(path, write), start(offset)
    {
        unsigned char boot[Sector];
        image.Read(start, boot, sizeof boot);
        cluster_sectors = boot[13];
        reserved = Get(boot, 14, 2);
        fats = boot[16];
        const uint32_t root_entries = Get(boot, 17, 2);
        uint32_t sectors = Get(boot, 19, 2);
        if (!sectors) sectors = Get(boot, 32, 4);
        fat_sectors = Get(boot, 22, 2);
        fat32 = !fat_sectors;
        if (fat32) fat_sectors = Get(boot, 36, 4);
        root_sectors = (root_entries * 32 + Sector - 1) / Sector;
        const uint64_t before = reserved + uint64_t(fats) * fat_sectors + root_sectors;
        if (Get(boot, 11, 2) != Sector || !cluster_sectors || cluster_sectors & (cluster_sectors - 1) || !reserved || !fats || fats > 2 ||
            !fat_sectors || before >= sectors)
            image.Fail("there is no FAT file system");
        data = (uint32_t)before;
        clusters = (sectors - data) / cluster_sectors + 2;
        if (fat32 ? clusters < 65527 : clusters >= 4087) image.Fail("only FAT12 and FAT32 are known here");
        if (uint64_t(fat_sectors) * Sector < (fat32 ? uint64_t(clusters) * 4 : (uint64_t(clusters) * 3 + 1) / 2))
            image.Fail("there is no FAT file system");
        if (fat32) root = Get(boot, 44, 4), info = Get(boot, 48, 2);
        table.resize(size_t(fat_sectors) * Sector);
        image.Read(start + reserved * Sector, table.data(), table.size());
    }
    std::vector<Item> List(const std::string &folder = "") { return Items(Find(folder)); }
    bool Exists(const std::string &path)
    {
        Item item;
        return Look(path, item);
    }
    std::string Read(const std::string &path)
    {
        Item item;
        if (!Look(path, item) || item.attributes & Folder) image.Fail(path + " is missing");
        std::string content;
        for (const uint32_t cluster : Chain(item.cluster))
        {
            const size_t part = std::min(ClusterBytes(), item.size - content.size());
            if (!part) break;
            content.resize(content.size() + part);
            image.Read(Place(cluster), &content[content.size() - part], part);
        }
        if (content.size() != item.size) image.Fail(path + " is damaged");
        return content;
    }
    // Makes or replaces a file, and the folders on the way to it.
    void Write(const std::string &path, const std::string &content, unsigned attributes = Archive)
    {
        const size_t slash = path.rfind('/');
        const uint32_t folder = slash == std::string::npos ? 0 : MakeFolder(path.substr(0, slash));
        const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
        if (Exists(path)) Remove(path);
        std::vector<uint32_t> chain;
        for (size_t at = 0; at < content.size(); at += ClusterBytes())
        {
            chain.push_back(Allocate(chain.empty() ? 0 : chain.back()));
            std::string part = content.substr(at, ClusterBytes());
            part.resize(ClusterBytes());
            image.Write(Place(chain.back()), part.data(), part.size());
        }
        Enter(folder, name, attributes, chain.empty() ? 0 : chain.front(), (uint32_t)content.size());
        Flush();
    }
    void Remove(const std::string &path)
    {
        Item item;
        if (!Look(path, item) || item.attributes & Folder) image.Fail(path + " is missing");
        const unsigned char gone = 0xe5;
        for (const uint32_t cluster : Chain(item.cluster)) Set(cluster, 0);
        image.Write(item.place, &gone, 1);
        Flush();
    }

  private:
    size_t ClusterBytes() const { return size_t(cluster_sectors) * Sector; }
    uint64_t Place(uint32_t cluster) const { return start + (data + uint64_t(cluster - 2) * cluster_sectors) * Sector; }
    uint32_t Next(uint32_t cluster) const
    {
        if (fat32) return Get(table.data(), size_t(cluster) * 4, 4) & 0x0fffffff;
        const uint32_t pair = Get(table.data(), cluster * 3 / 2, 2);
        return cluster & 1 ? pair >> 4 : pair & 0xfff;
    }
    void Set(uint32_t cluster, uint32_t value)
    {
        const size_t at = fat32 ? size_t(cluster) * 4 : cluster * 3 / 2;
        if (fat32) Put(table.data(), at, 4, (Get(table.data(), at, 4) & 0xf0000000) | value);
        else
        {
            const uint32_t pair = Get(table.data(), at, 2);
            Put(table.data(), at, 2, cluster & 1 ? (pair & 0xf) | value << 4 : (pair & 0xf000) | value);
        }
        changed.insert(at / Sector);
        changed.insert((at + (fat32 ? 3 : 1)) / Sector);
    }
    std::vector<uint32_t> Chain(uint32_t cluster) const
    {
        std::vector<uint32_t> chain;
        const uint32_t end = fat32 ? 0x0ffffff8 : 0xff8;
        for (; cluster && cluster < end; cluster = Next(cluster))
        {
            if (cluster < 2 || cluster >= clusters || chain.size() >= clusters) image.Fail("the file system is damaged");
            chain.push_back(cluster);
        }
        return chain;
    }
    uint32_t Allocate(uint32_t previous)
    {
        for (uint32_t cluster = search; cluster < clusters; ++cluster)
        {
            if (Next(cluster)) continue;
            Set(cluster, fat32 ? 0x0fffffff : 0xfff);
            if (previous) Set(previous, cluster);
            search = cluster + 1;
            return cluster;
        }
        image.Fail("the disk is full");
    }
    // The table goes to the disk; only what changed, so the image stays sparse.
    void Flush()
    {
        for (const size_t sector : changed)
            for (uint32_t copy = 0; copy < fats; ++copy)
                image.Write(start + (reserved + uint64_t(copy) * fat_sectors + sector) * Sector, table.data() + sector * Sector, Sector);
        changed.clear();
        search = 2;
        if (!fat32 || !info || info >= reserved) return;
        unsigned char record[Sector];
        image.Read(start + info * Sector, record, sizeof record);
        if (Get(record, 0, 4) != 0x41615252 || Get(record, 484, 4) != 0x61417272) return;
        uint32_t unused = 0, last = 2;
        for (uint32_t cluster = 2; cluster < clusters; ++cluster)
            if (Next(cluster)) last = cluster;
            else ++unused;
        Put(record, 488, 4, unused);
        Put(record, 492, 4, last);
        image.Write(start + info * Sector, record, sizeof record);
    }

    // Folders: 0 is the root, any other is its first cluster.
    std::vector<uint64_t> Entries(uint32_t folder) const
    {
        std::vector<uint64_t> places;
        const auto add = [&](uint64_t at, size_t bytes) {
            for (size_t i = 0; i < bytes; i += 32) places.push_back(at + i);
        };
        if (!folder && !fat32) add(start + (reserved + uint64_t(fats) * fat_sectors) * Sector, root_sectors * Sector);
        else
            for (const uint32_t cluster : Chain(folder ? folder : root)) add(Place(cluster), ClusterBytes());
        return places;
    }
    std::vector<Item> Items(uint32_t folder) const
    {
        std::vector<Item> items;
        for (const uint64_t place : Entries(folder))
        {
            unsigned char entry[32];
            image.Read(place, entry, sizeof entry);
            if (!entry[0]) break;
            if (entry[0] == 0xe5 || entry[0] == '.' || entry[11] & Label) continue;
            Item item;
            for (int i = 0; i < 11; ++i)
            {
                if (i == 8 && entry[8] != ' ') item.name += '.';
                if (entry[i] != ' ') item.name += char(entry[i] == 5 && !i ? 0xe5 : entry[i]);
            }
            item.attributes = entry[11];
            item.cluster = Get(entry, 26, 2) | (fat32 ? Get(entry, 20, 2) << 16 : 0);
            item.size = Get(entry, 28, 4);
            item.place = place;
            items.push_back(item);
        }
        return items;
    }
    bool Look(const std::string &path, Item &found)
    {
        uint32_t folder = 0;
        for (size_t at = 0;;)
        {
            const size_t slash = std::min(path.find('/', at), path.size());
            const std::string name = path.substr(at, slash - at);
            const auto items = Items(folder);
            const auto item = std::find_if(items.begin(), items.end(), [&](const Item &one) { return one.name == name; });
            if (item == items.end()) return false;
            found = *item;
            if (slash == path.size()) return true;
            if (!(item->attributes & Folder) || !item->cluster) return false;
            folder = item->cluster;
            at = slash + 1;
        }
    }
    uint32_t Find(const std::string &folder)
    {
        Item item;
        if (folder.empty()) return 0;
        if (!Look(folder, item) || !(item.attributes & Folder) || !item.cluster) image.Fail("the folder " + folder + " is missing");
        return item.cluster;
    }
    uint32_t MakeFolder(const std::string &path)
    {
        if (Exists(path)) return Find(path);
        const size_t slash = path.rfind('/');
        const uint32_t parent = slash == std::string::npos ? 0 : MakeFolder(path.substr(0, slash));
        const uint32_t cluster = Allocate(0);
        std::string empty(ClusterBytes(), '\0');
        Fill(&empty[0], ".          ", Folder, cluster, 0);
        Fill(&empty[32], "..         ", Folder, parent, 0);
        image.Write(Place(cluster), empty.data(), empty.size());
        Enter(parent, path.substr(slash == std::string::npos ? 0 : slash + 1), Folder, cluster, 0);
        return cluster;
    }
    void Enter(uint32_t folder, const std::string &name, unsigned attributes, uint32_t cluster, uint32_t size)
    {
        const size_t dot = std::min(name.rfind('.'), name.size());
        std::string base = name.substr(0, dot), extension = dot < name.size() ? name.substr(dot + 1) : "";
        const auto bad = [](unsigned char c) { return c <= ' ' || strchr("\"*+,./:;<=>?[\\]|", c) || (c >= 'a' && c <= 'z'); };
        if (base.empty() || base.size() > 8 || extension.size() > 3 || std::any_of(base.begin(), base.end(), bad) ||
            std::any_of(extension.begin(), extension.end(), bad))
            image.Fail(name + " is no file name of MS-DOS");
        base.resize(8, ' ');
        extension.resize(3, ' ');
        auto places = Entries(folder);
        size_t at = 0;
        for (unsigned char first; at < places.size(); ++at)
            if (image.Read(places[at], &first, 1); !first || first == 0xe5) break;
        if (at == places.size())
        {
            if (!folder && !fat32) image.Fail("the root folder is full");
            const uint32_t cluster_new = Allocate(Chain(folder ? folder : root).back());
            const std::string empty(ClusterBytes(), '\0');
            image.Write(Place(cluster_new), empty.data(), empty.size());
            places.push_back(Place(cluster_new));
        }
        char entry[32] = {};
        Fill(entry, (base + extension).c_str(), attributes, cluster, size);
        image.Write(places[at], entry, sizeof entry);
    }

  public:
    static void Fill(char *entry, const char *name, unsigned attributes, uint32_t cluster, uint32_t size)
    {
        const time_t now = time(nullptr);
        struct tm local{};
        localtime_r(&now, &local);
        const uint32_t hour = uint32_t(local.tm_hour << 11 | local.tm_min << 5 | std::min(local.tm_sec, 59) / 2);
        const uint32_t day = uint32_t(std::max(local.tm_year - 80, 0) << 9 | (local.tm_mon + 1) << 5 | local.tm_mday);
        memcpy(entry, name, 11);
        entry[11] = char(attributes);
        Put(entry, 14, 2, hour); // made
        Put(entry, 16, 2, day);
        Put(entry, 18, 2, day); // read
        Put(entry, 20, 2, cluster >> 16);
        Put(entry, 22, 2, hour); // written
        Put(entry, 24, 2, day);
        Put(entry, 26, 2, cluster & 0xffff);
        Put(entry, 28, 4, size);
    }

  private:
    Image image;
    uint64_t start;
    uint32_t cluster_sectors = 0, reserved = 0, fats = 0, fat_sectors = 0, root_sectors = 0, data = 0;
    uint32_t clusters = 0; // the number after the last one
    uint32_t root = 0, info = 0, search = 2;
    bool fat32 = false;
    std::vector<unsigned char> table;
    std::set<size_t> changed;
};

// An empty FAT32 file system, in clusters of 4 KB, in the partition that
// begins at sector `first`. The place must hold zeros. No boot code.
inline void Format(const std::string &path, uint32_t first, uint32_t sectors, const char *label, uint32_t serial)
{
    constexpr uint32_t reserved = 32, cluster = 8;
    // As many sectors as the table needs for the clusters that remain beside it.
    const uint32_t fat = (sectors - reserved + 2 * cluster + cluster * 128 + 1) / (cluster * 128 + 2);
    const uint32_t data = reserved + 2 * fat, clusters = (sectors - data) / cluster;
    char name[12];
    snprintf(name, sizeof name, "%-11.11s", label);
    unsigned char boot[Sector] = {0xeb, 0x58, 0x90, 'N', 'E', 'O', '-', 'D', 'O', 'S', ' '};
    Put(boot, 11, 2, Sector);
    boot[13] = cluster;
    Put(boot, 14, 2, reserved);
    boot[16] = 2;
    boot[21] = 0xf8;
    Put(boot, 24, 2, 63);
    Put(boot, 26, 2, 128);
    Put(boot, 28, 4, first); // the boot sector finds the rest of the partition by it
    Put(boot, 32, 4, sectors);
    Put(boot, 36, 4, fat);
    Put(boot, 44, 4, 2); // the cluster of the root
    Put(boot, 48, 2, 1); // the sector with the free space
    Put(boot, 50, 2, 6); // the copy of this one
    boot[64] = 0x80;
    boot[66] = 0x29;
    Put(boot, 67, 4, serial);
    memcpy(boot + 71, name, 11);
    memcpy(boot + 82, "FAT32   ", 8);
    boot[90] = 0xcd, boot[91] = 0x18; // INT 18h: nothing to start here
    boot[510] = 0x55, boot[511] = 0xaa;
    unsigned char info[Sector] = {'R', 'R', 'a', 'A'};
    memcpy(info + 484, "rrAa", 4);
    Put(info, 488, 4, clusters - 1);
    Put(info, 492, 4, 2);
    info[510] = 0x55, info[511] = 0xaa;
    unsigned char table[Sector] = {0xf8, 0xff, 0xff, 0x0f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f};
    char entry[32] = {};
    Volume::Fill(entry, name, Label, 0, 0);
    Image image(path, true);
    const uint64_t start = uint64_t(first) * Sector;
    image.Write(start, boot, Sector);
    image.Write(start + Sector, info, Sector);
    image.Write(start + 6 * Sector, boot, Sector);
    image.Write(start + 7 * Sector, info, Sector);
    image.Write(start + reserved * Sector, table, Sector);
    image.Write(start + (reserved + fat) * Sector, table, Sector);
    image.Write(start + uint64_t(data) * Sector, entry, sizeof entry);
}
} // namespace MsdosFat
