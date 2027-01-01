#!/bin/bash
# Compressed cartridges (docs/PACKED-ROM.md): v32pack gives the same file back, v32sim runs both alike, damaged files are refused.
#   tests/run_pack_tests.sh [CARTRIDGE...]       needs python3 and a C compiler; oggenc or ffmpeg with libvorbis for the Vorbis part (left out without)
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd); cd "$HERE" || exit 2
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; bad=0
ok() { if [ "$1" = 0 ]; then echo "ok    $2"; else echo "FAIL  $2"; bad=1; fi; }
python3 - "$W/parts.v32" <<'PY'
import math, random, struct, sys
random.seed(3)
pal = [random.getrandbits(32) for _ in range(9)]
def tex(w, h): return w, h, struct.pack('<%dI' % (w * h), *[pal[(x // 5 * y // 7) % 9] for y in range(h) for x in range(w)])
def wave(n, a): return b''.join(struct.pack('<2h', int(a * math.sin(i / 9) + random.gauss(0, a / 30)), int(a * math.sin(i / 11))) for i in range(n))
noise = bytes(random.getrandbits(8) for _ in range(4000))
prog, textures = noise + b'\1\0\0\0' * 3000, [tex(97, 61), tex(1, 1), (3, 2, bytes(24))]
sounds = [wave(100000, 9000), struct.pack('<2h', -32768, -32768) + struct.pack('<2h', 32767, -32768) * 700, bytes(40000), wave(1, 5), noise]
v = b'V32-VBIN' + struct.pack('<I', len(prog) // 4) + prog
t = b''.join(b'V32-VTEX' + struct.pack('<2I', w, h) + d for w, h, d in textures); s = b''.join(b'V32-VSND' + struct.pack('<I', len(d) // 4) + d for d in sounds)
open(sys.argv[1], 'wb').write(b'V32-CART' + struct.pack('<2I', 1, 0) + b'parts'.ljust(64, b'\0') + struct.pack('<12I', 1, 0, len(textures), len(sounds), 128, len(v), 128 + len(v), len(t), 128 + len(v) + len(t), len(s), 0, 0) + v + t + s)
PY
P=bin/v32pack
for c in "$W/parts.v32" bios/StubBios.v32 cart/flappy.v32 cart/hello_bitwise.v32 "$@"; do
    $P pack "$c" "$W/p.v32" >/dev/null && $P unpack "$W/p.v32" "$W/u.v32" >/dev/null && cmp -s "$c" "$W/u.v32"; ok $? "$(basename "$c"): the same after pack and unpack"
done
kinds="ll qoa"; $P pack "$W/parts.v32" "$W/ll.v32" >/dev/null; $P pack --lossy=qoa --from=0.5 "$W/parts.v32" "$W/qoa.v32" | grep -q 'qoa,'; ok $? "a sound as QOA"
if (cd "$W" && "$HERE/$P" pack --lossy=vorbis parts.v32 vorbis.v32 >/dev/null 2>&1); then kinds="$kinds vorbis"; (cd "$W" && "$HERE/$P" pack --lossy=vorbis --from=0.5 parts.v32 vorbis.v32 | grep -q 'vorbis$'); ok $? "a sound as Vorbis"; fi
$P pack bios/StubBios.v32 "$W/bios.v32" >/dev/null; $P pack cart/flappy.v32 "$W/flappy.v32" >/dev/null
bin/v32sim -r -x -B bios/StubBios.v32 --max-frames=300 --seed=1 --audio="$W/a.wav" --frame-stats="$W/a.csv" cart/flappy.v32 </dev/null >/dev/null 2>&1; a=$?
bin/v32sim -r -x -B "$W/bios.v32"     --max-frames=300 --seed=1 --audio="$W/b.wav" --frame-stats="$W/b.csv" "$W/flappy.v32" </dev/null >/dev/null 2>&1; b=$?
[ $a = $b ] && [ -s "$W/a.csv" ] && cmp -s "$W/a.wav" "$W/b.wav" && cmp -s "$W/a.csv" "$W/b.csv"; ok $? "v32sim: the same sound and load with a compressed cartridge and BIOS"
printf '\001' | dd of="$W/flappy.v32" bs=1 seek=3000 conv=notrunc 2>/dev/null
bin/v32sim -x "$W/flappy.v32" </dev/null >/dev/null 2>"$W/said"; [ $? = 21 ] && grep -q damaged "$W/said"; ok $? "a damaged one is refused, exit status 21"
# with the sanitizers where such a program runs, which is not everywhere that one compiles (an emulated Raspberry Pi: AddressSanitizer stops before main;
# Haiku). Elsewhere without them: wrong data and crashes are still found, a read just outside a buffer may not be
fuzz() { ${CC:-cc} -w -g -O1 "$@" -funsigned-char -Icore -Itools tests/packfuzz.c core/pack.c core/vorbis.c -o "$W/fuzz" -lm 2>/dev/null; }
S="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
printf '#include <stdio.h>\n#include <stdlib.h>\nint table[9] = { 1 };\nint main(void) { int *p = malloc(40); p[9] = table[0]; printf("%%d\\n", p[9]); free(p); return 0; }\n' > "$W/probe.c"
with=
if ${CC:-cc} -w -g -O1 $S "$W/probe.c" -o "$W/probe" 2>/dev/null && [ "$("$W/probe" 2>/dev/null)" = 1 ] && fuzz $S; then with=" (with sanitizers)"; else echo "note: no sanitizers here, the next checks do without"; fi
if [ -n "$with" ] || fuzz; then
    for k in $kinds; do said=$("$W/fuzz" 0 "$W/$k.v32" 2>&1); ok $? "a long sound in any order, $k: ${said##*/}$with"; done
    for k in $kinds; do said=$("$W/fuzz" "${ROUNDS:-1500}" "$W/$k.v32" 2>&1); ok $? "damaged files, $k: $(echo "$said" | tail -1)$with"; done
else ok 1 "tests/packfuzz.c does not compile"; fi
exit $bad
