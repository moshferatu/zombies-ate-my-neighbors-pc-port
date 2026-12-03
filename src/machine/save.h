// A saved state of the console, in the port's own layout.
//
// Both games save through this: `zamn`, on `src/machine`, and `zamn_with_ppu`,
// on LakeSnes's console, which has the same structures (`snes.h`). So a state
// saved by one loads in the other. LakeSnes's own `snes_saveState`, and the
// layout it has, is left to the test tools that run on LakeSnes alone.
//
// What is in it, in order:
//
//   * a head: "ZAMS", the layout's version and the whole state's length;
//   * work RAM, all 128 KB;
//   * the clock: where the beam is, the frame, the cycles, the sound's share
//     of them still owed;
//   * the NMI and the vblank;
//   * the pads: the auto-read, its timer, what it read and the buttons held;
//   * the console's other registers: the multiplier, the divider, the open
//     bus, the latch and the fast ROM;
//   * the 65816's registers, which `zamn` keeps as the reset left them;
//   * the eight DMA channels;
//   * the cartridge's RAM, if it has any;
//   * the video chip's share (`video/state.h`), then the sound's
//     (`sound/console.c`), each through the console's hook.
//
// What the game never uses is not in it: the IRQ timers, the pads read by
// hand, the WRAM port and the PAL timing (see `console.c`). A load leaves
// them as they were.
#ifndef ZAMN_MACHINE_SAVE_H
#define ZAMN_MACHINE_SAVE_H

#include <stdbool.h>
#include <stdint.h>

#include "snes.h"

// Saves into `data`, if it is not NULL, and says how many bytes the state is.
// 0 is a console with no sound of the port's attached, which cannot be saved.
int machine_state_save(Snes* snes, uint8_t* data);

// Loads a state of `size` bytes, or, if its head is not this layout's or its
// length is not `size`, touches nothing and says false.
bool machine_state_load(Snes* snes, const uint8_t* data, int size);

#endif
