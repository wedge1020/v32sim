#!/bin/bash
# Command-line and in-sim help checks that need no toolchain: -b (labels that look like hex, FILE:LINE),
# -L, --help against src/args.c, help topics against the parser, tbreak without an argument,
# command abbreviations, --screenshot-at counting, startup exit statuses.
# tests/kbd_probe.py writes the tiny BIOS and cartridge itself.
#
#   tests/run_cli_tests.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SIM=${V32SIM:-$HERE/../bin/v32sim}
W=${WORK:-$(mktemp -d)}; mkdir -p "$W"
pass=0; fail=0
ok()  { pass=$((pass+1)); }
bad() { fail=$((fail+1)); echo "  FAIL: $1"; }
check() { if [ "$2" = "$3" ]; then ok; else bad "$1: got '$2', want '$3'"; fi; }
has()   { case "$2" in *"$3"*) ok;; *) bad "$1: '$3' not in '$2'";; esac; }
hasnt() { case "$2" in *"$3"*) bad "$1: '$3' in '$2'";; *) ok;; esac; }

python3 -I "$HERE/kbd_probe.py" --bios "$W/bios.vbin" && python3 -I "$HERE/mkcart.py" --bios "$W/bios.vbin" "$W/bios.v32" || exit 2
python3 -I "$HERE/kbd_probe.py" --hlt "$W/h.vbin" && python3 -I "$HERE/mkcart.py" "$W/h.vbin" "$W/h.v32" || exit 2
# labels that are also hex numbers: add = 0x20000000, face = 0x20000001, main = 0x20000002
printf '0x20000000,x.asm,1,add\n0x20000001,x.asm,2,face\n0x20000002,x.asm,3,main\n' > "$W/lab.dbg"

# sim ARGS...: batch run with the label file; stdin is the command list; stdout and stderr together
sim() { timeout 60 "$SIM" --batch -B "$W/bios.v32" --cart-asm-debug="$W/lab.dbg" "$@" "$W/h.v32" 2>&1; }
brk() { { echo break; echo quit; } | sim "$@" | grep '^\[[0-9]'; }

echo "== -b: a label wins over hex, else hex, FILE:LINE as 'break'"
check "-b add (label, also hex)"   "$(brk -b add)"        "[0] 0x20000000 (x.asm:1)"
check "-b face"                    "$(brk -b face)"       "[0] 0x20000001 (x.asm:2)"
check "-b main"                    "$(brk -b main)"       "[0] 0x20000002 (x.asm:3)"
check "-b 0xdead is an address"    "$(brk -b 0xdead)"     "[0] 0x0000DEAD"
check "-b dead without label"      "$(brk -b dead)"       "[0] 0x0000DEAD"
check "-b 20000002 (hex, no 0x)"   "$(brk -b 20000002)"   "[0] 0x20000002 (x.asm:3)"
check "-b 0xadd is an address"     "$(brk -b 0xadd)"      "[0] 0x00000ADD"
check "-b FILE:LINE"               "$(brk -b x.asm:2)"    "[0] 0x20000001 (x.asm:2)"
check "-b twice, same place"       "$(brk -b face -b x.asm:2)" "[0] 0x20000001 (x.asm:2)"
check "-b repeated, in order"      "$(brk -b main -b add | tr '\n' ' ')" "[0] 0x20000002 (x.asm:3) [1] 0x20000000 (x.asm:1) "
out=$({ echo quit; } | sim -b nosuchlabel); st=$?
has   "-b unknown: reported"       "$out" "[ERROR] -b: 'nosuchlabel' is not a known label"
check "-b unknown: not fatal"      "$st" "0"

echo "== -L"
out=$(timeout 20 "$SIM" -L pascal 2>&1 </dev/null); st=$?
check "-L pascal: status"          "$st" "1"
has   "-L pascal: names the modes" "$out" "unknown mode 'pascal' (use C, lua or src)"
for m in C lua src; do
    timeout 20 "$SIM" -L $m --version >/dev/null 2>&1 </dev/null; check "-L $m accepted" "$?" "0"
done

echo "== --help lists every long option of src/args.c"
# an output option without its file name takes the cartridge as its output file: refused, the cartridge untouched
cp "$W/h.v32" "$W/keep.v32"; sum0=$(cksum < "$W/keep.v32")
for o in --frame-stats --frame-log --gpu-trace --spu-trace --profile-out; do
    out=$(timeout 20 "$SIM" -r -q --max-frames=5 -B "$W/bios.v32" $o "$W/keep.v32" 2>&1 </dev/null); st=$?
    check "$o CART: status 1"         "$st" "1"
    has   "$o CART: says why"         "$out" "that is a Vircon32 file"
done
check "the cartridge is unchanged"    "$(cksum < "$W/keep.v32")" "$sum0"
H=$("$SIM" --help)
echo "== --fixed-rng, --host-math (20261223-dev)"
timeout 20 "$SIM" --batch --fixed-rng=5 --host-math -r --fast --max-frames=2 -B "$W/bios.v32" "$W/h.v32" >/dev/null 2>&1 </dev/null; check "accepted" "$?" "0"
for o in $(grep -o '{ "[a-z0-9-]*"' "$HERE/../src/args.c" | tr -d '{ "'); do
    case "$H" in *"--$o"*) ok;; *) bad "--help lacks --$o";; esac
done
for o in quiet stats= stats-skip= stats-top= frame-log= ; do has "--help: --$o" "$H" "--$o"; done
has   "--help: -S is the default"  "$(echo "$H" | grep -e '--bios-start')" "(the default)"
hasnt "--help: typo"               "$H" "addres "
echo "$H" | grep -q -- '--frame-log=FILE      ' && ok || bad "--frame-log has its own line"

echo "== in-sim help against the parser"
run() { { printf '%s\n' "$@"; echo quit; } | timeout 20 "$SIM" --batch -B "$W/bios.v32" 2>&1; }
out=$(run 'help set');             has   "help set: src"        "$out" "asm|src|C|lua"
out=$(run 'set nosuch=1');         has   "set error: source"    "$out" "(color deref errorchk debug profile verbose source mode)"
out=$(run 'help print');           has   "help print: /s"       "$out" "/s    display as string"
out=$(run 'help display');         has   "help display: /s"     "$out" "/s    display as string"
out=$(run 'help break');           has   "help break: FILE:LINE" "$out" "break FILE:LINE | LINE"
out=$(run 'help until');           has   "help until: source"   "$out" "until [LINE | FILE:LINE]"

echo "== tbreak with no argument behaves like break with none"
check "break, none set"            "$(run break | tr '\n' ' ')"  ""
check "tbreak, none set"           "$(run tbreak | tr '\n' ' ')" ""
check "tbreak lists"               "$({ echo 'tbreak 0x20000000'; echo tbreak; echo break; echo quit; } | timeout 20 "$SIM" --batch -B "$W/bios.v32" "$W/h.v32" 2>/dev/null | tr '\n' '|')" "[0] 0x20000000|      (one-shot)|[0] 0x20000000|      (one-shot)|"
out=$(run tbreak); check "tbreak: no error"  "$(echo "$out" | grep -c ERROR)" "0"

echo "== abbreviations: the first command of the table wins"
out=$(run 'help r');   has "r = replace"  "$out" "replace IP:0xADDR"
out=$(run 'help ru');  has "ru = run"     "$out" "run N"
out=$(run 'help s');   has "s = step"     "$out" "Single-step execution of current instruction"
out=$(run 'help w');   has "w = watch"    "$out" "watch[/d] LOCATION OP VALUE"
out=$(run 'help');     has "help lists the letters" "$out" "r replace (run needs ru)"

echo "== --screenshot-at counts cartridge frames (the tiny BIOS hands over at once, the cartridge runs 2 frames)"
rm -f "$W"/s*.png
out=$(timeout 60 "$SIM" --batch -r --fast -B "$W/bios.v32" --screenshot-at=0,1,2 --screenshot-file="$W/s%d.png" "$W/h.v32" 2>&1 </dev/null)
check "frames 0 and 1 written"  "$(ls "$W" | grep -c '^s[0-9]*\.png$')" "2"
has   "frame 2 never reached: warning" "$out" "[WARNING] --screenshot-at: 2 of 3 screenshots taken"
out=$(timeout 60 "$SIM" --batch -r --fast -B "$W/bios.v32" --screenshot-at=0-1 --screenshot-file="$W/t%d.png" "$W/h.v32" 2>&1 </dev/null)
hasnt "all reached: no warning" "$out" "WARNING"
out=$(timeout 60 "$SIM" --batch -r --fast -B "$W/bios.v32" --screenshot-at=0 --screenshot-file="$W/u%d.png" - 2>&1 </dev/null)

echo "== --max-frames waits for --screenshot-at; exit status 0 when every shot was taken (-x)"
rm -f "$W"/m*.png
out=$(timeout 60 "$SIM" --batch -r -q -x --fast -B "$W/bios.v32" --max-frames=1 --screenshot-at=0 --screenshot-file="$W/m%d.png" "$W/h.v32" 2>&1 </dev/null); st=$?
check "max-frames=1 before the shot: shot written" "$(ls "$W" | grep -c '^m0\.png$')" "1"
check "-x, all shots taken: status 0"              "$st" "0"
hasnt "no warning"                                 "$out" "WARNING"
timeout 60 "$SIM" --batch -r -q -x --fast -B "$W/bios.v32" --max-frames=1 "$W/h.v32" >/dev/null 2>&1 </dev/null
check "-x, frame limit, no shots asked: status 2"  "$?" "2"
out=$(timeout 60 "$SIM" --batch -r -q -x --fast -B "$W/bios.v32" --max-frames=1 --screenshot-at=0-1 --screenshot-file="$W/n%d.png" "$W/h.v32" 2>&1 </dev/null); st=$?
check "limit waits for the last shot of a range"   "$(ls "$W" | grep -c '^n[01]\.png$')" "2"
check "range, all taken: status 0"                 "$st" "0"
out=$(timeout 60 "$SIM" --batch -r -q -x --fast -B "$W/bios.v32" --max-frames=1 --screenshot-at=0,5 --screenshot-file="$W/o%d.png" "$W/h.v32" 2>&1 </dev/null); st=$?
has   "HLT before frame 5: warning"                "$out" "[WARNING] --screenshot-at: 1 of 2 screenshots taken"
has   "--help documents the shot/limit rule"       "$("$SIM" --help)" "(or the frame limit with every --screenshot-at shot taken)"

echo "== --expect-reach, --heap (no toolchain: the tiny cartridge, labels add/face/main at 0x20000000-2)"
out=$(sim -r --fast --expect-reach main </dev/null); st=$?
check "--expect-reach: label reached, exit 0"  "$st" "0"
has   "--expect-reach: REACHED line"           "$out" "EXPECT REACHED main frame="
has   "--expect-reach: ip"                     "$out" "ip=0x20000002"
out=$(sim -r --fast --expect-reach nosuch,main </dev/null); st=$?
check "--expect-reach: unknown label, exit 1"  "$st" "1"
has   "--expect-reach: unknown label, message" "$out" "[ERROR] --expect-reach: 'nosuch' is not a known label"
hasnt "--expect-reach: unknown label, nothing ran" "$out" "EXPECT"
printf '0x20000100,x.asm,1,faraway\n' > "$W/far.dbg"
out=$(timeout 60 "$SIM" --batch -r --fast -x -B "$W/bios.v32" --cart-asm-debug="$W/far.dbg" --expect-reach faraway "$W/h.v32" 2>&1 </dev/null); st=$?
check "--expect-reach: label never reached, exit 1 (also with -x)" "$st" "1"
has   "--expect-reach: MISSED line"            "$out" "EXPECT MISSED faraway"
out=$(sim -r --fast --heap </dev/null); st=$?
check "--heap without HEAP_START: exit 0"      "$st" "0"
has   "--heap without HEAP_START: warning"     "$out" "HEAP_START is unknown"
out=$(sim -r --fast --heap=/nonexistent/x.asm </dev/null); st=$?
check "--heap=missing.asm: exit 1"             "$st" "1"
H=$("$SIM" --help)
has   "--help: --heap"                         "$H" "--heap[=PROG.asm]"
has   "--help: --expect-reach"                 "$H" "--expect-reach LABELS"
has   "--help: status 1 names --expect-reach"  "$H" "1 a check failed (expect, until, --expect-reach)"

echo "== output files in folders that do not exist yet are created (20261128-dev); a plain file in the way still fails as before"
O="$W/outdirs"; rm -rf "$O"; mkdir -p "$O"; : > "$O/blk"
osim() { timeout 60 "$SIM" --batch -B "$W/bios.v32" "$@" 2>&1 </dev/null; }
out=$(osim -r --fast --screenshot-at=0 --screenshot-file="$O/shots/a/s%d.png" "$W/h.v32")
check "--screenshot-file: nested folders created"  "$([ -s "$O/shots/a/s0.png" ] && echo yes)" "yes"
out=$(osim -r --fast --screenshot-at=0 --screenshot-file="$O/blk/s%d.png" "$W/h.v32")
has   "--screenshot-file under a plain file: old message" "$out" "[ERROR] screenshot: could not write '$O/blk/s0.png'"
out=$(osim -r --fast --frame-stats="$O/fs/x/fs.csv" --profile-out="$O/pr/y/p.txt" --frame-log="$O/fl/z/f.csv" --gpu-trace="$O/gt/g/g.bin" --spu-trace="$O/st/s/s.bin" "$W/h.v32"); st=$?
check "--frame-stats, --profile-out, --frame-log, --gpu-trace, --spu-trace: status" "$st" "0"
for f in fs/x/fs.csv pr/y/p.txt fl/z/f.csv gt/g/g.bin st/s/s.bin; do check "created $f" "$([ -f "$O/$f" ] && echo yes)" "yes"; done
out=$(osim -r --fast --frame-stats="$O/blk/fs.csv" --profile-out="$O/blk/p" --frame-log="$O/blk/f.csv" "$W/h.v32"); st=$?
has   "--frame-stats under a plain file: old message" "$out" "[ERROR] could not write the frame statistics '$O/blk/fs.csv'"
has   "--profile-out under a plain file: old message" "$out" "[ERROR] could not write the profile '$O/blk/p'"
has   "--frame-log under a plain file: old message"   "$out" "[ERROR] could not write the frame log '$O/blk/f.csv'"
check "plain file in the way: status unchanged" "$st" "0"
out=$(run "console $O/cmd/c/screen.txt" "save $O/cmd/s/state.bin" "stats save $O/cmd/t/stats.csv" "screenshot $O/cmd/p/x.png")
for f in c/screen.txt s/state.bin t/stats.csv p/x.png; do check "command output cmd/$f" "$([ -f "$O/cmd/$f" ] && echo yes)" "yes"; done
out=$(run "console $O/blk/screen.txt" "save $O/blk/state.bin" "stats save $O/blk/stats.csv" "screenshot $O/blk/x.png")
has   "console FILE under a plain file: old message"    "$out" "[ERROR] console: could not write '$O/blk/screen.txt'"
has   "save FILE under a plain file: old message"       "$out" "[ERROR] save: could not write '$O/blk/state.bin'"
has   "stats save under a plain file: old message"      "$out" "[ERROR] stats save: could not write '$O/blk/stats.csv'"
has   "screenshot FILE under a plain file: old message" "$out" "[ERROR] screenshot: could not write '$O/blk/x.png'"
# --v32trace (the report files), --v32dev-host (a storage file with create=, a serial out=)
cp "$W/h.v32" "$O/tr.v32"; printf 'format 2\narch test\ntrap _trap\n' > "$O/tr.v32trace.meta"; printf '0x20000000 _trap\n' > "$O/tr.labels.txt"
printf 'run 2\nquit\n' | timeout 60 "$SIM" --batch -q --fast -x -B "$W/bios.v32" --v32trace="$O/vt/a/pre" "$O/tr.v32" >/dev/null 2>&1
for f in traps blocks trace; do check "--v32trace: vt/a/pre.$f.txt" "$([ -f "$O/vt/a/pre.$f.txt" ] && echo yes)" "yes"; done
printf 'run 2\nquit\n' | timeout 60 "$SIM" --batch -q --fast -x -B "$W/bios.v32" --v32trace="$O/blk/pre" "$O/tr.v32" >/dev/null 2>&1
check "--v32trace under a plain file: still a plain file" "$([ -f "$O/blk" ] && [ ! -d "$O/blk" ] && echo yes)" "yes"
{ printf 'V32-MEMC'; dd if=/dev/zero bs=1024 count=1024 2>/dev/null; } > "$O/card.bin"
out=$(osim --fast -q -M "$O/card.bin" --v32dev-host=0=storage:"$O/dev/d/disk.img",create=4 "$W/h.v32"); st=$?
check "storage create=: nested folder created" "$([ -f "$O/dev/d/disk.img" ] && echo yes)" "yes"
out=$(osim --fast -q -M "$O/card.bin" --v32dev-host=1=serial:echo,out="$O/dev/o/ser.bin" "$W/h.v32")
check "serial out=: nested folder created"     "$([ -f "$O/dev/o/ser.bin" ] && echo yes)" "yes"
out=$(osim --fast -q -M "$O/card.bin" --v32dev-host=0=storage:"$O/blk/disk.img",create=4 "$W/h.v32"); st=$?
has   "storage create= under a plain file: old message" "$out" "[ERROR:DEVHOST] channel 0: cannot create '$O/blk/disk.img'"
check "storage create= under a plain file: status 1"    "$st" "1"
out=$(osim --fast -q -M "$O/card.bin" --v32dev-host=1=serial:echo,out="$O/blk/ser.bin" "$W/h.v32"); st=$?
has   "serial out= under a plain file: old message"     "$out" "[ERROR:DEVHOST] channel 1: cannot write '$O/blk/ser.bin'"
check "serial out= under a plain file: status 1"        "$st" "1"

echo "== next over a CALL stops at the return once, not at every later pass (20261203-dev)"
# loop: CALL sub (2 words), WAIT, JMP loop (2 words); sub: RET
python3 -I -c 'import struct,sys
w=[0x0E000000,0x20000005,0x04000000,0x0A000000,0x20000000,0x10000000]
open(sys.argv[1],"wb").write(b"V32-VBIN"+struct.pack("<I",len(w))+b"".join(struct.pack("<I",x) for x in w))' "$W/nx.vbin" \
  && python3 -I "$HERE/mkcart.py" "$W/nx.vbin" "$W/nx.v32" || exit 2
printf '0x20000000,nx.asm,1,loop\n0x20000002,nx.asm,2\n0x20000003,nx.asm,3\n0x20000005,nx.asm,4,sub\n' > "$W/nx.dbg"
nsim() { timeout 60 "$SIM" --batch -B "$W/bios.v32" --cart-asm-debug="$W/nx.dbg" "$W/nx.v32" 2>&1; }
out=$(printf 'break loop\ncontinue\nnext\nprint IP\ncontinue\nprint IP\ncontinue\nprint IP\nquit\n' | nsim)
check "next, then continue twice: only the breakpoint stops" "$(echo "$out" | grep '^IP' | tr '\n' ' ')" "IP: 0x20000002 IP: 0x20000000 IP: 0x20000000 "
out=$(printf 'break loop\nbreak sub\ncontinue\nnext\nprint IP\nunbreak 1\ncontinue\nprint IP\ncontinue\nprint IP\nquit\n' | nsim)
check "next cut short by a breakpoint inside the call is forgotten" "$(echo "$out" | grep '^IP' | tr '\n' ' ')" "IP: 0x20000005 IP: 0x20000000 IP: 0x20000000 "
out=$(printf 'break 0x20000005\nquit\n' | nsim)
has "break 0xADDR says which line it is (20261203-dev)" "$out" "[break] 0x20000005 (nx.asm:4 in sub)"

echo "== -e stops before a failing instruction also without the -v trace (20261203-dev)"
# MOV R1, 0 (2 words); IDIV R2, R1 (division by zero); HLT
python3 -I -c 'import struct,sys
w=[0x4E200000,0x00000000,0xA4420000,0x00000000]
open(sys.argv[1],"wb").write(b"V32-VBIN"+struct.pack("<I",len(w))+b"".join(struct.pack("<I",x) for x in w))' "$W/dz.vbin" \
  && python3 -I "$HERE/mkcart.py" "$W/dz.vbin" "$W/dz.v32" || exit 2
out=$(printf 'continue\nprint IP\nstep\nprint IP\nquit\n' | timeout 60 "$SIM" --batch -e -B "$W/bios.v32" "$W/dz.v32" 2>&1)
has   "-e: a continue stops with a message"           "$out" "[errorchk] the next instruction would raise a CPU error"
check "-e: stopped before the IDIV, then the step fails" "$(echo "$out" | grep '^IP' | tr '\n' ' ')" "IP: 0x20000002 IP: 0x10000000 "
# 'ignore' at that stop skips the IDIV: no error (with -x, exit 3 before 20261203-dev).
# Not --batch: the bug came from the prompt's error mark, which batch mode does not draw.
printf 'continue\nignore\nquit\n' | timeout 60 "$SIM" -e -x -B "$W/bios.v32" "$W/dz.v32" >/dev/null 2>&1
check "-e: ignore skips the failing instruction (no CPU error)" "$?" "0"

echo "== -L lua: only /B and /s read a word as a boxed Lua value (20261205-dev)"
# HLT, then data words: 0x7FFFFFFF has the bits of a boxed ROM string that points past the ROM; nil
python3 -I -c 'import struct,sys
w=[0x00000000,0x7FFFFFFF,0xFFC00000]
open(sys.argv[1],"wb").write(b"V32-VBIN"+struct.pack("<I",len(w))+b"".join(struct.pack("<I",x) for x in w))' "$W/lw.vbin" \
  && python3 -I "$HERE/mkcart.py" "$W/lw.vbin" "$W/lw.v32" || exit 2
luad() { printf '%s\nquit\n' "$1" | timeout 60 "$SIM" --batch -L lua -B "$W/bios.v32" "$W/lw.v32" 2>&1; }
has   "print: a word that looks like a bad string"  "$(luad 'print 0x20000001')"   "0x7FFFFFFF"
hasnt "print: ... is not an invalid address"  "$(luad 'print 0x20000001')"   "invalid"
has   "print/B: nil is still read as a Lua value"  "$(luad 'print/B 0x20000002')" "nil"

echo "== --dump is repeatable; with -r a -C file waits on run N like the prompt (20261213-dev)"
python3 -I "$HERE/kbd_probe.py" "$W/fc.vbin" && python3 -I "$HERE/mkcart.py" "$W/fc.vbin" "$W/fc.v32" || exit 2
# fc.v32 counts frames at RAM[0xFF] (one WAIT per frame); RAM[0x100] stays 0 with no v32kbd
out=$(timeout 60 "$SIM" --batch -r -x --max-frames=12 -B "$W/bios.v32" --dump=1@0xFF --dump=1@0x100 --dump=1@0xFF "$W/fc.v32" 2>/dev/null </dev/null | tr '\n' ' ')
check "--dump given three times prints three dumps in order" "$out" "11 0 11 "
timeout 60 "$SIM" --batch -r -x --max-frames=12 -B "$W/bios.v32" --dump=1@0xFF "$W/fc.v32" >/dev/null 2>&1 </dev/null
check "one --dump: exit status unchanged (2 at -x)" "$?" "2"
printf 'run 10\nx/d 0xFF\nrun 5\nx/d 0xFF\nquit\n' > "$W/fc.cmd"
a=$(timeout 60 "$SIM" --batch -r -C "$W/fc.cmd" -B "$W/bios.v32" "$W/fc.v32" 2>&1 </dev/null | grep '/d:' | tr '\n' ' ')
b=$(timeout 60 "$SIM" --batch -C "$W/fc.cmd" -B "$W/bios.v32" "$W/fc.v32" 2>&1 </dev/null | grep '/d:' | tr '\n' ' ')
check "-r -C: run 10 / x / run 5 / x waits like the prompt" "$a" "$b"
hasnt "-r -C: the second x is not at the frame of the first" "$a" "$(echo "$a" | cut -d' ' -f2) 0x000000FF/d: $(echo "$a" | cut -d' ' -f2)"
printf 'run 3\nbreak 0x2000000B\ncontinue\nx/d 0xFF\nquit\n' > "$W/fc2.cmd"
a=$(timeout 60 "$SIM" --batch -r -C "$W/fc2.cmd" -B "$W/bios.v32" "$W/fc.v32" 2>&1 </dev/null | grep '/d:')
b=$(timeout 60 "$SIM" --batch -C "$W/fc2.cmd" -B "$W/bios.v32" "$W/fc.v32" 2>&1 </dev/null | grep '/d:')
check "-r -C: a break after run 3 is set after the 3 frames" "$a" "$b"
check "-r -C: ... and stops at frame 3" "$a" "0x000000FF/d: 3"

echo "== startup exit statuses"
echo hello > "$W/junk.v32"
timeout 20 "$SIM" --batch -B "$W/nosuchfile" "$W/h.v32" >/dev/null 2>&1 </dev/null; check "missing BIOS: 11"    "$?" "11"
timeout 20 "$SIM" --batch -B "$W/junk.v32"   "$W/h.v32" >/dev/null 2>&1 </dev/null; check "not a V32 file: 21" "$?" "21"
timeout 20 "$SIM" --bogus >/dev/null 2>&1 </dev/null;                                  check "bad option: 1"      "$?" "1"
timeout 20 "$SIM" --halt-status=0 >/dev/null 2>&1 </dev/null;                          check "bad value: 1"       "$?" "1"
timeout 20 "$SIM" --batch -C "$W/nosuchcmds" -B "$W/bios.v32" "$W/h.v32" >/dev/null 2>&1 </dev/null; check "-C unreadable: 1" "$?" "1"
H=$("$SIM" --help)
has "--help lists 11 / 12 / 21"   "$H" "11 a file cannot be opened, 12 not read, 21 not a V32 file"

echo "cli tests: $pass passed, $fail failed"
[ $fail -eq 0 ]
