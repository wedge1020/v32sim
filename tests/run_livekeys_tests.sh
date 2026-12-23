#!/bin/bash
# The live keyboard (devices/livekeys.c) against the keyboard database: the v32io project's test of the DesktopEmulator's
# v32kbd, for 29 layouts, with our code in place of the emulator's. Needs libxkbcommon and its data.
#   tests/run_livekeys_tests.sh V32IO_PROJECT [layout ...]
set -eu
T=$(cd "$(dirname "$0")" && pwd); S=$T/..; IO=$(cd "$1" && pwd); shift
W=${WORK:-$(mktemp -d)}
# the font's characters come from kbd.c itself; its other functions are the harness's
sed -n '/^int  v32io_bios_code/,/^}/p' "$S/devices/kbd.c" > "$W/bios_code.inc"
printf '#include "defines.h"\n#include "biosfont.h"\n#include "bios_code.inc"\n' > "$W/bios_code.c"
${CC:-cc} -w --std=gnu18 -funsigned-char -I"$S/inc" -I"$S/core" -I"$W" -o "$W/livekeys" "$T/livekeys_harness.c" "$S/devices/livekeys.c" "$W/bios_code.c"
COMPUTERSOFTWARE=- SDL2_INCLUDE=- python3 -I - "$IO/tests/v32io/emulator_layout_test.py" "$W/livekeys" "$@" <<'P'
import importlib.util, sys
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("elt", sys.argv[1])
t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
exe = sys.argv[2]
t.build_harness = lambda *a: exe
sys.argv[1:] = sys.argv[3:]
sys.exit(t.main())
P
