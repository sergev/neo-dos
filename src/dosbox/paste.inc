// SPDX-License-Identifier: GPL-2.0-or-later
// Included by the patched libretro adapter: Paste of the window.
//
// The host queues OEM text in DBP_Neo.paste_text, CR LF already made one CR
// (src/machine/host_dos_vm.cpp); CR is Enter, a lone LF Ctrl+Enter. The characters go
// straight into the BIOS keyboard buffer, each with the scan code of its key,
// whenever the program asks INT 16h for a key and at every frame. There is no
// keyboard interrupt and no shift key: what the program reads does not depend on
// the keys held down, and it reads the text as fast as it asks for it.
extern unsigned BIOS_NeoPasteRoom(bool frame);
extern bool BIOS_NeoAddKey(Bit16u code, bool frame);
extern char DBP_DOS_KeyboardLayout_MapChar(char, bool &, bool &);

static bool DBP_NeoPasteNext(unsigned char &character)
{
    const unsigned head = __atomic_load_n(&DBP_Neo.paste_head, __ATOMIC_RELAXED);
    if (head == __atomic_load_n(&DBP_Neo.paste_tail, __ATOMIC_ACQUIRE)) return false;
    character = (unsigned char)DBP_Neo.paste_text[head % sizeof(DBP_Neo.paste_text)];
    return true;
}
static void DBP_NeoPasteTaken()
{
    __atomic_store_n(&DBP_Neo.paste_head, DBP_Neo.paste_head + 1, __ATOMIC_RELEASE);
}

// The scan code of a pasted character: the key that types it, the letter of a control character
// (Ctrl+U for 15h), 0 for a character without a key.
static unsigned DBP_NeoPasteScan(unsigned char character)
{
    // The keys of the first 56 scan codes, unshifted, as MapChar names them.
    static const char keys[] = " \x1B" "1234567890-=\b\tqwertyuiop[]  asdfghjkl;'` \\zxcvbnm,./";
    switch (character)
    {
    case '\r': case '\n': return 0x1c;
    case '\t': return 0x0f;
    case '\b': return 0x0e;
    case 0x1b: return 0x01;
    case ' ': return 0x39;
    }
    if (character >= 1 && character <= 26) return DBP_NeoPasteScan((unsigned char)('a' + character - 1));
    if (character < 0x20) return 0;
    bool shift = false, altgr = false;
    const char mapped = DBP_DOS_KeyboardLayout_MapChar((char)character, shift, altgr);
    if (mapped == ' ') return 0;
    for (unsigned i = 1; i < sizeof(keys) - 1; ++i)
        if (keys[i] == mapped && mapped != ' ') return i;
    return 0;
}

// Fills the BIOS buffer. `frame`: at a frame, not because INT 16h asks.
static void DBP_NeoPasteFill(bool frame)
{
    if (!DBP_Neo.active) return;
    unsigned char character;
    if (!DBP_NeoPasteNext(character)) return;
    for (unsigned room = BIOS_NeoPasteRoom(frame); room && DBP_NeoPasteNext(character); --room)
    {
        if (!BIOS_NeoAddKey((Bit16u)(DBP_NeoPasteScan(character) << 8 | character), frame)) break;
        DBP_NeoPasteTaken();
    }
}
void DBP_NeoPasteAsked() { DBP_NeoPasteFill(false); } // INT 16h is asked for a key
static void DBP_NeoPasteFrame() { DBP_NeoPasteFill(true); }
