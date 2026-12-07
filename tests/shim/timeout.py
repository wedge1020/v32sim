# the python half of tests/shim/timeout: timeout.py SECONDS COMMAND [ARG]...
import os
import subprocess
import sys

if len(sys.argv) < 3:
    sys.stderr.write("usage: timeout SECONDS COMMAND [ARG]...\n")
    sys.exit(125)
try:
    secs = float(sys.argv[1].rstrip("s"))
except ValueError:
    sys.stderr.write("timeout: invalid time interval '%s'\n" % sys.argv[1])
    sys.exit(125)
try:    # V32_TIMEOUT_SCALE=10: every limit ten times longer (an emulated guest is that much slower)
    secs *= float(os.environ.get("V32_TIMEOUT_SCALE", "1"))
except ValueError:
    pass
try:
    child = subprocess.Popen(sys.argv[2:])
except OSError as e:
    sys.stderr.write("timeout: failed to run command '%s': %s\n" % (sys.argv[2], e.strerror))
    sys.exit(127 if e.errno == 2 else 126)
try:
    rc = child.wait(timeout=secs)
except subprocess.TimeoutExpired:
    child.kill()
    child.wait()
    sys.exit(124)
sys.exit(rc if rc >= 0 else 128 - rc)
