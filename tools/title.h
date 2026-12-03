// The game's title screen, for the launcher's icon (`make_icon.c`) and
// heading (`make_logo.c`).
//
// The game is booted as `zamn` boots it: on the port's console
// (`src/machine`), with every ported routine and the port's sound, and the
// picture drawn by `src/video`. Nothing is held and nothing in the cartridge
// is changed. Nothing of LakeSnes is in it.

#ifndef ZAMN_TOOLS_TITLE_H
#define ZAMN_TOOLS_TITLE_H

#include <stdint.h>

#include "video/chip.h"

typedef struct Title Title;

// The game booted from `rom`, at its reset. NULL if the console would not
// take the cartridge.
Title* title_boot(const uint8_t* rom, long rom_len);

// `frames` frames of the game.
void title_run(Title* t, int frames);

// The console's video chip, to be changed before a frame is run.
VideoChip* title_chip(Title* t);

// The last frame's picture, as the console's frame: 512x480, XRGB, each of
// the game's pixels twice across and twice down, and the 224 lines of the
// picture from row 16.
void title_picture(const Title* t, uint8_t* pixels);

void title_free(Title* t);

#endif
