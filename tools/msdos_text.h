// SPDX-License-Identifier: GPL-2.0-or-later
// Text between the host, UTF-8, and the screen and keyboard of MS-DOS, code
// page 437.
#pragma once
#include <string>

namespace MsdosText
{
// The characters 80h to FFh.
inline const char16_t High[129] = u"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";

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
