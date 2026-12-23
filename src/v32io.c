#include "defines.h"
#include <termios.h>
#include <fcntl.h>
#include <errno.h>

////////////////////////////////////////////////////////////////////////////////////////
//
// v32io.c: what the v32kbd (devices/kbd.c) gets from the host in the simulator: a terminal in raw mode, a pipe, a FIFO
// or a file (--kbd-input), and the full-screen text console (--tty)
//
////////////////////////////////////////////////////////////////////////////////////////

#define  READ_MAX    4096

static struct
{
    int             fd;                   // host input source, -1 = none
    int             keepfd;               // do not close it (stdin)
    int             istty;
    int             eofignore;            // FIFO or terminal: no data is not the end
    int             raw;                  // terminal is in raw mode
    struct termios  saved;
    char            spec[256];
} in = { .fd = -1 };

static void  source_poll     (void);
static void  source_show     (void);

////////////////////////////////////////////////////////////////////////////////////////
//
// the host terminal
//
//
// Full-screen mode (--tty): while the program runs, the host terminal shows the text
// console (gpu.c) on the alternate screen and the keys typed go to the v32kbd. Leaving
// it (the prompt, the end of the run) gives the terminal back, and the last screen is
// left in the scrollback as plain text.
//
static int       tty_on        = 0;       // --tty was asked for
static int       tty_shown     = 0;       // the alternate screen is up
static uint32_t  tty_gen       = 0;
static int       tty_since     = 0;       // frames since the last repaint
static int       tty_dirty     = 1;

void  v32io_tty (int on)
{
    tty_on  = (on != 0);
}

int  v32io_tty_on (void)
{
    return (tty_on);
}

static void  tty_write (const char *s, size_t n)
{
    ssize_t  r  = 0;

    while (n > 0)
    {
        r  = write (STDOUT_FILENO, s, n);
        if (r <= 0)  return;
        s  = s + r;
        n  = n - (size_t) r;
    }
}

static void  tty_enter (void)
{
    static const char  seq[]  = "\033[?1049h\033[?25l\033[2J";

    if ((tty_on != 0) && (tty_shown == 0))
    {
        tty_write (seq, sizeof (seq) - 1);
        tty_shown  = 1;
        tty_dirty  = 1;
    }
}

static void  tty_leave (void)
{
    static const char  seq[]  = "\033[0m\033[?25h\033[?1049l";

    if (tty_shown != 0)
    {
        tty_write (seq, sizeof (seq) - 1);
        tty_shown  = 0;
        fflush (stdout);
        gpu_console_show (stdout);        // what the screen said, for the record
        fflush (stdout);
    }
}

static uint32_t  tty_real_us  = 0;        // the frame time to go back to when Ctrl-\ ends fast mode (0: not toggled yet)

static void  tty_paint (void)
{
    size_t  n     = 0;
    char   *text  = gpu_console_render (1, &n);
    char    foot[96];
    int     fl;

    if (text == NULL)  return;
    fl = snprintf (foot, sizeof (foot), "\033[J\033[7m v32sim: Ctrl-] = debugger, Ctrl-\\ = %s \033[0m",
                   (frame_us == 0) ? "real time (now FAST)" : "fast (now real time)");
    tty_write ("\033[H", 3);
    tty_write (text, n);
    tty_write (foot, (size_t) fl);
    free (text);
}

//
// v32io_tty_frame(): once per frame; repaint when the text changed (at most every
// 2 frames) while the program runs
//
void  v32io_tty_frame (void)
{
    if ((tty_shown == 0) || (runflag != TRUE))
    {
        return;
    }
    tty_since  = tty_since + 1;
    if (((console_gen != tty_gen) || (tty_dirty != 0)) && (tty_since >= 2))
    {
        tty_paint ();
        tty_gen    = console_gen;
        tty_dirty  = 0;
        tty_since  = 0;
    }
}

static void  term_restore (void)
{
    if ((in.raw != 0) && (in.fd >= 0))
    {
        tcsetattr (in.fd, TCSANOW, &in.saved);
    }
    if (in.raw != 0)
    {
        tty_leave ();
    }
    in.raw  = 0;
}

void  v32io_term_suspend (void)
{
    term_restore ();
}

void  v32io_term_resume (void)
{
    struct termios  t;

    if ((in.istty == 0) || (in.fd < 0) || (in.raw != 0))
    {
        return;
    }
    if (tcgetattr (in.fd, &in.saved) != 0)
    {
        return;
    }
    t            = in.saved;
    t.c_lflag   &= ~(tcflag_t) (ICANON | ECHO | ISIG | IEXTEN);
    t.c_iflag   &= ~(tcflag_t) (ICRNL | INLCR | IGNCR | IXON | BRKINT);
    t.c_cc[VMIN]   = 0;
    t.c_cc[VTIME]  = 0;
    if (tcsetattr (in.fd, TCSANOW, &t) == 0)
    {
        in.raw  = 1;
        tty_enter ();
    }
}

void  v32io_shutdown (void)
{
    term_restore ();
}

////////////////////////////////////////////////////////////////////////////////////////
//
// the host input source
//
static void  source_close (void)
{
    term_restore ();
    if ((in.fd >= 0) && (in.keepfd == 0))
    {
        close (in.fd);
    }
    in.fd      = -1;
    in.keepfd  = 0;
    in.istty   = 0;
    in.spec[0] = '\0';
}

int  v32io_kbd_source (const char *spec)
{
    struct stat  st;
    int          fd  = -1;
    int          n   = 0;

    v32io_host_poll   = source_poll;
    v32io_host_frame  = v32io_tty_frame;
    v32io_host_show   = source_show;
    source_close ();
    if ((spec == NULL) || (0 == strcmp (spec, "off")) || (spec[0] == '\0'))
    {
        return (0);
    }

    if ((0 == strcmp (spec, "stdin")) || (0 == strcmp (spec, "-")))
    {
        fd           = STDIN_FILENO;
        in.keepfd   = 1;
    }
    else if (1 == sscanf (spec, "fd:%d%n", &fd, &n) && (spec[n] == '\0') && (fd >= 0))
    {
        in.keepfd   = 1;
    }
    else
    {
        fd  = open (spec, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
        {
            fprintf (stderr, "[ERROR] kbd: cannot open '%s' as a host input\n", spec);
            return (-1);
        }
    }

    in.fd     = fd;
    in.istty  = isatty (fd);
    in.eofignore = 0;
    if ((fstat (fd, &st) == 0) && S_ISFIFO (st.st_mode) && (fd != STDIN_FILENO))
    {
        in.eofignore  = 1;                              // writers come and go
    }
    if (in.istty != 0)
    {
        in.eofignore  = 1;
    }
    fcntl (fd, F_SETFL, fcntl (fd, F_GETFL) | O_NONBLOCK);
    snprintf (in.spec, sizeof (in.spec), "%s", spec);
    atexit (v32io_shutdown);
    if (runflag == TRUE)
    {
        v32io_term_resume ();
    }
    return (0);
}

//
// source_poll(): take what the host has typed. Only while the program runs: at the
// prompt (or when single-stepping) the input belongs to the debugger
//
static void  source_poll (void)
{
    uint8_t  buf[READ_MAX];
    ssize_t  n     = 0;
    ssize_t  i     = 0;
    ssize_t  keep  = 0;
    size_t   room  = 0;

    if ((in.fd < 0) || (runflag != TRUE))
    {
        return;
    }
    if (v32io_kbd_waiting () > (size_t) (4 * READ_MAX))
    {
        return;                                          // plenty waiting: backpressure
    }
    room  = READ_MAX;
    n     = read (in.fd, buf, room);
    if (n < 0)
    {
        if ((errno != EAGAIN) && (errno != EINTR) && (errno != EWOULDBLOCK))
        {
            source_close ();
        }
        return;
    }
    if (n == 0)
    {
        if (in.eofignore == 0)
        {
            DPRINTF(verbose, "[v32kbd] end of the host input\n");
            source_close ();
        }
        return;
    }

    // Ctrl-] from a terminal is not for the program: it asks for the debugger
    for (i = 0; i < n; i = i + 1)
    {
        if ((in.istty != 0) && (tty_on != 0) && (buf[i] == V32KBD_SPEED))
        {
            // Ctrl-\ (--tty): a compile takes 20 s at the console's own speed; this drops the 60 frames/s limit, and the next one puts it back
            if (frame_us != 0)  { tty_real_us = frame_us;  frame_us = 0; }
            else                { frame_us = (tty_real_us != 0) ? tty_real_us : 1000000 / 60; }
            tty_dirty  = 1;
        }
        else if ((in.istty != 0) && (buf[i] == V32KBD_ATTENTION))
        {
            fprintf (stdout, "\n[v32kbd] attention (Ctrl-])\n");
            runflag  = FALSE;
        }
        else
        {
            buf[keep]  = buf[i];
            keep       = keep + 1;
        }
    }
    v32io_kbd_text (buf, (size_t) keep, (n < (ssize_t) room) ? 1 : 0);
}

static void  source_show (void)
{
    if (in.fd >= 0)
    {
        fprintf (stdout, "  host input: %s%s\n", in.spec, in.istty ? " (terminal; Ctrl-] returns to the debugger)" : "");
    }
    else
    {
        fprintf (stdout, "  host input: none\n");
    }
}
