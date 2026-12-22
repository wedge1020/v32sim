#!/bin/sh
# tests/run_audio.sh TOOLS [SEEDS...]: --audio against the console's own sound, sample for sample.
# TOOLS: a tools/oracle/build.sh output directory (assemble, packrom, v32orun).
O=$(cd "${1:?usage: run_audio.sh TOOLS [SEEDS...]}" && pwd); shift; SEEDS=${*:-1 2 3 4 5}
T=$(cd "$(dirname "$0")" && pwd); S=$T/..; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
BIOS=$S/bios/StubBios.v32; fail=0; cd "$W" || exit 1
for s in $SEEDS; do
    python3 "$T/audio/gen.py" $s 600 . && "$O/assemble" a$s.asm -o a$s.vbin >/dev/null && "$O/packrom" a$s.xml -o a$s.v32 >/dev/null || { echo "a$s: build failed"; fail=1; continue; }
    "$O/v32orun" --bios $BIOS --cart a$s.v32 -f 590 --fixed-time -m 0x1000,1100 --audio=ref.raw > ref.txt 2>&1
    "$S/bin/v32sim" -r -B $BIOS --fast --max-frames=590 --dump=1100@0x1000 --audio=sim.wav a$s.v32 > sim.txt 2>&1
    sed -n 's/^ *MEM [0-9A-F]* = \([0-9A-F]*\).*/\1/p' ref.txt > ref.ram
    grep -E '^-?[0-9]+$' sim.txt | tail -n 1100 | while read -r x; do printf '%08X\n' $((x & 0xFFFFFFFF)); done > sim.ram
    n=$(wc -c < ref.raw)
    tail -c +45 sim.wav | head -c "$n" > sim.raw
    if [ "$n" -gt 0 ] && cmp -s ref.raw sim.raw && [ -s ref.ram ] && cmp -s ref.ram sim.ram; then
        echo "a$s: ok ($((n / 2940)) frames)"
    else
        echo "a$s: DIFFERS"; cmp ref.raw sim.raw; cmp ref.ram sim.ram; fail=1
    fi
done
exit $fail
