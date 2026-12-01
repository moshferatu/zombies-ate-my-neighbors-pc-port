// The screen after a level -- see port/level_end.h.
//
// What is written here is what the game does, and beside it what the ROM
// spends doing it: `spent` names each run of the listing as it is gone
// through, and `took` counts a branch taken. The harness prices those. The
// carry and overflow are kept as the ROM leaves them, because a sleep saves
// them on the thread's stack; and at each stop the registers the next
// routine reads. Nothing here reads any of that back but the carry a
// routine returns.

#include "port/level_end.h"

#include "port/bcd.h"
#include "port/coverage.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  LevelEndWork* k;
} End;

// A block hands back the address it goes to next, in its bank, or `STOP`
// and the instruction it stopped on.
#define STOP 0x01000000u

// --- Its words and tables ------------------------------------------------------

#define W_BRIGHTNESS 0x136cu
#define W_PLAYING 0x1e88u        // a word a player: in the game
#define W_PLAYING_B 0x1e8au
#define W_SIDE 0x1e84u           // ...and which side
#define W_LIVES 0x1d4cu
#define W_SAVED 0x1f9cu          // neighbours saved, a word a player
#define W_SAVED_B 0x1f9eu
#define W_SHOWN 0x1e9cu          // ...left to show
#define W_SHOWN_B 0x1e9eu
#define W_KINDS 0x1fa0u          // the kind of each saved, a byte apiece
#define W_KINDS_B 0x1fabu
#define W_STATE 0x1eb2u          // the state's routine, one on
#define W_LEVEL 0x1e7cu
#define W_SCORE_A 0x1e72u        // two words each, in decimal
#define W_SCORE_A_HI 0x1e74u
#define W_SCORE_B 0x1e76u
#define W_SCORE_B_HI 0x1e78u
#define W_TARGET 0x005cu         // what each counts up to, likewise
#define W_PADS_A 0x006eu
#define W_PADS_B 0x0070u
#define W_LIST 0x7e6d8eu         // the threads it showed, six words a player
#define W_LIST_B 0x7e6d9au
#define W_NEXT_LIFE 0x7e6054u    // the score's top word that pays a life
#define W_COUNT 0x1e92u
#define W_AT 0x1e94u             // the player, doubled, or across
#define W_EACH 0x1f54u           // ...and the player, counted down
#define W_RECORDS 0x1e96u        // a player's last life's record

#define BONUSES 0xc346u          // its handlers, by the id in the record
#define LEVEL_BONUSES 0xd1eeu    // ...and one of `$82:D0CB`'s, by the level
#define DP_RECORD 0x10           // the main thread's level record

// --- Memory ----------------------------------------------------------------------

static uint16_t field(const End* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(End* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word read through the data bank, which is its own: a table of its own,
// or low memory.
static uint16_t data(const End* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)LEVEL_END_BANK << 16 | at);
}

// ...and one written, which is always to low memory.
static void set_data(End* s, uint16_t at, uint16_t v) { wram_w16(s->w, at, v); }

// A word at a long address: the level's record in `$9F`, or WRAM in `$7E`.
static uint16_t far(const End* s, uint32_t at) {
  return bus_r16(s->w, s->rom, at & 0xffffffu);
}

static void set_far(End* s, uint32_t at, uint16_t v) {
  wram_w16(s->w, (at & 0xffffffu) - 0x7e0000u, v);
}

// `$82:BF38` and `$82:D4FC`: a word of a record.
static void set_record(End* s, uint16_t record, uint16_t at, uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

static bool playing(const End* s, int p) {
  return data(s, (uint16_t)(W_PLAYING + 2 * p)) != 0;
}

static uint16_t saved(const End* s, int p) {
  return data(s, (uint16_t)(W_SAVED + 2 * p));
}

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// `DEC` and `INC` of a word of low memory.
static uint16_t count_down_at(End* s, uint16_t at) {
  const uint16_t v = (uint16_t)(data(s, at) - 1);
  set_data(s, at, v);
  set_nz16(s->c, v);
  return v;
}

static uint16_t count_up_at(End* s, uint16_t at) {
  const uint16_t v = (uint16_t)(data(s, at) + 1);
  set_data(s, at, v);
  set_nz16(s->c, v);
  return v;
}

// --- What the ROM spends, and the flags it leaves -----------------------------

static void spent(End* s, LevelEndRun run) { s->k->runs[run]++; }

static bool took(End* s, bool taken) {
  if (taken) s->k->taken++;
  return taken;
}

static bool carry(const End* s) { return flag(s->c, PORT_P_C); }
static bool minus(const End* s) { return flag(s->c, PORT_P_N); }

// `CMP`: the carry is whether `a` is at least `b`.
static bool at_least(End* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a >= b;
}

// ...and the same compare, asked whether the two are the same.
static bool same(End* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a == b;
}

// `CLC : ADC`: a sum, and the carry and overflow it leaves.
static uint16_t plus(End* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  s->k->v_known = true;
  return adc16(s->c, a, b);
}

// `SED : LDA lo : CLC : ADC #v : STA lo : LDA #0 : ADC hi : STA hi : CLD`:
// the score at `lo`, `v` more, in decimal. The carry is the top word's; the
// overflow is not modelled.
static void pays(End* s, uint16_t lo, uint16_t v) {
  bool c = false, adjusted = false;
  set_data(s, lo, bcd_add16(data(s, lo), v, &c, &adjusted));
  set_data(s, (uint16_t)(lo + 2),
           bcd_add16(0, data(s, (uint16_t)(lo + 2)), &c, &adjusted));
  set_c(s->c, c);
  s->k->v_known = false;
}

// --- Calls, returns and stops ---------------------------------------------------

// A `JSR` at `at`, going to `to`: its return is left on the thread's stack.
static uint32_t jsr(End* s, uint16_t at, uint16_t to) {
  push16(s->w, s->c, (uint16_t)(at + 2));
  return to;
}

// An `RTS`: where it goes is what it pulls, and one on.
static uint32_t rts(End* s) { return (uint16_t)(pull16(s->w, s->c) + 1); }

// ...one that is a run of its own.
static uint32_t lone_rts(End* s) {
  spent(s, LEVEL_END_RUN_RTS);
  return rts(s);
}

static uint32_t stop(uint16_t at) {
  return STOP | (uint32_t)LEVEL_END_BANK << 16 | at;
}

// A stop where the next routine reads only A, and the status byte: a sleep,
// which `thread_yield` saves on the thread's stack, or a sound, which leaves
// the overflow as it found it. X and Y are its own.
static uint32_t stop_with_a(End* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  s->k->only_a = true;
  return stop(at);
}

// A `WAI`, or a call that takes nothing but A: A is left as the ROM has it.
static uint32_t wait_frame(End* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  return stop(at);
}

// A call with its three arguments, Y loaded last.
static uint32_t call_with(End* s, uint16_t at, uint16_t a, uint16_t x,
                          uint16_t y) {
  s->c->a = a;
  s->c->x = x;
  s->c->y = y;
  set_nz16(s->c, y);
  return stop(at);
}

// A stop at `text_print`: its words in X, their bank in A, and in Y where
// the words go, or nought for where they say. A is loaded last.
static uint32_t print(End* s, uint16_t at, uint16_t words, uint16_t a,
                      uint16_t y) {
  s->c->y = y;
  s->c->x = words;
  s->c->a = a;
  set_nz16(s->c, a);
  return stop(at);
}

// `$82:D774`'s three arguments: a payment's points in Y, in decimal, its
// words in X, and in A the bank with `$0400` for the second player.
static uint32_t pay(End* s, uint16_t points, uint16_t words, int player) {
  s->c->y = points;
  s->c->x = words;
  s->c->a = (uint16_t)(LEVEL_END_BANK | (player ? 0x0400u : 0));
  return 0xd774;
}

// ...and the `JSR` to it at `at`.
static uint32_t pay_and_return(End* s, uint16_t at, uint16_t points,
                               uint16_t words, int player) {
  pay(s, points, words, player);
  return jsr(s, at, 0xd774);
}

// --- `$82:BD6A`: the screen ---------------------------------------------------
//
// The thread's own routine: the screen set up, the scores printed and the
// password's string cleared, a fade in, and then a state a tick at a time
// (`W_STATE`, the neighbours saved and then the bonuses) until one says it is
// done. After every fourth level the password; otherwise a rest of three
// seconds that a pad cuts short. Then a fade out, and back to the main
// thread.

#define W_TO_LEVEL 0x137cu    // the level the password is for
#define W_REST 0x004eu
#define W_SPRITES 0x0068u     // what `sprite_cache_init` handed back
#define W_STRING 0x1ea0u      // the password's string, nine words
#define W_FLASHES 0x004cu
#define W_LOOSE_PAD 0x1f94u
#define BRIGHTEST 0x000fu
#define BLANKED 0x0080u
#define REST_TICKS 0x00b4u    // three seconds
#define LIVES_ACROSS 0x0018u  // where each player's row of lives begins
#define SCORE_PAIRS 3         // a score is four bytes, two digits apiece
#define SCORE_DIGITS 0x1e75u  // a score's top byte, a player four on
#define SCORE_STRINGS 0xc056u  // a player's: where their digits go...
#define SCORE_WORDS 0xc05au    // ...and the words that print them
#define DIGIT_SHOWN 0x0048u    // bit 15 once a digit is not a leading nought
#define DIGIT_BLANK 0x002fu
#define DIGIT_NOUGHT 0x0030u

// `$82:BD6A`: its data bank its own, under the caller's, and the screen.
static uint32_t screen_begins(End* s) {
  // `PHB : PEA $0082 : PLB`: the `PLB` takes the `$82`, and the `$00` stays
  // until the `PLB : PLB` at the end.
  push8(s->w, s->c, s->c->db);
  push16(s->w, s->c, LEVEL_END_BANK);
  s->c->db = pull8(s->w, s->c);
  set_nz8(s->c, s->c->db);
  spent(s, LEVEL_END_RUN_BD6A);
  return jsr(s, 0xbd6f, 0xbe80);
}

static uint32_t screen_set_up(End* s) {
  spent(s, LEVEL_END_RUN_BD72);
  return jsr(s, 0xbd72, 0xbe5e);
}

static uint32_t string_cleared(End* s) {
  spent(s, LEVEL_END_RUN_BD75);
  return jsr(s, 0xbd75, 0xbfd5);
}

static uint32_t scores_printed(End* s) {
  spent(s, LEVEL_END_RUN_BD78);
  return stop_with_a(s, 0xbd7b, 1);
}

// A frame brighter at a time; at the brightest, the neighbours saved.
static uint32_t fading_in(End* s) {
  const uint16_t b = data(s, W_BRIGHTNESS);
  const bool lit = same(s, b, BRIGHTEST);
  spent(s, LEVEL_END_RUN_BD80);
  if (took(s, lit)) {
    PORT_COVER(level_end_lit);
    spent(s, LEVEL_END_RUN_BD8E);
    return jsr(s, 0xbd8e, 0xc068);
  }
  set_data(s, W_BRIGHTNESS, (uint16_t)(b + 1));
  spent(s, LEVEL_END_RUN_BD88);
  s->k->taken++;
  return wait_frame(s, 0xbd7f, (uint16_t)(b + 1));
}

static uint32_t state_wait(End* s) {
  spent(s, LEVEL_END_RUN_BD91);
  return stop_with_a(s, 0xbd94, 0x0010);
}

// A tick of the state: `PEA $BDA0 : LDA $1EB2 : DEC : PHA : RTS`, and its
// `RTS` comes back to `$82:BDA1` with the carry set when it is done.
static uint32_t ticked(End* s) {
  push16(s->w, s->c, 0xbda0);
  const uint16_t state = (uint16_t)(data(s, W_STATE) - 1);
  s->c->a = state;
  push16(s->w, s->c, state);
  spent(s, LEVEL_END_RUN_BD98);
  return rts(s);
}

// The state done or not; then the password, or a rest.
static uint32_t state_back(End* s) {
  spent(s, LEVEL_END_RUN_BDA1);
  if (took(s, !carry(s))) return state_wait(s);
  const uint16_t level = data(s, W_LEVEL);
  spent(s, LEVEL_END_RUN_BDA3);
  if (!took(s, level == 0)) {
    spent(s, LEVEL_END_RUN_BDA8);
    if (!took(s, (level & 0x0003u) != 0)) {
      PORT_COVER(level_end_password);
      spent(s, LEVEL_END_RUN_BDAD);
      return jsr(s, 0xbdad, 0xbdf5);
    }
  }
  PORT_COVER(level_end_rests);
  set_data(s, W_REST, REST_TICKS);
  spent(s, LEVEL_END_RUN_BDB9);
  return 0xbdbf;
}

// After the password: the next level is the one it is for.
static uint32_t password_done(End* s) {
  const uint16_t next = (uint16_t)(data(s, W_LEVEL) + 1);
  set_data(s, W_TO_LEVEL, next);
  spent(s, LEVEL_END_RUN_BDB0);
  s->k->taken++;
  return wait_frame(s, 0xbdd3, next);
}

static uint32_t rest(End* s) {
  spent(s, LEVEL_END_RUN_BDBF);
  return stop_with_a(s, 0xbdc2, 1);
}

static uint32_t rested(End* s) {
  const uint16_t pads = data(s, W_PADS_A) | data(s, W_PADS_B);
  spent(s, LEVEL_END_RUN_BDC6);
  if (took(s, pads != 0)) {
    PORT_COVER(level_end_rest_cut);
    return wait_frame(s, 0xbdd3, pads);
  }
  const uint16_t left = count_down_at(s, W_REST);
  spent(s, LEVEL_END_RUN_BDCE);
  if (took(s, !negative(left))) return rest(s);
  s->c->a = pads;
  return stop(0xbdd3);
}

// A frame darker at a time; then blanked.
static uint32_t fading_out(End* s) {
  const uint16_t b = data(s, W_BRIGHTNESS);
  spent(s, LEVEL_END_RUN_BDD4);
  if (!took(s, b == 0)) {
    set_data(s, W_BRIGHTNESS, (uint16_t)(b - 1));
    spent(s, LEVEL_END_RUN_BDD9);
    s->k->taken++;
    return wait_frame(s, 0xbdd3, (uint16_t)(b - 1));
  }
  set_data(s, W_BRIGHTNESS, BLANKED);
  spent(s, LEVEL_END_RUN_BDDF);
  return wait_frame(s, 0xbde5, BLANKED);
}

// The sprites put back (`$80:83D5`, by what `sprite_cache_init` gave).
static uint32_t faded_out(End* s) {
  spent(s, LEVEL_END_RUN_BDEA);
  return wait_frame(s, 0xbded, data(s, W_SPRITES));
}

// `PLB : PLB`, and its `RTL`.
static uint32_t screen_ends(End* s) {
  for (int i = 0; i < 2; i++) {
    s->c->db = pull8(s->w, s->c);
    set_nz8(s->c, s->c->db);
  }
  spent(s, LEVEL_END_RUN_BDF2);
  return stop(0xbdf4);
}

// --- `$82:BDF5`: the password ---------------------------------------------------
//
// PASSWORD written, a sound, and the password itself flashed five times,
// three ticks shown and three not; then it stays until a pad is pressed.

static uint32_t password(End* s) {
  spent(s, LEVEL_END_RUN_BDF5);
  return print(s, 0xbdfe, 0xbfbe, LEVEL_END_BANK, 0);
}

static uint32_t password_written(End* s) {
  spent(s, LEVEL_END_RUN_BE06);
  return stop_with_a(s, 0xbe09, 3);
}

// `$82:B84A` with Y the string: the words at X, put into the string, and
// shown. Y is loaded last.
static uint32_t password_print(End* s, uint16_t at, uint16_t words,
                               LevelEndRun run) {
  set_data(s, W_REST, 0);
  spent(s, run);
  print(s, at, words, LEVEL_END_BANK, W_STRING);
  set_nz16(s->c, W_STRING);
  return stop(at);
}

static uint32_t password_flash(End* s) {
  return password_print(s, 0xbe1f, 0xbfd0, LEVEL_END_RUN_BE13);
}

static uint32_t password_heard(End* s) {
  set_data(s, W_FLASHES, 4);
  spent(s, LEVEL_END_RUN_BE0D);
  return password_flash(s);
}

static uint32_t password_shown(End* s) {
  spent(s, LEVEL_END_RUN_BE27);
  return stop_with_a(s, 0xbe2a, 3);
}

static uint32_t password_waited(End* s) {
  return password_print(s, 0xbe3a, 0xbfcb, LEVEL_END_RUN_BE2E);
}

static uint32_t password_hidden(End* s) {
  spent(s, LEVEL_END_RUN_BE42);
  return stop_with_a(s, 0xbe45, 3);
}

static uint32_t password_pad_wait(End* s) {
  spent(s, LEVEL_END_RUN_BE4E);
  return stop_with_a(s, 0xbe51, 1);
}

static uint32_t password_flashed(End* s) {
  const uint16_t left = count_down_at(s, W_FLASHES);
  spent(s, LEVEL_END_RUN_BE49);
  if (took(s, !negative(left))) return password_flash(s);
  return password_pad_wait(s);
}

static uint32_t password_read(End* s) {
  const uint16_t pads = data(s, W_PADS_A) | data(s, W_PADS_B);
  spent(s, LEVEL_END_RUN_BE55);
  if (took(s, pads == 0)) return password_pad_wait(s);
  return lone_rts(s);
}

// --- `$82:BE5E`: the password's string cleared, and the pads ----------------------

static uint32_t clear_string(End* s) {
  spent(s, LEVEL_END_RUN_BE5E);
  for (int at = 0x10; at >= 0; at -= 2) {
    set_data(s, (uint16_t)(W_STRING + at), 0);
    spent(s, LEVEL_END_RUN_BE64);
    if (at) took(s, true);
  }
  set_data(s, W_STRING, 0);
  set_data(s, W_PADS_A, 0);
  set_data(s, W_PADS_B, 0);
  const bool first = same(s, data(s, W_LEVEL), 0);
  spent(s, LEVEL_END_RUN_BE6B);
  if (took(s, first)) return lone_rts(s);
  set_data(s, W_LOOSE_PAD, 0);
  spent(s, LEVEL_END_RUN_BE7C);
  return lone_rts(s);
}

// --- `$82:BE80`: the screen set up ---------------------------------------------

// Blanked, and VRAM cleared.
static uint32_t set_up(End* s) {
  const uint16_t b = data(s, W_BRIGHTNESS) | BLANKED;
  set_data(s, W_BRIGHTNESS, b);
  spent(s, LEVEL_END_RUN_BE80);
  return wait_frame(s, 0xbe89, b);
}

// Its colours, from `$83:F18C`...
static uint32_t cleared(End* s) {
  spent(s, LEVEL_END_RUN_BE8D);
  return call_with(s, 0xbe96, 0x0083, 0xf18c, 0x0100);
}

// ...its tiles, from `$96:8340`, sent: `$96` is on the stack, under the call.
static uint32_t coloured(End* s) {
  push16(s->w, s->c, 0x0096);
  spent(s, LEVEL_END_RUN_BE9A);
  return call_with(s, 0xbea7, 0x9683, 0x4000, 0x1620);
}

static uint32_t unpacked(End* s) {
  const uint16_t a = pull16(s->w, s->c);
  spent(s, LEVEL_END_RUN_BEAB);
  return wait_frame(s, 0xbeac, a);
}

// Only the first layer and the sprites shown; LEVEL COMPLETE, and each
// player's name if they are playing.
static uint32_t layers(End* s) {
  // `SEP #$20 : LDA #$11 : STA $212C : REP #$20`.
  s->c->a = (uint16_t)((s->c->a & 0xff00u) | LEVEL_END_TM_SPRITES_AND_FIRST);
  set_nz8(s->c, LEVEL_END_TM_SPRITES_AND_FIRST);
  s->k->layers_set = true;
  spent(s, LEVEL_END_RUN_BEB4);
  spent(s, LEVEL_END_RUN_BEBB);
  if (took(s, !playing(s, 0))) return 0xbecf;
  spent(s, LEVEL_END_RUN_BEC2);
  return print(s, 0xbecb, 0xbfb2, LEVEL_END_BANK, 0);
}

static uint32_t named_a(End* s) {
  spent(s, LEVEL_END_RUN_BECF);
  if (took(s, !playing(s, 1))) return 0xbee1;
  spent(s, LEVEL_END_RUN_BED4);
  return print(s, 0xbedd, 0xbfb8, LEVEL_END_BANK, 0);
}

static uint32_t named_b(End* s) {
  spent(s, LEVEL_END_RUN_BEE1);
  return print(s, 0xbeea, 0xbf9e, LEVEL_END_BANK, 0);
}

// Dark, for a frame.
static uint32_t titled(End* s) {
  set_data(s, W_BRIGHTNESS, 0);
  spent(s, LEVEL_END_RUN_BEEE);
  return stop(0xbef1);
}

// Shown, and the sprites: `JSR` to a `JSL $80:BDF2`.
static uint32_t lit(End* s) {
  const uint16_t b = data(s, W_BRIGHTNESS) & 0x007fu;
  set_data(s, W_BRIGHTNESS, b);
  spent(s, LEVEL_END_RUN_BEF2);
  jsr(s, 0xbefb, 0xbeff);
  return wait_frame(s, 0xbeff, b);
}

static uint32_t oam_cleared(End* s) {
  spent(s, LEVEL_END_RUN_BF03);
  s->c->a = 0x8000;
  s->c->y = 0x0084;
  set_nz16(s->c, s->c->y);
  return stop(0xbf09);
}

// --- `$82:BF11`: each player's lives, a record apiece ---------------------------

static uint32_t lives_of(End* s);

static uint32_t sprites_ready(End* s) {
  set_data(s, W_SPRITES, s->c->x);
  set_data(s, 0x1b6a, 0);
  set_data(s, 0x1b6c, 0);
  set_data(s, W_EACH, 2);
  spent(s, LEVEL_END_RUN_BF11);
  return lives_of(s);
}

// The second player first: for one playing, a record for each life, in a
// row from 24 across. X is the player, and A their lives.
static uint32_t lives_of(End* s) {
  for (;;) {
    const uint16_t each = data(s, W_EACH);
    spent(s, LEVEL_END_RUN_BF20);
    if (!took(s, !playing(s, each / 2))) {
      const uint16_t lives = data(s, (uint16_t)(W_LIVES + each));
      set_data(s, W_AT, LIVES_ACROSS);
      set_data(s, W_COUNT, lives);
      spent(s, LEVEL_END_RUN_BF28);
      s->c->x = each;
      s->c->a = lives;
      set_nz16(s->c, lives);
      return stop(0xbf34);
    }
    const uint16_t next = (uint16_t)(each - 2);
    set_data(s, W_EACH, next);
    spent(s, LEVEL_END_RUN_BF86);
    if (!took(s, !negative(next))) break;
  }
  spent(s, LEVEL_END_RUN_BF8E);
  return stop_with_a(s, 0xbf91, 1);
}

// A life's record: 16 further across than the last, by the player and their
// side. The record is in A, and stays in Y.
static uint32_t life_made(End* s) {
  const uint16_t record = s->c->a;
  const uint16_t across = data(s, W_AT);
  const uint16_t each = data(s, W_EACH);
  const uint16_t side = data(s, (uint16_t)(W_SIDE + each));
  set_record(s, record, 0x02, across);
  set_data(s, W_AT, plus(s, across, 0x0010));
  set_record(s, record, 0x04, 0);
  set_record(s, record, 0x06, data(s, (uint16_t)(0xbf96 + each)));
  set_record(s, record, 0x08, data(s, (uint16_t)(0xbf9a + side)));
  set_record(s, record, 0x0a, 0x008f);
  set_record(s, record, 0x0c, data(s, 0x0008));
  set_record(s, record, 0x0e, 0);
  const uint16_t first = (uint16_t)(0xc008u | data(s, record));
  set_record(s, record, 0x00, first);
  const uint16_t left = count_down_at(s, W_COUNT);
  spent(s, LEVEL_END_RUN_BF38);
  s->c->y = record;
  if (took(s, !negative(left))) {
    s->c->x = side;
    s->c->a = first;
    return stop(0xbf34);
  }
  set_data(s, (uint16_t)(W_RECORDS + each), record);
  spent(s, LEVEL_END_RUN_BF7F);
  const uint16_t next = (uint16_t)(each - 2);
  set_data(s, W_EACH, next);
  spent(s, LEVEL_END_RUN_BF86);
  if (took(s, !negative(next))) return lives_of(s);
  spent(s, LEVEL_END_RUN_BF8E);
  return stop_with_a(s, 0xbf91, 1);
}

// --- `$82:BFD5`: both scores into their strings, and sent ------------------------
//
// A score is eight decimal digits in four bytes. Each is put into the
// player's string from the top, with leading noughts blank, and the string
// printed; after both, `$82:B820` sends them.

// `$82:C039`: a digit at Y, blank while it is a leading nought. It is a
// `JSR`, and its return is left under the stack.
static void put_digit(End* s, uint16_t jsr_at, uint16_t digit) {
  push16(s->w, s->c, (uint16_t)(jsr_at + 2));
  spent(s, LEVEL_END_RUN_C039);
  uint16_t ch;
  bool shown = took(s, digit != 0);
  if (!shown) {
    s->c->a = digit;
    bit16(s->c, data(s, DIGIT_SHOWN));
    s->k->v_known = true;
    spent(s, LEVEL_END_RUN_C03B);
    shown = took(s, minus(s));
  }
  if (shown) {
    ch = plus(s, digit, DIGIT_NOUGHT);
    // `SEC : ROR`: a digit has been shown.
    const uint16_t m = data(s, DIGIT_SHOWN);
    set_data(s, DIGIT_SHOWN, (uint16_t)(m >> 1 | 0x8000u));
    set_c(s->c, (m & 1) != 0);
    spent(s, LEVEL_END_RUN_C045);
  } else {
    ch = DIGIT_BLANK;
    spent(s, LEVEL_END_RUN_C040);
    s->k->taken++;
  }
  wram_w8(s->w, s->c->y, (uint8_t)ch);
  s->c->y = (uint16_t)(s->c->y + 1);
  spent(s, LEVEL_END_RUN_C04D);
  pull16(s->w, s->c);
}

static uint32_t score_print(End* s);

static uint32_t scores_print(End* s) {
  set_data(s, W_EACH, 2);
  spent(s, LEVEL_END_RUN_BFD5);
  return score_print(s);
}

// Player `W_EACH`'s, if they are playing; the second first.
static uint32_t score_print(End* s) {
  const uint16_t each = data(s, W_EACH);
  spent(s, LEVEL_END_RUN_BFDB);
  if (took(s, !playing(s, each / 2))) {
    // What the test leaves.
    s->c->y = each;
    s->c->a = 0;
    return 0xc02c;
  }
  set_c(s->c, (each & 0x8000u) != 0);  // `ASL`
  uint16_t byte_at = plus(s, (uint16_t)(each << 1), SCORE_DIGITS);
  s->c->y = data(s, (uint16_t)(SCORE_STRINGS + each));
  set_data(s, 0x004a, SCORE_PAIRS);
  set_data(s, DIGIT_SHOWN, 0);
  spent(s, LEVEL_END_RUN_BFE3);
  for (int pair = SCORE_PAIRS; pair >= 0; pair--, byte_at--) {
    const uint16_t byte = data(s, byte_at) & 0x00ffu;
    set_c(s->c, (byte & 0x0008u) != 0);  // the last `LSR`
    spent(s, LEVEL_END_RUN_BFF7);
    put_digit(s, 0xc001, byte >> 4);
    spent(s, LEVEL_END_RUN_C004);
    put_digit(s, 0xc00a, byte & 0x000fu);
    set_data(s, 0x004a, (uint16_t)(pair - 1));
    spent(s, LEVEL_END_RUN_C00D);
    if (pair) took(s, true);
  }
  const uint16_t string = plus(s, data(s, (uint16_t)(SCORE_STRINGS + each)), 1);
  set_data(s, W_REST, 0);
  spent(s, LEVEL_END_RUN_C013);
  // The string, at its second byte, by the player's words. `PLY` last.
  return call_with(s, 0xc028, LEVEL_END_BANK,
                   data(s, (uint16_t)(SCORE_WORDS + each)), string);
}

static uint32_t score_printed(End* s) {
  count_down_at(s, W_EACH);
  const uint16_t next = count_down_at(s, W_EACH);
  spent(s, LEVEL_END_RUN_C02C);
  if (took(s, !negative(next))) return score_print(s);
  return stop(0xc034);
}

static bool screen_block(End* s, uint16_t pc, uint32_t* next) {
  switch (pc) {
    case 0xbd6a: *next = screen_begins(s); break;
    case 0xbd72: *next = screen_set_up(s); break;
    case 0xbd75: *next = string_cleared(s); break;
    case 0xbd78: *next = scores_printed(s); break;
    case 0xbd80: *next = fading_in(s); break;
    case 0xbd91: *next = state_wait(s); break;
    case 0xbd98: *next = ticked(s); break;
    case 0xbda1: *next = state_back(s); break;
    case 0xbdb0: *next = password_done(s); break;
    case 0xbdbf: *next = rest(s); break;
    case 0xbdc6: *next = rested(s); break;
    case 0xbdd4: *next = fading_out(s); break;
    case 0xbdea: *next = faded_out(s); break;
    case 0xbdf2: *next = screen_ends(s); break;
    case 0xbdf5: *next = password(s); break;
    case 0xbe06: *next = password_written(s); break;
    case 0xbe0d: *next = password_heard(s); break;
    case 0xbe27: *next = password_shown(s); break;
    case 0xbe2e: *next = password_waited(s); break;
    case 0xbe42: *next = password_hidden(s); break;
    case 0xbe49: *next = password_flashed(s); break;
    case 0xbe55: *next = password_read(s); break;
    case 0xbe5e: *next = clear_string(s); break;
    case 0xbe80: *next = set_up(s); break;
    case 0xbe8d: *next = cleared(s); break;
    case 0xbe9a: *next = coloured(s); break;
    case 0xbeab: *next = unpacked(s); break;
    case 0xbeb4: *next = layers(s); break;
    case 0xbecf: *next = named_a(s); break;
    case 0xbee1: *next = named_b(s); break;
    case 0xbeee: *next = titled(s); break;
    case 0xbef2: *next = lit(s); break;
    case 0xbf03: *next = oam_cleared(s); break;
    case 0xbf11: *next = sprites_ready(s); break;
    case 0xbf38: *next = life_made(s); break;
    case 0xbefe:
    case 0xbf95:
    case 0xc038: *next = lone_rts(s); break;
    case 0xbfd5: *next = scores_print(s); break;
    case 0xc02c: *next = score_printed(s); break;
    default: return false;
  }
  return true;
}

// --- `$82:C068`: the neighbours saved -----------------------------------------
//
// Each player's count of the neighbours they saved is taken, a fewer for
// each if the two make more than ten. Then, a tick at a time, the next kind
// each saved is shown: a thread of its own that draws it, and a sound. The
// threads are kept in a row of six a player, and every fifth tick, and at the
// end, each in the row is told (`thread_call_handler`) and pays 50 points.

#define W_ROW_AT 0x005cu       // in the row, the next place, two bytes apiece
#define W_SHOWN_AT 0x0044u     // where the next shown of each goes, across
#define W_SHOWN_AT_B 0x0046u
#define SHOWN_FROM 0x0024u     // ...from here
#define ROW_PLACES 6
#define ROW_FULL 0x000au       // five shown, two bytes apiece
#define ROW_EMPTY 0xffffu
#define SAVED_TICK 0xc0bbu     // the state, a tick at a time
#define SAVED_MAX 10
#define SAVED_SOUND 0x0010u
#define SAVED_PAY 0x0050u      // fifty points each, in decimal
#define SAVED_PAY_SOUND 0x000eu
#define SAVED_THREADS 0xc209u  // by kind: the thread that shows one, and its bank
#define SAVED_WIDTHS 0xc239u   // ...and how far across the next goes
#define SAVED_ROW_WAIT 0x003cu
#define SAVED_PAY_WAIT 3
#define SAVED_LAST_WAIT 3

static void set_row(End* s, int p, uint16_t at, uint16_t v) {
  set_far(s, (p ? W_LIST_B : W_LIST) + at, v);
}

// The row emptied, the counts taken, and the first tick.
static uint32_t saved_begin(End* s) {
  set_data(s, W_SHOWN, 0);
  set_data(s, W_SHOWN_B, 0);
  set_data(s, W_ROW_AT, 0);
  set_data(s, W_AT, 0);
  set_data(s, W_SHOWN_AT, SHOWN_FROM);
  set_data(s, W_SHOWN_AT_B, SHOWN_FROM);
  set_c(s->c, false);  // `ASL` of eleven
  spent(s, LEVEL_END_RUN_C068);
  // Both rows, from the end: `W_LIST_B` is the six words after `W_LIST`.
  for (int at = 2 * (2 * ROW_PLACES - 1); at >= 0; at -= 2) {
    set_row(s, 0, (uint16_t)at, ROW_EMPTY);
    spent(s, LEVEL_END_RUN_C088);
    if (at) took(s, true);
  }
  spent(s, LEVEL_END_RUN_C090);
  // The second player first. More than ten between the two, and the player
  // has one fewer.
  for (int p = 1; p >= 0; p--) {
    spent(s, LEVEL_END_RUN_C093);
    if (!took(s, !playing(s, p))) {
      const bool many = at_least(s, plus(s, saved(s, 0), saved(s, 1)),
                                 SAVED_MAX + 1);
      spent(s, LEVEL_END_RUN_C098);
      if (!took(s, !many)) {
        PORT_COVER(level_end_saved_cut);
        set_data(s, (uint16_t)(W_SAVED + 2 * p), (uint16_t)(saved(s, p) - 1));
        spent(s, LEVEL_END_RUN_C0A4);
      }
      set_data(s, (uint16_t)(W_SHOWN + 2 * p), saved(s, p));
      spent(s, LEVEL_END_RUN_C0AB);
    }
    spent(s, LEVEL_END_RUN_C0B1);
    if (p) took(s, true);
  }
  set_data(s, W_STATE, SAVED_TICK);
  spent(s, LEVEL_END_RUN_C0B5);
  return 0xc0bb;
}

// The next of player `p`'s shown: the thread that draws its kind begun at
// the next place across, or none left to show.
static uint32_t show_saved(End* s, int p) {
  static const LevelEndRun RUNS[2][2] = {
      {LEVEL_END_RUN_C0BB, LEVEL_END_RUN_C0C0},
      {LEVEL_END_RUN_C0FF, LEVEL_END_RUN_C104},
  };
  const uint16_t left = data(s, (uint16_t)(W_SHOWN + 2 * p));
  const uint16_t across = p ? W_SHOWN_AT_B : W_SHOWN_AT;
  const uint32_t none = p ? 0xc143 : 0xc0ff;
  spent(s, RUNS[p][0]);
  if (took(s, left == 0)) return none;
  set_data(s, (uint16_t)(W_SHOWN + 2 * p), (uint16_t)(left - 1));
  // Where it goes, for the thread: across, and the row's height.
  set_field(s, 0x00, data(s, across));
  set_field(s, 0x02, p ? 0x00ae : 0x0066);
  const uint16_t kind =
      data(s, (uint16_t)((p ? W_KINDS_B : W_KINDS) + data(s, W_AT))) & 0x00ffu;
  spent(s, RUNS[p][1]);
  if (took(s, kind == 0)) return none;
  if (!p) PORT_COVER(level_end_saved_shown);
  set_data(s, across,
           plus(s, data(s, across), data(s, (uint16_t)(SAVED_WIDTHS + kind))));
  set_c(s->c, false);  // `ASL` of the kind
  const uint16_t at = (uint16_t)(kind << 1);
  spent(s, p ? LEVEL_END_RUN_C11D : LEVEL_END_RUN_C0D9);
  // `thread_spawn`: the thread in A, its bank in Y.
  s->c->x = at;
  s->c->y = data(s, (uint16_t)(SAVED_THREADS + 2 + at));
  s->c->a = data(s, (uint16_t)(SAVED_THREADS + at));
  set_nz16(s->c, s->c->a);
  return stop(p ? 0xc131 : 0xc0ed);
}

// The thread begun is kept in the row, and a sound.
static uint32_t saved_begun(End* s, int p) {
  set_row(s, p, data(s, W_ROW_AT), s->c->a);
  spent(s, p ? LEVEL_END_RUN_C135 : LEVEL_END_RUN_C0F1);
  return stop_with_a(s, p ? 0xc13f : 0xc0fb, SAVED_SOUND);
}

// After both: the next place in the row, and with five there each is paid.
// The carry says the state goes on; with none left to show, after the row is
// paid and a wait, the bonuses are next.
static uint32_t saved_ticked(End* s) {
  count_up_at(s, W_AT);
  spent(s, LEVEL_END_RUN_C143);
  if (took(s, (data(s, W_SHOWN) | data(s, W_SHOWN_B)) == 0)) {
    spent(s, LEVEL_END_RUN_C160);
    return jsr(s, 0xc160, 0xc16d);
  }
  const uint16_t at = (uint16_t)(data(s, W_ROW_AT) + 2);
  set_data(s, W_ROW_AT, at);
  const bool full = same(s, at, ROW_FULL);
  spent(s, LEVEL_END_RUN_C14E);
  if (took(s, !full)) return 0xc15e;
  PORT_COVER(level_end_saved_row);
  spent(s, LEVEL_END_RUN_C15B);
  return jsr(s, 0xc15b, 0xc16d);
}

static uint32_t saved_goes_on(End* s) {
  set_c(s->c, false);
  spent(s, LEVEL_END_RUN_C15E);
  return rts(s);
}

static uint32_t saved_all_paid(End* s) {
  spent(s, LEVEL_END_RUN_C163);
  return stop_with_a(s, 0xc166, SAVED_LAST_WAIT);
}

static uint32_t saved_done(End* s) {
  spent(s, LEVEL_END_RUN_C16A);
  set_data(s, W_STATE, 0xc259);
  set_c(s->c, false);
  spent(s, LEVEL_END_RUN_C251);
  return rts(s);
}

// --- `$82:C16D`: the row told, and paid for ------------------------------------

static uint32_t row_pay(End* s) {
  spent(s, LEVEL_END_RUN_C16D);
  return stop_with_a(s, 0xc170, SAVED_ROW_WAIT);
}

static uint32_t row_pay_place(End* s) {
  spent(s, LEVEL_END_RUN_C177);
  return jsr(s, 0xc177, 0xbfd5);
}

static uint32_t row_pay_begin(End* s) {
  set_data(s, W_ROW_AT, 0);
  spent(s, LEVEL_END_RUN_C174);
  return row_pay_place(s);
}

static uint32_t row_place_shown(End* s) {
  spent(s, LEVEL_END_RUN_C17A);
  return stop_with_a(s, 0xc17d, SAVED_PAY_WAIT);
}

// Player `p`'s thread in this place of the row, if any, is told: X is the
// thread, and Y `$FF`.
static uint32_t row_tell(End* s, int p) {
  const uint16_t thread =
      far(s, (p ? W_LIST_B : W_LIST) + data(s, W_ROW_AT));
  const bool none = same(s, thread, ROW_EMPTY);
  spent(s, p ? LEVEL_END_RUN_C1B1 : LEVEL_END_RUN_C181);
  if (took(s, none)) return p ? 0xc1e1 : 0xc1b1;
  spent(s, p ? LEVEL_END_RUN_C1C0 : LEVEL_END_RUN_C190);
  s->c->y = 0x00ff;
  s->c->x = thread;
  s->c->a = thread;
  set_nz16(s->c, thread);
  return stop(p ? 0xc1c1 : 0xc191);
}

static uint32_t row_told(End* s, int p) {
  if (!p) PORT_COVER(level_end_saved_paid);
  pays(s, p ? W_SCORE_B : W_SCORE_A, SAVED_PAY);
  spent(s, p ? LEVEL_END_RUN_C1C5 : LEVEL_END_RUN_C195);
  return stop_with_a(s, p ? 0xc1dd : 0xc1ad, SAVED_PAY_SOUND);
}

// The place emptied in both rows, and the next; after the sixth the rows
// start again.
static uint32_t row_place_paid(End* s) {
  const uint16_t at = data(s, W_ROW_AT);
  set_row(s, 0, at, ROW_EMPTY);
  set_row(s, 1, at, ROW_EMPTY);
  set_data(s, W_ROW_AT, (uint16_t)(at + 2));
  const bool last = same(s, (uint16_t)(at + 2), 2 * ROW_PLACES);
  spent(s, LEVEL_END_RUN_C1E1);
  if (!took(s, last)) {
    spent(s, LEVEL_END_RUN_C1F9);
    return row_pay_place(s);
  }
  set_data(s, W_SHOWN_AT, SHOWN_FROM);
  set_data(s, W_SHOWN_AT_B, SHOWN_FROM);
  set_data(s, W_ROW_AT, 0);
  spent(s, LEVEL_END_RUN_C1FC);
  return rts(s);
}

// --- `$82:D44E`: the lives for the score --------------------------------------
//
// A player playing whose score's top word has reached the next 40,000 has
// the next put 40,000 on, and is given a neighbour more if the two saved
// fewer than ten; or else a life, a record more in the row, flashed; or with
// five lives already, 5,000 points.

#define W_THEIR_NEIGHBOURS 0x1d50u  // the neighbours shown on the panel, in
#define W_THEIR_NEIGHBOURS_B 0x1d52u  // decimal
#define LIFE_SCORE_STEP 0x0004u     // 40,000, in the top word, in decimal
#define LIVES_MAX 5
#define LIFE_FLASHES 5
#define LIFE_FLASH_TICKS 3
#define LIFE_FLASHED_TICKS 0x0028u
#define LIFE_WORDS 0xd61cu          // by the player: the words for a life
#define LIFE_SAVED_WORDS 0xd570u    // ...for a neighbour
#define LIFE_FULL_WORDS 0xd6c8u     // ...and for 5,000 points
#define LIFE_FULL_POINTS 0x5000u

static uint32_t lives_next(End* s);

static uint32_t lives_begin(End* s) {
  set_data(s, W_AT, 0);
  spent(s, LEVEL_END_RUN_D44E);
  return lives_next(s);
}

// Player `W_AT`'s: is their score at the next 40,000?
static uint32_t lives_next(End* s) {
  const uint16_t at = data(s, W_AT);
  const uint16_t top = data(s, (uint16_t)(W_SCORE_A_HI + 2 * at));
  set_c(s->c, (at & 0x8000u) != 0);  // `ASL`
  const bool reached = at_least(s, top, far(s, W_NEXT_LIFE + at));
  spent(s, LEVEL_END_RUN_D451);
  if (!took(s, reached)) {
    spent(s, LEVEL_END_RUN_D460);
    return 0xd4d8;
  }
  spent(s, LEVEL_END_RUN_D463);
  if (took(s, !playing(s, at / 2))) {
    spent(s, LEVEL_END_RUN_D460);
    return 0xd4d8;
  }
  PORT_COVER(level_end_life_earned);
  bool c = false, adjusted = false;
  set_far(s, W_NEXT_LIFE + at,
          bcd_add16(far(s, W_NEXT_LIFE + at), LIFE_SCORE_STEP, &c, &adjusted));
  s->k->v_known = false;
  const bool many = at_least(s, plus(s, saved(s, 0), saved(s, 1)), SAVED_MAX);
  spent(s, LEVEL_END_RUN_D468);
  if (took(s, many)) return 0xd4b5;
  PORT_COVER(level_end_life_as_saved);
  spent(s, LEVEL_END_RUN_D485);
  return pay_and_return(s, 0xd48f, 0, data(s, (uint16_t)(LIFE_SAVED_WORDS + at)),
                        0);
}

// A decimal count of one more: `LDA #1 : CLC : ADC`.
static void one_more(End* s, uint16_t at) {
  bool c = false, adjusted = false;
  set_data(s, at, bcd_add16(1, data(s, at), &c, &adjusted));
  set_c(s->c, c);
  s->k->v_known = false;
}

// ...the neighbour more: on their count, and on both counts shown.
static uint32_t life_as_saved(End* s) {
  const uint16_t at = data(s, W_AT);
  set_data(s, (uint16_t)(W_SAVED + at), (uint16_t)(saved(s, at / 2) + 1));
  one_more(s, W_THEIR_NEIGHBOURS);
  one_more(s, W_THEIR_NEIGHBOURS_B);
  spent(s, LEVEL_END_RUN_D492);
  return 0xd4d8;
}

// ...a life, or 5,000 points.
static uint32_t life_or_points(End* s) {
  const uint16_t at = data(s, W_AT);
  const uint16_t lives = data(s, (uint16_t)(W_LIVES + at));
  const bool full = at_least(s, lives, LIVES_MAX);
  spent(s, LEVEL_END_RUN_D4B5);
  if (took(s, full)) {
    PORT_COVER(level_end_lives_full);
    spent(s, LEVEL_END_RUN_D4C9);
    // The words are the player's, but A has no `$0400` for the second: the
    // ROM puts their 5,000 points on the first player's mark.
    return pay_and_return(s, 0xd4d5, LIFE_FULL_POINTS,
                          data(s, (uint16_t)(LIFE_FULL_WORDS + at)), 0);
  }
  set_data(s, (uint16_t)(W_LIVES + at), (uint16_t)(lives + 1));
  spent(s, LEVEL_END_RUN_D4C0);
  return jsr(s, 0xd4c4, 0xd4e9);
}

static uint32_t life_given(End* s) {
  spent(s, LEVEL_END_RUN_D4C7);
  s->k->taken++;
  return 0xd4d8;
}

static uint32_t lives_player_done(End* s) {
  const uint16_t at = (uint16_t)(data(s, W_AT) + 2);
  set_data(s, W_AT, at);
  const bool both = at_least(s, at, 4);
  spent(s, LEVEL_END_RUN_D4D8);
  if (took(s, both)) return lone_rts(s);
  spent(s, LEVEL_END_RUN_D4E5);
  return lives_next(s);
}

// `$82:D4E9`: its words, and then a record for the life.
static uint32_t life_shown(End* s) {
  const uint16_t at = data(s, W_AT);
  spent(s, LEVEL_END_RUN_D4E9);
  return pay_and_return(s, 0xd4f5, 0, data(s, (uint16_t)(LIFE_WORDS + at)), 0);
}

// The life's record, a copy of their last one, 16 further across; and it is
// their last one now.
static uint32_t life_record(End* s) {
  const uint16_t record = s->c->a;
  const uint16_t at = data(s, W_AT);
  const uint16_t last = data(s, (uint16_t)(W_RECORDS + at));
  set_record(s, record, 0x02, plus(s, data(s, (uint16_t)(last + 0x02)), 0x0010));
  set_record(s, record, 0x04, 0);
  set_record(s, record, 0x06, data(s, (uint16_t)(last + 0x06)));
  set_record(s, record, 0x08, data(s, (uint16_t)(last + 0x08)));
  set_record(s, record, 0x0a, data(s, (uint16_t)(last + 0x0a)));
  set_record(s, record, 0x0c, data(s, 0x0008));
  set_record(s, record, 0x0e, 0);
  set_record(s, record, 0x00, data(s, last));
  set_data(s, (uint16_t)(W_RECORDS + at), record);
  set_data(s, W_EACH, LIFE_FLASHES);
  spent(s, LEVEL_END_RUN_D4FC);
  spent(s, LEVEL_END_RUN_D545);
  return stop_with_a(s, 0xd548, LIFE_FLASH_TICKS);
}

// ...flashed: bit 15 of its first word hides it, by turns.
static uint32_t life_flashed(End* s) {
  const uint16_t record = data(s, (uint16_t)(W_RECORDS + data(s, W_AT)));
  uint16_t first = data(s, record);
  spent(s, LEVEL_END_RUN_D54C);
  if (took(s, negative(first))) {
    first &= 0x7fffu;
    spent(s, LEVEL_END_RUN_D55D);
  } else {
    first |= 0x8000u;
    spent(s, LEVEL_END_RUN_D558);
    s->k->taken++;
  }
  set_data(s, record, first);
  const uint16_t left = count_down_at(s, W_EACH);
  spent(s, LEVEL_END_RUN_D560);
  if (took(s, !negative(left))) {
    spent(s, LEVEL_END_RUN_D545);
    return stop_with_a(s, 0xd548, LIFE_FLASH_TICKS);
  }
  spent(s, LEVEL_END_RUN_D568);
  return stop_with_a(s, 0xd56b, LIFE_FLASHED_TICKS);
}

static bool saved_and_lives_block(End* s, uint16_t pc, uint32_t* next) {
  switch (pc) {
    case 0xc068: *next = saved_begin(s); break;
    case 0xc0bb: *next = show_saved(s, 0); break;
    case 0xc0f1: *next = saved_begun(s, 0); break;
    case 0xc0ff: *next = show_saved(s, 1); break;
    case 0xc135: *next = saved_begun(s, 1); break;
    case 0xc143: *next = saved_ticked(s); break;
    case 0xc15e: *next = saved_goes_on(s); break;
    case 0xc163: *next = saved_all_paid(s); break;
    case 0xc16a: *next = saved_done(s); break;
    case 0xc16d: *next = row_pay(s); break;
    case 0xc174: *next = row_pay_begin(s); break;
    case 0xc17a: *next = row_place_shown(s); break;
    case 0xc181: *next = row_tell(s, 0); break;
    case 0xc195: *next = row_told(s, 0); break;
    case 0xc1b1: *next = row_tell(s, 1); break;
    case 0xc1c5: *next = row_told(s, 1); break;
    case 0xc1e1: *next = row_place_paid(s); break;
    case 0xd44e: *next = lives_begin(s); break;
    case 0xd492: *next = life_as_saved(s); break;
    case 0xd4b5: *next = life_or_points(s); break;
    case 0xd4c7: *next = life_given(s); break;
    case 0xd4d8: *next = lives_player_done(s); break;
    case 0xd4e9: *next = life_shown(s); break;
    case 0xd4f8: *next = stop(0xd4f8); break;
    case 0xd4fc: *next = life_record(s); break;
    case 0xd54c: *next = life_flashed(s); break;
    case 0xd56f: *next = lone_rts(s); break;
    default: return false;
  }
  return true;
}

// --- The bonuses --------------------------------------------------------------
//
// The bonuses are the screen's state for a tick at a time, from `$82:C259`:
// one of the level's list of handlers each tick, and then the scores count
// up to what they are owed. Every bonus paid flashes its words, and that
// sleeps, so what follows a payment is where the thread wakes: the handler
// goes on with the second player, from the return its `JSR` left.

#define W_COUNTED 0x0038u      // this tick, how many scores counted up
#define W_BONUS_AT 0x0044u     // the level's list, the next bonus in it
#define W_BONUS_END 0x0046u    // ...and four bonuses on, where it ends
#define W_LEVEL_AGAIN 0x1f50u  // a level to be played again, by `$82:D118`
#define W_OWN_BONUS 0x1ff0u    // a word a player: the level's own bonus earned

#define BONUS_TICK 0xc299u     // the state, after the first tick
#define BONUS_LISTS 0x9f003au  // the level record's word: its list of bonuses
#define BONUS_SOUND 0x001bu
#define BONUS_SOUND_NONE 0x0003u
#define COUNT_SOUND 0x000eu
#define COUNT_STEP 0x0100u     // a hundred points a tick, in decimal
#define COUNT_TICKS 4
#define FLASH_TICKS 5
#define FLASHED_TICKS 0x001eu
#define FLASHES 6              // words and blanks, three times

// --- `$82:C259`: the first tick ----------------------------------------------

// What each score is now is what it counts up to; and the level's list of
// bonuses, if it has one. Its first handler is always `$82:C56B`, called
// before the list's.
static uint32_t bonuses_begin(End* s) {
  for (uint16_t i = 0; i < 8; i += 2)
    set_data(s, (uint16_t)(W_TARGET + i), data(s, (uint16_t)(W_SCORE_A + i)));
  const uint16_t list = far(s, BONUS_LISTS + field(s, DP_RECORD));
  spent(s, LEVEL_END_RUN_C259);
  if (took(s, list != 0)) {
    set_data(s, W_BONUS_AT, list);
    set_data(s, W_BONUS_END, plus(s, list, 8));
    set_data(s, W_STATE, BONUS_TICK);
    spent(s, LEVEL_END_RUN_C284);
    return jsr(s, 0xc294, 0xc56b);
  }
  PORT_COVER(level_end_no_bonuses);
  set_data(s, W_BONUS_AT, 0);
  set_data(s, W_BONUS_END, 0);
  spent(s, LEVEL_END_RUN_C279);
  return jsr(s, 0xc27f, 0xc56b);
}

// --- `$82:C299`: a tick of the list --------------------------------------------

static bool bonus_ported(uint16_t at);

// The next bonus in the list, or with none left the scores counted up and
// the lives they pay.
static uint32_t bonus_tick(End* s) {
  const uint16_t at = data(s, W_BONUS_AT);
  const uint16_t id = far(s, 0x9f0000u + at);
  spent(s, LEVEL_END_RUN_C299);
  if (took(s, id == 0)) return 0xc2b1;
  set_data(s, W_BONUS_AT, (uint16_t)(at + 2));
  spent(s, LEVEL_END_RUN_C2A2);
  // `JSR ($C346,X)`.
  const uint16_t handler = data(s, (uint16_t)(BONUSES + id));
  if (!bonus_ported(handler)) {
    // The harness cannot make that `JSR`, so the whole stretch is the
    // 65816's. No level's list names one.
    PORT_COVER(level_end_bonus_unported);
    s->k->lost = true;
    return stop(0xc2a8);
  }
  spent(s, LEVEL_END_RUN_C2A8);
  return jsr(s, 0xc2a8, handler);
}

// After a handler: the scores count up, and when they have and the list is
// over, the lives.
static uint32_t bonus_back(End* s) {
  spent(s, LEVEL_END_RUN_C2AB);
  return jsr(s, 0xc2ab, 0xc2c6);
}

static uint32_t bonus_counted(End* s) {
  spent(s, LEVEL_END_RUN_C2AE);
  if (took(s, carry(s))) return 0xc2b1;
  return lone_rts(s);
}

// The list over: a life for every 40,000 points, the scores counted up again,
// and ALL BONUSES PAID. Then the carry says the state is done.
static uint32_t bonuses_paid(End* s) {
  PORT_COVER(level_end_bonuses_paid);
  spent(s, LEVEL_END_RUN_C2B1);
  return jsr(s, 0xc2b1, 0xd44e);
}

static uint32_t lives_paid(End* s) {
  spent(s, LEVEL_END_RUN_C2B4);
  return jsr(s, 0xc2b4, 0xc2c6);
}

static uint32_t all_counted(End* s) {
  spent(s, LEVEL_END_RUN_C2B7);
  return print(s, 0xc2c0, 0xc369, LEVEL_END_BANK, 0);
}

static uint32_t all_paid(End* s) {
  set_c(s->c, true);
  spent(s, LEVEL_END_RUN_C2C4);
  return rts(s);
}

// --- `$82:C2C6`: the scores counting up --------------------------------------

// Is player `p`'s score short of what it counts up to? The top words are
// compared first, and the bottom only when they are the same.
static bool short_of(End* s, int p, LevelEndRun top, LevelEndRun bottom) {
  const uint16_t mine = (uint16_t)(4 * p);
  if (took(s, !same(s, data(s, (uint16_t)(W_TARGET + 2 + mine)),
                    data(s, (uint16_t)(W_SCORE_A_HI + mine))))) {
    spent(s, top);
    return true;
  }
  spent(s, top);
  spent(s, bottom);
  return !took(s, same(s, data(s, (uint16_t)(W_TARGET + mine)),
                       data(s, (uint16_t)(W_SCORE_A + mine))));
}

// A tick: each score short of its mark a hundred more, with a sound; then
// both shown, and four ticks' sleep. With neither short, the carry says
// whether the list is over.
static uint32_t count_up(End* s) {
  set_data(s, W_COUNTED, 0);
  if (!short_of(s, 0, LEVEL_END_RUN_C2C6, LEVEL_END_RUN_C2D1)) return 0xc2f8;
  PORT_COVER(level_end_counts_up);
  count_up_at(s, W_COUNTED);
  pays(s, W_SCORE_A, COUNT_STEP);
  spent(s, LEVEL_END_RUN_C2D9);
  return stop_with_a(s, 0xc2f4, COUNT_SOUND);
}

static uint32_t counted_a(End* s) {
  if (!short_of(s, 1, LEVEL_END_RUN_C2F8, LEVEL_END_RUN_C300)) return 0xc327;
  count_up_at(s, W_COUNTED);
  pays(s, W_SCORE_B, COUNT_STEP);
  spent(s, LEVEL_END_RUN_C308);
  return stop_with_a(s, 0xc323, COUNT_SOUND);
}

static uint32_t counted_b(End* s) {
  spent(s, LEVEL_END_RUN_C327);
  if (took(s, data(s, W_COUNTED) != 0)) {
    spent(s, LEVEL_END_RUN_C338);
    return jsr(s, 0xc338, 0xbfd5);
  }
  const bool over = same(s, data(s, W_BONUS_AT), data(s, W_BONUS_END));
  spent(s, LEVEL_END_RUN_C32C);
  set_c(s->c, took(s, over));
  spent(s, over ? LEVEL_END_RUN_C336 : LEVEL_END_RUN_C334);
  return rts(s);
}

static uint32_t count_shown(End* s) {
  spent(s, LEVEL_END_RUN_C33B);
  return stop_with_a(s, 0xc33e, COUNT_TICKS);
}

static uint32_t count_waited(End* s) {
  spent(s, LEVEL_END_RUN_C342);
  return 0xc2c6;
}

// --- `$82:D774`: a bonus paid ------------------------------------------------

// Its points onto what the player's score counts up to, and a sound; none
// for a bonus of no points. Its words and A stay on the thread's stack while
// they flash.
static uint32_t bonus_pay(End* s) {
  PORT_COVER(level_end_bonus_paid);
  const uint16_t points = s->c->y, words = s->c->x, how = s->c->a;
  push16(s->w, s->c, words);
  push16(s->w, s->c, how);
  const uint16_t target = (uint16_t)(W_TARGET + (how >> 8 & 0x00ff));
  pays(s, target, points);
  // `CPY #0`: the carry is always set by it.
  set_c(s->c, true);
  spent(s, LEVEL_END_RUN_D774);
  if (took(s, points != 0)) {
    stop_with_a(s, 0xd799, BONUS_SOUND);
    set_nz16(s->c, points);
    return stop(0xd799);
  }
  PORT_COVER(level_end_bonus_none);
  spent(s, LEVEL_END_RUN_D796);
  return stop_with_a(s, 0xd799, BONUS_SOUND_NONE);
}

// Its words, and blanks, by turns three times, five ticks each.
static uint32_t bonus_flash(End* s) {
  const uint16_t turn = data(s, W_COUNT) & 0x0002u;
  const uint16_t how = wram_r16(s->w, (uint16_t)(s->c->s + 1));
  const uint16_t words = wram_r16(s->w, (uint16_t)(s->c->s + 3));
  spent(s, LEVEL_END_RUN_D7A3);
  print(s, 0xd7b2, data(s, (uint16_t)(words + turn)), how, 0);
  set_nz16(s->c, 0);
  return stop(0xd7b2);
}

static uint32_t bonus_heard(End* s) {
  set_data(s, W_COUNT, FLASHES);
  spent(s, LEVEL_END_RUN_D79D);
  return bonus_flash(s);
}

static uint32_t bonus_shown(End* s) {
  spent(s, LEVEL_END_RUN_D7B6);
  return stop_with_a(s, 0xd7b9, FLASH_TICKS);
}

static uint32_t bonus_flashed(End* s) {
  count_down_at(s, W_COUNT);
  const uint16_t left = count_down_at(s, W_COUNT);
  spent(s, LEVEL_END_RUN_D7BD);
  if (took(s, !negative(left))) return bonus_flash(s);
  pull16(s->w, s->c);
  pull16(s->w, s->c);
  spent(s, LEVEL_END_RUN_D7C5);
  return stop_with_a(s, 0xd7ca, FLASHED_TICKS);
}

// --- The handlers -----------------------------------------------------------

// `$82:C56B`: with both playing, 1,000 points to whoever saved more, and
// none on a draw. It goes to `$82:D774` by a `JMP`, so its return is the
// list's.
static uint32_t more_saved(End* s) {
  spent(s, LEVEL_END_RUN_C56B);
  if (!took(s, (data(s, W_PLAYING) & data(s, W_PLAYING_B)) != 0))
    return lone_rts(s);
  const uint16_t a = saved(s, 0), b = saved(s, 1);
  const bool a_more = at_least(s, a, b);
  spent(s, LEVEL_END_RUN_C574);
  if (took(s, a == b)) return lone_rts(s);
  spent(s, LEVEL_END_RUN_C57C);
  if (took(s, !a_more)) {
    spent(s, LEVEL_END_RUN_C58A);
    return pay(s, 0x1000, 0xc5ed, 1);
  }
  PORT_COVER(level_end_more_saved);
  spent(s, LEVEL_END_RUN_C57E);
  return pay(s, 0x1000, 0xc599, 0);
}

// `$82:C499`: 1,000 points to each player who saved ten, playing or not.
static uint32_t ten_saved_a(End* s) {
  const bool ten = at_least(s, saved(s, 0), 10);
  spent(s, LEVEL_END_RUN_C499);
  if (took(s, !ten)) return 0xc4ad;
  PORT_COVER(level_end_ten_saved);
  spent(s, LEVEL_END_RUN_C4A1);
  return pay_and_return(s, 0xc4aa, 0x1000, 0xc4c5, 0);
}

static uint32_t ten_saved_b(End* s) {
  const bool ten = at_least(s, saved(s, 1), 10);
  spent(s, LEVEL_END_RUN_C4AD);
  if (took(s, !ten)) return lone_rts(s);
  spent(s, LEVEL_END_RUN_C4B5);
  return pay_and_return(s, 0xc4c1, 0x1000, 0xc517, 1);
}

// Thirteen handlers are one shape. Some first ask something of both players
// (a tally of theirs both, or the two's neighbours saved); then for each
// player in turn: are they playing, does their tally pass, and if so the
// bonus is paid. What differs is how a tally passes:
typedef enum {
  BONUS_AT_LEAST,      // the player's tally is at least the mark
  BONUS_NONE,          // ...is nought
  BONUS_WITH_OTHER,    // ...is not nought, and with the other's at the mark
  BONUS_EITHER,        // the two's tallies are not nought between them
  BONUS_SHARED,        // one tally for both, at the mark, asked once first
  BONUS_CHEERLEADERS,  // the two's neighbours saved, at the mark, asked once
                       // first; and a player paid has their own bonus too
} BonusShape;

typedef struct {
  uint16_t at;
  BonusShape shape;
  uint16_t tally;  // the first player's; the second's is the next word
  uint16_t limit;
  uint16_t points;  // in decimal
  uint16_t words[2];
  uint16_t part[2];  // where each player's part begins
  uint16_t done;     // its `RTS`
  LevelEndRun first;  // its runs are in a row from here, in the listing's order
} Bonus;

static const Bonus TALLY_BONUSES[] = {
    {0xc3b9, BONUS_CHEERLEADERS, 0x1f9c, 0x000a, 0x1000, {0xc3f1, 0xc445},
     {0xc3c5, 0xc3d9}, 0xc3f0, LEVEL_END_RUN_C3B9},
    {0xc641, BONUS_SHARED, 0x1fc2, 0x0032, 0x2000, {0xc66f, 0xc6c3},
     {0xc649, 0xc65a}, 0xc66e, LEVEL_END_RUN_C641},
    {0xc717, BONUS_AT_LEAST, 0x1fc4, 0x000a, 0x5000, {0xc74d, 0xc79f},
     {0xc717, 0xc730}, 0xc74c, LEVEL_END_RUN_C717},
    {0xc7f3, BONUS_AT_LEAST, 0x1fc8, 0x012c, 0x1000, {0xc829, 0xc87d},
     {0xc7f3, 0xc80c}, 0xc828, LEVEL_END_RUN_C7F3},
    {0xc8d1, BONUS_NONE, 0x1fcc, 0x0000, 0x1000, {0xc901, 0xc955},
     {0xc8d1, 0xc8e7}, 0xc900, LEVEL_END_RUN_C8D1},
    {0xc9a9, BONUS_AT_LEAST, 0x1fdc, 0x000a, 0x1000, {0xc9df, 0xca33},
     {0xc9a9, 0xc9c2}, 0xc9de, LEVEL_END_RUN_C9A9},
    {0xca87, BONUS_AT_LEAST, 0x1fe0, 0x0028, 0x1000, {0xcabd, 0xcb11},
     {0xca87, 0xcaa0}, 0xcabc, LEVEL_END_RUN_CA87},
    {0xcb65, BONUS_AT_LEAST, 0x1fd4, 0x000a, 0x1000, {0xcb9b, 0xcbef},
     {0xcb65, 0xcb7e}, 0xcb9a, LEVEL_END_RUN_CB65},
    {0xcc43, BONUS_WITH_OTHER, 0x1fd0, 0x0007, 0x5000, {0xcc85, 0xccd9},
     {0xcc43, 0xcc62}, 0xcc84, LEVEL_END_RUN_CC43},
    {0xcd2d, BONUS_WITH_OTHER, 0x1fd8, 0x000a, 0x1000, {0xcd6f, 0xcdc3},
     {0xcd2d, 0xcd4c}, 0xcd6e, LEVEL_END_RUN_CD2D},
    {0xce17, BONUS_WITH_OTHER, 0x1fe8, 0x0002, 0x2000, {0xce59, 0xcead},
     {0xce17, 0xce36}, 0xce58, LEVEL_END_RUN_CE17},
    {0xcf01, BONUS_WITH_OTHER, 0x1fec, 0x0002, 0x9900, {0xcf43, 0xcf97},
     {0xcf01, 0xcf20}, 0xcf42, LEVEL_END_RUN_CF01},
    {0xcfeb, BONUS_EITHER, 0x1fe4, 0x0000, 0x9900, {0xd023, 0xd077},
     {0xcfeb, 0xd005}, 0xd022, LEVEL_END_RUN_CFEB},
};

#define TALLY_BONUS_COUNT ((int)(sizeof TALLY_BONUSES / sizeof TALLY_BONUSES[0]))

static bool asks_both_first(const Bonus* b) {
  return b->shape == BONUS_CHEERLEADERS || b->shape == BONUS_SHARED;
}

// How many runs a player's own test takes, after the one that asks whether
// they are playing.
static int own_test_runs(const Bonus* b) {
  switch (b->shape) {
    case BONUS_WITH_OTHER: return 2;
    case BONUS_AT_LEAST:
    case BONUS_NONE:
    case BONUS_EITHER: return 1;
    default: return 0;
  }
}

static void cover_bonus(uint16_t at) {
  switch (at) {
    case 0xc3b9: PORT_COVER(level_end_ten_cheerleaders); break;
    case 0xc641: PORT_COVER(level_end_massive_destruction); break;
    case 0xc717: PORT_COVER(level_end_pass_completion); break;
    case 0xc7f3: PORT_COVER(level_end_weed_cutting); break;
    case 0xc8d1: PORT_COVER(level_end_no_bazooka); break;
    case 0xc9a9: PORT_COVER(level_end_martian_bubbled); break;
    case 0xca87: PORT_COVER(level_end_monster_frozen); break;
    case 0xcb65: PORT_COVER(level_end_extermination); break;
    case 0xcc43: PORT_COVER(level_end_chainsaw_begone); break;
    case 0xcd2d: PORT_COVER(level_end_fish_fry); break;
    case 0xce17: PORT_COVER(level_end_frankenstein_bonus); break;
    case 0xcf01: PORT_COVER(level_end_vampire_destroyed); break;
    case 0xcfeb: PORT_COVER(level_end_bonus_cfeb); break;
  }
}

// Does player `p`'s tally pass? Each test is a run, and the first that fails
// is a branch taken past the payment.
static bool tally_passes(End* s, const Bonus* b, int p, LevelEndRun run) {
  const uint16_t mine = data(s, (uint16_t)(b->tally + 2 * p));
  const uint16_t other = data(s, (uint16_t)(b->tally + 2 - 2 * p));
  switch (b->shape) {
    case BONUS_AT_LEAST: {
      const bool passes = at_least(s, mine, b->limit);
      spent(s, run);
      return !took(s, !passes);
    }
    case BONUS_NONE:
      spent(s, run);
      return !took(s, mine != 0);
    case BONUS_EITHER:
      spent(s, run);
      return !took(s, plus(s, mine, other) == 0);
    case BONUS_WITH_OTHER: {
      spent(s, run);
      if (took(s, mine == 0)) return false;
      const bool passes = at_least(s, plus(s, mine, other), b->limit);
      spent(s, run + 1);
      return !took(s, !passes);
    }
    default:
      return true;
  }
}

// The handler from player `p`'s part on: the first who earns it is paid,
// and the `JSR` returns to the next part.
static uint32_t tally_bonus_from(End* s, const Bonus* b, int p) {
  LevelEndRun run = b->first + (asks_both_first(b) ? 1 : 0);
  run += p * (2 + own_test_runs(b));
  for (; p < 2; p++, run += 2 + own_test_runs(b)) {
    const uint16_t next = p ? b->done : b->part[1];
    spent(s, run);
    if (took(s, !playing(s, p))) continue;
    if (!tally_passes(s, b, p, run + 1)) continue;
    cover_bonus(b->at);
    if (b->shape == BONUS_CHEERLEADERS)
      count_up_at(s, (uint16_t)(W_OWN_BONUS + 2 * p));
    spent(s, run + 1 + own_test_runs(b));
    return pay_and_return(s, (uint16_t)(next - 3), b->points, b->words[p], p);
  }
  return lone_rts(s);
}

// Its test for both, which fails past both parts to the `RTS`.
static uint32_t tally_bonus(End* s, const Bonus* b) {
  if (!asks_both_first(b)) return tally_bonus_from(s, b, 0);
  uint16_t total = data(s, b->tally);
  if (b->shape == BONUS_CHEERLEADERS)
    total = plus(s, total, data(s, (uint16_t)(b->tally + 2)));
  const bool passes = at_least(s, total, b->limit);
  spent(s, b->first);
  if (took(s, !passes)) return lone_rts(s);
  return tally_bonus_from(s, b, 0);
}

// The block of one that begins at `pc`, if `pc` is one of theirs.
static bool tally_bonus_block(End* s, uint16_t pc, uint32_t* next) {
  for (int i = 0; i < TALLY_BONUS_COUNT; i++) {
    const Bonus* b = &TALLY_BONUSES[i];
    if (pc == b->at) *next = tally_bonus(s, b);
    else if (pc == b->part[1]) *next = tally_bonus_from(s, b, 1);
    else if (pc == b->done) *next = lone_rts(s);
    else continue;
    return true;
  }
  return false;
}

static const Bonus* tally_bonus_at(uint16_t at) {
  for (int i = 0; i < TALLY_BONUS_COUNT; i++)
    if (TALLY_BONUSES[i].at == at) return &TALLY_BONUSES[i];
  return 0;
}

static bool bonus_ported(uint16_t at) {
  return at == 0xc499 || at == 0xc56b || at == 0xd0cb || tally_bonus_at(at);
}

// --- `$82:D0CB`: the level's own bonus ----------------------------------------
//
// A player whose `$1FF0` word is set has the level's own: a routine of the
// level's, by `$82:D1EE`, and then 2,000 points. Most levels' do nothing.
// Some put a level to be played again in `$1F50`. Two show words of their
// own and wait for a pad, with no points or with 9,900, and then go back
// past both the 2,000 points and the second player.

#define LEVEL_BONUS_POINTS 0x2000u

static bool level_bonus_ported(uint16_t at) {
  switch (at) {
    case 0xd117:
    case 0xd118:
    case 0xd126:
    case 0xd159:
    case 0xd17d:
      return true;
  }
  return false;
}

static uint32_t level_bonus_from(End* s, int p) {
  static const LevelEndRun RUNS[2][4] = {
      {LEVEL_END_RUN_D0CB, LEVEL_END_RUN_D0D0, LEVEL_END_RUN_D0D5,
       LEVEL_END_RUN_D0E0},
      {LEVEL_END_RUN_D0EF, LEVEL_END_RUN_D0F4, LEVEL_END_RUN_D0F9,
       LEVEL_END_RUN_D104},
  };
  for (; p < 2; p++) {
    spent(s, RUNS[p][0]);
    if (took(s, !playing(s, p))) continue;
    spent(s, RUNS[p][1]);
    if (took(s, data(s, (uint16_t)(W_OWN_BONUS + 2 * p)) == 0)) continue;
    set_data(s, W_AT, (uint16_t)(2 * p));
    const uint16_t level = data(s, W_LEVEL);
    set_c(s->c, (level & 0x8000u) != 0);  // `ASL`
    spent(s, RUNS[p][2]);
    const uint16_t to =
        data(s, (uint16_t)(LEVEL_BONUSES + (uint16_t)(level << 1)));
    const uint16_t at = p ? 0xd104 : 0xd0e0;
    if (!level_bonus_ported(to)) {
      s->k->lost = true;
      return stop(at);
    }
    spent(s, RUNS[p][3]);
    return jsr(s, at, to);
  }
  return lone_rts(s);
}

// Back from the level's routine: the 2,000 points.
static uint32_t level_bonus_paid(End* s, int p) {
  if (!p) PORT_COVER(level_end_level_bonus);
  spent(s, p ? LEVEL_END_RUN_D107 : LEVEL_END_RUN_D0E3);
  return pay_and_return(s, p ? 0xd113 : 0xd0ec, LEVEL_BONUS_POINTS,
                        p ? 0xd2b2 : 0xd25e, p);
}

// `$82:D118`: the level's word from `$82:D17E`, if any, is a level to be
// played again.
static uint32_t level_again(End* s) {
  const uint16_t level = data(s, W_LEVEL);
  set_c(s->c, (level & 0x8000u) != 0);  // `ASL`
  const uint16_t again = data(s, (uint16_t)(0xd17e + (uint16_t)(level << 1)));
  spent(s, LEVEL_END_RUN_D118);
  if (took(s, again == 0)) return lone_rts(s);
  set_data(s, W_LEVEL_AGAIN, again);
  spent(s, LEVEL_END_RUN_D122);
  return rts(s);
}

// `$82:D126` and `$82:D159`: words of the level's own for whichever player
// it is, worth `points`; and then, for `$82:D126`, a wait for a pad.
typedef struct {
  uint16_t points;
  uint16_t words[2];
  LevelEndRun runs[3];  // the test, and each player's payment
  uint16_t jsr_at[2];
} LevelWords;

static const LevelWords LEVEL_WORDS_WAITED = {
    0x0000, {0xd30a, 0xd35a},
    {LEVEL_END_RUN_D126, LEVEL_END_RUN_D12B, LEVEL_END_RUN_D139},
    {0xd134, 0xd145}};
static const LevelWords LEVEL_WORDS_PAID = {
    0x9900, {0xd3ae, 0xd3fe},
    {LEVEL_END_RUN_D159, LEVEL_END_RUN_D15E, LEVEL_END_RUN_D16C},
    {0xd167, 0xd178}};

static uint32_t level_words(End* s, const LevelWords* l) {
  spent(s, l->runs[0]);
  const int p = took(s, data(s, W_AT) != 0) ? 1 : 0;
  spent(s, l->runs[1 + p]);
  return pay_and_return(s, l->jsr_at[p], l->points, l->words[p], p);
}

// ...and back from them, the return to the 2,000 points dropped: back to
// the list.
static uint32_t level_words_over(End* s, LevelEndRun run) {
  pull16(s->w, s->c);
  spent(s, run);
  return rts(s);
}

static uint32_t level_words_wait(End* s) {
  spent(s, LEVEL_END_RUN_D148);
  return stop_with_a(s, 0xd14b, 1);
}

static uint32_t level_words_waited(End* s) {
  const uint16_t pads = data(s, W_PADS_A) | data(s, W_PADS_B);
  spent(s, LEVEL_END_RUN_D14F);
  if (took(s, pads == 0)) return level_words_wait(s);
  return level_words_over(s, LEVEL_END_RUN_D157);
}

// --- Where each block of theirs begins ----------------------------------------

static bool bonus_block(End* s, uint16_t pc, uint32_t* next) {
  if (tally_bonus_block(s, pc, next)) return true;
  switch (pc) {
    case 0xc259: *next = bonuses_begin(s); break;
    case 0xc282:
    case 0xc297:
      spent(s, pc == 0xc282 ? LEVEL_END_RUN_C282 : LEVEL_END_RUN_C297);
      s->k->taken++;
      *next = bonus_back(s);
      break;
    case 0xc299: *next = bonus_tick(s); break;
    case 0xc2ab: *next = bonus_back(s); break;
    case 0xc2ae: *next = bonus_counted(s); break;
    case 0xc2b1: *next = bonuses_paid(s); break;
    case 0xc2b4: *next = lives_paid(s); break;
    case 0xc2b7: *next = all_counted(s); break;
    case 0xc2c4: *next = all_paid(s); break;
    case 0xc2c6: *next = count_up(s); break;
    case 0xc2f8: *next = counted_a(s); break;
    case 0xc327: *next = counted_b(s); break;
    case 0xc33b: *next = count_shown(s); break;
    case 0xc342: *next = count_waited(s); break;
    case 0xc499: *next = ten_saved_a(s); break;
    case 0xc4ad: *next = ten_saved_b(s); break;
    case 0xc4c4: *next = lone_rts(s); break;
    case 0xc56b: *next = more_saved(s); break;
    case 0xd0cb: *next = level_bonus_from(s, 0); break;
    case 0xd0e3: *next = level_bonus_paid(s, 0); break;
    case 0xd0ef: *next = level_bonus_from(s, 1); break;
    case 0xd107: *next = level_bonus_paid(s, 1); break;
    case 0xd116:
    case 0xd117:
    case 0xd17d: *next = lone_rts(s); break;
    case 0xd118: *next = level_again(s); break;
    case 0xd126:
      PORT_COVER(level_end_level_words);
      *next = level_words(s, &LEVEL_WORDS_WAITED);
      break;
    case 0xd137:
      spent(s, LEVEL_END_RUN_D137);
      s->k->taken++;
      *next = level_words_wait(s);
      break;
    case 0xd148: *next = level_words_wait(s); break;
    case 0xd14f: *next = level_words_waited(s); break;
    case 0xd159: *next = level_words(s, &LEVEL_WORDS_PAID); break;
    case 0xd16a:
      spent(s, LEVEL_END_RUN_D16A);
      s->k->taken++;
      *next = level_words_over(s, LEVEL_END_RUN_D17B);
      break;
    case 0xd17b: *next = level_words_over(s, LEVEL_END_RUN_D17B); break;
    case 0xd774: *next = bonus_pay(s); break;
    case 0xd79d: *next = bonus_heard(s); break;
    case 0xd7b6: *next = bonus_shown(s); break;
    case 0xd7bd: *next = bonus_flashed(s); break;
    case 0xd7ce: *next = lone_rts(s); break;
    default: return false;
  }
  return true;
}

// --- Where each block begins ------------------------------------------------

// The block at `pc`, which hands back where it goes next, or `STOP` and the
// instruction it stopped on. An address none of them knows is turned down.
static uint32_t block(End* s, uint16_t pc) {
  uint32_t next;
  if (screen_block(s, pc, &next) || saved_and_lives_block(s, pc, &next) ||
      bonus_block(s, pc, &next))
    return next;
  s->k->lost = true;
  return stop(pc);
}

void level_end_run(Wram* w, const Rom* rom, PortCpu* c, LevelEndWork* k) {
  End s = {w, rom, c, k};
  k->v_known = true;
  uint32_t pc = c->pc & 0xffffu;
  for (int i = 0; i < 4096; i++) {
    pc = block(&s, (uint16_t)pc);
    if (pc & STOP) {
      c->pc = pc & 0xffffffu;
      return;
    }
  }
  k->lost = true;
}
