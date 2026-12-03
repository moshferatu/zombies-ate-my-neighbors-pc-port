// The two pads, for `zamn`.
//
// It is what `input.h` declares, less the shift register: the console reads
// both pads after each frame for `$4218`-`$421F` (`read_pads` in
// `console.c`), and the game reads nothing by hand, so `$4016`-`$4017` are
// left out. A pad is the buttons held, `currentState`, bit 0 B, as the
// frontend sets them; the latch and what is left in the register are kept
// for a saved state's sake.
#include <stdlib.h>

#include "input.h"

Input* input_init(Snes* snes) {
  Input* input = calloc(1, sizeof(Input));
  if (!input) return NULL;
  input->snes = snes;
  input->type = 1;  // a pad
  return input;
}

void input_free(Input* input) { free(input); }

void input_reset(Input* input) {
  input->latchLine = false;
  input->latchedState = 0;
}

void input_handleState(Input* input, StateHandler* sh) {
  sh_handleBytes(sh, &input->type, NULL);
  sh_handleBools(sh, &input->latchLine, NULL);
  sh_handleWords(sh, &input->currentState, &input->latchedState, NULL);
}
