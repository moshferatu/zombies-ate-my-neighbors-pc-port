// The video chip's share of a saved state (`src/machine/save.h`).
//
// The registers a field at a time, then the memories, then the two rows of
// the last line's sprites as far as the console's 256 columns. A sprite's
// priority is in its row only where a sprite is. Where there is a PPU beside
// the chip (`beside.c`) it is the chip that is saved, and the PPU that is
// given what was loaded, so a state is the same in either build.

#ifndef ZAMN_VIDEO_STATE_H
#define ZAMN_VIDEO_STATE_H

#include <stdint.h>

#include "statehandler.h"
#include "video/registers.h"

// Save from, or load into, `r`, its memories and the two rows.
void video_state_handle(VideoRegisters* r, uint8_t* obj_pixel, uint8_t* obj_priority,
                        StateHandler* sh);

#endif
