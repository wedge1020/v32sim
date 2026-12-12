#!/bin/bash
# tests/run_v32trace_continue.sh: --v32trace-continue with a meta `skiptrap LABEL`: past a trap the recorder
# resumes at LABEL at once (no 60-frame hold, no restart from `resume`), so one session records successive
# traps; the same trap three times in a row stops the continuing.  No toolchain needed: the test cartridge
# is encoded by the python block below; the BIOS is the stub.
#
#   tests/run_v32trace_continue.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SIM=${V32SIM:-$HERE/../bin/v32sim}
BIOS=$HERE/../bios/StubBios.v32
W=${WORK:-$(mktemp -d)}; mkdir -p "$W"; trap '[ -z "${WORK:-}" ] && rm -rf "$W"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); }
bad() { fail=$((fail+1)); echo "FAIL: $*"; }
check() { if [ "$2" = "$3" ]; then ok; else bad "$1: got '$2', want '$3'"; fi; }

# the test cartridge: frames count in R1; at frames 30 and 50 it enters _trap (which waits for ever);
# the meta's `skiptrap _skip` label sends it back to the main loop
python3 -I - "$W" <<'PY' || { echo "cannot build the test cartridge"; exit 2; }
import struct, sys
w = sys.argv[1]
OP = dict(WAIT=0x01, JMP=0x02, JF=0x06, MOV=0x13, IADD=0x26, ISUB=0x27)
def ins(op, dst=0, src=0, mode=0, imm=None):
    x = (OP[op] << 26) | (dst << 21) | (src << 17) | (mode << 14)
    if imm is not None: x |= 0x02000000
    return [x, imm] if imm is not None else [x]
B = 0x20000000                              # jump immediates carry the program base
prog  = ins("MOV", dst=1, imm=0)            # _start: R1 = 0
prog += ins("IADD", dst=1, imm=1)          # __frame: R1 += 1
prog += ins("MOV", dst=5, src=1, mode=1)    # R5 = R1
prog += ins("ISUB", dst=5, imm=30)
prog += ins("JF", dst=5, imm=B + 17)        # -> _trap (word 17)
prog += ins("MOV", dst=5, src=1, mode=1)
prog += ins("ISUB", dst=5, imm=50)
prog += ins("JF", dst=5, imm=B + 17)        # -> _trap
prog += ins("WAIT")                         # word 14
prog += ins("JMP", imm=B + 2)              # -> __frame
prog += ins("WAIT")                         # _trap (word 17)
prog += ins("JMP", imm=B + 17)             # jmp _trap
prog += ins("JMP", imm=B + 2)              # _skip (word 20): jmp __frame
words = prog
open(w + "/tc.vbin", "wb").write(b"V32-VBIN" + struct.pack("<I", len(words)) + b"".join(struct.pack("<I", x) for x in words))
open(w + "/tc.labels.txt", "w").write("0x20000000 _start\n0x20000002 __frame\n0x20000011 _trap\n0x20000014 _skip\n")
PY
python3 -I "$HERE/mkcart.py" "$W/tc.vbin" "$W/tc.v32" || { echo "cannot wrap the test cartridge"; exit 2; }
run() {   # run PREFIX COMMANDS EXTRA-ARGS: the test cartridge driven by the commands
    printf '%s' "$2" | "$SIM" -q --fast -x -B "$BIOS" ${3:-} --v32trace="$W/$1" "$W/tc.v32" >"$W/$1.out" 2>"$W/$1.err"
}

# 1. --v32trace-continue with `skiptrap _skip`: both traps (frames 30 and 50) are recorded in one session,
#    the cartridge is continued past twice and never restarted
printf 'format 2\narch test\ntrap _trap\nskiptrap _skip\nresume _start\n' > "$W/tc.v32trace.meta"
run a $'run 80\nquit\n' --v32trace-continue
grep -q '^# V32TRACE-traps 2 cart=tc.v32 fnv1a=[0-9A-F]* restarts=0 continues=2$' "$W/a.traps.txt" && ok || bad "header: $(head -1 "$W/a.traps.txt")"
grep -q '^TRAP n=1 cartframe=[0-9]* count=2 arch=test' "$W/a.traps.txt" && ok || bad "one TRAP line with count=2: $(grep -c '^TRAP' "$W/a.traps.txt") TRAP lines: $(sed -n 2p "$W/a.traps.txt" | cut -c1-100)"
check "two continue events" "$(grep -c 'cartridge continued past the trap (continue [0-9]*)' "$W/a.trace.txt")" "2"
grep -q '^frame [0-9]*: TRAP #1: trap$' "$W/a.trace.txt" && ok || bad "report TRAP line: $(grep -n 'TRAP' "$W/a.trace.txt" | head -2)"
grep -q 'continued past a trap 2 times' "$W/a.trace.txt" && ok || bad "report continues note: $(grep -n 'continued past' "$W/a.trace.txt")"
grep -q 'restarted' "$W/a.trace.txt" && bad "a restart happened under --v32trace-continue" || ok

# 2. without --v32trace-continue the same meta falls back to the restart behaviour: no continues, a restart happens
run b $'run 200\nquit\n'
grep -q '^# V32TRACE-traps 2 cart=tc.v32 fnv1a=[0-9A-F]* restarts=[1-9][0-9]*$' "$W/b.traps.txt" && ok || bad "header without continue: $(head -1 "$W/b.traps.txt")"
grep -q 'continues=' "$W/b.traps.txt" && bad "continues= without --v32trace-continue" || ok
grep -q 'cartridge restarted after the trap' "$W/b.trace.txt" && ok || bad "no restart event: $(grep -n 'restarted' "$W/b.trace.txt" | head -2)"

# 3. --v32trace-continue without a meta `skiptrap`: noted on stderr, restart behaviour as without the option
printf 'format 2\narch test\ntrap _trap\nresume _start\n' > "$W/tc.v32trace.meta"
run c $'run 200\nquit\n' --v32trace-continue
grep -q 'restarts=[1-9][0-9]*$' "$W/c.traps.txt" && ok || bad "no-skiptrap header: $(head -1 "$W/c.traps.txt")"
grep -q 'continues=' "$W/c.traps.txt" && bad "continues= without a skiptrap label" || ok
grep -q 'without a meta .skiptrap' "$W/c.err" && ok || bad "no stderr note: $(cat "$W/c.err")"

# 4. `skiptrap` at the trap label itself: the same trap comes back three times in a row, continuing stops
printf 'format 2\narch test\ntrap _trap\nskiptrap _trap\nresume _start\n' > "$W/tc.v32trace.meta"
run d $'run 40\nquit\n' --v32trace-continue
grep -q 'continues=2$' "$W/d.traps.txt" && ok || bad "give-up header: $(head -1 "$W/d.traps.txt")"
grep -q 'not continuing past it again' "$W/d.trace.txt" && ok || bad "no give-up event: $(grep -n 'continuing' "$W/d.trace.txt")"
grep -q 'not continuing past it again' "$W/d.err" && ok || bad "no give-up note on stderr: $(cat "$W/d.err")"
echo "v32trace continue tests: $pass passed, $fail failed"
[ $fail -eq 0 ]
