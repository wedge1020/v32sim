#include "defines.h"
////////////////////////////////////////////////////////////////////////////////////////
//
// state.c: the state of the console that its parts share
//
////////////////////////////////////////////////////////////////////////////////////////

FILE      *devnull;                  // where messages nobody asked for go; DPRINTF tests for it
FILE      *debug;
FILE      *verbose;
int8_t    *biosfile;                 // the names of the images, when they have one
int8_t    *cartfile;
int8_t    *memcfile;

data_t    *reg;
data_t   **ioports;
mem_t     *memory;
vtex_t    *bios_vtex;                // for managing textures and regions within textures
vtex_t    *cart_vtex;
gamepad_t *gamepad;

int8_t     sys_error;                // the hardware error the current instruction raised
uint8_t    haltflag;                 // the console has stopped (HLT, a frame limit)
uint8_t    waitflag;                 // WAIT: the frame ends after this instruction
uint8_t    branchflag;               // rom_offset has been set to somewhere else than the next instruction
uint32_t   rom_offset;               // the address of the next instruction
