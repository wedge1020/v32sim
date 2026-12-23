#include "hostio.h"
#include "portable.h"
#include <fcntl.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#include <poll.h>
#ifndef __EMSCRIPTEN__
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#endif
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

// ---- files ----

int  hostio_open (const char *path, int readonly)  { return (open (path, (readonly ? O_RDONLY : O_RDWR) | O_BINARY)); }
void  hostio_close (int fd)  { close (fd); }

int  hostio_exists (const char *path)
{
    struct stat  st;

    return (stat (path, &st) == 0);
}

int  hostio_create (const char *path, int64_t bytes)
{
    int  rc  = 0;
    int  f   = 0;

    (void) v32_mkparents (path);
    f  = open (path, O_WRONLY | O_CREAT | O_BINARY, 0666);
    if (f < 0)  return (-1);
#ifdef _WIN32
    rc  = _chsize_s (f, bytes);
#else
    rc  = ftruncate (f, (off_t) bytes);
#endif
    close (f);
    return ((rc == 0) ? 0 : -1);
}

#ifdef _WIN32
int64_t  hostio_size (int fd)  { return (_filelengthi64 (fd)); }
int  hostio_sync (int fd)      { return (_commit (fd)); }
int  hostio_read (int fd, void *buf, uint32_t n, int64_t at)
{
    return (((_lseeki64 (fd, at, SEEK_SET) == at) && (_read (fd, buf, n) == (int) n)) ? 0 : -1);
}
int  hostio_write (int fd, const void *buf, uint32_t n, int64_t at)
{
    return (((_lseeki64 (fd, at, SEEK_SET) == at) && (_write (fd, buf, n) == (int) n)) ? 0 : -1);
}
#else
int64_t  hostio_size (int fd)
{
    struct stat  st;

    return ((fstat (fd, &st) == 0) ? (int64_t) st.st_size : -1);
}
int  hostio_sync (int fd)      { return (fsync (fd)); }
int  hostio_read (int fd, void *buf, uint32_t n, int64_t at)
{
    return ((pread (fd, buf, n, (off_t) at) == (ssize_t) n) ? 0 : -1);
}
int  hostio_write (int fd, const void *buf, uint32_t n, int64_t at)
{
    return ((pwrite (fd, buf, n, (off_t) at) == (ssize_t) n) ? 0 : -1);
}
#endif

// ---- standard input ----

int  hostio_stdin (void *buf, int n)
{
#if defined (_WIN32) || defined (__EMSCRIPTEN__)
    (void) buf;                                          // a Windows program with a window has none; nor has a web page
    (void) n;
    return (0);
#else
    struct pollfd  p  = { 0, POLLIN, 0 };

    if (poll (&p, 1, 0) <= 0)  return (0);
    n  = (int) read (0, buf, (size_t) n);
    return ((n <= 0) ? -1 : n);
#endif
}

// ---- sockets ----

#ifdef __EMSCRIPTEN__
int  hostio_listen (int port)                        { (void) port;  return (-1); }
int  hostio_accept (int s)                           { (void) s;  return (-1); }
int  hostio_send   (int s, const void *b, int n)     { (void) s; (void) b; (void) n;  return (-1); }
int  hostio_recv   (int s, void *b, int n)           { (void) s; (void) b; (void) n;  return (-1); }
void  hostio_hangup (int s)                          { (void) s; }
#else

#ifdef _WIN32
#define later()  (WSAGetLastError () == WSAEWOULDBLOCK)
static int  no_wait (int s)  { u_long  on = 1;  return (ioctlsocket ((SOCKET) s, FIONBIO, &on)); }
void  hostio_hangup (int s)  { closesocket ((SOCKET) s); }
#else
#define later()  ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == EINTR))
static int  no_wait (int s)
{
    int  fl  = fcntl (s, F_GETFL, 0);

    return ((fl < 0) ? -1 : fcntl (s, F_SETFL, fl | O_NONBLOCK));
}
void  hostio_hangup (int s)  { close (s); }
#endif

int  hostio_listen (int port)
{
    struct sockaddr_in  a;
    int                 one  = 1;
    int                 s    = 0;

#ifdef _WIN32
    static WSADATA  wsa;

    if ((wsa.wVersion == 0) && (WSAStartup (MAKEWORD (2, 2), &wsa) != 0))  return (-1);
#endif
    s  = (int) socket (AF_INET, SOCK_STREAM, 0);
    if (s < 0)  return (-1);
#ifndef _WIN32                                           // (there it would let two programs share the port)
    (void) setsockopt (s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof (one));
#endif
    (void) one;
    memset (&a, 0, sizeof (a));
    a.sin_family       = AF_INET;
    a.sin_port         = htons ((unsigned short) port);
    a.sin_addr.s_addr  = htonl (INADDR_LOOPBACK);
    if ((bind (s, (struct sockaddr *) &a, sizeof (a)) != 0) || (listen (s, 2) != 0) || (no_wait (s) != 0))
    {
        hostio_hangup (s);
        return (-1);
    }
    return (s);
}

int  hostio_accept (int s)
{
    int  one  = 1;
    int  c    = (int) accept (s, NULL, NULL);

    if (c < 0)  return (-1);
    if (no_wait (c) != 0)
    {
        hostio_hangup (c);
        return (-1);
    }
    (void) setsockopt (c, IPPROTO_TCP, TCP_NODELAY, (const char *) &one, sizeof (one));
#ifdef SO_NOSIGPIPE
    (void) setsockopt (c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
#endif
    return (c);
}

int  hostio_send (int s, const void *buf, int n)
{
    n  = (int) send (s, buf, (size_t) n, MSG_NOSIGNAL);
    return ((n > 0) ? n : ((n < 0) && later ()) ? 0 : -1);
}

int  hostio_recv (int s, void *buf, int n)
{
    n  = (int) recv (s, buf, (size_t) n, 0);
    return ((n > 0) ? n : ((n < 0) && later ()) ? 0 : -1);
}
#endif
