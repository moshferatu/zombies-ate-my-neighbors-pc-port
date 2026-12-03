// See `title.h`.
#include "title.h"

#include <stdlib.h>

#include "cosim/cosim.h"
#include "snes.h"
#include "sound/console.h"
#include "video/console.h"

struct Title {
  Snes* snes;
  Cosim cosim;
  Sound sound;
  Player lead;
};

Title* title_boot(const uint8_t* rom, long rom_len) {
  Title* t = (Title*)calloc(1, sizeof *t);
  if (t == NULL) return NULL;
  t->snes = video_snes_init(VIDEO_NATIVE, false);
  if (t->snes == NULL || !snes_loadRom(t->snes, (uint8_t*)rom, (int)rom_len)) {
    if (t->snes != NULL) video_snes_free(t->snes);
    free(t);
    return NULL;
  }
  video_set_pixel_format(video_chip_of(t->snes), VIDEO_PIXELS_XRGB);
  // As `src/main_sdl.c` has it: the harness first, then the sound, then the
  // reset.
  cosim_init(&t->cosim, t->snes, COSIM_NATIVE);
  cosim_enable_all(&t->cosim);
  sound_attach(t->snes, &t->sound, &t->lead);
  t->lead.silent = true;
  snes_reset(t->snes, true);
  return t;
}

void title_run(Title* t, int frames) {
  for (int i = 0; i < frames; i++) cosim_frame(&t->cosim);
}

VideoChip* title_chip(Title* t) { return video_chip_of(t->snes); }

void title_picture(const Title* t, uint8_t* pixels) {
  video_put_pixels(video_chip_of(t->snes), pixels);
}

void title_free(Title* t) {
  cosim_free(&t->cosim);
  video_snes_free(t->snes);
  free(t);
}
