// The commands of the v32io project's tests/v32io/emulator_harness.cpp, for devices/livekeys.c
// (see tests/run_livekeys_tests.sh). It is linked with livekeys.c and stands in for the event queue.
#include "defines.h"

static char  out[4096];

void  v32io_kbd_event (int code, int pressed)  { sprintf (out + strlen (out), "K:%d:%d ", code, pressed); }
void  v32io_kbd_char (int c)                   { sprintf (out + strlen (out), "C:%d ", c); }

int main (void)
{
    char      line[512];
    char      text[64];
    unsigned  byte  = 0;
    int       usage = 0;
    int       mods  = 0;
    int       n     = 0;
    char     *p     = NULL;

    while (fgets (line, sizeof (line), stdin) != NULL)
    {
        switch (line[0])
        {
            case 'R':  v32io_live_reset ();  out[0]  = 0;  break;
            case 'D':
            case 'U':
                sscanf (line + 1, "%d %d", &usage, &mods);
                v32io_live_key (usage, line[0] == 'D', 0, mods);
                break;
            case 'T':
                for (n = 0, p = line + 2; (n < 63) && (sscanf (p, "%2x", &byte) == 1); p = p + 2)  text[n++]  = (char) byte;
                text[n]  = 0;
                v32io_live_text (text);
                break;
            case 'Q':  puts (out);  out[0]  = 0;  break;
        }
        if (line[0] != 'Q')  puts ("ok");
        fflush (stdout);
    }
    return (0);
}
