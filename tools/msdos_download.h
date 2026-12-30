// SPDX-License-Identifier: GPL-2.0-or-later
// The installation CD of MS-DOS 7.1 from WinWorld and Volkov Commander from
// GitHub, for the setup.
//
// The page of the download names its mirrors; the first that sends the archive
// with the pinned SHA-256 is enough. The image is kept in a folder, so that the
// site is asked only once. NEODOS_URL is another page and
// NEODOS_COMMANDER_URL another address of Volkov Commander (tests).
//
// The libcurl of the system does the transfer: it knows where the system has
// its certificates. Without one there is no download, and the person gives an
// image.
#pragma once
#include "msdos_packages.h"
#include "msdos_unpack.h"
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace MsdosDownload
{
struct Pins
{
    std::string archive = "dd6f7867ce65887d244259ba45008d60858ae72883eb2ddf44162366728e1d76";
    std::string image = "522ab8d624ee31f295d51a90a721eb5817c5255abd4e0fd5f352dc5c7f80adaa";
    // This one 7z archive is known to the byte: after a header of 32 bytes
    // comes one LZMA stream with the image of the CD and two notes.
    size_t header = 32, size = 9455616;
    // Every file of the archive. VC.COM and VC.OVL work only together.
    MsdosPackages::Files commander = {
        {"ARCHIVES.MNU", "e39b7d24363c22d3754131ae41fc7c7243cae8bb01e1621ed87c73f798a8f6bf"},
        {"FORMAT.MNU", "beb7f358d3689307576c9b11aa4ee5d984bdb43b456ac7d1ef14d51f45cb4a69"},
        {"LICENSE.TXT", "9e4c567baf169d442dfa9b3bdda7de9ddd4aa6c9bd4f6bc3e73e2e13e76b24a1"},
        {"VC.COM", "35017c7ad138fd4a765bcfdc1beb4ba4ddce4512b6dbef6e1da10e263f1ecdeb"},
        {"VC.EXT", "439c533e013dc4800e326f50b77c0b1e7c76dfff42014e783731288a02aa2d8d"},
        {"VC.HLP", "e31b0a0fe5d63f4734a768c64ff62a381cd9f1ea98da726c11c07b5d9375e351"},
        {"VC.INI", "d70edefb38146cdce9477ee6b9e978ce618ba454c62ccf63f7b5c4b0591cccde"},
        {"VC.MNU", "f8dff2471bb61b5415745c3f985c373beeb37686c10e9e534818f8cbd3e184cf"},
        {"VC.OVL", "de1492a4181da0457c150a1e715f77bc2db0e8d80fcd60d2e8c329028f891615"},
        {"VCEDIT.EXT", "81111bc2f170e1cc72a14e4ab1f4b3f53af3ac5ca8d4c3ef42c9430203df73e2"},
        {"VCINFO.TXT", "ab53c2031e13ecaa9d134930b262ce2a7a0729f6bdda43955be2f6a80a015a84"},
        {"VCNEWS.TXT", "912fb94fdb1212550aa6f09a0be2b2de5a95e7a4d95b1c24739920c61ebedcd8"},
        {"VCVIEW.EXT", "8dc6495834a534192e448dd416f009b1f8e76dd3fc9aca8912a2b62ab68ba713"}};
};
constexpr const char *Page = "https://winworldpc.com/download/40c2bd6b-6618-c39a-11c3-a4e284a2c3a5";
constexpr const char *Commander = "https://github.com/sergev/Volkov-Commander/releases/download/v4.99.10/vc49910.zip";
constexpr size_t Largest = 32 << 20;
constexpr long Patience = 20; // seconds without an answer
using Report = std::function<void(const std::string &)>;

// The site does not give the file.
struct Unavailable : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

inline std::string Address(const char *variable, const char *usual)
{
    const char *other = getenv(variable);
    return other && *other ? other : usual;
}
struct Url
{
    std::string scheme, authority, host;
    explicit Url(const std::string &address)
    {
        const size_t colon = address.find("://");
        if (colon == std::string::npos) return;
        scheme = address.substr(0, colon);
        authority = address.substr(colon + 3, address.find_first_of("/?#\\", colon + 3) - colon - 3);
        host = authority.substr(authority.rfind('@') + 1); // from 0 without one
        host = host.substr(0, host.find(':'));
    }
};
// `link` as it stands on the page `page`.
inline std::string Join(const std::string &page, const std::string &link)
{
    if (link.find("://") != std::string::npos) return link;
    const Url base(page);
    if (link.rfind("//", 0) == 0) return base.scheme + ":" + link;
    if (link.rfind("/", 0) == 0) return base.scheme + "://" + base.authority + link;
    return page.substr(0, page.rfind('/') + 1) + link;
}

class Curl
{
  public:
    Curl()
    {
#ifdef __APPLE__
        const char *const names[] = {"/usr/lib/libcurl.4.dylib"};
#else
        const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4"};
#endif
        for (const char *name : names)
            if (!library) library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        if (!library) throw std::runtime_error("this system has no libcurl");
        Bind(init, "curl_easy_init");
        Bind(set, "curl_easy_setopt");
        Bind(perform, "curl_easy_perform");
        Bind(info, "curl_easy_getinfo");
        Bind(text, "curl_easy_strerror");
        Bind(cleanup, "curl_easy_cleanup");
    }
    // The file at `address`, over HTTPS or from a server on this machine (the
    // tests). Every address a server sends it on to is checked too.
    std::string Get(std::string address) const
    {
        for (int hops = 0; hops < 10; ++hops)
        {
            const Url url(address);
            if (url.scheme != "https" && !(url.scheme == "http" && url.host == "127.0.0.1"))
                throw std::runtime_error("the address is not encrypted");
            std::string data, next;
            const long status = Once(address, data, next);
            if (status >= 300 && status < 400 && !next.empty()) address = next;
            else if (status != 200) throw std::runtime_error("the server answered with error " + std::to_string(status));
            else return data;
        }
        throw std::runtime_error("the server sends from one address to the next");
    }

  private:
    // Numbers of curl/curl.h, which never change.
    enum Option { WriteData = 10001, Address = 10002, ErrorText = 10010, WriteFunction = 20011, SlowBytes = 19, SlowSeconds = 20,
                  ConnectSeconds = 78, NoSignal = 99 };
    enum Info { RedirectAddress = 0x100000 + 31, Status = 0x200000 + 2 };
    template <typename Function> void Bind(Function &function, const char *name)
    {
        function = reinterpret_cast<Function>(dlsym(library, name));
        if (!function) throw std::runtime_error("the libcurl of this system cannot be used");
    }
    static size_t Take(char *part, size_t one, size_t count, void *data)
    {
        auto &all = *static_cast<std::string *>(data);
        if (all.size() + one * count > Largest) return 0;
        all.append(part, one * count);
        return one * count;
    }
    long Once(const std::string &address, std::string &data, std::string &next) const
    {
        void *handle = init();
        if (!handle) throw std::runtime_error("libcurl does not start");
        char reason[256] = {}; // CURL_ERROR_SIZE
        set(handle, Address, address.c_str());
        set(handle, WriteFunction, &Take);
        set(handle, WriteData, &data);
        set(handle, ErrorText, reason);
        set(handle, NoSignal, 1L);
        set(handle, ConnectSeconds, Patience);
        set(handle, SlowBytes, 1L);
        set(handle, SlowSeconds, Patience);
        const int result = perform(handle);
        long status = 0;
        const char *redirect = nullptr;
        info(handle, Status, &status);
        info(handle, RedirectAddress, &redirect);
        if (redirect) next = redirect;
        cleanup(handle);
        if (result) throw std::runtime_error(*reason ? reason : text(result));
        return status;
    }
    void *library = nullptr;
    void *(*init)() = nullptr;
    int (*set)(void *, int, ...) = nullptr;
    int (*perform)(void *) = nullptr;
    int (*info)(void *, int, ...) = nullptr;
    const char *(*text)(int) = nullptr;
    void (*cleanup)(void *) = nullptr;
};

// The addresses on the page of the form .../download/.../from/...
inline std::vector<std::string> Mirrors(const std::string &page)
{
    std::vector<std::string> mirrors;
    const std::string mark = "href=\"";
    for (size_t at = 0; (at = page.find(mark, at)) != std::string::npos;)
    {
        at += mark.size();
        const std::string link = page.substr(at, page.find('"', at) - at);
        const size_t download = link.find("/download/");
        if (download != std::string::npos && link.find("/from/", download + 10) != std::string::npos) mirrors.push_back(link);
    }
    return mirrors;
}

// The contents of the image.
inline std::string Download(const Pins &pins)
{
    const std::string page = Address("NEODOS_URL", Page);
    std::string reason;
    try
    {
        const Curl curl;
        reason = "its page names no download";
        for (const auto &mirror : Mirrors(curl.Get(page)))
        {
            std::string archive;
            try
            {
                archive = curl.Get(Join(page, mirror));
            }
            catch (const std::runtime_error &error)
            {
                reason = error.what();
                continue;
            }
            if (MsdosUnpack::Sha256(archive) == pins.archive) return MsdosUnpack::Lzma::Decode(archive.substr(pins.header), pins.size);
            reason = "it sent another file than expected";
        }
    }
    catch (const std::runtime_error &error)
    {
        reason = error.what();
    }
    throw Unavailable("The installation CD of MS-DOS 7.1 cannot be downloaded from " + Url(page).host + ": " + reason);
}

inline std::string Contents(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (!file.is_open() || file.bad()) throw std::runtime_error(path + " cannot be read");
    return data;
}
inline void Store(const std::string &path, const std::string &data)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(data.data(), (std::streamsize)data.size());
    file.close();
    if (!file) throw std::runtime_error(path + " cannot be written");
}
inline void Keep(const std::string &path, const std::string &data)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    Store(path + ".new", data);
    std::filesystem::rename(path + ".new", path);
}

// The path of the image in `folder`, downloaded unless it is there.
inline std::string Fetch(const std::string &folder, const Report &report, const Pins &pins = {})
{
    const std::string path = folder + "/dos71cd.iso";
    if (!std::filesystem::is_regular_file(path) || MsdosUnpack::Sha256(Contents(path)) != pins.image)
    {
        report("Downloading the installation CD");
        Keep(path, Download(pins));
    }
    return path;
}

// The files of Volkov Commander in a ZIP archive; none when they are not the
// pinned ones.
inline MsdosPackages::Files CommanderFiles(const std::string &archive, const Pins &pins)
{
    MsdosPackages::Files files;
    try
    {
        const auto all = MsdosPackages::Unzip(archive);
        for (const auto &[name, hash] : pins.commander)
        {
            const auto file = all.find(name);
            if (file == all.end() || MsdosUnpack::Sha256(file->second) != hash) return {};
            files[name] = file->second;
        }
    }
    catch (const std::runtime_error &)
    {
        return {};
    }
    return files;
}
// Its files; the archive is kept in `folder` too.
inline MsdosPackages::Files FetchCommander(const std::string &folder, const Report &report, const Pins &pins = {})
{
    const std::string path = folder + "/vc49910.zip";
    if (std::filesystem::is_regular_file(path))
        if (auto files = CommanderFiles(Contents(path), pins); !files.empty()) return files;
    report("Downloading Volkov Commander");
    const std::string address = Address("NEODOS_COMMANDER_URL", Commander);
    std::string archive;
    try
    {
        archive = Curl().Get(address);
    }
    catch (const std::runtime_error &error)
    {
        throw Unavailable("Volkov Commander cannot be downloaded from " + Url(address).host + ": " + error.what());
    }
    auto files = CommanderFiles(archive, pins);
    if (files.empty()) throw Unavailable("Volkov Commander cannot be downloaded: its site sent another version than expected");
    Keep(path, archive);
    return files;
}
} // namespace MsdosDownload
