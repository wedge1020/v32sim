#include "defines.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// shots.c: --screenshot-at=FRAMES, --screenshot-file=PATTERN
//
//   FRAMES  =  ITEM[,ITEM...]     ITEM  =  N   |   FIRST-LAST   |   FIRST-LAST/STEP
//
// Cartridge frames, as --input counts them: frame 0 is the first frame the cartridge runs
// (the BIOS logo before it is not counted). The screenshot is the screen as that frame
// left it, written as 'screenshot' would write it, with the grid and the outlines from
// 'screengrid' and 'highlight' unless 'noextra' is on. PATTERN is a file name; a %d in it
// is the frame number (%05d works too). Without %d, ".png" gets "-FRAME" before it
// when more than one frame is asked for. Default: v32sim-shot-%05d.png.
//
////////////////////////////////////////////////////////////////////////////////////////

#define  MAX_ITEMS  64

typedef struct { int32_t from, to, step; } item_t;

static item_t     items[MAX_ITEMS];
static int        nitems    = 0;
static int        nframes   = 0;
static int32_t    last_cf   = -1;                       // the last cart frame asked for
static const char *pattern  = "v32sim-shot-%05d.png";
static int        ntaken    = 0;                        // screenshots written
static int32_t    next_cf   = -1;                       // the cart frame that just ended, once the cart runs

static int  wanted (int32_t cf)
{
    int  i  = 0;

    for (i = 0; i < nitems; i = i + 1)
    {
        if ((cf >= items[i].from) && (cf <= items[i].to) && (((cf - items[i].from) % items[i].step) == 0))
        {
            return (TRUE);
        }
    }
    return (FALSE);
}

int  shots_set_frames (const char *spec)
{
    char  *copy  = strdup (spec);
    char  *p     = NULL;
    int    ok    = 1;

    nitems   = 0;
    nframes  = 0;
    last_cf  = -1;
    for (p = strtok (copy, ","); (p != NULL) && (ok == 1); p = strtok (NULL, ","))
    {
        item_t  it  = { 0, 0, 1 };
        char   *e   = NULL;

        it.from  = (int32_t) strtol (p, &e, 10);
        it.to    = it.from;
        if ((e == p) || (it.from < 0) || (nitems >= MAX_ITEMS))  { ok = 0;  break; }
        if (*e == '-')
        {
            char  *q  = e + 1;
            it.to  = (int32_t) strtol (q, &e, 10);
            if ((e == q) || (it.to < it.from))  { ok = 0;  break; }
            if (*e == '/')
            {
                q  = e + 1;
                it.step  = (int32_t) strtol (q, &e, 10);
                if ((e == q) || (it.step < 1))  { ok = 0;  break; }
            }
        }
        if (*e != '\0')  { ok = 0;  break; }
        items[nitems]  = it;
        nitems         = nitems + 1;
        nframes        = nframes + ((it.to - it.from) / it.step) + 1;
        if (it.to - ((it.to - it.from) % it.step) > last_cf)  { last_cf = it.to - ((it.to - it.from) % it.step); }
    }
    free (copy);
    if (ok == 0)
    {
        nitems  = 0;
        return (-1);
    }
    return (0);
}

void  shots_set_file (const char *pat)
{
    pattern  = pat;
}

//
// TRUE while the cartridge runs and a requested frame is still to come: --max-frames waits for it
// (it never extends a run in which the cartridge has not started, so a BIOS that does not hand over still ends)
//
int  shots_pending (void)
{
    return ((nitems > 0) && (next_cf >= 0) && (next_cf < last_cf)) ? TRUE : FALSE;
}

//
// TRUE when screenshots were asked for and every one was written: the run did what it was asked, even if
// --max-frames is what ended it
//
int  shots_complete (void)
{
    return ((nitems > 0) && (ntaken >= nframes)) ? TRUE : FALSE;
}

//
// once per frame, as it ends, before the GPU starts the next one
//
void  shots_frame (void)
{
    char  name[512];
    char  fmt[512];
    char *dot  = NULL;

    if (nitems == 0)
    {
        return;
    }
    if (next_cf < 0)
    {
        if ((((uint32_t) REG(IP)) >> 28) != V32_PAGE_CART)
        {
            return;                                          // still in the BIOS
        }
        next_cf  = 0;
    }
    else
    {
        next_cf  = next_cf + 1;
    }
    if (wanted (next_cf) == FALSE)
    {
        return;
    }
    if (strchr (pattern, '%') != NULL)
    {
        snprintf (fmt, sizeof (fmt), "%s", pattern);
    }
    else if ((nframes > 1) && ((dot = strrchr (pattern, '.')) != NULL))
    {
        snprintf (fmt, sizeof (fmt), "%.*s-%%d%s", (int) (dot - pattern), pattern, dot);
    }
    else if (nframes > 1)
    {
        snprintf (fmt, sizeof (fmt), "%s-%%d", pattern);
    }
    else
    {
        snprintf (fmt, sizeof (fmt), "%s", pattern);
    }
    snprintf (name, sizeof (name), fmt, (int) next_cf);       // fmt is checked by the user: one %d at most
    if (gpu_screenshot (name) == TRUE)
    {
        ntaken  = ntaken + 1;
        status_printf ("[screenshot] frame %d: wrote %s\n", (int) next_cf, name);
    }
    else
    {
        fprintf (stderr, "[ERROR] screenshot: could not write '%s'\n", name);
    }
}

//
// at exit: say so when frames were asked for that the run never reached (the cartridge frames
// only start when the BIOS hands over to the cartridge, and --max-frames counts from power-on)
//
void  shots_report (void)
{
    if ((nitems == 0) || (ntaken >= nframes))
    {
        return;
    }
    if (next_cf < 0)
    {
        fprintf (stderr, "[WARNING] --screenshot-at: no screenshot taken: the cartridge never started "
                         "(the BIOS did not hand over to it before the run ended)\n");
    }
    else
    {
        fprintf (stderr, "[WARNING] --screenshot-at: %d of %d screenshots taken: the run ended after cartridge frame %d "
                         "(the run ended by HLT, a CPU error or a command before it)\n",
                 ntaken, nframes, (int) next_cf);
    }
}
