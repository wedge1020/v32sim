#!/usr/bin/env python3
"""tty_speed.py SIM BIOS CART : --tty with a pseudo-terminal: Ctrl-\\ switches between real time and as-fast-as-possible.
Runs the cartridge for 240 frames (4 s in real time) three times and prints the seconds each took:
  plain   no key                      -> about 4 s
  fast    Ctrl-\\ at once              -> well under 1 s
  back    Ctrl-\\ twice (fast, real)   -> about 4 s again
The time starts when the program has the terminal. V32_TIMEOUT_SCALE=N: limits N times longer.
Prints  plain=S fast=S back=S ; exit status 0."""
import os, pty, select, sys, time, fcntl, termios, struct

sim, bios, cart = sys.argv[1:4]

SCALE = float(os.environ.get("V32_TIMEOUT_SCALE", "1"))       # an emulated guest is that much slower

def drain(fd, wait):
    """Read what the program writes, for at most `wait` seconds. False: it has closed the terminal."""
    if select.select([fd], [], [], wait)[0]:
        try: return bool(os.read(fd, 65536))
        except OSError: return False                # EIO: how some systems say it
    return True

def wait_raw(fd):
    """Until the program has made the terminal raw: before that, Ctrl-\\ is the terminal's quit key and kills it."""
    end = time.time() + 30 * SCALE
    while time.time() < end:
        try: lflag = termios.tcgetattr(fd)[3]
        except termios.error:                       # a system that does not tell on this side of the terminal
            time.sleep(1 * SCALE); return
        if not lflag & termios.ISIG: return
        if not drain(fd, 0.01): break
    sys.exit("v32sim did not make the terminal raw")

def run(keys, gap=0.05):
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(sim, [sim, "--tty", "--v32kbd=1", "--max-frames=240", "-B", bios, cart])
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
    wait_raw(fd)
    t0 = time.time()
    for k in keys:
        os.write(fd, k); time.sleep(gap)
    is_open = True
    while True:
        if is_open: is_open = drain(fd, 0.05)
        else: time.sleep(0.01)
        done, status = os.waitpid(pid, os.WNOHANG)
        if done: break
        if time.time() - t0 > 20 * SCALE:
            os.kill(pid, 9); os.waitpid(pid, 0)
            sys.exit("v32sim did not end")
    t = time.time() - t0
    os.close(fd)
    if status != 0:                                 # ended early is not fast
        sys.exit("v32sim ended with %s" % ("signal %d" % os.WTERMSIG(status) if os.WIFSIGNALED(status) else "status %d" % os.WEXITSTATUS(status)))
    return t

plain = run([])
fast = run([b"\x1c"])
back = run([b"\x1c", b"\x1c"], 0.0)
print("plain=%.2f fast=%.2f back=%.2f" % (plain, fast, back))
