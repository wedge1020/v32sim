#!/usr/bin/env python3
# gen.py SEED FRAMES DIR: random sounds and a program that drives the SPU ports with random
# writes each frame, then logs every channel's state and position to RAM from 0x1000.
import random, struct, sys, os
seed, frames, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
R = random.Random(seed)
SOUNDS = 6
for k in range(SOUNDS):
    n = R.choice([1, 7, 300, 800, 5000, 40000])
    with open(os.path.join(out, 'a%d_%d.vsnd' % (seed, k)), 'wb') as f:
        f.write(b'V32-VSND' + struct.pack('<I', n))
        f.write(b''.join(struct.pack('<I', R.getrandbits(32)) for _ in range(n)))
asm = []
def port(name, v):
    asm.append('MOV R0, %s\nOUT %s, R0' % (v, name))
def real(lo, hi):
    return '%.6f' % R.uniform(lo, hi)
def pick(hi):
    return R.choice([-2, -1, 0, 1, 7, hi - 1, hi, R.randrange(-5, hi + 5)])
log = 0x1000
for frame in range(frames):
    for _ in range(R.randrange(0, 9)):
        op = R.randrange(16)
        if   op == 0: port('SPU_SelectedSound', R.randrange(-2, SOUNDS + 1))
        elif op == 1: port('SPU_SelectedChannel', R.choice([0, 1, 2, 3, 15, 16, -1]))
        elif op == 2: port('SPU_ChannelAssignedSound', R.randrange(-2, SOUNDS + 1))
        elif op == 3: port('SPU_ChannelVolume', R.choice(['0.0', '1.0', real(-1, 3), real(0, 9)]))
        elif op == 4: port('SPU_ChannelSpeed', R.choice(['0.0', '1.0', real(0, 3), real(-1, 200)]))
        elif op == 5: port('SPU_GlobalVolume', R.choice(['1.0', real(-1, 3)]))
        elif op == 6: port('SPU_ChannelLoopEnabled', R.randrange(2))
        elif op == 7: port('SPU_ChannelPosition', pick(5000))
        elif op == 8: port('SPU_SoundPlayWithLoop', R.randrange(2))
        elif op == 9: port('SPU_SoundLoopStart', pick(800))
        elif op == 10: port('SPU_SoundLoopEnd', pick(800))
        else: port('SPU_Command', R.choice([0x30] * 6 + [0x31, 0x32, 0x33, 0x34, 0x35]))
    for name in ('SPU_ChannelState', 'SPU_ChannelPosition'):
        asm.append('IN R1, %s\nMOV [0x%X], R1' % (name, log))
        log += 1
    asm.append('WAIT')
asm.append('HLT')
open(os.path.join(out, 'a%d.asm' % seed), 'w').write('\n'.join(asm) + '\n')
open(os.path.join(out, 'a%d.xml' % seed), 'w').write(
    '<?xml version="1.0"?>\n<rom-definition version="1.0"><rom type="cartridge" title="audio" version="1.0" />'
    '<binary path="a%d.vbin" /><textures /><sounds>%s</sounds></rom-definition>\n'
    % (seed, ''.join('<sound path="a%d_%d.vsnd" />' % (seed, k) for k in range(SOUNDS))))
