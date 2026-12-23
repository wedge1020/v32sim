// hostio.h: the files, sockets and standard input of the devices, the only things in devices/ that differ between
// hosts (POSIX, Windows, a web browser). Nothing here waits.
#ifndef V32_HOSTIO_H
#define V32_HOSTIO_H
#include <stdint.h>

int      hostio_open   (const char *path, int readonly);                    // -1: cannot
int      hostio_create (const char *path, int64_t bytes);                   // a file of zeros; its folders too. 0 or -1
int      hostio_exists (const char *path);
int64_t  hostio_size   (int fd);                                            // -1: cannot tell
int      hostio_read   (int fd, void *buf, uint32_t n, int64_t at);         // 0, or -1 if not all of it
int      hostio_write  (int fd, const void *buf, uint32_t n, int64_t at);
int      hostio_sync   (int fd);
void     hostio_close  (int fd);

int      hostio_stdin  (void *buf, int n);                                  // bytes; 0: none now; -1: the end

// TCP on 127.0.0.1 only. Not in a browser: listen fails there
int      hostio_listen (int port);                                          // -1: cannot
int      hostio_accept (int s);                                             // -1: nobody is waiting
int      hostio_send   (int s, const void *buf, int n);                     // bytes; 0: not now; -1: the other end is gone
int      hostio_recv   (int s, void *buf, int n);                           //   the same
void     hostio_hangup (int s);

#endif
