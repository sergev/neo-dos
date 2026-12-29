// SPDX-License-Identifier: GPL-2.0-or-later
// Text between the host, UTF-8, and the screen and keyboard of MS-DOS, code
// page 437.
#pragma once
#include <string>

namespace MsdosText
{
// The characters 80h to FFh.
inline const char16_t High[129] = 
    u"\u00c7\u00fc\u00e9\u00e2\u00e4\u00e0\u00e5\u00e7\u00ea\u00eb\u00e8\u00ef\u00ee\u00ec\u00c4\u00c5"
    u"\u00c9\u00e6\u00c6\u00f4\u00f6\u00f2\u00fb\u00f9\u00ff\u00d6\u00dc\u00a2\u00a3\u00a5\u20a7\u0192"
    u"\u00e1\u00ed\u00f3\u00fa\u00f1\u00d1\u00aa\u00ba\u00bf\u2310\u00ac\u00bd\u00bc\u00a1\u00ab\u00bb"
    u"\u2591\u2592\u2593\u2502\u2524\u2561\u2562\u2556\u2555\u2563\u2551\u2557\u255d\u255c\u255b\u2510"
    u"\u2514\u2534\u252c\u251c\u2500\u253c\u255e\u255f\u255a\u2554\u2569\u2566\u2560\u2550\u256c\u2567"
    u"\u2568\u2564\u2565\u2559\u2558\u2552\u2553\u256b\u256a\u2518\u250c\u2588\u2584\u258c\u2590\u2580"
    u"\u03b1\u00df\u0393\u03c0\u03a3\u03c3\u00b5\u03c4\u03a6\u0398\u03a9\u03b4\u221e\u03c6\u03b5\u2229"
    u"\u2261\u00b1\u2265\u2264\u2320\u2321\u00f7\u2248\u00b0\u2219\u00b7\u221a\u207f\u00b2\u25a0\u00a0";

inline void Append(std::string &out, unsigned c)
{
    if (c < 0x80) out += char(c);
    else if (c < 0x800) (out += char(0xc0 | c >> 6)) += char(0x80 | (c & 63));
    else ((out += char(0xe0 | c >> 12)) += char(0x80 | (c >> 6 & 63))) += char(0x80 | (c & 63));
}
// What the clipboard gives for the screen: lines without blanks at their end,
// and none after the last with text.
inline std::string FromScreen(const unsigned short *cells, unsigned columns, unsigned rows)
{
    std::string text;
    size_t end = 0;
    for (unsigned row = 0; row < rows; ++row)
    {
        size_t line = text.size();
        for (unsigned column = 0; column < columns; ++column)
        {
            const unsigned c = cells[row * columns + column] & 0xff;
            Append(text, c >= 0x80 ? High[c - 0x80] : c >= 0x20 ? c : ' ');
            if (c != ' ' && c && c != 0xff) line = text.size();
        }
        text.resize(line);
        text += '\n';
        if (line && text.size() >= 2 && text[text.size() - 2] != '\n') end = text.size();
    }
    text.resize(end);
    return text;
}
// A character without a place in the code page becomes a question mark.
inline std::string ToKeyboard(const char *utf8)
{
    std::string out;
    for (const unsigned char *p = (const unsigned char *)utf8; *p;)
    {
        unsigned c = *p++;
        unsigned more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (more) c &= 0x3f >> more;
        for (; more && (*p & 0xc0) == 0x80; --more) c = c << 6 | (*p++ & 63);
        if (c < 0x80)
        {
            out += char(c);
            continue;
        }
        if (c == 0x2018 || c == 0x2019) c = '\'';
        else if (c == 0x201c || c == 0x201d) c = '"';
        else if (c == 0x2013 || c == 0x2014) c = '-';
        unsigned found = c < 0x80 ? c : '?';
        for (unsigned i = 0; i < 128; ++i)
            if (High[i] == c) found = 0x80 + i;
        out += char(found);
    }
    return out;
}
} // namespace MsdosText
