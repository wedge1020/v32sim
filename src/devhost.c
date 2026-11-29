#include "defines.h"
#include "memc.h"
#include "devhost.h"
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <ctype.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

////////////////////////////////////////////////////////////////////////////////////////
//
// devhost.c: a native v32dev host for the simulator (storage and serial devices)
//
// A port of tools/v32dev.py (v32io project; PROTOCOL.md section 2): Channel, StorageDevice
// and SerialDevice, word for word. The differences are only where the host lives: the
// words it reads and writes are the simulator's card memory, not a file; a device is
// polled at every frame boundary (and, with --v32dev-doorbell, at once when the program
// rings); the heartbeat moves once per frame; and the session number is a counter,
// so that a run is repeatable. Nothing here uses wall-clock time (a serial:tcp client is the one outside party, and it
// is polled at the frame boundary like the rest).
//
// The same devices are also what the DesktopEmulator's built-in v32dev server serves (v32io project, emulator/v32dev-server):
// V32DEV_SERVER and V32DEV_CH0..3 give them, the specs are the same ones (storage options are read from the right, so a
// file name may hold commas; serial:tcp=PORT listens on 127.0.0.1, one client at a time, a new one replaces the old, output
// is dropped while nobody is connected, and the program sees a hang up when the client goes away, until the next one comes).
//
////////////////////////////////////////////////////////////////////////////////////////

#define  MSG_MAX         2020
#define  RING            DEV_RING_WORDS

#define  HOST_ATTACHED   1
#define  ST_READY        1
#define  ST_HUP          4

#define  TYPE_STORAGE    ((1u << 24) | 1)
#define  TYPE_SERIAL     ((2u << 24) | 1)

#define  OP_READ         1
#define  OP_WRITE        2
#define  OP_FLUSH        3
#define  OP_REPLY        128
#define  S_OK            0
#define  S_EINVAL        1
#define  S_ERANGE        2
#define  S_EROFS         3
#define  S_EIO           4
#define  FL_RO           1
#define  FL_BYTES        2

typedef struct
{
    uint32_t   op;
    uint32_t   n;
    uint32_t  *w;
} msg_t;

typedef struct
{
    int        kind;                    // 0 none, 1 storage, 2 serial
    char       spec[1024];
    int        running;
    // the channel, seen from the host
    uint32_t   cart_session;
    uint32_t  *pend;
    uint32_t   npend, cpend;
    uint32_t   bad;
    uint8_t    warned;
    // storage
    int        fd;
    char       path[768];
    int        bytes_mode, readonly;
    uint32_t   sector_words, word_size, sector_bytes, max_sectors;
    uint64_t   sectors;
    int64_t    create;
    msg_t     *out;
    uint32_t   nout, cout;
    uint32_t   st_read, st_write, st_flush, st_bad;
    // serial
    int        echo, hangup_opt, hung_up, hup_req, use_stdio;
    int64_t    hup_after;
    uint64_t   received, sent;
    uint32_t  *inbox;
    uint32_t   nin, cin;
    char       infile[768], outfile[768];
    FILE      *sink;
    // serial:tcp=PORT
    int        tcp_port, lfd, cfd;
    uint8_t    ever;                    // a client has been connected at some time
    uint32_t   ntout;
    uint8_t    tout[65536];             // output the socket did not take yet
} dh_t;

static dh_t      dh[DEV_CHANNELS];
static uint8_t   stdin_ok     = FALSE;
static uint8_t   stdin_eof    = FALSE;
static uint8_t   failed       = FALSE;
static uint32_t  sessions     = 0;
static uint8_t   exit_hooked  = FALSE;
static uint8_t   server_on    = FALSE;           // V32DEV_SERVER
static uint8_t   explicit_opt = FALSE;           // some channel came from --v32dev-host
static uint32_t  type_over[DEV_CHANNELS];
static uint8_t   type_has[DEV_CHANNELS];
uint8_t          devhost_force = FALSE;
#ifndef MSG_NOSIGNAL
#define  MSG_NOSIGNAL    0
#endif
#define  TCP_INBOX       16384               // words a client may have in flight towards the program
#define  TCP_OUTBOX      65536               // bytes held for a slow client

////////////////////////////////////////////////////////////////////////////////////////
//
// small helpers
//
static void  push (uint32_t **buf, uint32_t *n, uint32_t *cap, const uint32_t *w, uint32_t count)
{
    if (*n + count > *cap)
    {
        uint32_t  want  = (*n + count) * 2 + 64;
        uint32_t *nb    = (uint32_t *) realloc (*buf, (size_t) want * 4);

        if (nb == NULL)
        {
            fprintf (stderr, "[ERROR:DEVHOST] out of memory\n");
            exit (1);
        }
        *buf  = nb;
        *cap  = want;
    }
    if (count > 0)
    {
        memcpy (*buf + *n, w, (size_t) count * 4);
        *n  = *n + count;
    }
}

static void  drop (uint32_t *buf, uint32_t *n, uint32_t count)
{
    if (count >= *n)
    {
        *n  = 0;
        return;
    }
    memmove (buf, buf + count, (size_t) (*n - count) * 4);
    *n  = *n - count;
}

static uint32_t  hp_of (int ch)  { return (DEV_HOST_START + (uint32_t) ch * DEV_PART_WORDS); }
static uint32_t  cp_of (int ch)  { return (DEV_CART_START + (uint32_t) ch * DEV_PART_WORDS); }

////////////////////////////////////////////////////////////////////////////////////////
//
// the channel (v32dev.py: class Channel)
//
static void  ch_reset (dh_t *d, int ch)
{
    memc_word_set (hp_of (ch) + DEV_HP_H2C_HEAD, memc_word (cp_of (ch) + DEV_CP_H2C_TAIL) % RING);
    memc_word_set (hp_of (ch) + DEV_HP_C2H_TAIL, memc_word (cp_of (ch) + DEV_CP_C2H_HEAD) % RING);
    d -> npend  = 0;
}

static void  ch_beat (int ch)
{
    memc_word_set (hp_of (ch) + DEV_HP_BEAT, memc_word (hp_of (ch) + DEV_HP_BEAT) + 1);
}

static void  ch_status (int ch, uint32_t st)
{
    memc_word_set (hp_of (ch) + DEV_HP_STATUS, st);
}

static void  ch_announce (dh_t *d, int ch, uint32_t type, const uint32_t *desc, int ndesc, uint32_t status)
{
    int       k  = 0;
    uint32_t  hp = hp_of (ch);

    memc_word_set (hp + DEV_HP_FLAGS, 0);
    ch_reset (d, ch);
    sessions  = sessions + 1;
    memc_word_set (hp + DEV_HP_SESSION, 0x32000000u + sessions);
    for (k = 0; k < 8; k = k + 1)
    {
        memc_word_set (hp + DEV_HP_DESC + (uint32_t) k, (k < ndesc) ? desc[k] : 0);
    }
    ch_status (ch, status);
    memc_word_set (hp + DEV_HP_TYPE, type);
    ch_beat (ch);
    memc_word_set (hp + DEV_HP_FLAGS, HOST_ATTACHED);
}

static void  ch_withdraw (int ch)
{
    memc_word_set (hp_of (ch) + DEV_HP_FLAGS,  0);
    memc_word_set (hp_of (ch) + DEV_HP_STATUS, 0);
}

static int  ch_check_cart (dh_t *d, int ch)
{
    uint32_t  session  = memc_word (cp_of (ch) + DEV_CP_SESSION);

    if (session != d -> cart_session)
    {
        d -> cart_session  = session;
        d -> npend         = 0;
        return (1);
    }
    return (0);
}

static int  ch_corrupt (dh_t *d, int ch)
{
    if (d -> warned == FALSE)
    {
        d -> warned  = TRUE;
        fprintf (stderr, "[WARNING:DEVHOST] channel %d has corrupt ring indices\n", ch);
    }
    return (0);
}

// words the host can still put in the host to cart ring; -1 if the indices are corrupt
static int32_t  ch_free (dh_t *d, int ch)
{
    uint32_t  head  = memc_word (hp_of (ch) + DEV_HP_H2C_HEAD);
    uint32_t  tail  = memc_word (cp_of (ch) + DEV_CP_H2C_TAIL);

    if ((head >= RING) || (tail >= RING))
    {
        ch_corrupt (d, ch);
        return (-1);
    }
    return ((int32_t) ((tail + RING - head - 1) % RING));
}

// all or nothing: data first, then the head index
static int  ch_write (dh_t *d, int ch, const uint32_t *w, uint32_t n)
{
    int32_t   room  = ch_free (d, ch);
    uint32_t  head  = 0;
    uint32_t  base  = hp_of (ch) + DEV_CONTROL_WORDS;
    uint32_t  first = 0;
    uint32_t  k     = 0;

    if ((room < 0) || (n > (uint32_t) room))
    {
        return (0);
    }
    if (n == 0)
    {
        return (1);
    }
    head   = memc_word (hp_of (ch) + DEV_HP_H2C_HEAD);
    first  = (n < RING - head) ? n : (RING - head);
    for (k = 0; k < first; k = k + 1)
    {
        memc_word_set (base + head + k, w[k]);
    }
    for (k = first; k < n; k = k + 1)
    {
        memc_word_set (base + (k - first), w[k]);
    }
    memc_word_set (hp_of (ch) + DEV_HP_H2C_HEAD, (head + n) % RING);
    return (1);
}

static int  ch_send (dh_t *d, int ch, uint32_t op, const uint32_t *payload, uint32_t n)
{
    uint32_t  *w  = (uint32_t *) malloc (((size_t) n + 2) * 4);
    int        r  = 0;

    if (w == NULL)
    {
        return (0);
    }
    w[0]  = n;
    w[1]  = op;
    if (n > 0)
    {
        memcpy (w + 2, payload, (size_t) n * 4);
    }
    r  = ch_write (d, ch, w, n + 2);
    free (w);
    return (r);
}

// takes every word available in the cart to host ring; returns how many were appended to buf
static uint32_t  ch_read (dh_t *d, int ch, uint32_t **buf, uint32_t *n, uint32_t *cap)
{
    uint32_t  head   = memc_word (cp_of (ch) + DEV_CP_C2H_HEAD);
    uint32_t  tail   = memc_word (hp_of (ch) + DEV_HP_C2H_TAIL);
    uint32_t  base   = cp_of (ch) + DEV_CONTROL_WORDS;
    uint32_t  count  = 0;
    uint32_t  k      = 0;
    uint32_t  w      = 0;

    if ((head >= RING) || (tail >= RING))
    {
        ch_corrupt (d, ch);
        return (0);
    }
    count  = (head + RING - tail) % RING;
    for (k = 0; k < count; k = k + 1)
    {
        w  = memc_word (base + (tail + k) % RING);
        push (buf, n, cap, &w, 1);
    }
    if (count > 0)
    {
        memc_word_set (hp_of (ch) + DEV_HP_C2H_TAIL, head);
    }
    return (count);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// storage (v32dev.py: class StorageDevice)
//
static void  out_add (dh_t *d, uint32_t op, const uint32_t *w, uint32_t n)
{
    if (d -> nout >= d -> cout)
    {
        d -> cout  = d -> cout * 2 + 8;
        d -> out   = (msg_t *) realloc (d -> out, (size_t) d -> cout * sizeof (msg_t));
        if (d -> out == NULL)
        {
            fprintf (stderr, "[ERROR:DEVHOST] out of memory\n");
            exit (1);
        }
    }
    d -> out[d -> nout].op  = op;
    d -> out[d -> nout].n   = n;
    d -> out[d -> nout].w   = (uint32_t *) malloc (((size_t) n + 1) * 4);
    if (n > 0)
    {
        memcpy (d -> out[d -> nout].w, w, (size_t) n * 4);
    }
    d -> nout  = d -> nout + 1;
}

static void  out_clear (dh_t *d)
{
    uint32_t  k  = 0;

    for (k = 0; k < d -> nout; k = k + 1)
    {
        free (d -> out[k].w);
    }
    d -> nout  = 0;
}

static void  reply2 (dh_t *d, uint32_t op, uint32_t tag, uint32_t status)
{
    uint32_t  w[2];

    w[0]  = tag;
    w[1]  = status;
    out_add (d, OP_REPLY + op, w, 2);
}

static void  st_handle (dh_t *d, uint32_t op, const uint32_t *p, uint32_t n)
{
    uint32_t  tag     = 0;
    uint64_t  sector  = 0;
    uint64_t  count   = 0;
    uint32_t  bytes   = 0;
    uint32_t  k       = 0;
    uint32_t *rep     = NULL;
    uint8_t  *raw     = NULL;
    ssize_t   r       = 0;

    if (n == 0)
    {
        reply2 (d, op, 0, S_EINVAL);
        return;
    }
    tag  = p[0];
    if (op == OP_FLUSH)
    {
        d -> st_flush  = d -> st_flush + 1;
        reply2 (d, op, tag, (0 == fsync (d -> fd)) ? S_OK : S_EIO);
        return;
    }
    if (((op != OP_READ) && (op != OP_WRITE)) || (n < 3))
    {
        d -> st_bad  = d -> st_bad + 1;
        reply2 (d, op, tag, S_EINVAL);
        return;
    }
    sector  = p[1];
    count   = p[2];
    if ((count < 1) || (count > d -> max_sectors))
    {
        reply2 (d, op, tag, S_EINVAL);
        return;
    }
    if (sector + count > d -> sectors)
    {
        reply2 (d, op, tag, S_ERANGE);
        return;
    }
    bytes  = (uint32_t) count * d -> sector_bytes;
    raw    = (uint8_t *) malloc ((size_t) bytes + 4);
    if (raw == NULL)
    {
        reply2 (d, op, tag, S_EIO);
        return;
    }
    if (op == OP_READ)
    {
        if (n != 3)
        {
            reply2 (d, op, tag, S_EINVAL);
        }
        else
        {
            r  = pread (d -> fd, raw, bytes, (off_t) (sector * d -> sector_bytes));
            if (r != (ssize_t) bytes)
            {
                reply2 (d, op, tag, S_EIO);
            }
            else
            {
                uint32_t  words  = bytes / d -> word_size;

                rep  = (uint32_t *) malloc (((size_t) words + 2) * 4);
                rep[0]  = tag;
                rep[1]  = S_OK;
                for (k = 0; k < words; k = k + 1)
                {
                    rep[2 + k]  = (d -> bytes_mode == TRUE) ? raw[k] :
                                  ((uint32_t) raw[4*k] | ((uint32_t) raw[4*k+1] << 8) |
                                   ((uint32_t) raw[4*k+2] << 16) | ((uint32_t) raw[4*k+3] << 24));
                }
                d -> st_read  = d -> st_read + (uint32_t) count;
                out_add (d, OP_REPLY + op, rep, words + 2);
                free (rep);
            }
        }
    }
    else if (d -> readonly == TRUE)
    {
        reply2 (d, op, tag, S_EROFS);
    }
    else if (n != 3 + count * d -> sector_words)
    {
        reply2 (d, op, tag, S_EINVAL);
    }
    else
    {
        uint32_t  words  = (uint32_t) count * d -> sector_words;

        for (k = 0; k < words; k = k + 1)
        {
            if (d -> bytes_mode == TRUE)
            {
                raw[k]  = (uint8_t) (p[3 + k] & 0xFF);
            }
            else
            {
                raw[4*k]    = (uint8_t) (p[3 + k]);
                raw[4*k+1]  = (uint8_t) (p[3 + k] >> 8);
                raw[4*k+2]  = (uint8_t) (p[3 + k] >> 16);
                raw[4*k+3]  = (uint8_t) (p[3 + k] >> 24);
            }
        }
        r  = pwrite (d -> fd, raw, bytes, (off_t) (sector * d -> sector_bytes));
        if (r != (ssize_t) bytes)
        {
            reply2 (d, op, tag, S_EIO);
        }
        else
        {
            d -> st_write  = d -> st_write + (uint32_t) count;
            reply2 (d, op, tag, S_OK);
        }
    }
    free (raw);
}

static int  out_flush (dh_t *d, int ch)
{
    int  did  = 0;

    while (d -> nout > 0)
    {
        if (0 == ch_send (d, ch, d -> out[0].op, d -> out[0].w, d -> out[0].n))
        {
            break;
        }
        free (d -> out[0].w);
        memmove (d -> out, d -> out + 1, (size_t) (d -> nout - 1) * sizeof (msg_t));
        d -> nout  = d -> nout - 1;
        did        = 1;
    }
    return (did);
}

// complete messages in pend -> handler
static void  ch_messages (dh_t *d, int ch, void (*handle) (dh_t *, uint32_t, const uint32_t *, uint32_t))
{
    uint32_t  words  = 0;

    ch_read (d, ch, &d -> pend, &d -> npend, &d -> cpend);
    while (d -> npend >= 2)
    {
        words  = d -> pend[0];
        if (words > MSG_MAX)
        {
            d -> bad  = d -> bad + 1;
            drop (d -> pend, &d -> npend, 1);
            continue;
        }
        if (d -> npend < words + 2)
        {
            break;
        }
        handle (d, d -> pend[1], d -> pend + 2, words);
        drop (d -> pend, &d -> npend, words + 2);
    }
}

static int  st_poll (dh_t *d, int ch)
{
    int  did  = 0;

    if (ch_check_cart (d, ch) != 0)
    {
        out_clear (d);
        did  = 1;
    }
    if (d -> nout > 0)
    {
        if (out_flush (d, ch) != 0)  did = 1;
        if (d -> nout > 0)           return (did);
    }
    {
        uint32_t  before  = d -> nout;

        ch_messages (d, ch, st_handle);
        if (d -> nout != before)  did = 1;
    }
    if (out_flush (d, ch) != 0)  did = 1;
    return (did);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// serial (v32dev.py: class SerialDevice)
//
static void  sink_words (dh_t *d, const uint32_t *w, uint32_t n)
{
    uint32_t  k  = 0;

    if (d -> sink != NULL)
    {
        for (k = 0; k < n; k = k + 1)
        {
            fputc ((int) (w[k] & 0xFF), d -> sink);
        }
        fflush (d -> sink);
    }
}

static void  load_infile (dh_t *d)
{
    FILE     *f  = NULL;
    int       c  = 0;
    uint32_t  w  = 0;

    if (d -> infile[0] == 0)
    {
        return;
    }
    f  = fopen (d -> infile, "rb");
    if (f == NULL)
    {
        fprintf (stderr, "[WARNING:DEVHOST] could not read '%s'\n", d -> infile);
        return;
    }
    for (;;)
    {
        c  = fgetc (f);
        if (c == EOF)  break;
        w  = (uint32_t) c;
        push (&d -> inbox, &d -> nin, &d -> cin, &w, 1);
    }
    fclose (f);
}

static void  read_stdin (dh_t *d)
{
    struct pollfd  p;
    uint8_t        buf[4096];
    ssize_t        n  = 0;
    ssize_t        k  = 0;
    uint32_t       w  = 0;

    if ((d -> use_stdio == FALSE) || (stdin_ok == FALSE) || (stdin_eof == TRUE))
    {
        return;
    }
    p.fd      = 0;
    p.events  = POLLIN;
    p.revents = 0;
    if (poll (&p, 1, 0) <= 0)
    {
        return;
    }
    n  = read (0, buf, sizeof (buf));
    if (n <= 0)
    {
        stdin_eof    = TRUE;
        d -> hup_req = TRUE;                 // end of input
        return;
    }
    for (k = 0; k < n; k = k + 1)
    {
        w  = buf[k];
        push (&d -> inbox, &d -> nin, &d -> cin, &w, 1);
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// serial:tcp=PORT: a port of this computer only (127.0.0.1), one client at a time. A new client replaces
// the old one. What the program writes while nobody is connected is dropped, like a serial line with
// nothing plugged in. When the client goes away the program sees a hang up, until the next one connects
// (the DesktopEmulator's server: V32DevServer.cpp, TcpEndpoint)
//
static void  tcp_drop_client (dh_t *d)
{
    if (d -> cfd >= 0)
    {
        close (d -> cfd);
    }
    d -> cfd    = -1;
    d -> ntout  = 0;
}

static void  tcp_close (dh_t *d)
{
    if (d -> tcp_port == 0)                 // (an unused channel's descriptors are zero: fd 0 is standard input)
    {
        return;
    }
    tcp_drop_client (d);
    if (d -> lfd >= 0)
    {
        close (d -> lfd);
    }
    d -> lfd   = -1;
    d -> ever  = FALSE;
}

static int  tcp_open (dh_t *d, int ch)
{
    struct sockaddr_in  a;
    int                 one  = 1;
    int                 fl   = 0;

    d -> lfd  = socket (AF_INET, SOCK_STREAM, 0);
    if (d -> lfd < 0)
    {
        fprintf (stderr, "[ERROR:DEVHOST] channel %d: cannot create a socket\n", ch);
        return (-1);
    }
    (void) setsockopt (d -> lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof (one));
    memset (&a, 0, sizeof (a));
    a.sin_family       = AF_INET;
    a.sin_port         = htons ((unsigned short) d -> tcp_port);
    a.sin_addr.s_addr  = htonl (INADDR_LOOPBACK);
    fl  = fcntl (d -> lfd, F_GETFL, 0);
    if ((bind (d -> lfd, (struct sockaddr *) &a, sizeof (a)) != 0) || (listen (d -> lfd, 2) != 0) ||
        (fl < 0) || (fcntl (d -> lfd, F_SETFL, fl | O_NONBLOCK) != 0))
    {
        fprintf (stderr, "[ERROR:DEVHOST] channel %d: cannot listen on 127.0.0.1:%d (is the port in use?)\n", ch, d -> tcp_port);
        close (d -> lfd);
        d -> lfd  = -1;
        return (-1);
    }
    d -> cfd    = -1;
    d -> ntout  = 0;
    d -> ever   = FALSE;
    return (0);
}

static void  tcp_flush (dh_t *d)
{
    ssize_t  n  = 0;

    while ((d -> cfd >= 0) && (d -> ntout > 0))
    {
        n  = send (d -> cfd, d -> tout, d -> ntout, MSG_NOSIGNAL);
        if (n > 0)
        {
            memmove (d -> tout, d -> tout + n, d -> ntout - (uint32_t) n);
            d -> ntout  = d -> ntout - (uint32_t) n;
        }
        else if ((n < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == EINTR)))
        {
            return;
        }
        else
        {
            tcp_drop_client (d);
        }
    }
}

static void  tcp_accept (dh_t *d)
{
    int  fd  = 0;
    int  fl  = 0;
    int  one = 1;

    for (;;)
    {
        fd  = accept (d -> lfd, NULL, NULL);
        if (fd < 0)
        {
            return;
        }
        fl  = fcntl (fd, F_GETFL, 0);
        if ((fl < 0) || (fcntl (fd, F_SETFL, fl | O_NONBLOCK) != 0))
        {
            close (fd);
            continue;
        }
        (void) setsockopt (fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof (one));
#ifdef SO_NOSIGPIPE
        (void) setsockopt (fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
#endif
        tcp_drop_client (d);
        d -> cfd   = fd;
        d -> ever  = TRUE;
    }
}

static void  tcp_output (dh_t *d, const uint32_t *w, uint32_t n)
{
    uint32_t  k  = 0;

    if (d -> cfd < 0)
    {
        return;
    }
    for (k = 0; (k < n) && (d -> ntout < TCP_OUTBOX); k = k + 1)
    {
        d -> tout[d -> ntout]  = (uint8_t) (w[k] & 0xFF);
        d -> ntout             = d -> ntout + 1;
    }
    tcp_flush (d);
}

// the client's bytes, as words (at most TCP_INBOX waiting)
static void  tcp_pump (dh_t *d)
{
    uint8_t   buf[512];
    ssize_t   n    = 0;
    ssize_t   k    = 0;
    uint32_t  w    = 0;
    size_t    want = 0;

    if (d -> lfd < 0)
    {
        return;
    }
    tcp_accept (d);
    tcp_flush (d);
    if ((d -> cfd < 0) || (d -> nin >= TCP_INBOX))
    {
        return;
    }
    want  = TCP_INBOX - d -> nin;
    if (want > sizeof (buf))  want = sizeof (buf);
    n  = recv (d -> cfd, buf, want, 0);
    if (n > 0)
    {
        for (k = 0; k < n; k = k + 1)
        {
            w  = buf[k];
            push (&d -> inbox, &d -> nin, &d -> cin, &w, 1);
        }
    }
    else if ((n == 0) || ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR)))
    {
        tcp_drop_client (d);
    }
}

static int  se_poll (dh_t *d, int ch)
{
    int       did    = 0;
    uint32_t  n0     = 0;
    uint32_t *got    = NULL;
    uint32_t  ngot   = 0, cgot = 0;
    uint32_t  got_n  = 0;
    int32_t   room   = 0;
    uint32_t  chunk  = 0;

    if (ch_check_cart (d, ch) != 0)
    {
        d -> nin       = 0;
        d -> received  = 0;
        load_infile (d);
        if (d -> hung_up == TRUE)             // the program came back: a new conversation
        {
            d -> hung_up  = FALSE;
            ch_status (ch, ST_READY);
        }
        did  = 1;
    }
    read_stdin (d);
    if (d -> tcp_port != 0)
    {
        tcp_pump (d);
        d -> hup_req  = (d -> ever == TRUE) && (d -> cfd < 0);
        if ((d -> hung_up == TRUE) && (d -> hup_req == FALSE))        // a client came back
        {
            d -> hung_up  = FALSE;
            ch_status (ch, ST_READY);
            did           = 1;
        }
    }

    n0     = 0;
    got_n  = ch_read (d, ch, &got, &ngot, &cgot);
    (void) n0;
    if (got_n > 0)
    {
        did  = 1;
        d -> received  = d -> received + got_n;
        sink_words (d, got, got_n);
        if (d -> tcp_port != 0)  tcp_output (d, got, got_n);
        if (d -> echo == TRUE)
        {
            push (&d -> inbox, &d -> nin, &d -> cin, got, got_n);
        }
    }
    free (got);

    if (d -> nin > 0)
    {
        room   = ch_free (d, ch);
        chunk  = (room < 0) ? 0 : ((d -> nin < (uint32_t) room) ? d -> nin : (uint32_t) room);
        if ((chunk > 0) && (0 != ch_write (d, ch, d -> inbox, chunk)))
        {
            drop (d -> inbox, &d -> nin, chunk);
            d -> sent  = d -> sent + chunk;
            did        = 1;
        }
    }
    if ((d -> hung_up == FALSE) && (d -> nin == 0) &&
        ((d -> hup_req == TRUE) ||
         ((d -> hangup_opt == TRUE) && (d -> infile[0] != 0)) ||
         ((d -> hup_after >= 0) && (d -> received >= (uint64_t) d -> hup_after))))
    {
        d -> hung_up  = TRUE;
        ch_status (ch, ST_READY | ST_HUP);
        did           = 1;
    }
    return (did);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// specs
//
static int  parse_u (const char *s, int64_t *out)
{
    char *end  = NULL;

    *out  = (int64_t) strtoll (s, &end, 0);
    return ((end != s) && (*end == 0));
}

// SPEC for channel ch into dh[ch] (which must be unused). 0 = accepted; -1 = an [ERROR:DEVHOST] was printed
// and the channel is unused
static int  parse_spec (int ch, const char *eq)
{
    char        spec[1024];
    char       *kind  = NULL;
    char       *rest  = NULL;
    char       *tok   = NULL;
    char       *save  = NULL;
    char       *comma = NULL;
    dh_t       *d     = dh + ch;
    int64_t     v     = 0;

    snprintf (spec, sizeof (spec), "%s", eq);
    kind  = spec;
    rest  = strchr (spec, ':');
    if (rest != NULL)
    {
        *rest  = 0;
        rest   = rest + 1;
    }
    for (tok = kind; *tok; tok = tok + 1)  *tok = (char) tolower ((unsigned char) *tok);

    memset (d, 0, sizeof (*d));
    d -> fd         = -1;
    d -> lfd        = -1;
    d -> cfd        = -1;
    d -> hup_after  = -1;
    d -> create     = -1;
    snprintf (d -> spec, sizeof (d -> spec), "%s", eq);

    if (0 == strcmp (kind, "storage"))
    {
        if ((rest == NULL) || (rest[0] == 0) || (rest[0] == ','))
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: storage needs a file\n", ch);
            goto bad;
        }
        // the options are taken from the right, what is left is the file name (which can have commas)
        for (;;)
        {
            comma  = strrchr (rest, ',');
            if (comma == NULL)  break;
            tok  = comma + 1;
            if (0 == strcmp (tok, "bytes"))                d -> bytes_mode = TRUE;
            else if (0 == strcmp (tok, "ro"))              d -> readonly   = TRUE;
            else if (0 == strncmp (tok, "sector=", 7))
            {
                if ((parse_u (tok + 7, &v) == 0) || (v < 1) || (v > MSG_MAX - 4))
                {
                    fprintf (stderr, "[ERROR:DEVHOST] channel %d: bad sector size in \"%s\"\n", ch, tok);
                    goto bad;
                }
                d -> sector_words  = (uint32_t) v;
            }
            else if (0 == strncmp (tok, "create=", 7))
            {
                if ((parse_u (tok + 7, &v) == 0) || (v < 0) || (v > 0x7FFFFFFF))
                {
                    fprintf (stderr, "[ERROR:DEVHOST] channel %d: bad sector count in \"%s\"\n", ch, tok);
                    goto bad;
                }
                d -> create  = v;
            }
            else
            {
                break;
            }
            *comma  = 0;
        }
        if (rest[0] == 0)
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: storage needs a file\n", ch);
            goto bad;
        }
        snprintf (d -> path, sizeof (d -> path), "%s", rest);
        d -> kind  = 1;
        if (d -> sector_words == 0)  d -> sector_words = (d -> bytes_mode == TRUE) ? 512 : 128;
        d -> word_size    = (d -> bytes_mode == TRUE) ? 1 : 4;
        d -> sector_bytes = d -> sector_words * d -> word_size;
        d -> max_sectors  = (MSG_MAX - 4) / d -> sector_words;
        if (d -> max_sectors < 1)
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: sector size is too big (at most %d words)\n", ch, MSG_MAX - 4);
            goto bad;
        }
    }
    else if (0 == strcmp (kind, "serial"))
    {
        if ((rest == NULL) || (rest[0] == 0))
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: serial needs echo[,hup=N], stdio or tcp=PORT\n", ch);
            goto bad;
        }
        for (tok = strtok_r (rest, ",", &save); tok != NULL; tok = strtok_r (NULL, ",", &save))
        {
            if (0 == strcmp (tok, "stdio"))               { d -> use_stdio = TRUE; }
            else if (0 == strcmp (tok, "echo"))           d -> echo = TRUE;
            else if (0 == strcmp (tok, "hangup"))         d -> hangup_opt = TRUE;
            else if ((0 == strncmp (tok, "hup=", 4)) && parse_u (tok + 4, &v) && (v >= 0))   d -> hup_after = v;
            else if (0 == strncmp (tok, "tcp=", 4))
            {
                if ((parse_u (tok + 4, &v) == 0) || (v < 1) || (v > 65535))
                {
                    fprintf (stderr, "[ERROR:DEVHOST] channel %d: bad TCP port in \"%s\"\n", ch, tok);
                    goto bad;
                }
                d -> tcp_port  = (int) v;
            }
            else if (0 == strncmp (tok, "in=", 3))        snprintf (d -> infile,  sizeof (d -> infile),  "%s", tok + 3);
            else if (0 == strncmp (tok, "out=", 4))       snprintf (d -> outfile, sizeof (d -> outfile), "%s", tok + 4);
            else
            {
                fprintf (stderr, "[ERROR:DEVHOST] channel %d: unknown serial option: %s\n", ch, tok);
                goto bad;
            }
        }
        if ((d -> use_stdio == FALSE) && (d -> echo == FALSE) && (d -> infile[0] == 0) && (d -> outfile[0] == 0) &&
            (d -> hup_after < 0) && (d -> tcp_port == 0))
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: serial needs echo[,hup=N], stdio or tcp=PORT\n", ch);
            goto bad;
        }
        if ((d -> tcp_port != 0) && ((d -> use_stdio == TRUE) || (d -> echo == TRUE) || (d -> infile[0] != 0) || (d -> hup_after >= 0) || (d -> hangup_opt == TRUE)))
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: serial:tcp=PORT takes no other option but out=FILE\n", ch);
            goto bad;
        }
        d -> kind  = 2;
    }
    else
    {
        fprintf (stderr, "[ERROR:DEVHOST] channel %d: unknown device: %s\n", ch, eq);
        goto bad;
    }
    if (exit_hooked == FALSE)
    {
        exit_hooked  = TRUE;
        atexit (devhost_stop);
    }
    return (0);

bad:
    memset (d, 0, sizeof (*d));
    d -> fd   = -1;
    d -> lfd  = -1;
    d -> cfd  = -1;
    return (-1);
}

int  devhost_add (const char *arg)
{
    int         ch    = -1;
    const char *p     = arg;

    if ((p == NULL) || (p[0] < '0') || (p[0] > '3') || (p[1] != '='))
    {
        fprintf (stderr, "[ERROR:DEVHOST] --v32dev-host wants N=SPEC with N from 0 to 3 (got '%s')\n", (arg == NULL) ? "" : arg);
        return (-1);
    }
    ch   = p[0] - '0';
    if (dh[ch].kind != 0)
    {
        fprintf (stderr, "[ERROR:DEVHOST] channel %d is given twice\n", ch);
        return (-1);
    }
    if (parse_spec (ch, p + 2) != 0)
    {
        return (-1);
    }
    explicit_opt  = TRUE;
    return (0);
}

//
// devhost_env(): V32DEV_SERVER and V32DEV_CH0..3, as the DesktopEmulator's v32dev server reads them. V32DEV_SERVER
// set to anything but 0 turns the server mode on (the environment is then in charge); unset or 0, the variables
// V32DEV_CHn are not looked at. A channel that --v32dev-host gave keeps its option (the option wins). A variable that
// is empty is as if it were not set; one that is wrong is reported and its channel is left alone
//
void  devhost_env (void)
{
    const char *s  = getenv ("V32DEV_SERVER");
    char        name[16];
    const char *v  = NULL;
    int         ch = 0;

    if ((s == NULL) || (0 == strcmp (s, "0")))
    {
        return;
    }
    server_on  = TRUE;
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        snprintf (name, sizeof (name), "V32DEV_CH%d", ch);
        v  = getenv (name);
        if ((v == NULL) || (v[0] == 0) || (dh[ch].kind != 0))
        {
            continue;
        }
        if (parse_spec (ch, v) != 0)
        {
            fprintf (stderr, "[WARNING:DEVHOST] %s is not used\n", name);
        }
    }
}

uint8_t  devhost_server (void)
{
    return (server_on);
}

uint8_t  devhost_strict (void)
{
    return ((explicit_opt == TRUE) && (server_on == FALSE));
}

void  devhost_type_set (int ch, uint32_t type)
{
    if ((ch >= 0) && (ch < DEV_CHANNELS))
    {
        type_over[ch]  = type;
        type_has[ch]   = TRUE;
    }
}

void  devhost_type_clear (void)
{
    memset (type_has, 0, sizeof (type_has));
}

static const struct { const char *name; uint32_t type; }  type_names[] =
{
    { "none",    0x00000000u }, { "storage", 0x01000001u }, { "block",   0x01000000u }, { "serial",  0x02000001u },
    { "char",    0x02000000u }, { "pipe",    0x03000001u }, { "tcp",     0x04000001u }, { "udp",     0x04000002u },
    { "netplay", 0x04000003u }, { "socket",  0x04000000u }
};

int  devhost_type_parse (const char *text, uint32_t *type)
{
    unsigned  k    = 0;
    char     *end  = NULL;
    unsigned long long  v  = 0;

    for (k = 0; k < sizeof (type_names) / sizeof (type_names[0]); k = k + 1)
    {
        if (0 == strcmp (text, type_names[k].name))
        {
            *type  = type_names[k].type;
            return (0);
        }
    }
    if ((text[0] == 0) || (text[0] == '-') || (text[0] == '+'))
    {
        return (-1);
    }
    v  = strtoull (text, &end, 0);
    if ((*end != 0) || (v > 0xFFFFFFFFull))
    {
        return (-1);
    }
    *type  = (uint32_t) v;
    return (0);
}

// v32dev.py's describe_type: "storage (block kind 1)", or "block kind 5" for a type with no name
void  devhost_type_text (uint32_t type, char *out, size_t len)
{
    static const char  *cls_names[5]  = { "none", "block", "char", "pipe", "socket" };
    unsigned    k      = 0;
    uint32_t    cls    = type >> 24;
    char        cn[24];

    if (cls < 5)  snprintf (cn, sizeof (cn), "%s", cls_names[cls]);
    else          snprintf (cn, sizeof (cn), "class %u", cls);
    for (k = 0; k < sizeof (type_names) / sizeof (type_names[0]); k = k + 1)
    {
        if (type_names[k].type == type)
        {
            snprintf (out, len, "%s (%s kind %u)", type_names[k].name, cn, type & 0xFFFFFF);
            return;
        }
    }
    snprintf (out, len, "%s kind %u", cn, type & 0xFFFFFF);
}

uint8_t  devhost_configured (void)
{
    int  ch  = 0;

    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        if (dh[ch].kind != 0)  return (TRUE);
    }
    return (FALSE);
}

void  devhost_fail (void)
{
    failed  = TRUE;
}

uint8_t  devhost_ok (void)
{
    return (failed == FALSE);
}

uint8_t  devhost_serves (int ch)
{
    return ((ch >= 0) && (ch < DEV_CHANNELS) && (dh[ch].kind != 0) && (dh[ch].running != 0));
}

void  devhost_stdin (uint8_t on)
{
    stdin_ok  = on;
}

int  devhost_types (uint32_t *types)
{
    int  ch = 0, n = 0;

    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        types[ch]  = (dh[ch].kind == 1) ? TYPE_STORAGE : (dh[ch].kind == 2) ? TYPE_SERIAL : 0;
        if (dh[ch].kind != 0)  n = n + 1;
        if (type_has[ch] == TRUE)  types[ch] = type_over[ch];
    }
    return (n);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// start / stop
//
static void  dev_open (dh_t *d, int ch)
{
    struct stat  st;
    uint32_t     desc[4];
    uint32_t     flags  = 0;

    d -> running  = 0;
    d -> cart_session  = memc_word (cp_of (ch) + DEV_CP_SESSION);
    d -> npend = d -> nin = d -> nout = 0;
    d -> received = d -> sent = 0;
    d -> hung_up = d -> hup_req = FALSE;

    if (d -> kind == 1)
    {
        if ((d -> create >= 0) && (0 != stat (d -> path, &st)))
        {
            (void) v32_mkparents (d -> path);
            int  f  = open (d -> path, O_WRONLY | O_CREAT, 0666);

            if ((f < 0) || (0 != ftruncate (f, (off_t) (d -> create * d -> sector_bytes))))
            {
                fprintf (stderr, "[ERROR:DEVHOST] channel %d: cannot create '%s'\n", ch, d -> path);
                failed  = TRUE;
                if (f >= 0)  close (f);
                return;
            }
            close (f);
        }
        d -> fd  = open (d -> path, (d -> readonly == TRUE) ? O_RDONLY : O_RDWR);
        if ((d -> fd < 0) || (0 != fstat (d -> fd, &st)))
        {
            fprintf (stderr, "[ERROR:DEVHOST] channel %d: cannot open '%s'%s\n", ch, d -> path,
                     (strchr (d -> path, ',') != NULL) ? " (the options of a storage SPEC are read from the right: what is not bytes, ro, sector=N or create=N belongs to the file name)" : "");
            failed  = TRUE;
            return;
        }
        d -> sectors  = (uint64_t) st.st_size / d -> sector_bytes;
        flags         = ((d -> readonly == TRUE) ? FL_RO : 0) | ((d -> bytes_mode == TRUE) ? FL_BYTES : 0);
        desc[0]  = d -> sector_words;
        desc[1]  = (d -> sectors > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t) d -> sectors;
        desc[2]  = flags;
        desc[3]  = d -> max_sectors;
        ch_announce (d, ch, TYPE_STORAGE, desc, 4, ST_READY);
    }
    else
    {
        d -> sink  = NULL;
        if (d -> use_stdio == TRUE)
        {
            d -> sink  = stdout;
        }
        if (d -> outfile[0] != 0)
        {
            d -> sink  = v32_fopen_out (d -> outfile, "wb");
            if (d -> sink == NULL)
            {
                fprintf (stderr, "[ERROR:DEVHOST] channel %d: cannot write '%s'\n", ch, d -> outfile);
                failed  = TRUE;
                return;
            }
        }
        if ((d -> tcp_port != 0) && (tcp_open (d, ch) != 0))
        {
            failed  = TRUE;
            if ((d -> sink != NULL) && (d -> sink != stdout))  fclose (d -> sink);
            d -> sink  = NULL;
            return;
        }
        load_infile (d);
        ch_announce (d, ch, TYPE_SERIAL, NULL, 0, ST_READY);
    }
    d -> running  = 1;
}

void  devhost_start (void)
{
    int  ch  = 0;

    failed  = FALSE;
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        if (dh[ch].kind != 0)
        {
            dev_open (dh + ch, ch);
            if (dh[ch].running != 0)
            {
                DPRINTF(verbose, "[DEVHOST] channel %d: %s\n", ch, dh[ch].spec);
            }
        }
    }
}

static void  ch_close (int ch)
{
    dh_t  *d  = dh + ch;

    if (d -> running != 0)
    {
        ch_withdraw (ch);
    }
    d -> running  = 0;
    if ((d -> kind != 0) && (d -> fd >= 0))             // an unused channel has no descriptor (fd 0 would be standard input)
    {
        close (d -> fd);
        d -> fd  = -1;
    }
    if ((d -> sink != NULL) && (d -> sink != stdout))
    {
        fclose (d -> sink);
    }
    d -> sink  = NULL;
    tcp_close (d);
    out_clear (d);
}

void  devhost_stop (void)
{
    int  ch  = 0;

    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        ch_close (ch);
    }
}

void  devhost_resync (void)
{
    int  ch  = 0;

    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        if (dh[ch].running != 0)
        {
            dh[ch].cart_session  = memc_word (cp_of (ch) + DEV_CP_SESSION);
            dh[ch].npend         = 0;
            out_clear (dh + ch);
        }
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// work
//
static int  poll_one (int ch)
{
    dh_t  *d  = dh + ch;

    if (d -> running == 0)
    {
        return (0);
    }
    return ((d -> kind == 1) ? st_poll (d, ch) : se_poll (d, ch));
}

void  devhost_poll (int ch)
{
    int  rounds  = 0;

    while ((rounds < 1000) && (0 != poll_one (ch)))
    {
        rounds  = rounds + 1;
    }
}

void  devhost_frame (void)
{
    int  ch = 0;

    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        if (dh[ch].running != 0)  ch_beat (ch);
    }
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        devhost_poll (ch);
    }
}

void  devhost_describe (int ch, char *out, size_t len)
{
    dh_t  *d  = dh + ch;

    out[0]  = 0;
    if ((ch < 0) || (ch >= DEV_CHANNELS) || (d -> kind == 0))
    {
        return;
    }
    if (d -> kind == 1)
    {
        snprintf (out, len, "native host: storage '%s'%s%s, sector %u words, %llu sectors, read %u write %u flush %u bad %u%s",
                  d -> path, (d -> readonly == TRUE) ? " ro" : "", (d -> bytes_mode == TRUE) ? " bytes" : "",
                  d -> sector_words, (unsigned long long) d -> sectors, d -> st_read, d -> st_write, d -> st_flush, d -> st_bad,
                  (d -> running != 0) ? "" : " (not running)");
    }
    else
    {
        snprintf (out, len, "native host: serial '%s', %llu words from the program, %llu to it%s%s%s%s",
                  d -> spec, (unsigned long long) d -> received, (unsigned long long) d -> sent,
                  (d -> tcp_port == 0) ? "" : (d -> cfd >= 0) ? ", client connected" : ", waiting for a client",
                  (d -> hung_up == TRUE) ? ", hung up" : "", (d -> bad != 0) ? ", corrupt stream seen" : "",
                  (d -> running != 0) ? "" : " (not running)");
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// 'dev' command: attach, detach and swap devices while the program runs
//
// A channel is given up completely (descriptors, buffers, the configuration) and its words in
// the card are withdrawn: the program sees the host go away (the flags and status go to zero),
// and an attach announces a new session, so a swap looks like a changed medium
//
static void  ch_forget (int ch)
{
    dh_t  *d  = dh + ch;

    ch_close (ch);
    free (d -> pend);
    free (d -> out);
    free (d -> inbox);
    memset (d, 0, sizeof (*d));
    d -> fd   = -1;
    d -> lfd  = -1;
    d -> cfd  = -1;
}

int  devhost_attach (int ch, const char *spec)
{
    char     arg[1100];
    uint8_t  was  = failed;

    if ((ch < 0) || (ch >= DEV_CHANNELS))
    {
        fprintf (stderr, "[ERROR] dev: no channel %d (valid: 0-%d)\n", ch, DEV_CHANNELS - 1);
        return (-1);
    }
    if (dh[ch].kind != 0)
    {
        fprintf (stderr, "[ERROR] dev: channel %d is served already (dev detach %d, or dev swap %d SPEC)\n", ch, ch, ch);
        return (-1);
    }
    snprintf (arg, sizeof (arg), "%d=%s", ch, spec);
    if (devhost_add (arg) != 0)
    {
        ch_forget (ch);
        return (-1);
    }
    if (memc_mailbox () == TRUE)
    {
        failed  = FALSE;
        dev_open (dh + ch, ch);
        if (dh[ch].running == 0)
        {
            ch_forget (ch);
            failed  = was;
            return (-1);
        }
        failed  = was;
        fprintf (stdout, "channel %d: %s\n", ch, dh[ch].spec);
    }
    else
    {
        fprintf (stdout, "channel %d: %s (it starts when the card is a mailbox: %s)\n", ch, dh[ch].spec,
                 (server_on == TRUE) ? "V32DEV_SERVER serves a card that is loaded and has the last 64 KiB free" : "dev format");
    }
    return (0);
}

int  devhost_detach (int ch)
{
    if ((ch < 0) || (ch >= DEV_CHANNELS) || (dh[ch].kind == 0))
    {
        fprintf (stderr, "[ERROR] dev: channel %d has no native device\n", ch);
        return (-1);
    }
    ch_forget (ch);
    fprintf (stdout, "channel %d: detached\n", ch);
    return (0);
}

int  devhost_swap (int ch, const char *spec)
{
    if (devhost_detach (ch) != 0)
    {
        return (-1);
    }
    return (devhost_attach (ch, spec));
}

// 'dev info': the lines `v32dev.py info` prints for a card
void  devhost_info (void)
{
    int       ch  = 0;
    uint32_t  hp  = 0, cp = 0, type = 0;
    char      named[80];

    if (memc_mailbox () == FALSE)
    {
        fprintf (stdout, "the memory card is not a v32dev mailbox (dev format)\n");
        return;
    }
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        hp     = hp_of (ch);
        cp     = cp_of (ch);
        type   = memc_word (hp + DEV_HP_TYPE);
        devhost_type_text (type, named, sizeof (named));
        fprintf (stdout, "channel %d: %s", ch, named);
        fprintf (stdout, ", host %s, program %s, session %u/%u, h2c(head=%u tail=%u) c2h(head=%u tail=%u)%s\n",
                 (memc_word (hp + DEV_HP_FLAGS) & 1) ? "attached" : "absent",
                 (memc_word (cp + DEV_CP_FLAGS) & 1) ? "open" : "closed",
                 memc_word (hp + DEV_HP_SESSION), memc_word (cp + DEV_CP_SESSION),
                 memc_word (hp + DEV_HP_H2C_HEAD), memc_word (cp + DEV_CP_H2C_TAIL),
                 memc_word (cp + DEV_CP_C2H_HEAD), memc_word (hp + DEV_HP_C2H_TAIL),
                 (dh[ch].running != 0) ? " [native]" : "");
    }
}

////////////////////////////////////////////////////////////////////////////////////////
//
// savestates: the native host's own state. It is written after everything else in the state
// file (a file without it, and an older v32sim reading one with it, are both fine). A restore
// puts back the whole mailbox region as it was saved, host-owned part included, and the host's
// queues, counters and session number: what ran on a native host is repeatable, so the program
// and the host continue exactly as they were. A disk image is a file outside the state; the
// restore only warns when its size differs.
//
#define  DH_TAG      0x53544844u            // "DHTS"
#define  DH_VERSION  1u

// the part of a configuration a state depends on: the geometry and mode, not the names of the files
static uint32_t  shape_of (const dh_t *d)
{
    return ((d -> sector_words << 8) | (uint32_t) ((d -> bytes_mode != 0) | ((d -> readonly != 0) << 1) | ((d -> echo != 0) << 2) |
                                                   ((d -> use_stdio != 0) << 3) | ((d -> tcp_port != 0) << 4)));
}

static int  w32 (FILE *f, uint32_t v)  { return (state_wr32 (f, v)); }
static int  w64 (FILE *f, uint64_t v)  { return (state_wr32 (f, (uint32_t) v) || state_wr32 (f, (uint32_t) (v >> 32))); }
static int  wwords (FILE *f, const uint32_t *w, uint32_t n)
{
    uint32_t  k  = 0;

    for (k = 0; k < n; k = k + 1)  { if (w32 (f, w[k]) != 0)  return (-1); }
    return (0);
}
static int  r64 (FILE *f, uint64_t *v)
{
    uint32_t  lo = 0, hi = 0;

    if (state_rd32 (f, &lo) || state_rd32 (f, &hi))  return (-1);
    *v  = (uint64_t) lo | ((uint64_t) hi << 32);
    return (0);
}
static int  rwords (FILE *f, uint32_t **w, uint32_t *n, uint32_t limit)
{
    uint32_t  k = 0;

    if ((state_rd32 (f, n) != 0) || (*n > limit))  return (-1);
    *w  = (uint32_t *) calloc ((size_t) *n + 1, 4);
    if (*w == NULL)  return (-1);
    for (k = 0; k < *n; k = k + 1)  { if (state_rd32 (f, *w + k) != 0)  return (-1); }
    return (0);
}

int  devhost_save (FILE *f)
{
    int       ch = 0;
    uint32_t  k  = 0;
    dh_t     *d  = NULL;

    if ((devhost_configured () == FALSE) || (memc_mailbox () == FALSE))
    {
        return (0);
    }
    if (w32 (f, DH_TAG) || w32 (f, DH_VERSION) || w32 (f, sessions) || w32 (f, stdin_eof))  return (-1);
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        d  = dh + ch;
        if (w32 (f, (uint32_t) d -> kind) || w32 (f, (d -> kind != 0) ? (uint32_t) d -> running : 0))  return (-1);
        if (d -> kind == 0)  continue;
        if (w32 (f, shape_of (d)))  return (-1);                          // what kind of device, not which file
        if (d -> running == 0)  continue;
        if (w32 (f, d -> cart_session) || w32 (f, d -> bad) || w32 (f, d -> warned) ||
            w32 (f, d -> st_read) || w32 (f, d -> st_write) || w32 (f, d -> st_flush) || w32 (f, d -> st_bad) ||
            w32 (f, (uint32_t) d -> hung_up) || w32 (f, (uint32_t) d -> hup_req) ||
            w64 (f, d -> received) || w64 (f, d -> sent) || w64 (f, d -> sectors))  return (-1);
        if (w32 (f, d -> npend) || wwords (f, d -> pend, d -> npend))  return (-1);
        if (w32 (f, d -> nin) || wwords (f, d -> inbox, d -> nin))  return (-1);
        if (w32 (f, d -> nout))  return (-1);
        for (k = 0; k < d -> nout; k = k + 1)
        {
            if (w32 (f, d -> out[k].op) || w32 (f, d -> out[k].n) || wwords (f, d -> out[k].w, d -> out[k].n))  return (-1);
        }
    }
    return (0);
}

// Returns 0: the host's state was read and applied (region = the saved mailbox region, put back whole first);
// 1: the state file has none, or this run serves other devices: nothing was changed; -1: damaged (truncated).
int  devhost_load (FILE *f, const uint32_t *region)
{
    dh_t      snap[DEV_CHANNELS];
    uint32_t  tag = 0, ver = 0, sess = 0, eof = 0, kind = 0, run = 0, len = 0, c = 0, k = 0;
    int       ch = 0, mismatch = 0, rc = -1;
    uint64_t  sectors[DEV_CHANNELS];

    memset (snap, 0, sizeof (snap));
    memset (sectors, 0, sizeof (sectors));
    if (state_rd32 (f, &tag) != 0)  return (1);                                     // end of file: an older state
    if ((tag != DH_TAG) || (state_rd32 (f, &ver) != 0) || (ver != DH_VERSION))  return (1);
    if ((state_rd32 (f, &sess) != 0) || (state_rd32 (f, &eof) != 0))  return (-1);
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        dh_t  *s  = snap + ch;

        if ((state_rd32 (f, &kind) != 0) || (state_rd32 (f, &run) != 0))  goto out;
        s -> kind     = (int) kind;
        s -> running  = (int) run;
        if (kind == 0)
        {
            if (dh[ch].kind != 0)  mismatch = 1;
            continue;
        }
        if (state_rd32 (f, &len) != 0)  goto out;
        if ((dh[ch].kind != (int) kind) || (len != shape_of (dh + ch)) || ((run != 0) != (dh[ch].running != 0)))  mismatch = 1;
        if (run == 0)  continue;
        if (state_rd32 (f, &s -> cart_session) || state_rd32 (f, &s -> bad) || state_rd32 (f, &c))  goto out;
        s -> warned  = (uint8_t) c;
        if (state_rd32 (f, &s -> st_read) || state_rd32 (f, &s -> st_write) || state_rd32 (f, &s -> st_flush) || state_rd32 (f, &s -> st_bad))  goto out;
        if (state_rd32 (f, &c))  goto out;
        s -> hung_up  = (int) c;
        if (state_rd32 (f, &c))  goto out;
        s -> hup_req  = (int) c;
        if (r64 (f, &s -> received) || r64 (f, &s -> sent) || r64 (f, &sectors[ch]))  goto out;
        if (rwords (f, &s -> pend, &s -> npend, 1u << 20))  goto out;
        if (rwords (f, &s -> inbox, &s -> nin, 1u << 26))  goto out;
        s -> cin  = s -> nin;
        if (state_rd32 (f, &s -> nout) || (s -> nout > (1u << 20)))  goto out;
        s -> out  = (msg_t *) calloc ((size_t) s -> nout + 1, sizeof (msg_t));
        s -> cout = s -> nout;
        for (k = 0; k < s -> nout; k = k + 1)
        {
            if (state_rd32 (f, &s -> out[k].op) || rwords (f, &s -> out[k].w, &s -> out[k].n, MSG_MAX))  goto out;
        }
    }
    if (mismatch != 0)
    {
        fprintf (stderr, "[WARNING:DEVHOST] the state was saved with other native devices than these ('dev' shows them): "
                         "the mailbox keeps the present host side\n");
        rc  = 1;
        goto out;
    }
    if (region != NULL)
    {
        memc_region_put (region);                                                    // calls devhost_resync, undone below
    }
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        dh_t  *d = dh + ch, *s = snap + ch;

        if ((d -> kind == 0) || (d -> running == 0))  continue;
        if ((d -> kind == 1) && (sectors[ch] != d -> sectors))
        {
            fprintf (stderr, "[WARNING:DEVHOST] channel %d: '%s' has %llu sectors, the state was saved with %llu: the image is not the same\n",
                     ch, d -> path, (unsigned long long) d -> sectors, (unsigned long long) sectors[ch]);
        }
        free (d -> pend);   d -> pend  = s -> pend;   d -> npend = s -> npend;   d -> cpend = s -> npend;   s -> pend = NULL;
        free (d -> inbox);  d -> inbox = s -> inbox;  d -> nin   = s -> nin;     d -> cin   = s -> cin;     s -> inbox = NULL;
        out_clear (d);
        free (d -> out);    d -> out   = s -> out;    d -> nout  = s -> nout;    d -> cout  = s -> cout;    s -> out = NULL;
        d -> cart_session = s -> cart_session;  d -> bad = s -> bad;  d -> warned = s -> warned;
        d -> st_read = s -> st_read;  d -> st_write = s -> st_write;  d -> st_flush = s -> st_flush;  d -> st_bad = s -> st_bad;
        d -> hung_up = s -> hung_up;  d -> hup_req = s -> hup_req;  d -> received = s -> received;  d -> sent = s -> sent;
    }
    sessions   = sess;
    stdin_eof  = (uint8_t) eof;
    rc         = 0;
out:
    for (ch = 0; ch < DEV_CHANNELS; ch = ch + 1)
    {
        free (snap[ch].pend);  free (snap[ch].inbox);
        for (k = 0; k < snap[ch].nout; k = k + 1)  free (snap[ch].out[k].w);
        free (snap[ch].out);
    }
    return (rc);
}
