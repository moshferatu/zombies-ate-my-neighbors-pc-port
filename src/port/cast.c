// The cast after level 48 -- see port/cast.h.
//
// What is written here is what the screen does, and beside it what the ROM
// spends doing it, in order: `spent` names each run of the listing as it is
// gone through, `took` a branch taken, and `write_reg` a write to the
// console. The carry and overflow are kept as the ROM leaves them, because a
// sleep saves them on the thread's stack; and at each stop the registers the
// next routine reads.

#include "port/cast.h"

#include "port/coverage.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  CastWork* k;
  uint8_t bank;  // the code's
  int taken_run;
} Cast;

// A step hands back the address it goes to next, in its bank, or `STOP`
// and the instruction it stopped on.
#define STOP 0x01000000u

// --- Its words ---------------------------------------------------------------

#define W_BRIGHTNESS 0x136cu
#define W_FRAME 0x0008u          // copied into a record as it is made
#define W_COLOURS_WAIT 0x0046u   // the colours' job: frames to the next set
#define W_COLOURS_SET 0x0048u    // ...and which of six
#define W_FIXED_COLOUR 0x1370u   // what the storm's job sends to `$2132`
#define W_PAD_A 0x006eu
#define W_PAD_B 0x0070u
#define PAD_START 0x1000u
#define BLANKED 0x0080u

// The screen's page.
#define DP_TEXT 0x00             // a far address: where the count is written
#define DP_LIMIT 0x04            // the count's end
#define DP_KIND 0x06             // which of the eighteen
#define DP_RECORD 0x08           // the record that shows them
#define DP_COUNT 0x16

// A record's words.
#define REC_FLAGS 0x00
#define REC_X 0x02
#define REC_X_FRACTION 0x04
#define REC_Y 0x06
#define REC_PICTURES 0x08        // a far address
#define REC_PICTURES_BANK 0x0a
#define REC_BORN 0x0c
#define REC_0E 0x0e
#define REC_PALETTE 0x10

#define COUNT_TEXT 0x0038u       // in bank 0: the count's line, as words
#define COUNT_MOST 0x03e7u       // 999

// Its tables, in bank `$80`.
#define KIND_PICTURES 0x8e9au    // a far address a kind, four bytes apart
#define KIND_TALLY 0x8ee6u       // where each kind's kills are kept
#define KIND_END_PICTURES 0x8f0au  // and the pictures it ends on, with a bank
#define COLOURS_AT 0xa2e2u       // the six sets' offsets...
#define COLOURS 0xa2eeu          // ...into these
#define COLOURS_SETS 6
#define COLOURS_FRAMES 0x000au   // frames between sets, less one
#define COLOURS_FIRST 0x0020u    // the colour they are sent to
#define COLOURS_JOB 0xa2abu

// The words it writes, in bank `$80`.
#define WORDS_TITLE 0x8e5eu
#define WORDS_COUNT_BLANK 0x8e84u
#define WORDS_BLANK 0x8e70u
#define WORDS_BLANK_SIGN 0x8e92u
#define WORDS_KIND 0x8e76u
#define WORDS_SIGN 0x8e6au

// The storm's, in bank `$82`.
#define STORM_PALETTES 0xe0a4u
#define STORM_FLASH 0xe082u      // a flash's pictures
#define STORM_FLASHED 0xf9a7u    // ...and what the record shows after
#define STORM_JOB 0xe076u
#define STORM_BRIGHT 0x00efu     // the fixed colour while it is lit

// --- Memory ------------------------------------------------------------------

static uint16_t field(const Cast* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(Cast* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word read through the data bank: a table of its own, or low memory.
static uint16_t data(const Cast* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)s->c->db << 16 | at);
}

// ...and one written, which is always to low memory.
static void set_data(Cast* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, at, v);
}

static void set_record(Cast* s, uint16_t record, uint16_t at, uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

// --- What the ROM spends, and the flags it leaves ----------------------------

static void spent(Cast* s, int run) { hw_run(&s->k->trace, run); }

static bool took(Cast* s, bool taken) {
  if (taken) hw_run(&s->k->trace, s->taken_run);
  return taken;
}

static void write_reg(Cast* s, uint16_t reg, uint8_t v) {
  hw_w8(&s->k->trace, reg, v);
}

// `CMP`: the carry is whether `a` is at least `b`; N and Z are the
// difference's.
static bool at_least(Cast* s, uint16_t a, uint16_t b) {
  cmp16(s->c, a, b);
  return a >= b;
}

// `CLC : ADC`: a sum, and the flags it leaves.
static uint16_t plus(Cast* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  return adc16(s->c, a, b);
}

// `ASL : ASL`: four apiece, and the carry the second leaves.
static uint16_t times_four(Cast* s, uint16_t v) {
  set_c(s->c, (v & 0x4000u) != 0);
  return (uint16_t)(v << 2);
}

// `LDA #` with an 8-bit accumulator: the top byte stays.
static void a8(Cast* s, uint8_t v) {
  s->c->a = (uint16_t)((s->c->a & 0xff00u) | v);
  set_nz8(s->c, v);
}

// --- Calls, returns and stops ------------------------------------------------

// A `JSR` at `at`: its return is left on the stack.
static void jsr(Cast* s, uint16_t at) {
  push16(s->w, s->c, (uint16_t)(at + 2));
}

// An `RTS`: where it goes is what it pulls, and one on.
static uint32_t rts(Cast* s) { return (uint16_t)(pull16(s->w, s->c) + 1); }

// ...where the screen goes on at `at`. Any other return is one this file does
// not know, and the stretch is turned down.
static void back_to(Cast* s, uint16_t at) {
  if (rts(s) != at) s->k->lost = true;
}

static uint32_t stop(const Cast* s, uint16_t at) {
  return STOP | (uint32_t)s->bank << 16 | at;
}

// A stop where the next routine reads only A and the status byte: a sleep,
// which saves it on the thread's stack, or a sound.
static uint32_t stop_with_a(Cast* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  s->k->only_a = true;
  return stop(s, at);
}

// A stop with A as the ROM leaves it, and N and Z its.
static uint32_t stop_a(Cast* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  return stop(s, at);
}

// A call with A, and Y loaded last.
static uint32_t call_ay(Cast* s, uint16_t at, uint16_t a, uint16_t y) {
  s->c->a = a;
  s->c->y = y;
  set_nz16(s->c, y);
  return stop(s, at);
}

// ...with X as well, loaded before Y.
static uint32_t call_axy(Cast* s, uint16_t at, uint16_t a, uint16_t x,
                         uint16_t y) {
  s->c->x = x;
  return call_ay(s, at, a, y);
}

// `text_print_lines`: words in bank `$80`, where they say.
static uint32_t print_lines(Cast* s, uint16_t at, uint16_t words) {
  return call_axy(s, at, CAST_BANK, words, 0);
}

// `thread_set_handler` with nothing: `LDA #0 : TAY`.
static uint32_t no_handler(Cast* s, uint16_t at) {
  return call_ay(s, at, 0, 0);
}

// --- The count's line ----------------------------------------------------------

// `STA [$00]`: a word of the count's line. The pointer is always the line in
// bank 0, which is low memory.
static void put(Cast* s, uint16_t v) {
  const uint32_t at = (uint32_t)wram_r8(s->w, (uint16_t)(s->c->d + DP_TEXT + 2))
                          << 16 |
                      field(s, DP_TEXT);
  if ((at & 0x400000u) || (at & 0xffffu) >= 0x1fffu) {
    s->k->lost = true;  // somewhere this file does not write
    return;
  }
  wram_w16(s->w, at & 0xffffu, v);
}

// ...and `INC $00`: on a byte.
static void put_on(Cast* s, uint16_t v) {
  put(s, v);
  const uint16_t next = (uint16_t)(field(s, DP_TEXT) + 1);
  set_field(s, DP_TEXT, next);
  set_nz16(s->c, next);
}

// `STA $4204 : SEP #$20 : LDA #by : STA $4206`, and the quotient and the
// remainder read back after the wait.
static uint16_t divide(Cast* s, uint16_t dividend, int to_dividend,
                       int to_divisor, uint8_t by, uint16_t* remainder) {
  spent(s, to_dividend);
  write_reg(s, 0x4204, (uint8_t)dividend);
  write_reg(s, 0x4205, (uint8_t)(dividend >> 8));
  a8(s, by);
  spent(s, to_divisor);
  write_reg(s, 0x4206, by);
  *remainder = (uint16_t)(dividend % by);
  return (uint16_t)(dividend / by);
}

// `$80:8D60`: the count written, with what goes before it in X and Y, its
// digits with no noughts in front, then shown.
static uint32_t write_count(Cast* s, uint16_t count, uint16_t x, uint16_t y) {
  push16(s->w, s->c, count);
  set_nz8(s->c, 0);  // `LDA #0 : XBA`
  set_field(s, DP_TEXT + 1, 0);
  set_field(s, DP_TEXT, COUNT_TEXT);
  put_on(s, x);
  put_on(s, y);
  put_on(s, 0x0006);
  put_on(s, 0);
  pull16(s->w, s->c);
  uint16_t digits = count;
  int next;
  if (!at_least(s, count, 10)) {
    spent(s, CAST_RUN_8D60);
    PORT_COVER(cast_count_digit);
    took(s, true);
    next = 1;
  } else {
    spent(s, CAST_RUN_8D60);
    if (!at_least(s, count, 100)) {
      spent(s, CAST_RUN_8D8A);
      PORT_COVER(cast_count_digits);
      took(s, true);
      next = 10;
    } else {
      spent(s, CAST_RUN_8D8A);
      PORT_COVER(cast_count_hundreds);
      next = 100;
    }
  }
  // The leading digits, each by the divider.
  for (; next > 1; next /= 10) {
    const bool hundreds = next == 100;
    uint16_t rest = 0;
    const uint16_t q = divide(
        s, digits, hundreds ? CAST_RUN_8D8F : CAST_RUN_8DAF,
        hundreds ? CAST_RUN_8D92 : CAST_RUN_8DB2, (uint8_t)next, &rest);
    put_on(s, plus(s, q, '0'));
    digits = rest;
    set_nz16(s->c, rest);
    spent(s, hundreds ? CAST_RUN_8D99 : CAST_RUN_8DB9);
  }
  put_on(s, plus(s, digits, '0'));
  set_nz16(s->c, 0);
  put(s, 0);
  spent(s, CAST_RUN_8DCF);
  return call_axy(s, 0x8de5, 0, COUNT_TEXT, 0);
}

// --- `$80:8BBB`: the screen set up ---------------------------------------------

static uint32_t begins(Cast* s) {
  PORT_COVER(cast_begins);
  const uint16_t b = (uint16_t)(data(s, W_BRIGHTNESS) | BLANKED);
  set_data(s, W_BRIGHTNESS, b);
  spent(s, CAST_RUN_8BBB);
  return stop_a(s, 0x8bc4, b);
}

// `JSL $82:ACF0`, and the big letters' colours it sends first.
static uint32_t letters_sent(Cast* s) {
  push8(s->w, s->c, CAST_BANK);
  push16(s->w, s->c, 0x8bd8);
  spent(s, CAST_RUN_8BD5);
  spent(s, CAST_RUN_ACF0);
  s->bank = 0x82;
  return call_axy(s, 0xacf9, 0x0083, 0xf08c, 0x0100);
}

static uint32_t cache_ask(Cast* s) {
  spent(s, CAST_RUN_8BE5);
  return call_ay(s, 0x8beb, 0x8000, 0x0084);
}

// `$80:8D24`: the record that shows each kind.
static uint32_t record_ask(Cast* s) {
  spent(s, CAST_RUN_8BF3);
  jsr(s, 0x8bf3);
  return stop(s, 0x8d24);
}

// ...in the middle of the screen. It is in A and in Y.
static uint32_t record_made(Cast* s) {
  PORT_COVER(cast_record_made);
  set_field(s, DP_RECORD, s->c->a);
  const uint16_t r = s->c->y;
  set_record(s, r, REC_X, 0x0050);
  set_record(s, r, REC_X_FRACTION, 0);
  set_record(s, r, REC_Y, 0x00b4);
  set_record(s, r, REC_PICTURES, 0);
  set_record(s, r, REC_PICTURES_BANK, 0);
  set_record(s, r, REC_0E, 0);
  set_record(s, r, REC_BORN, data(s, W_FRAME));
  set_record(s, r, REC_FLAGS, (uint16_t)(0xc001u | data(s, r + REC_FLAGS)));
  spent(s, CAST_RUN_8D28);
  return no_handler(s, 0x8d5b);
}

// `$80:8D10`: the first layer and the sprites, and the big letters.
static uint32_t record_handled(Cast* s) {
  spent(s, CAST_RUN_8D5F);
  back_to(s, 0x8bf6);
  spent(s, CAST_RUN_8BF6);
  jsr(s, 0x8bf6);
  a8(s, 0x11);
  spent(s, CAST_RUN_8D10);
  write_reg(s, 0x212c, 0x11);
  s->c->a = 0x0080;
  s->c->x = WORDS_TITLE;
  set_nz16(s->c, WORDS_TITLE);
  spent(s, CAST_RUN_8D17);
  return stop(s, 0x8d1f);
}

// `$80:8CCD`: five threads for the storm, one a call.
static const struct {
  uint16_t at;
  CastRun run;
} STORMS[] = {{0x8ccd, CAST_RUN_8CCD}, {0x8cd7, CAST_RUN_8CD7},
              {0x8ce1, CAST_RUN_8CE1}, {0x8ceb, CAST_RUN_8CEB},
              {0x8cf5, CAST_RUN_8CF5}};

static uint32_t storm_spawn(Cast* s, int i) {
  if (i == 0) PORT_COVER(cast_storm_asked);
  spent(s, STORMS[i].run);
  return call_ay(s, (uint16_t)(STORMS[i].at + 6), (uint16_t)CAST_STORM_PC,
                 CAST_STORM_BANK);
}

static uint32_t title_written(Cast* s) {
  spent(s, CAST_RUN_8D23);
  back_to(s, 0x8bf9);
  spent(s, CAST_RUN_8BF9);
  jsr(s, 0x8bf9);
  return storm_spawn(s, 0);
}

// ...and the job that turns the colours over.
static uint32_t storm_begun(Cast* s) {
  set_data(s, W_COLOURS_WAIT, 0);
  set_data(s, W_COLOURS_SET, 0);
  spent(s, CAST_RUN_8CFF);
  return call_ay(s, 0x8d0b, COLOURS_JOB, CAST_BANK);
}

// Back to fade in.
static uint32_t colours_asked(Cast* s) {
  spent(s, CAST_RUN_8D0F);
  back_to(s, 0x8bfc);
  return stop(s, 0x8bfc);
}

// --- `$80:8C04`: the roll call ---------------------------------------------------

// A turn: the last's words cleared, and the record shows nothing for half a
// second.
static uint32_t turn(Cast* s) {
  spent(s, CAST_RUN_8C09);
  jsr(s, 0x8c09);
  spent(s, CAST_RUN_8E29);
  return print_lines(s, 0x8e32, WORDS_COUNT_BLANK);
}

static uint32_t faded_in(Cast* s) {
  PORT_COVER(cast_faded_in);
  spent(s, CAST_RUN_8C00);
  jsr(s, 0x8c00);
  set_field(s, DP_KIND, 0);
  set_nz16(s->c, 0);
  spent(s, CAST_RUN_8C04);
  return turn(s);
}

static uint32_t count_cleared(Cast* s) {
  spent(s, CAST_RUN_8E36);
  back_to(s, 0x8c0c);
  spent(s, CAST_RUN_8C0C);
  jsr(s, 0x8c0c);
  spent(s, CAST_RUN_8E06);
  return print_lines(s, 0x8e0f, WORDS_BLANK);
}

static uint32_t words_cleared(Cast* s) {
  spent(s, CAST_RUN_8E13);
  back_to(s, 0x8c0f);
  spent(s, CAST_RUN_8C0F);
  jsr(s, 0x8c0f);
  spent(s, CAST_RUN_8DEA);
  return print_lines(s, 0x8df3, WORDS_BLANK_SIGN);
}

static uint32_t blanks_written(Cast* s) {
  spent(s, CAST_RUN_8DF7);
  back_to(s, 0x8c12);
  const uint16_t r = field(s, DP_RECORD);
  set_record(s, r, REC_PICTURES, 0);
  set_record(s, r, REC_PICTURES_BANK, 0);
  spent(s, CAST_RUN_8C12);
  return stop_with_a(s, 0x8c1d, 0x001e);
}

// After the last kind, Start.
static uint32_t start_wait(Cast* s) {
  spent(s, CAST_RUN_8C93);
  return stop_with_a(s, 0x8c96, 1);
}

// The kind's pictures given to the record, and a second to see them. A bank
// of nought means the kinds are over.
static uint32_t blank_waited(Cast* s) {
  const uint16_t at = times_four(s, field(s, DP_KIND));
  const uint16_t r = field(s, DP_RECORD);
  s->c->x = at;
  s->c->y = r;
  set_record(s, r, REC_PICTURES, data(s, (uint16_t)(KIND_PICTURES + at)));
  const uint16_t bank = data(s, (uint16_t)(KIND_PICTURES + 2 + at));
  set_record(s, r, REC_PICTURES_BANK, bank);
  spent(s, CAST_RUN_8C21);
  if (took(s, bank == 0)) {
    PORT_COVER(cast_last_turn);
    return start_wait(s);
  }
  PORT_COVER(cast_turn);
  spent(s, CAST_RUN_8C36);
  return stop_with_a(s, 0x8c39, 0x003c);
}

// Its words, with sound `$10`, and twenty frames.
static uint32_t shown_waited(Cast* s) {
  spent(s, CAST_RUN_8C3D);
  jsr(s, 0x8c3d);
  spent(s, CAST_RUN_8E14);
  return stop_with_a(s, 0x8e17, 0x0010);
}

static uint32_t words_heard(Cast* s) {
  spent(s, CAST_RUN_8E1B);
  return print_lines(s, 0x8e24, WORDS_KIND);
}

static uint32_t words_written(Cast* s) {
  spent(s, CAST_RUN_8E28);
  back_to(s, 0x8c40);
  spent(s, CAST_RUN_8C40);
  return stop_with_a(s, 0x8c43, 0x0014);
}

static uint32_t words_waited(Cast* s) {
  spent(s, CAST_RUN_8C47);
  jsr(s, 0x8c47);
  spent(s, CAST_RUN_8DF8);
  return print_lines(s, 0x8e01, WORDS_SIGN);
}

// The count from nought, written at each step.
static uint32_t count_step(Cast* s) {
  const uint16_t count = field(s, DP_COUNT);
  spent(s, CAST_RUN_8C63);
  jsr(s, 0x8c6b);
  return write_count(s, count, 0x0011, 0x0013);
}

// How many of the kind were killed, as far as 999; the next kind is
// counted on.
static uint32_t sign_written(Cast* s) {
  spent(s, CAST_RUN_8E05);
  back_to(s, 0x8c4a);
  const uint16_t kind = field(s, DP_KIND);
  set_field(s, DP_KIND, (uint16_t)(kind + 1));
  set_c(s->c, (kind & 0x8000u) != 0);  // `ASL`
  const uint16_t tally = data(s, (uint16_t)(KIND_TALLY + (uint16_t)(kind << 1)));
  uint16_t limit = data(s, tally);
  const bool most = at_least(s, limit, COUNT_MOST + 1);
  spent(s, CAST_RUN_8C4A);
  if (!took(s, !most)) {
    PORT_COVER(cast_count_most);
    limit = COUNT_MOST;
    spent(s, CAST_RUN_8C5C);
  }
  set_field(s, DP_LIMIT, limit);
  set_field(s, DP_COUNT, 0);
  spent(s, CAST_RUN_8C5F);
  return count_step(s);
}

// Written: a step up, with its sound, or the count's end, with sound 6.
static uint32_t count_written(Cast* s) {
  spent(s, CAST_RUN_8DE9);
  back_to(s, 0x8c6e);
  const bool over = at_least(s, field(s, DP_COUNT), field(s, DP_LIMIT));
  spent(s, CAST_RUN_8C6E);
  if (took(s, over)) {
    spent(s, CAST_RUN_8C86);
    jsr(s, 0x8c86);
    spent(s, CAST_RUN_8E37);
    return stop_with_a(s, 0x8e3a, 0x0006);
  }
  PORT_COVER(cast_counted);
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) + 1);
  set_field(s, DP_COUNT, count);
  spent(s, CAST_RUN_8C74);
  return stop_with_a(s, 0x8c79, 0x000e);
}

static uint32_t count_heard(Cast* s) {
  spent(s, CAST_RUN_8C7D);
  return stop_with_a(s, 0x8c80, 0x0005);
}

static uint32_t count_waited(Cast* s) {
  spent(s, CAST_RUN_8C84);
  took(s, true);
  return count_step(s);
}

// `$80:8E37`: the kind's last pictures, in the bank beside them if it is
// not nought.
static uint32_t end_heard(Cast* s) {
  const uint16_t at = times_four(s, (uint16_t)(field(s, DP_KIND) - 1));
  s->c->x = at;
  const uint16_t bank = data(s, (uint16_t)(KIND_END_PICTURES + 2 + at));
  spent(s, CAST_RUN_8E3E);
  if (took(s, bank == 0)) {
    PORT_COVER(cast_end_same_bank);
  } else {
    PORT_COVER(cast_end_bank);
    s->c->y = field(s, DP_RECORD);
    set_record(s, s->c->y, REC_PICTURES_BANK, bank);
    spent(s, CAST_RUN_8E49);
  }
  spent(s, CAST_RUN_8E4E);
  return stop_a(s, 0x8e51, data(s, (uint16_t)(KIND_END_PICTURES + at)));
}

// ...over: the record shows nothing, and two seconds.
static uint32_t end_played(Cast* s) {
  const uint16_t r = field(s, DP_RECORD);
  s->c->x = r;
  set_record(s, r, REC_PICTURES, 0);
  set_record(s, r, REC_PICTURES_BANK, 0);
  spent(s, CAST_RUN_8E55);
  back_to(s, 0x8c89);
  spent(s, CAST_RUN_8C89);
  return stop_with_a(s, 0x8c8c, 0x0078);
}

static uint32_t turn_waited(Cast* s) {
  spent(s, CAST_RUN_8C90);
  return turn(s);
}

// Start on either pad, and nothing with it; then fade out.
static uint32_t start_waited(Cast* s) {
  const uint16_t a = data(s, W_PAD_A);
  at_least(s, a, PAD_START);
  spent(s, CAST_RUN_8C9A);
  if (took(s, a == PAD_START)) {
    PORT_COVER(cast_start_a);
    s->c->a = a;
    return stop(s, 0x8caa);
  }
  const uint16_t b = data(s, W_PAD_B);
  at_least(s, b, PAD_START);
  spent(s, CAST_RUN_8CA2);
  if (took(s, b != PAD_START)) {
    PORT_COVER(cast_waits);
    return start_wait(s);
  }
  PORT_COVER(cast_start_b);
  s->c->a = b;
  return stop(s, 0x8caa);
}

// Faded out: the colour maths as a level has it, and back.
static uint32_t faded_out(Cast* s) {
  PORT_COVER(cast_ends);
  a8(s, 0xa0);
  spent(s, CAST_RUN_8CAE);
  write_reg(s, 0x2125, 0xa0);
  a8(s, 0x10);
  spent(s, CAST_RUN_8CB5);
  write_reg(s, 0x2130, 0x10);
  a8(s, 0xa2);
  spent(s, CAST_RUN_8CBA);
  write_reg(s, 0x2131, 0xa2);
  a8(s, 0xe5);
  spent(s, CAST_RUN_8CBF);
  write_reg(s, 0x2132, 0xe5);
  wram_w8(s->w, W_FIXED_COLOUR, 0);
  spent(s, CAST_RUN_8CC4);
  write_reg(s, 0x2132, 0);
  spent(s, CAST_RUN_8CCA);
  back_to(s, 0x8c03);
  return stop(s, 0x8c03);
}

// --- `$80:A2AB`, the colours' job ------------------------------------------------
//
// Every eleven frames the next of six sets of 16 colours, sent to `$20`.
// The carry set at its `RTL` keeps it on the queue.

static uint32_t colours_job(Cast* s) {
  const uint16_t wait = (uint16_t)(data(s, W_COLOURS_WAIT) - 1);
  set_data(s, W_COLOURS_WAIT, wait);
  set_nz16(s->c, wait);
  spent(s, CAST_RUN_A2AB);
  if (took(s, !(wait & 0x8000u))) {
    PORT_COVER(cast_colours_wait);
    set_c(s->c, true);
    spent(s, CAST_RUN_A2E0);
    return stop(s, 0xa2e1);
  }
  set_data(s, W_COLOURS_WAIT, COLOURS_FRAMES);
  uint16_t set = (uint16_t)(data(s, W_COLOURS_SET) + 1);
  set_data(s, W_COLOURS_SET, set);
  const bool wraps = at_least(s, set, COLOURS_SETS);
  spent(s, CAST_RUN_A2B0);
  if (took(s, !wraps)) {
    PORT_COVER(cast_colours_turn);
  } else {
    PORT_COVER(cast_colours_wrap);
    set = 0;
    set_data(s, W_COLOURS_SET, 0);
    spent(s, CAST_RUN_A2C1);
  }
  set_c(s->c, (set & 0x8000u) != 0);  // `ASL`
  push16(s->w, s->c, COLOURS_FIRST);
  const uint16_t from = plus(
      s, data(s, (uint16_t)(COLOURS_AT + (uint16_t)(set << 1))), COLOURS);
  spent(s, CAST_RUN_A2C7);
  return call_axy(s, 0xa2db, CAST_BANK, from, COLOURS_FIRST);
}

static uint32_t colours_job_sent(Cast* s) {
  const uint16_t a = pull16(s->w, s->c);
  set_c(s->c, true);
  spent(s, CAST_RUN_A2DF);
  return stop_a(s, 0xa2e1, a);
}

static uint32_t screen_step(Cast* s, uint16_t pc) {
  switch (pc) {
    case 0x8bbb: return begins(s);
    case 0x8bd5: return letters_sent(s);
    case 0x8be5: return cache_ask(s);
    case 0x8bf3: return record_ask(s);
    case 0x8d28: return record_made(s);
    case 0x8d5f: return record_handled(s);
    case 0x8d23: return title_written(s);
    case 0x8cd7: return storm_spawn(s, 1);
    case 0x8ce1: return storm_spawn(s, 2);
    case 0x8ceb: return storm_spawn(s, 3);
    case 0x8cf5: return storm_spawn(s, 4);
    case 0x8cff: return storm_begun(s);
    case 0x8d0f: return colours_asked(s);
    case 0x8c00: return faded_in(s);
    case 0x8e36: return count_cleared(s);
    case 0x8e13: return words_cleared(s);
    case 0x8df7: return blanks_written(s);
    case 0x8c21: return blank_waited(s);
    case 0x8c3d: return shown_waited(s);
    case 0x8e1b: return words_heard(s);
    case 0x8e28: return words_written(s);
    case 0x8c47: return words_waited(s);
    case 0x8e05: return sign_written(s);
    case 0x8de9: return count_written(s);
    case 0x8c7d: return count_heard(s);
    case 0x8c84: return count_waited(s);
    case 0x8e3e: return end_heard(s);
    case 0x8e55: return end_played(s);
    case 0x8c90: return turn_waited(s);
    case 0x8c9a: return start_waited(s);
    case 0x8cae: return faded_out(s);
    case 0xa2ab: return colours_job(s);
    case 0xa2df: return colours_job_sent(s);
  }
  s->k->lost = true;
  return stop(s, pc);
}

// --- The storm ---------------------------------------------------------------------
//
// Each of five threads, over and over: a flash somewhere at random, with
// sound 6, and half the time the screen lit; then a random sleep. Most of its
// stops are for a random number, which comes back in A.

// After the first sleep, a part of a second at random.
static uint32_t storm_waited(Cast* s) {
  spent(s, CAST_STORM_RUN_DF6F);
  return stop_with_a(s, 0xdf72, s->c->a & 0x003f);
}

// A turn of the loop: a number for across.
static uint32_t storm_turn(Cast* s) {
  const uint16_t r = field(s, DP_RECORD);
  s->c->y = r;
  set_nz16(s->c, r);
  spent(s, CAST_STORM_RUN_DF7C);
  return stop(s, 0xdf7e);
}

static uint32_t storm_record(Cast* s) {
  set_field(s, DP_RECORD, s->c->a);
  spent(s, CAST_STORM_RUN_DF7A);
  return storm_turn(s);
}

// Across, but not in the middle, where the monster is: another number.
static uint32_t storm_across(Cast* s) {
  const uint16_t x = s->c->a;
  const bool right = at_least(s, x, 0x0050);
  spent(s, CAST_STORM_RUN_DF82);
  if (!took(s, !right)) {
    const bool past = at_least(s, x, 0x00a0);
    spent(s, CAST_STORM_RUN_DF87);
    if (!took(s, past)) {
      PORT_COVER(cast_storm_across_again);
      spent(s, CAST_STORM_RUN_DF8C);
      took(s, true);
      return stop(s, 0xdf7e);
    }
  }
  set_record(s, s->c->y, REC_X, x);
  set_record(s, s->c->y, REC_X_FRACTION, 0);
  spent(s, CAST_STORM_RUN_DF8E);
  return stop_a(s, 0xdf97, 0);
}

// Down, above 140; then the flash's record, and a number for its palette.
static uint32_t storm_down(Cast* s) {
  const uint16_t y = s->c->a;
  const bool low = at_least(s, y, 0x008c);
  spent(s, CAST_STORM_RUN_DF9B);
  if (took(s, low)) {
    PORT_COVER(cast_storm_down_again);
    return stop(s, 0xdf97);
  }
  const uint16_t r = s->c->y;
  set_record(s, r, REC_Y, y);
  set_record(s, r, REC_PICTURES, 0);
  set_record(s, r, REC_PICTURES_BANK, 0x008f);
  set_record(s, r, REC_BORN, data(s, W_FRAME));
  set_record(s, r, REC_0E, 0);
  spent(s, CAST_STORM_RUN_DFA0);
  return stop_a(s, 0xdfbb, 0);
}

static uint32_t storm_palette(Cast* s) {
  const uint16_t which = s->c->a & 0x0007u;
  set_c(s->c, false);  // `ASL` of under eight
  s->c->x = (uint16_t)(which << 1);
  const uint16_t r = s->c->y;
  set_record(s, r, REC_PALETTE, data(s, (uint16_t)(STORM_PALETTES + s->c->x)));
  set_record(s, r, REC_FLAGS, (uint16_t)(0xc018u | data(s, r + REC_FLAGS)));
  spent(s, CAST_STORM_RUN_DFBF);
  return no_handler(s, 0xdfd7);
}

static uint32_t storm_handled(Cast* s) {
  spent(s, CAST_STORM_RUN_DFDB);
  return stop_a(s, 0xdfde, STORM_FLASH);
}

static uint32_t storm_played(Cast* s) {
  spent(s, CAST_STORM_RUN_DFE2);
  return stop_with_a(s, 0xdfe5, 0x0006);
}

// After the flash, and a number for the light.
static uint32_t storm_heard(Cast* s) {
  const uint16_t r = field(s, DP_RECORD);
  s->c->x = r;
  set_record(s, r, REC_PICTURES, STORM_FLASHED);
  spent(s, CAST_STORM_RUN_DFE9);
  return stop_a(s, 0xdff1, STORM_FLASHED);
}

// Half the time, the screen lit (`$82:E01F`): the colour maths adds the
// fixed colour to everything, and the job sends it.
static uint32_t storm_lights(Cast* s) {
  const uint16_t lit = s->c->a & 0x0040u;
  set_nz16(s->c, lit);
  spent(s, CAST_STORM_RUN_DFF5);
  if (took(s, lit == 0)) {
    PORT_COVER(cast_storm_unlit);
    spent(s, CAST_STORM_RUN_DFFF);
    return stop_with_a(s, 0xe002, 0x0005);
  }
  PORT_COVER(cast_storm_lit);
  spent(s, CAST_STORM_RUN_DFFA);
  jsr(s, 0xdffa);
  a8(s, 0x00);
  spent(s, CAST_STORM_RUN_E01F);
  write_reg(s, 0x2130, 0x00);
  a8(s, 0x3f);
  spent(s, CAST_STORM_RUN_E026);
  write_reg(s, 0x2131, 0x3f);
  wram_w8(s->w, W_FIXED_COLOUR, 0xe0);
  set_data(s, W_FIXED_COLOUR, STORM_BRIGHT);
  spent(s, CAST_STORM_RUN_E02B);
  return call_ay(s, 0xe03e, STORM_JOB, CAST_STORM_BANK);
}

static uint32_t storm_lit(Cast* s) {
  spent(s, CAST_STORM_RUN_E042);
  return stop_with_a(s, 0xe045, 0x0021);
}

static uint32_t storm_thunder(Cast* s) {
  spent(s, CAST_STORM_RUN_E049);
  return stop_with_a(s, 0xe04c, 0x0003);
}

// ...and dark again.
static uint32_t storm_dark(Cast* s) {
  set_data(s, W_FIXED_COLOUR, 0);
  spent(s, CAST_STORM_RUN_E050);
  return call_ay(s, 0xe059, STORM_JOB, CAST_STORM_BANK);
}

// The record cleared, and a number for the sleep.
static uint32_t storm_flashed(Cast* s) {
  const uint16_t r = field(s, DP_RECORD);
  s->c->x = r;
  set_nz16(s->c, r);
  set_record(s, r, REC_PICTURES, 0);
  set_record(s, r, REC_PICTURES_BANK, 0);
  spent(s, CAST_STORM_RUN_E006);
  return stop(s, 0xe00e);
}

// The colour maths as a level has it, and back to the loop.
static uint32_t storm_unlit(Cast* s) {
  a8(s, 0xa0);
  spent(s, CAST_STORM_RUN_E05D);
  write_reg(s, 0x2125, 0xa0);
  a8(s, 0x10);
  spent(s, CAST_STORM_RUN_E064);
  write_reg(s, 0x2130, 0x10);
  a8(s, 0xa2);
  spent(s, CAST_STORM_RUN_E069);
  write_reg(s, 0x2131, 0xa2);
  a8(s, 0xe5);
  spent(s, CAST_STORM_RUN_E06E);
  write_reg(s, 0x2132, 0xe5);
  spent(s, CAST_STORM_RUN_E073);
  back_to(s, 0xdffd);
  spent(s, CAST_STORM_RUN_DFFD);
  took(s, true);
  return storm_flashed(s);
}

static uint32_t storm_slept(Cast* s) {
  spent(s, CAST_STORM_RUN_E016);
  return storm_turn(s);
}

// `$82:E076`, the job: the fixed colour's byte sent, and taken off the
// queue.
static uint32_t storm_job(Cast* s) {
  PORT_COVER(cast_storm_job);
  const uint8_t v = (uint8_t)data(s, W_FIXED_COLOUR);
  a8(s, v);
  spent(s, CAST_STORM_RUN_E076);
  write_reg(s, 0x2132, v);
  set_c(s->c, false);
  spent(s, CAST_STORM_RUN_E07E);
  return stop(s, 0xe081);
}

static uint32_t storm_step(Cast* s, uint16_t pc) {
  switch (pc) {
    case 0xdf6f: return storm_waited(s);
    case 0xdf7a: return storm_record(s);
    case 0xdf82: return storm_across(s);
    case 0xdf9b: return storm_down(s);
    case 0xdfbf: return storm_palette(s);
    case 0xdfdb: return storm_handled(s);
    case 0xdfe2: return storm_played(s);
    case 0xdfe9: return storm_heard(s);
    case 0xdff5: return storm_lights(s);
    case 0xe006: return storm_flashed(s);
    case 0xe016: return storm_slept(s);
    case 0xe042: return storm_lit(s);
    case 0xe049: return storm_thunder(s);
    case 0xe050: return storm_dark(s);
    case 0xe05d: return storm_unlit(s);
    case 0xe076: return storm_job(s);
  }
  s->k->lost = true;
  return stop(s, pc);
}

// --- The two machines --------------------------------------------------------

void cast_work_init(CastWork* k) {
  k->trace.n = 0;
  k->trace.cap = CAST_TRACE_STEPS;
  k->trace.full = false;
  k->trace.step = k->steps;
  k->lost = false;
  k->only_a = false;
}

void cast_run(Wram* w, const Rom* rom, PortCpu* c, CastWork* k) {
  Cast s = {w, rom, c, k, CAST_BANK, CAST_RUN_TAKEN};
  const uint32_t pc = screen_step(&s, (uint16_t)c->pc);
  c->pc = pc & 0xffffffu;
}

void cast_storm_run(Wram* w, const Rom* rom, PortCpu* c, CastWork* k) {
  Cast s = {w, rom, c, k, CAST_STORM_BANK, CAST_STORM_RUN_TAKEN};
  const uint32_t pc = storm_step(&s, (uint16_t)c->pc);
  c->pc = pc & 0xffffffu;
}
