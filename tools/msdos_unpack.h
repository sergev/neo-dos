// SPDX-License-Identifier: GPL-2.0-or-later
// SHA-256, and a decoder for one LZMA stream: what the setup of MS-DOS needs
// to check and unpack its downloads (tools/msdos_download.h).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace MsdosUnpack
{
// The SHA-256 of `data` in hexadecimal.
inline std::string Sha256(const std::string &data)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotate = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    const auto block = [&](const unsigned char *p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ w[i - 2] >> 10);
        uint32_t s[8];
        memcpy(s, h, sizeof s);
        for (int i = 0; i < 64; ++i)
        {
            const uint32_t a = s[7] + (rotate(s[4], 6) ^ rotate(s[4], 11) ^ rotate(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
            const uint32_t b = (rotate(s[0], 2) ^ rotate(s[0], 13) ^ rotate(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 7 * sizeof *s);
            s[4] += a;
            s[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += s[i];
    };
    const auto *bytes = reinterpret_cast<const unsigned char *>(data.data());
    const size_t whole = data.size() / 64 * 64, rest = data.size() - whole;
    for (size_t at = 0; at < whole; at += 64) block(bytes + at);
    unsigned char last[128] = {};
    memcpy(last, bytes + whole, rest);
    last[rest] = 0x80;
    const size_t end = rest < 56 ? 64 : 128;
    for (int i = 0; i < 8; ++i) last[end - 1 - i] = (unsigned char)(uint64_t(data.size()) * 8 >> (8 * i));
    for (size_t at = 0; at < end; at += 64) block(last + at);
    std::string text;
    for (const uint32_t value : h)
        for (int shift = 28; shift >= 0; shift -= 4) text += "0123456789abcdef"[value >> shift & 15];
    return text;
}

// The first `size` bytes of a raw LZMA stream, as in a 7z archive, with the
// usual parameters lc=3 lp=0 pb=2. The output itself is the dictionary.
class Lzma
{
  public:
    static std::string Decode(const std::string &packed, size_t size) { return Lzma(packed).Run(size); }

  private:
    using Probability = uint16_t;
    template <size_t Count> struct Tree
    {
        Probability at[Count];
        Tree()
        {
            for (auto &item : at) item = 1024;
        }
    };
    struct Length
    {
        Tree<2> choice;
        Tree<8> low[4], middle[4];
        Tree<256> high;
    };
    explicit Lzma(const std::string &data) : in(data), literals(8)
    {
        if (Byte()) Bad();
        for (int i = 0; i < 4; ++i) code = code << 8 | Byte();
    }
    [[noreturn]] static void Bad() { throw std::runtime_error("the archive is damaged"); }
    unsigned Byte()
    {
        if (next >= in.size()) Bad();
        return (unsigned char)in[next++];
    }
    void Normalize()
    {
        if (range >> 24) return;
        range <<= 8;
        code = code << 8 | Byte();
    }
    unsigned Bit(Probability &p)
    {
        Normalize();
        const uint32_t bound = (range >> 11) * p;
        if (code < bound)
        {
            range = bound;
            p = Probability(p + ((2048 - p) >> 5));
            return 0;
        }
        range -= bound;
        code -= bound;
        p = Probability(p - (p >> 5));
        return 1;
    }
    unsigned Direct(unsigned bits)
    {
        unsigned value = 0;
        while (bits--)
        {
            Normalize();
            range >>= 1;
            const unsigned bit = code >= range;
            if (bit) code -= range;
            value = value << 1 | bit;
        }
        return value;
    }
    unsigned Forward(Probability *tree, unsigned bits)
    {
        unsigned node = 1;
        for (unsigned i = 0; i < bits; ++i) node = node << 1 | Bit(tree[node]);
        return node - (1u << bits);
    }
    unsigned Reverse(Probability *tree, unsigned bits)
    {
        unsigned node = 1, value = 0;
        for (unsigned i = 0; i < bits; ++i)
        {
            const unsigned bit = Bit(tree[node]);
            node = node << 1 | bit;
            value |= bit << i;
        }
        return value;
    }
    unsigned Size(Length &length, unsigned place)
    {
        if (!Bit(length.choice.at[0])) return 2 + Forward(length.low[place].at, 3);
        if (!Bit(length.choice.at[1])) return 10 + Forward(length.middle[place].at, 3);
        return 18 + Forward(length.high.at, 8);
    }
    unsigned Distance(unsigned length)
    {
        const unsigned slot = Forward(slots[length < 6 ? length - 2 : 3].at, 6);
        if (slot < 4) return slot;
        const unsigned bits = (slot >> 1) - 1, base = (2 | (slot & 1)) << bits;
        if (slot < 14) return base + Reverse(special[slot].at, bits);
        const unsigned high = Direct(bits - 4) << 4;
        return base + high + Reverse(align.at, 4);
    }
    std::string Run(size_t size)
    {
        std::string out;
        out.reserve(size);
        unsigned state = 0;
        uint32_t back[4] = {};
        while (out.size() < size)
        {
            const unsigned place = out.size() & 3;
            const auto before = [&](uint32_t distance) -> unsigned char {
                if (distance >= out.size()) Bad();
                return (unsigned char)out[out.size() - 1 - distance];
            };
            if (!Bit(match[state].at[place]))
            {
                auto &literal = literals[out.empty() ? 0 : before(0) >> 5].at;
                unsigned node = 1;
                if (state >= 7)
                    for (unsigned old = before(back[0]); node < 256;)
                    {
                        const unsigned expected = old >> 7 & 1;
                        old <<= 1;
                        const unsigned bit = Bit(literal[((1 + expected) << 8) + node]);
                        node = node << 1 | bit;
                        if (bit != expected) break;
                    }
                while (node < 256) node = node << 1 | Bit(literal[node]);
                out += char(node);
                state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
                continue;
            }
            unsigned length;
            if (!Bit(repeat.at[state]))
            {
                memmove(back + 1, back, 3 * sizeof *back);
                length = Size(lengths, place);
                back[0] = Distance(length);
                if (back[0] == 0xffffffff) Bad(); // the end, before `size` bytes
                state = state < 7 ? 7 : 10;
            }
            else
            {
                if (!Bit(repeat0.at[state]))
                {
                    if (!Bit(repeat0_long[state].at[place]))
                    {
                        out += char(before(back[0]));
                        state = state < 7 ? 9 : 11;
                        continue;
                    }
                }
                else
                {
                    const unsigned which = !Bit(repeat1.at[state]) ? 1 : !Bit(repeat2.at[state]) ? 2 : 3;
                    const uint32_t distance = back[which];
                    memmove(back + 1, back, which * sizeof *back);
                    back[0] = distance;
                }
                length = Size(repeat_lengths, place);
                state = state < 7 ? 8 : 11;
            }
            while (length-- && out.size() < size) out += char(before(back[0]));
        }
        return out;
    }

    const std::string &in;
    size_t next = 0;
    uint32_t range = 0xffffffff, code = 0;
    std::vector<Tree<0x300>> literals;
    Tree<4> match[12], repeat0_long[12];
    Tree<12> repeat, repeat0, repeat1, repeat2;
    Tree<64> slots[4], special[14];
    Tree<16> align;
    Length lengths, repeat_lengths;
};
} // namespace MsdosUnpack
