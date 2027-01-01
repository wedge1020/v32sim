#!/bin/bash
# --tty: Ctrl-\ switches between real time and as fast as possible (tests/tty_speed.py runs v32sim on a pseudo-terminal).
# Needs python3 and a pty; no toolchain (tests/kbd_probe.py writes the cartridges).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SIM=${V32SIM:-$HERE/../bin/v32sim}
W=${WORK:-$(mktemp -d)}; mkdir -p "$W"
python3 -I "$HERE/kbd_probe.py" --bios "$W/bios.vbin" && python3 -I "$HERE/mkcart.py" --bios "$W/bios.vbin" "$W/bios.v32" || exit 2
python3 -I "$HERE/kbd_probe.py" --stall 0 "$W/p.vbin" && python3 -I "$HERE/mkcart.py" "$W/p.vbin" "$W/p.v32" || exit 2
out=$(python3 -I "$HERE/tty_speed.py" "$SIM" "$W/bios.v32" "$W/p.v32" 2>&1) || { echo "  FAIL: tty_speed.py: $out"; exit 1; }
echo "  $out"
fail=0
eval "$(echo "$out" | tr ' ' '\n' | sed 's/=/=/')"
lt() { python3 -I -c "import sys; sys.exit(0 if float(sys.argv[1]) < float(sys.argv[2]) else 1)" "$1" "$2"; }
lt 3.0 "$plain" || { echo "  FAIL: without Ctrl-\\ 240 frames took $plain s, want about 4"; fail=1; }
lt "$fast" "$(python3 -I -c "print(1.5 * ${V32_TIMEOUT_SCALE:-1})")" || { echo "  FAIL: after Ctrl-\\ 240 frames took $fast s, want well under 1.5"; fail=1; }
lt 3.0 "$back"  || { echo "  FAIL: after Ctrl-\\ twice 240 frames took $back s, want about 4"; fail=1; }
[ $fail = 0 ] && echo "tty speed: 3 checks passed"
exit $fail
