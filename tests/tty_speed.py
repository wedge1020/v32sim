#!/usr/bin/env python3
"""tty_speed.py SIM BIOS CART : --tty with a pseudo-terminal: Ctrl-\\ switches between real time and as-fast-as-possible.
Runs the cartridge for 240 frames (4 s in real time) three times and prints the seconds each took:
  plain   no key                      -> about 2 s
  fast    Ctrl-\\ at once              -> well under 1 s
  back    Ctrl-\\ twice (fast, real)   -> about 2 s again
Prints  plain=S fast=S back=S ; exit status 0."""
import os, pty, select, sys, time, fcntl, termios, struct

sim, bios, cart = sys.argv[1:4]

def run(keys, gap=0.05):
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(sim, [sim, "--tty", "--v32kbd=1", "--max-frames=240", "-B", bios, cart])
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
    t0 = time.time()
    time.sleep(0.15)                       # the terminal is in raw mode by now
    for k in keys:
        os.write(fd, k); time.sleep(gap)
    while time.time() - t0 < 10:
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            try:
                if not os.read(fd, 65536): break
            except OSError: break
        done, _ = os.waitpid(pid, os.WNOHANG)
        if done: break
    else:
        os.kill(pid, 9); os.waitpid(pid, 0)
    return time.time() - t0

plain = run([])
fast = run([b"\x1c"])
back = run([b"\x1c", b"\x1c"], 0.0)
print("plain=%.2f fast=%.2f back=%.2f" % (plain, fast, back))
