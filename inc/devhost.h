#ifndef  _DEVHOST_H
#define  _DEVHOST_H

////////////////////////////////////////////////////////////////////////////////////////
//
// devhost.h: a native, in-process v32dev host (storage and serial devices)
//
// --v32dev-host=N=SPEC serves channel N of the memory card's v32dev mailbox from inside
// the simulator, with the behaviour of tools/v32dev.py of the v32io project (the
// reference): the same specs, descriptors, opcodes, status codes and ring rules. The
// host works directly on the card's memory, so it needs no file round trip and, with
// --v32dev-doorbell, answers a ring at once and without any wall clock: runs are
// repeatable. The card's file still receives everything the program writes.
//
//   SPEC   storage:FILE[,bytes][,ro][,sector=N][,create=SECTORS]     (options are read from the right: FILE may hold commas)
//          serial:stdio | serial:echo[,hup=N] | serial:tcp=PORT      (PORT on 127.0.0.1 only; one client at a time)
//          serial: also takes, in any combination (v32sim extensions):
//                  in=FILE (fed to the program at start and at every reopen of the channel),
//                  out=FILE (low 8 bits of what the program writes), hangup (hang up once
//                  all the input has been delivered)
//          serial:host: the program the devices are part of has the other end (devhost_host_put, devhost_host_get): the
//                  terminal of v32emu's web page
//
// The same specs come from the environment, as for the DesktopEmulator's built-in v32dev server of the v32io project:
// V32DEV_SERVER (anything but 0: the "server" mode, in which the card's mailbox lives in memory only and nothing of it is
// ever written to the card file, on any card whose last 64 KiB are free) and V32DEV_CH0..V32DEV_CH3 (a SPEC each; the
// option --v32dev-host=N=SPEC wins over the variable of its channel).
//
////////////////////////////////////////////////////////////////////////////////////////

int       devhost_add         (const char *);              // --v32dev-host=N=SPEC; 0 = accepted
void      devhost_env         (void);                      // V32DEV_SERVER and V32DEV_CH0..3 (after the options are read)
uint8_t   devhost_server      (void);                      // V32DEV_SERVER is on: the mailbox stays out of the card file
uint8_t   devhost_strict      (void);                      // --v32dev-host asked and not the server: a card that cannot be served is an error
void      devhost_type_set    (int, uint32_t);             // the next format types channel N as this (as v32dev.py format --chN)
void      devhost_type_clear  (void);
int       devhost_type_parse  (const char *, uint32_t *);  // a type name (none storage block serial char pipe tcp udp netplay socket) or a number
void      devhost_type_text   (uint32_t, char *, size_t);  // v32dev.py's describe_type
uint8_t   devhost_configured  (void);                      // some channel was asked for
uint8_t   devhost_ok          (void);                      // ...and all of them are being served
uint8_t   devhost_serves      (int);                       // is channel N served natively?
void      devhost_stdin       (uint8_t);                   // may serial:stdio read standard input?
int       devhost_types       (uint32_t *);                // channel types for formatting; returns how many are served
void      devhost_start       (void);                      // the mailbox is live: open the devices and announce them
void      devhost_fail        (void);                      // formatting the card failed
void      devhost_stop        (void);                      // withdraw, close
void      devhost_resync      (void);                      // card memory was replaced (savestate load)
void      devhost_frame       (void);                      // frame boundary: heartbeat and work for every channel
void      devhost_poll        (int);                       // work for one channel (a doorbell ring)
void      devhost_describe    (int, char *, size_t);       // one line for the 'mailbox' command
int       devhost_attach      (int, const char *);         // 'dev attach N SPEC' (while running); 0 = served
int       devhost_detach      (int);                       // 'dev detach N'
int       devhost_swap        (int, const char *);         // 'dev swap N SPEC'
void      devhost_info        (void);                      // 'dev info': one line per channel, as v32dev.py info
const char *devhost_error     (void);                      // the last error, also printed to stderr
void      devhost_server_set  (uint8_t);                   // as V32DEV_SERVER does
int       devhost_host_put    (int, const uint8_t *, int); // serial:host, a program's own end of channel N: bytes for the cartridge; how many it took
int       devhost_host_get    (int, uint8_t *, int);       //   and from it
int       devhost_save        (FILE *);                    // the host's state, at the end of a state file
int       devhost_load        (FILE *, const uint32_t *);  // 0 applied, 1 none / other devices, -1 damaged
extern uint8_t   devhost_force;                                   // --v32dev-host-force: format a card with other data in its mailbox region

#endif
