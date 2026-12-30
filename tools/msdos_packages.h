// SPDX-License-Identifier: GPL-2.0-or-later
// The archives of the installation CD and disks: files of an ISO 9660 image
// and of a ZIP archive, also with the old encryption of PKZIP.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <zlib.h>

namespace MsdosPackages
{
using Files = std::map<std::string, std::string>; // {"DOSGUI/EDIT.COM": contents}
constexpr size_t Largest = 64 << 20;              // no file of an archive is larger

inline std::string Upper(std::string text)
{
    for (char &c : text)
        if (c >= 'a' && c <= 'z') c = char(c - 32);
    return text;
}
inline uint32_t Number(const std::string &data, size_t at, unsigned bytes)
{
    if (at > data.size() || data.size() - at < bytes) throw std::runtime_error("the archive is cut off");
    uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= uint32_t((unsigned char)data[at + i]) << (8 * i);
    return value;
}

inline bool IsCd(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    char mark[6] = {};
    return file.seekg(32768) && file.read(mark, sizeof mark) && !memcmp(mark, "\1CD001", sizeof mark);
}

// A file of a CD image, by its name in capitals. False when it is not there.
inline bool ReadCd(const std::string &path, const std::string &name, std::string &data)
{
    constexpr size_t block = 2048;
    std::ifstream file(path, std::ios::binary);
    const auto read = [&](uint64_t at, size_t size) {
        if (size > Largest) throw std::runtime_error("the image is damaged");
        std::string part(size, '\0');
        if (!file.seekg((std::streamoff)at) || (size && !file.read(&part[0], (std::streamsize)size)))
            throw std::runtime_error("the image is cut off");
        return part;
    };
    const auto content = [&](const std::string &record) { return read(uint64_t(Number(record, 2, 4)) * block, Number(record, 10, 4)); };
    std::string record = read(16 * block + 156, 34);
    for (size_t start = 0; start <= name.size();)
    {
        const size_t slash = std::min(name.find('/', start), name.size());
        const std::string part = name.substr(start, slash - start), folder = content(record);
        start = slash + 1;
        bool found = false;
        for (size_t at = 0; at < folder.size() && !found;)
        {
            const size_t length = (unsigned char)folder[at];
            if (!length) // no record crosses the end of a block
            {
                at = (at / block + 1) * block;
                continue;
            }
            const std::string item = folder.substr(at, length);
            const std::string label = item.size() > 33 ? item.substr(33, (unsigned char)item[32]) : "";
            if ((found = Upper(label.substr(0, label.find(';'))) == part)) record = item;
            at += length;
        }
        if (!found) return false;
    }
    data = content(record);
    return true;
}

// The keys of PKZIP's first encryption.
class ZipKeys
{
  public:
    explicit ZipKeys(const std::string &password)
    {
        for (const char c : password) Update((unsigned char)c);
    }
    unsigned char Decrypt(unsigned char c)
    {
        const unsigned mask = (key[2] & 0xffff) | 2;
        c = (unsigned char)(c ^ (mask * (mask ^ 1) >> 8));
        Update(c);
        return c;
    }

  private:
    static uint32_t Crc(uint32_t value, unsigned char c) { return (uint32_t)get_crc_table()[(value ^ c) & 0xff] ^ value >> 8; }
    void Update(unsigned char c)
    {
        key[0] = Crc(key[0], c);
        key[1] = (key[1] + (key[0] & 0xff)) * 134775813u + 1;
        key[2] = Crc(key[2], (unsigned char)(key[1] >> 24));
    }
    uint32_t key[3] = {0x12345678, 0x23456789, 0x34567890};
};

inline std::string Inflate(const std::string &packed, size_t size)
{
    std::string data(size + 1, '\0'); // one more, to see a file that is too long
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) throw std::runtime_error("zlib does not start");
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(packed.data()));
    stream.avail_in = (uInt)packed.size();
    stream.next_out = reinterpret_cast<Bytef *>(&data[0]);
    stream.avail_out = (uInt)data.size();
    const int result = inflate(&stream, Z_FINISH);
    const size_t made = stream.total_out;
    inflateEnd(&stream);
    if (result != Z_STREAM_END || made != size) throw std::runtime_error("a packed file is damaged");
    data.resize(size);
    return data;
}

// Every file of a ZIP archive, its name in capitals.
inline Files Unzip(const std::string &archive, const std::string &password = "")
{
    const size_t end = archive.rfind("PK\5\6");
    if (end == std::string::npos) throw std::runtime_error("it is no ZIP archive");
    const unsigned count = Number(archive, end + 10, 2);
    size_t at = Number(archive, end + 16, 4);
    Files files;
    for (unsigned i = 0; i < count; ++i)
    {
        if (Number(archive, at, 4) != 0x02014b50) throw std::runtime_error("the ZIP archive is damaged");
        const unsigned flags = Number(archive, at + 8, 2), method = Number(archive, at + 10, 2);
        const uint32_t crc = Number(archive, at + 16, 4), packed_size = Number(archive, at + 20, 4), size = Number(archive, at + 24, 4);
        const unsigned name_size = Number(archive, at + 28, 2);
        const size_t local = Number(archive, at + 42, 4);
        const std::string name = Upper(archive.substr(at + 46, name_size));
        at += 46 + size_t(name_size) + Number(archive, at + 30, 2) + Number(archive, at + 32, 2);
        if (name.empty() || name.back() == '/') continue;
        if (Number(archive, local, 4) != 0x04034b50) throw std::runtime_error("the ZIP archive is damaged");
        const size_t start = local + 30 + Number(archive, local + 26, 2) + Number(archive, local + 28, 2);
        if (start > archive.size() || archive.size() - start < packed_size || size > Largest)
            throw std::runtime_error("the ZIP archive is damaged");
        std::string data = archive.substr(start, packed_size);
        if (flags & 1)
        {
            ZipKeys keys(password);
            for (char &c : data) c = char(keys.Decrypt((unsigned char)c));
            if (data.size() < 12) throw std::runtime_error("the ZIP archive is damaged");
            data.erase(0, 12);
        }
        if (method == 8) data = Inflate(data, size);
        else if (method) throw std::runtime_error(name + " is packed in an unknown way");
        if (data.size() != size || crc32(0, reinterpret_cast<const Bytef *>(data.data()), (uInt)data.size()) != crc)
            throw std::runtime_error(name + " is damaged");
        files[name] = std::move(data);
    }
    return files;
}
} // namespace MsdosPackages
