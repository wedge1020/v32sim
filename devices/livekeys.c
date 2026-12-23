#include "defines.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// livekeys.c: a real keyboard on the v32kbd. The program with the window passes on each key as it goes down and up
// (v32io_live_key: its USB usage number, which is SDL's scancode, and the modifiers held) and the text the operating
// system says it typed (v32io_live_text). The rules are those of ProcessV32KbdKey and ProcessV32KbdText in the
// DesktopEmulator's v32io patch (v32io project, emulator/v32io/README.md, "keyboard layouts"):
//
//   * a key that types a character waits for its text, which comes right after it. If a key of a US keyboard types that
//     character with the same shift state, that key is reported, wherever it is on this keyboard; else the character
//     (a codepage prefix and its code), if the BIOS font has it. A key that types nothing (a dead key) is not reported
//   * with Control, the left Alt or the GUI key held the key is reported by its position, and its text is ignored
//   * repeats are not reported
//
////////////////////////////////////////////////////////////////////////////////////////

#define  ISO_KEY     100                  // the extra key of ISO keyboards: it has no code, but it can type something
#define  AS_CHAR     0xFF                 // in as[]: typed a character, so its release is not reported

static struct
{
    int      waiting;                     // the usage of the key that waits for its text, 0 = none
    int      code;                        // ...and its code (0: ISO_KEY)
    int      mods;
    int      ignore;                      // text of a shortcut
    int      repeated;
    int      had_text;                    // the last key was replaced by its text: more text belongs to it
    uint8_t  as[256];                     // what each held key was reported as, when not as itself
} live;

void  v32io_live_reset (void)
{
    memset (&live, 0, sizeof (live));
}

// the code of a key by its usage number, 0 if it has none
int  v32io_live_code (int usage)
{
    static const uint8_t  code[256]  =
    {
        [39] = '0', [40] = V32KEY_ENTER, [41] = V32KEY_ESCAPE, [42] = V32KEY_BACKSPACE, [43] = V32KEY_TAB, [44] = ' ',
        [45] = '-', [46] = '=', [47] = '[', [48] = ']', [49] = '\\', [50] = '\\', [51] = ';', [52] = '\'', [53] = '`',
        [54] = ',', [55] = '.', [56] = '/', [57] = V32KEY_CAPSLOCK, [76] = V32KEY_DELETE,
        [79] = V32KEY_RIGHT, [80] = V32KEY_LEFT, [81] = V32KEY_DOWN, [82] = V32KEY_UP,
        [84] = '/', [85] = '*', [86] = '-', [87] = '+', [88] = V32KEY_ENTER, [98] = '0', [99] = '.',
        [224] = V32KEY_LCTRL, [225] = V32KEY_LSHIFT, [226] = V32KEY_LALT, [227] = V32KEY_LGUI,
        [228] = V32KEY_RCTRL, [229] = V32KEY_RSHIFT, [230] = V32KEY_RALT, [231] = V32KEY_RGUI
    };

    if ((usage >= 4)  && (usage <= 29))  return ('a' + usage - 4);
    if ((usage >= 30) && (usage <= 38))  return ('1' + usage - 30);
    if ((usage >= 58) && (usage <= 69))  return (V32KEY_F1 + usage - 58);
    if ((usage >= 89) && (usage <= 97))  return ('1' + usage - 89);
    return (((usage > 0) && (usage < 256)) ? code[usage] : 0);
}

static const char  us_shifted[]    = "!@#$%^&*()_+{}|:\"<>?~";
static const char  us_unshifted[]  = "1234567890-=[]\\;',./`";

// what a key of a US keyboard types
static int  us_symbol (int code, int mods)
{
    int          shift  = (mods & V32MOD_SHIFT) != 0;
    const char  *p      = NULL;

    if ((code >= 'a') && (code <= 'z'))
    {
        return ((shift != ((mods & V32MOD_CAPS) != 0)) ? code - 32 : code);
    }
    p  = ((shift != 0) && (code != 0)) ? strchr (us_unshifted, code) : NULL;
    return ((p != NULL) ? us_shifted[p - us_unshifted] : code);
}

// the key of a US keyboard that types a character, with or without shift
static int  us_key (int c)
{
    const char  *p  = strchr (us_shifted, c);

    if ((c >= 'A') && (c <= 'Z'))  return (c + 32);
    if (p != NULL)                 return (us_unshifted[p - us_shifted]);
    return (c);
}

void  v32io_live_key (int usage, int down, int repeat, int mods)
{
    int  code      = v32io_live_code (usage);
    int  altgr     = (mods & V32MOD_RALT) != 0;
    int  shortcut  = ((mods & V32MOD_GUI) != 0) || (((mods & V32MOD_CTRL) != 0) && (altgr == 0));   // Windows: AltGr is Ctrl too

#ifndef __APPLE__                                        // (there both Option keys type characters)
    shortcut  = shortcut || ((mods & V32MOD_LALT) != 0);
#endif
    if ((down != 0) && (repeat != 0))
    {
        live.repeated  = 1;
        return;
    }
    if (down == 0)
    {
        live.ignore    = 0;
        live.had_text  = 0;
    }
    if (live.waiting != 0)                               // no text came for it
    {
        live.as[live.waiting]  = AS_CHAR;
        live.waiting           = 0;
    }
    if ((code == 0) && (usage != ISO_KEY))
    {
        return;
    }

    if (down == 0)
    {
        if (live.as[usage] != 0)
        {
            code            = (live.as[usage] == AS_CHAR) ? 0 : live.as[usage];
            live.as[usage]  = 0;
        }
        if (code != 0)
        {
            v32io_kbd_event (code, 0);
        }
        return;
    }

    live.repeated   = 0;
    live.had_text   = 0;
    live.as[usage]  = 0;
    live.ignore     = shortcut;
    if ((shortcut == 0) && ((usage == ISO_KEY) || ((code >= 32) && (code <= 126))))
    {
        live.waiting  = usage;
        live.code     = code;
        live.mods     = mods;
        return;
    }
    v32io_kbd_event (code, 1);
}

// the next character of UTF-8 text, 0 at its end. Bytes that are not UTF-8 are skipped
static uint32_t  next_char (const uint8_t **text)
{
    const uint8_t  *p   = *text;
    uint32_t        c   = 0;
    int             n   = 0;

    while (*p != 0)
    {
        c  = *p;
        p  = p + 1;
        n  = (c < 0x80) ? 0 : ((c & 0xE0) == 0xC0) ? 1 : ((c & 0xF0) == 0xE0) ? 2 : ((c & 0xF8) == 0xF0) ? 3 : -1;
        if (n < 0)  continue;
        c  = (n == 0) ? c : (c & (0x3F >> n));
        while ((n > 0) && ((*p & 0xC0) == 0x80))
        {
            c  = (c << 6) | (*p & 0x3F);
            p  = p + 1;
            n  = n - 1;
        }
        if (n == 0)
        {
            *text  = p;
            return (c);
        }
    }
    *text  = p;
    return (0);
}

void  v32io_live_text (const char *utf8)
{
    const uint8_t  *p      = (const uint8_t *) utf8;
    int             chars[32];
    int             n      = 0;
    int             i      = 0;
    int             key    = 0;
    int             usage  = live.waiting;
    uint32_t        c      = 0;

    while ((n < 32) && ((c = next_char (&p)) != 0))
    {
        chars[n]  = v32io_bios_code (c);
        if (chars[n] > 0)  n  = n + 1;
    }

    if (usage != 0)
    {
        live.waiting  = 0;
        if ((n == 1) && (chars[0] >= 32) && (chars[0] <= 126))
        {
            key  = us_key (chars[0]);
            if (us_symbol (live.code, live.mods) == chars[0])
            {
                v32io_kbd_event (live.code, 1);
                return;
            }
            if (us_symbol (key, live.mods) == chars[0])
            {
                live.as[usage]  = (uint8_t) key;
                live.had_text   = 1;
                v32io_kbd_event (key, 1);
                return;
            }
        }
        live.as[usage]  = AS_CHAR;
        live.had_text   = 1;
        for (i = 0; i < n; i = i + 1)  v32io_kbd_char (chars[i]);
        return;
    }

    if ((live.repeated != 0) || (live.ignore != 0))
    {
        return;
    }
    // more text of a replaced key is part of it (a dead key that did not combine: the accent, then the key). Other text
    // comes from no key (an input method): its ASCII is left out, because keys already gave that
    for (i = 0; i < n; i = i + 1)
    {
        if ((live.had_text != 0) || (chars[i] >= 128) || (chars[i] < 32))
        {
            v32io_kbd_char (chars[i]);
        }
    }
}
