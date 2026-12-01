// Dr. Tongue and his head, and its shot -- see port/dr_tongue.h.
//
// What is written here is what they do, and beside it what the ROM spends
// doing it, in order: `spent` names each run of the listing as it is gone
// through, and `took` a branch taken. A stop answers for the flags, and for
// the registers the routine it calls reads, which `stop_reads` lists.

#include "port/dr_tongue.h"

#include "port/coverage.h"
#include "port/oam.h"
#include "port/rng.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  DrTongueWork* k;
} DrTongue;

// A block hands back the 24-bit address it goes to next, or `STOP` and the
// instruction it stopped on.
#define STOP 0x01000000u
#define AT(a) (0x830000u | (a))

// --- Its words ---------------------------------------------------------------

#define W_LOAD 0x00deu           // the level's load
#define W_FRAME 0x0008u          // copied into a record as it is made
#define W_TICK 0x0020u
#define W_SOUNDS 0x1f52u
#define W_PLANE_X 0x1e62u        // where it is on its layer...
#define W_PLANE_Y 0x1e64u
#define W_PLANE_DX 0x1e66u       // ...the picture's offsets...
#define W_PLANE_DY 0x1e68u
#define W_PLANE_AT_X 0x1e6au     // ...and where on the layer it is drawn
#define W_PLANE_AT_Y 0x1e6cu
#define W_PLANE_SCROLL_X 0x1e6eu
#define W_PLANE_SCROLL_Y 0x1e70u
#define W_ONE_SRC 0x1e58u        // `boss_bg_queue_one`'s four words
#define W_ONE_BANK 0x1e5au
#define W_ONE_BYTES 0x1e56u
#define W_ONE_VRAM 0x1e5cu
#define W_FIGURE 0x0028u         // the figure's far address, for the queue
#define W_FIGURE_BANK 0x002au
#define W_BEARING_X 0x00a2u      // `$83:BD1D`'s two words
#define W_BEARING_Y 0x00a4u
#define W_BOX 0x0038u            // `actor_notify_box`'s box: four words...
#define W_BOX_RIGHT 0x003au
#define W_BOX_TOP 0x003cu
#define W_BOX_BOTTOM 0x003eu
#define W_BOX_KIND 0x0040u       // ...and what it is
#define W_PLAYER_RECORDS 0x00d2u // a word for each player, nought for none
#define W7E_MOSAIC 0x6db2u       // in bank `$7E`
#define W7E_SNAKEOID_UP 0x6058u

// Its page.
#define DP_AT_X 0x00             // the point it was given, and a place to
#define DP_AT_Y 0x02             // begin a thread at, and what to begin it
#define DP_ARG 0x04              // with
#define DP_ARG2 0x06
#define DP_RECORD DR_TONGUE_DP_RECORD
#define DP_LIFE DR_TONGUE_DP_LIFE
#define DP_TONGUES 0x16          // how many are out, of three
#define DP_TONGUE 0x18           // three of these four words, 8 apart: the
#define DP_TONGUE_LEFT 0x1a      // record or none; frames to go out, or
#define DP_TONGUE_DX 0x1c        // negative to come back; and its step
#define DP_TONGUE_DY 0x1e
#define DP_SPIT_LEFT 0x30        // frames to its next shots
#define DP_X 0x32
#define DP_Y 0x34
#define DP_COUNT 0x36
#define DP_STEP_X 0x38           // which way it sweeps...
#define DP_STEP_Y 0x3a           // ...across, or up and down
#define DP_WAY DR_TONGUE_DP_WAY
#define DP_FACING DR_TONGUE_DP_FACING
#define DP_STATE DR_TONGUE_DP_STATE
#define DP_TARGET DR_TONGUE_DP_TARGET
#define DP_PICTURE 0x44          // the picture it wants...
#define DP_SHOWN 0x46            // ...the one up...
#define DP_MIRRORED 0x48         // ...and `$8000` to have it mirrored
#define DP_BROKEN DR_TONGUE_DP_BROKEN
#define DP_HEALTH DR_TONGUE_DP_HEALTH
#define DP_HIT DR_TONGUE_DP_HIT
#define DP_FLASH DR_TONGUE_DP_FLASH
#define DP_HIT_BY DR_TONGUE_DP_HIT_BY
#define DP_TO_X 0x54             // where it would go
#define DP_TO_Y 0x56
#define DP_PROBE_X 0x58
#define DP_PROBE_Y 0x5a
#define DP_STUNG DR_TONGUE_DP_STUNG
#define DP_LEFT DR_TONGUE_DP_LEFT
#define DP_PICTURE_TICKS 0x60
#define DP_TEMP DR_TONGUE_DP_TEMP

// The shot's page.
#define SHOT_RECORD DR_TONGUE_SHOT_DP_RECORD
#define SHOT_X 0x0a
#define SHOT_Y 0x0c
#define SHOT_DX 0x0e
#define SHOT_DY 0x10
#define SHOT_WAY 0x12
#define SHOT_GONE DR_TONGUE_SHOT_DP_GONE
#define SHOT_FRAME 0x16
#define SHOT_FRAME_LEFT 0x18
#define SHOT_LEFT 0x1a           // frames to fly
#define SHOT_FLASH 0x1c          // frames hidden

// A record's words.
#define REC_FLAGS 0x00
#define REC_X 0x02
#define REC_X_FRACTION 0x04
#define REC_Y 0x06
#define REC_PICTURES 0x08
#define REC_PICTURES_BANK 0x0a
#define REC_BORN 0x0c
#define REC_COLLIDE_ID 0x0e
#define REC_PALETTE 0x10

// Its tables, in bank `$83`.
#define T_WAY_STEP 0xb9a9u       // a way's step across and down, 4 apart
#define T_WAY_STEP_Y 0xb9abu
#define T_PART_AT 0xb9cdu        // each record's place, 4 apart
#define T_PART_AT_Y 0xb9cfu
#define T_SPIT_AT 0xb9e5u        // where its shots begin, 4 apart
#define T_SPIT_AT_Y 0xb9e7u
#define T_FIGURES 0xba47u        // a picture's far address...
#define T_FIGURES_BANK 0xba49u
#define T_FIGURE_AT 0xba7fu      // ...and its offsets
#define T_FIGURE_AT_Y 0xba81u
#define T_TONGUE_OUT 0xbbf2u     // a tongue's pictures going out down...
#define T_TONGUE_OUT_MOVING 0xbbfau  // ...or across...
#define T_TONGUE_BACK 0xbc02u    // ...and coming back
#define T_TONGUE_WAY 0xbc81u     // a way's step, picture and flags, 8 apart
#define T_TONGUE_WAY_DY 0xbc83u
#define T_TONGUE_WAY_PICTURE 0xbc85u
#define T_TONGUE_WAY_FLAGS 0xbc87u
#define T_PROBES 0xbdc8u         // its two probes, 4 apart
#define T_PROBES_Y 0xbdcau
#define T_FACING_PICTURE 0xbf26u
#define T_PUFFS_AT 0xbfafu       // a life's three puffs, 4 apart
#define T_PUFFS_AT_Y 0xbfb1u
#define T_PART_PICTURES 0xc5ceu  // each record's picture, and its flags
#define T_PART_FLAGS 0xc5d0u
#define T_BLINK 0xc78fu          // Dr. Tongue's two pictures
#define T_DEATH_PUFFS_AT 0xc909u // its death's twelve puffs, 4 apart
#define T_DEATH_PUFFS_AT_Y 0xc90bu
#define T_SHOT_TURN 0xcb34u      // a way's turn across and down, 4 apart
#define T_SHOT_TURN_DY 0xcb36u
#define T_SHOT_FRAMES 0xcb74u
#define T_SHOT_WAY 0xcbdfu       // a way's step, 4 apart
#define T_SHOT_WAY_DY 0xcbe1u

// --- Memory -------------------------------------------------------------------

static uint16_t field(const DrTongue* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(DrTongue* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word through the data bank, `$83`: low memory, or a table of its own.
static uint16_t data(const DrTongue* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)s->c->db << 16 | at);
}

// ...and one written, which is always low memory.
static void set_data(DrTongue* s, uint16_t at, uint16_t v) {
  if (at >= 0x1fffu) {
    s->k->lost = true;  // somewhere this file does not write
    return;
  }
  wram_w16(s->w, at, v);
}

static uint16_t record_word(const DrTongue* s, uint16_t record, uint16_t at) {
  return data(s, (uint16_t)(record + at));
}

static void set_record(DrTongue* s, uint16_t record, uint16_t at, uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

static uint16_t mosaic(const DrTongue* s) { return wram_r16(s->w, W7E_MOSAIC); }
static void set_mosaic(DrTongue* s, uint16_t v) { wram_w16(s->w, W7E_MOSAIC, v); }

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// `DEC` and `INC` of a word on the page.
static uint16_t dec_field(DrTongue* s, uint16_t at) {
  const uint16_t v = (uint16_t)(field(s, at) - 1);
  set_field(s, at, v);
  return v;
}

static uint16_t inc_field(DrTongue* s, uint16_t at) {
  const uint16_t v = (uint16_t)(field(s, at) + 1);
  set_field(s, at, v);
  return v;
}

// --- What the ROM spends, and the flags it leaves -------------------------------
//
// The carry and overflow are kept as the ROM leaves them: a sleep saves them
// on the thread's stack, and a draw adds the carry in. N and Z are set at
// each stop, as the last instruction before it leaves them.

static void spent(DrTongue* s, int run) { hw_run(&s->k->trace, run); }

static bool took(DrTongue* s, bool taken) {
  if (taken) hw_run(&s->k->trace, DR_TONGUE_RUN_TAKEN);
  return taken;
}

static bool carry(const DrTongue* s) { return flag(s->c, PORT_P_C); }

// `CMP`: the carry is whether `a` is at least `b`.
static bool at_least(DrTongue* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a >= b;
}

// `ADC` with the carry as it stands; `CLC : ADC`; `SEC : SBC`.
static uint16_t adc(DrTongue* s, uint16_t a, uint16_t b) {
  s->k->v_unknown = false;
  return adc16(s->c, a, b);
}

static uint16_t plus(DrTongue* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  return adc(s, a, b);
}

static uint16_t less(DrTongue* s, uint16_t a, uint16_t b) {
  set_c(s->c, true);
  s->k->v_unknown = false;
  return sbc16(s->c, a, b);
}

// `ASL` and `LSR`, and the carry each leaves.
static uint16_t twice(DrTongue* s, uint16_t v) {
  set_c(s->c, negative(v));
  return (uint16_t)(v << 1);
}

static uint16_t half(DrTongue* s, uint16_t v) {
  set_c(s->c, (v & 1u) != 0);
  return (uint16_t)(v >> 1);
}

static uint16_t fours(DrTongue* s, uint16_t v) { return twice(s, twice(s, v)); }
static uint16_t quarter(DrTongue* s, uint16_t v) { return half(s, half(s, v)); }

// `BPL` over `EOR #$FFFF : INC`: how far, either way, with its run.
static uint16_t distance(DrTongue* s, uint16_t d, int negate) {
  if (took(s, !negative(d))) return d;
  spent(s, negate);
  return (uint16_t)(0 - d);
}

// --- Calls, returns and stops -----------------------------------------------------

// A `JSR` at `at`, going to `to`: its return is left on the stack.
static uint32_t jsr(DrTongue* s, uint16_t at, uint16_t to) {
  push16(s->w, s->c, (uint16_t)(at + 2));
  return AT(to);
}

// An `RTS`: where it goes is what it pulls, and one on.
static uint32_t rts(DrTongue* s) {
  return AT((uint16_t)(pull16(s->w, s->c) + 1));
}

// ...where the thread goes on at `at`. Any other return is one this file
// does not know, and the stretch is turned down.
static void back_to(DrTongue* s, uint16_t at) {
  if (rts(s) != AT(at)) s->k->lost = true;
}

// A `JSL` at `at` made here, and its `RTL`.
static void jsl(DrTongue* s, uint16_t at) {
  push8(s->w, s->c, DR_TONGUE_BANK);
  push16(s->w, s->c, (uint16_t)(at + 3));
}

static void rtl(DrTongue* s) {
  pull16(s->w, s->c);
  pull8(s->w, s->c);
}

// A stop at `at`, a call the harness makes. Which registers that routine
// reads is `stop_reads`'s, below; N and Z are `nz`'s, as the last
// instruction before the call leaves them.
static uint32_t stop_nz(DrTongue* s, uint16_t at, uint16_t nz) {
  set_nz16(s->c, nz);
  return STOP | AT(at);
}

// ...with A, which it loaded last.
static uint32_t stop_a(DrTongue* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  return stop_nz(s, at, a);
}

// ...with A and Y, Y last: `LDA #pc : LDY #bank` and the like.
static uint32_t stop_ay(DrTongue* s, uint16_t at, uint16_t a, uint16_t y) {
  s->c->a = a;
  s->c->y = y;
  return stop_nz(s, at, y);
}

// ...with X and Y, Y last: a point.
static uint32_t stop_xy(DrTongue* s, uint16_t at, uint16_t x, uint16_t y) {
  s->c->x = x;
  s->c->y = y;
  return stop_nz(s, at, y);
}

static uint32_t stop_axy(DrTongue* s, uint16_t at, uint16_t a, uint16_t x,
                         uint16_t y) {
  s->c->a = a;
  return stop_xy(s, at, x, y);
}

// A sleep, or a sound: A alone.
static uint32_t sleeps(DrTongue* s, uint16_t at, uint16_t ticks) {
  return stop_a(s, at, ticks);
}

// `thread_spawn`: the thread at `$83:pc`, at `$00` and `$02`.
static uint32_t begins(DrTongue* s, uint16_t at, uint16_t pc) {
  return stop_ay(s, at, pc, DR_TONGUE_BANK);
}

// `JSL rng_next` at `at`, which adds the carry in.
static uint16_t draw(DrTongue* s, uint16_t at) {
  RngResult r;
  jsl(s, at);
  rng_next(s->w, carry(s), &r);
  rtl(s);
  spent(s, r.v ? DR_TONGUE_RUN_RNG_TWICE : DR_TONGUE_RUN_RNG_ONCE);
  set_c(s->c, r.c);
  set_v(s->c, r.v);
  s->k->v_unknown = false;
  return r.a;
}

// `$83:BDD0`, by its `JSR`: would a probe stand at a point? The Snakeoid's
// `$82:A214`, which pushes its page and the point less 17, and pulls both.
// Carry set: no.
static bool wide(DrTongue* s, uint16_t x, uint16_t y) {
  PortCpu* c = s->c;
  TerrainRegs r;
  TerrainWideWork work = {{0}};
  push16(s->w, c, c->d);
  push16(s->w, c, (uint16_t)(x - 0x0011u));
  pull16(s->w, c);
  terrain_blocked_wide_low_counted(s->w, x, y, &r, &work);
  pull16(s->w, c);
  for (int i = 0; i < WIDE_BLOCK_COUNT; i++)
    hw_run_n(&s->k->trace, DR_TONGUE_RUN_WIDE + i, work.blocks[i]);
  set_c(c, r.blocked);
  s->k->v_unknown = true;
  return r.blocked;
}

// The `RTS` at `$83:C6B3` goes to its state, the routine at `$40`, which
// must be one of the seven.
static uint32_t dispatched(DrTongue* s, uint32_t state) {
  switch (state) {
    case AT(0xc030): case AT(0xc0d4): case AT(0xc199): case AT(0xc256):
    case AT(0xc31b): case AT(0xc3fd): case AT(0xc518):
      return state;
  }
  s->k->lost = true;
  return state;
}

// --- `$83:BA17`: its picture on its layer ------------------------------------------

// Picture `picture` of its set: the figure and its offsets, mirrored when
// `$48` is negative, and put up at (24, 64) by `boss_bg_queue`, or its flip.
static uint32_t picture(DrTongue* s, uint16_t picture) {
  const uint16_t at = fours(s, picture);
  set_data(s, W_FIGURE, data(s, (uint16_t)(T_FIGURES + at)));
  set_data(s, W_FIGURE_BANK, data(s, (uint16_t)(T_FIGURES_BANK + at)));
  uint16_t dx = data(s, (uint16_t)(T_FIGURE_AT + at));
  const uint16_t mirrored = field(s, DP_MIRRORED);
  s->c->a = dx;
  bit16(s->c, mirrored);  // `BIT $48`: N and V
  s->k->v_unknown = false;
  spent(s, DR_TONGUE_RUN_BA17);
  if (!took(s, !negative(mirrored))) {
    dx = (uint16_t)(0 - dx);
    spent(s, DR_TONGUE_RUN_BA2D);
  }
  set_data(s, W_PLANE_DX, dx);
  set_data(s, W_PLANE_DY, data(s, (uint16_t)(T_FIGURE_AT_Y + at)));
  spent(s, DR_TONGUE_RUN_BA31);
  const bool flip = took(s, mirrored != 0);
  if (flip) {
    PORT_COVER(dr_tongue_picture_mirrored);
    spent(s, DR_TONGUE_RUN_BA43);
    jsr(s, 0xba43, 0xba06);
  } else {
    PORT_COVER(dr_tongue_picture_plain);
    spent(s, DR_TONGUE_RUN_BA3E);
    jsr(s, 0xba3e, 0xb9f5);
  }
  set_data(s, W_PLANE_AT_X, 0x0018);
  set_data(s, W_PLANE_AT_Y, 0x0040);
  spent(s, flip ? DR_TONGUE_RUN_BA06 : DR_TONGUE_RUN_B9F5);
  s->c->a = 0x0040;
  return stop_nz(s, flip ? 0xba12 : 0xba01, 0x0040);
}

static uint32_t picture_up(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BA05);
  back_to(s, 0xba41);
  spent(s, DR_TONGUE_RUN_BA41);
  took(s, true);
  spent(s, DR_TONGUE_RUN_BA46);
  return rts(s);
}

static uint32_t picture_flip_up(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BA16);
  back_to(s, 0xba46);
  spent(s, DR_TONGUE_RUN_BA46);
  return rts(s);
}

// --- `$83:BB27`: each frame, its place, its flash and its scroll --------------------

// `$83:BAE0`: where it is on its layer; once the last picture is up, every
// twelve frames the picture it wants.
static uint32_t place(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB27);
  jsr(s, 0xbb27, 0xbae0);
  set_data(s, W_PLANE_X, field(s, DP_X));
  set_data(s, W_PLANE_Y, field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_BAE0);
  jsl(s, 0xbaea);
  const uint16_t busy = data(s, W_BG_DMA_CURSOR);
  spent(s, DR_TONGUE_RUN_80E0);
  rtl(s);
  spent(s, DR_TONGUE_RUN_BAEE);
  if (took(s, busy != 0)) {
    spent(s, DR_TONGUE_RUN_BB09);
    return rts(s);
  }
  const uint16_t ticks = dec_field(s, DP_PICTURE_TICKS);
  spent(s, DR_TONGUE_RUN_BAF0);
  if (took(s, !negative(ticks))) {
    spent(s, DR_TONGUE_RUN_BB09);
    return rts(s);
  }
  PORT_COVER(dr_tongue_picture_ticks);
  set_field(s, DP_PICTURE_TICKS, 0x000c);
  const uint16_t want = field(s, DP_PICTURE) | field(s, DP_MIRRORED);
  at_least(s, want, field(s, DP_SHOWN));
  spent(s, DR_TONGUE_RUN_BAF4);
  if (took(s, want == field(s, DP_SHOWN))) {
    spent(s, DR_TONGUE_RUN_BB09);
    return rts(s);
  }
  PORT_COVER(dr_tongue_picture_new);
  set_field(s, DP_SHOWN, want);
  spent(s, DR_TONGUE_RUN_BB01);
  jsr(s, 0xbb06, 0xba17);
  return picture(s, want & 0x7fffu);
}

static uint32_t placed(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB09);
  return rts(s);
}

// `$83:BAB7`: its flash: two frames white when it was hit, and then its
// colours put back.
static uint32_t flash(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB2A);
  jsr(s, 0xbb2a, 0xbab7);
  spent(s, DR_TONGUE_RUN_BAB7);
  if (!took(s, field(s, DP_FLASH) == 0)) {
    const uint16_t left = dec_field(s, DP_FLASH);
    spent(s, DR_TONGUE_RUN_BABB);
    if (took(s, left != 0)) {
      spent(s, DR_TONGUE_RUN_BADF);
      return rts(s);
    }
    PORT_COVER(dr_tongue_unflash);
    spent(s, DR_TONGUE_RUN_BABF);
    return stop_ay(s, 0xbac5, 0xffd1, 0x0092);
  }
  const uint16_t hit = field(s, DP_HIT);
  s->c->a = 0;
  bit16(s->c, hit);  // `BIT $4E`: N and V
  s->k->v_unknown = false;
  spent(s, DR_TONGUE_RUN_BACA);
  if (took(s, !negative(hit))) {
    spent(s, DR_TONGUE_RUN_BADF);
    return rts(s);
  }
  PORT_COVER(dr_tongue_flash);
  set_field(s, DP_HIT, 0);
  set_field(s, DP_FLASH, 0x0002);
  spent(s, DR_TONGUE_RUN_BACE);
  return stop_ay(s, 0xbadb, 0xffc3, 0x0095);
}

static uint32_t unflashed(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BAC9);
  return rts(s);
}

static uint32_t flashed(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BADF);
  return rts(s);
}

// `$83:BB0A`: its layer's scroll, from where it is and where it is drawn.
static uint32_t scroll(DrTongue* s) {
  set_data(s, W_PLANE_SCROLL_X,
           less(s, plus(s, data(s, W_PLANE_DX), data(s, W_PLANE_X)),
                data(s, W_PLANE_AT_X)));
  set_data(s, W_PLANE_SCROLL_Y,
           less(s, plus(s, data(s, W_PLANE_DY), data(s, W_PLANE_Y)),
                data(s, W_PLANE_AT_Y)));
  spent(s, DR_TONGUE_RUN_BB0A);
  return rts(s);
}

static uint32_t flash_done(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB2D);
  jsr(s, 0xbb2d, 0xbb0a);
  return scroll(s);
}

static uint32_t frame_shown(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB30);
  return rts(s);
}

// --- Its tongues ----------------------------------------------------------------------

// `$83:BB31`: no tongue out.
static uint32_t no_tongues(DrTongue* s) {
  set_field(s, DP_TONGUES, 0);
  spent(s, DR_TONGUE_RUN_BB31);
  for (uint16_t at = 0x0010;;) {
    set_field(s, (uint16_t)(DP_TONGUE + at), 0xffff);
    at = less(s, at, 0x0008);
    spent(s, DR_TONGUE_RUN_BB39);
    if (negative(at)) break;
    took(s, true);
  }
  spent(s, DR_TONGUE_RUN_BB43);
  return rts(s);
}

static uint32_t tongue(DrTongue* s);

// `$83:BB44`: each tongue out, from the last.
static uint32_t tongue_next(DrTongue* s) {
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t record = field(s, (uint16_t)(DP_TONGUE + at));
  at_least(s, record, 0xffff);
  spent(s, DR_TONGUE_RUN_BB49);
  if (took(s, record == 0xffff)) return AT(0xbb55);
  spent(s, DR_TONGUE_RUN_BB52);
  jsr(s, 0xbb52, 0xbb60);
  return tongue(s);
}

static uint32_t tongues(DrTongue* s) {
  set_field(s, DP_COUNT, 0x0010);
  spent(s, DR_TONGUE_RUN_BB44);
  return tongue_next(s);
}

static uint32_t tongues_on(DrTongue* s) {
  const uint16_t at = less(s, field(s, DP_COUNT), 0x0008);
  set_field(s, DP_COUNT, at);
  spent(s, DR_TONGUE_RUN_BB55);
  if (took(s, !negative(at))) return tongue_next(s);
  spent(s, DR_TONGUE_RUN_BB5F);
  return rts(s);
}

static uint32_t tongue_done(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BBE1);
  return rts(s);
}

// Drawn back: it is freed.
static uint32_t tongue_gone(DrTongue* s) {
  PORT_COVER(dr_tongue_tongue_gone);
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t record = field(s, (uint16_t)(DP_TONGUE + at));
  set_field(s, (uint16_t)(DP_TONGUE + at), 0xffff);
  spent(s, DR_TONGUE_RUN_BBE2);
  return stop_a(s, 0xbbeb, record);
}

// Out as far as it goes, or stopped by the ground: it draws back for sixteen
// frames.
static uint32_t tongue_turns(DrTongue* s) {
  PORT_COVER(dr_tongue_tongue_turns);
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t record = field(s, (uint16_t)(DP_TONGUE + at));
  set_field(s, (uint16_t)(DP_TONGUE_LEFT + at), 0xfff0);
  set_record(s, record, REC_PICTURES, 0xc3bd);
  set_record(s, record, REC_PICTURES_BANK, 0x0090);
  spent(s, DR_TONGUE_RUN_BBCC);
  return tongue_done(s);
}

// `$83:BB60`: a tongue goes out its way four pixels a frame for as long as
// it was sent, or draws back: every fourth frame of that a picture and a
// box told about it.
static uint32_t tongue(DrTongue* s) {
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t record = field(s, (uint16_t)(DP_TONGUE + at));
  uint16_t left = field(s, (uint16_t)(DP_TONGUE_LEFT + at));
  spent(s, DR_TONGUE_RUN_BB60);
  if (took(s, !negative(left))) {
    PORT_COVER(dr_tongue_tongue_goes);
    left = (uint16_t)(left - 1);
    set_field(s, (uint16_t)(DP_TONGUE_LEFT + at), left);
    spent(s, DR_TONGUE_RUN_BB92);
    if (took(s, negative(left))) return tongue_turns(s);
    push16(s->w, s->c, at);
    const uint16_t frame = half(s, left & 0x000cu);
    push16(s->w, s->c, frame);
    uint16_t pictures;
    spent(s, DR_TONGUE_RUN_BB97);
    if (took(s, field(s, (uint16_t)(DP_TONGUE_DX + at)) == 0)) {
      PORT_COVER(dr_tongue_tongue_down);
      pull16(s->w, s->c);
      pictures = data(s, (uint16_t)(T_TONGUE_OUT + frame));
      spent(s, DR_TONGUE_RUN_BBA7);
    } else {
      PORT_COVER(dr_tongue_tongue_side);
      pull16(s->w, s->c);
      pictures = data(s, (uint16_t)(T_TONGUE_OUT_MOVING + frame));
      spent(s, DR_TONGUE_RUN_BBA1);
      took(s, true);
    }
    set_record(s, record, REC_PICTURES, pictures);
    pull16(s->w, s->c);
    const uint16_t x =
        plus(s, record_word(s, record, REC_X), field(s, (uint16_t)(DP_TONGUE_DX + at)));
    set_record(s, record, REC_X, x);
    push16(s->w, s->c, x);
    const uint16_t y =
        plus(s, record_word(s, record, REC_Y), field(s, (uint16_t)(DP_TONGUE_DY + at)));
    set_record(s, record, REC_Y, y);
    pull16(s->w, s->c);
    spent(s, DR_TONGUE_RUN_BBAB);
    s->c->x = x;
    s->c->y = y;
    set_nz16(s->c, x);  // `PLX`
    return STOP | AT(0xbbc4);
  }
  PORT_COVER(dr_tongue_tongue_back);
  left = (uint16_t)(left + 1);
  set_field(s, (uint16_t)(DP_TONGUE_LEFT + at), left);
  spent(s, DR_TONGUE_RUN_BB66);
  if (!took(s, negative(left))) {
    spent(s, DR_TONGUE_RUN_BB6B);
    return tongue_gone(s);
  }
  const uint16_t back = (uint16_t)(0 - left);
  spent(s, DR_TONGUE_RUN_BB70);
  if (!took(s, (back & 0x0003u) == 0)) {
    spent(s, DR_TONGUE_RUN_BB79);
    return tongue_done(s);
  }
  PORT_COVER(dr_tongue_tongue_bites);
  set_record(s, record, REC_PICTURES,
             data(s, (uint16_t)(T_TONGUE_BACK + half(s, back))));
  s->c->x = record_word(s, record, REC_X);
  s->c->y = record_word(s, record, REC_Y);
  spent(s, DR_TONGUE_RUN_BB7C);
  return jsr(s, 0xbb8c, 0xbedd);
}

static uint32_t tongue_told(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BB8F);
  return tongue_done(s);
}

// Back from the ground's test: it goes on, or turns.
static uint32_t tongue_ground(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BBC8);
  if (took(s, carry(s))) return tongue_turns(s);
  spent(s, DR_TONGUE_RUN_BBCA);
  took(s, true);
  return tongue_done(s);
}

static uint32_t tongue_freed(DrTongue* s) {
  dec_field(s, DP_TONGUES);
  spent(s, DR_TONGUE_RUN_BBEF);
  return rts(s);
}

// `$83:BC0A`: a tongue sent out, for `$00` frames, the way `$02` says, if
// fewer than three are and a place is free.
static uint32_t send_tongue(DrTongue* s) {
  const bool full = at_least(s, field(s, DP_TONGUES), 0x0003);
  spent(s, DR_TONGUE_RUN_BC0A);
  if (took(s, full)) {
    spent(s, DR_TONGUE_RUN_BC23);
    return rts(s);
  }
  uint16_t at = 0x0010;
  spent(s, DR_TONGUE_RUN_BC11);
  for (;;) {
    const uint16_t record = field(s, (uint16_t)(DP_TONGUE + at));
    at_least(s, record, 0xffff);
    spent(s, DR_TONGUE_RUN_BC14);
    if (took(s, record == 0xffff)) break;
    at = less(s, at, 0x0008);
    spent(s, DR_TONGUE_RUN_BC1B);
    if (!took(s, !negative(at))) {
      spent(s, DR_TONGUE_RUN_BC23);
      return rts(s);
    }
  }
  PORT_COVER(dr_tongue_tongue_out);
  const uint16_t out = inc_field(s, DP_TONGUES);
  push16(s->w, s->c, at);
  spent(s, DR_TONGUE_RUN_BC24);
  return stop_nz(s, 0xbc27, out);
}

// Its record, in A: at its place, the way's step, picture and flags, as a
// thing that hits (collide id 9).
static uint32_t tongue_made(DrTongue* s) {
  const uint16_t record = s->c->a;
  const uint16_t at = pull16(s->w, s->c);
  set_field(s, (uint16_t)(DP_TONGUE + at), record);
  push16(s->w, s->c, record);
  set_field(s, (uint16_t)(DP_TONGUE_LEFT + at), field(s, DP_AT_X));
  const uint16_t way = twice(s, twice(s, twice(s, field(s, DP_AT_Y))));
  set_field(s, (uint16_t)(DP_TONGUE_DX + at), data(s, (uint16_t)(T_TONGUE_WAY + way)));
  set_field(s, (uint16_t)(DP_TONGUE_DY + at),
            data(s, (uint16_t)(T_TONGUE_WAY_DY + way)));
  set_field(s, DP_ARG, data(s, (uint16_t)(T_TONGUE_WAY_PICTURE + way)));
  set_field(s, DP_ARG2, data(s, (uint16_t)(T_TONGUE_WAY_FLAGS + way)));
  pull16(s->w, s->c);
  set_record(s, record, REC_X, field(s, DP_X));
  set_record(s, record, REC_X_FRACTION, 0);
  set_record(s, record, REC_Y, field(s, DP_Y));
  set_record(s, record, REC_PICTURES, field(s, DP_ARG));
  set_record(s, record, REC_PICTURES_BANK, 0x008f);
  set_record(s, record, REC_COLLIDE_ID, 0x0009);
  set_record(s, record, REC_BORN, data(s, W_FRAME));
  set_record(s, record, REC_FLAGS,
             (uint16_t)(field(s, DP_ARG2) | 0x0008u | record_word(s, record, REC_FLAGS)));
  spent(s, DR_TONGUE_RUN_BC2B);
  return rts(s);
}

// --- Who is near, and which way ------------------------------------------------------

// `$83:BCE8`: the nearest within `within` of it, if it is a player: who, in
// X, how far, in Y, and the way of eight to them, in A.
static uint32_t nearest(DrTongue* s, int run, uint16_t jsr_at,
                        uint16_t within) {
  const uint16_t x = field(s, DP_X), y = field(s, DP_Y);
  spent(s, run);
  jsr(s, jsr_at, 0xbce8);
  set_field(s, DP_TEMP, within);
  spent(s, DR_TONGUE_RUN_BCE8);
  return stop_xy(s, 0xbcea, x, y);
}

// `$83:BD1D`: the way of eight from it to a point, by the signs of the
// differences. `ADC` with the carry each `CMP` left.
static uint16_t bearing(DrTongue* s, uint16_t x, uint16_t y) {
  set_data(s, W_BEARING_X, x);
  set_data(s, W_BEARING_Y, y);
  uint16_t at = 0;
  at_least(s, field(s, DP_Y), y);
  spent(s, DR_TONGUE_RUN_BD1D);
  if (!took(s, field(s, DP_Y) == y)) {
    at = fours(s, adc(s, at, 0x0001));
    spent(s, DR_TONGUE_RUN_BD2D);
  }
  at_least(s, field(s, DP_X), x);
  spent(s, DR_TONGUE_RUN_BD34);
  if (!took(s, field(s, DP_X) == x)) {
    at = adc(s, at, 0x0001);
    spent(s, DR_TONGUE_RUN_BD3B);
  }
  const uint16_t way = bus_r16(s->w, s->rom, 0x83bd48u + at) & 0x00ffu;
  spent(s, DR_TONGUE_RUN_BD40);
  return way;
}

static uint32_t nobody_near(DrTongue* s) {
  PORT_COVER(dr_tongue_nearest_none);
  s->c->a = 0;
  s->c->x = 0;
  s->c->y = 0;
  spent(s, DR_TONGUE_RUN_BD17);
  return rts(s);
}

// Back from `actor_nearest`: who, in X, and how far, in A.
static uint32_t nearest_found(DrTongue* s) {
  const uint16_t gap = s->c->a, who = s->c->x;
  const bool far = at_least(s, gap, field(s, DP_TEMP));
  spent(s, DR_TONGUE_RUN_BCEE);
  if (took(s, far)) return nobody_near(s);
  PORT_COVER(dr_tongue_nearest_near);
  set_field(s, DP_TEMP, gap);
  const uint16_t id = record_word(s, who, REC_COLLIDE_ID);
  static const struct {
    uint16_t id;
    int run;
  } PLAYERS[] = {{0x0005, DR_TONGUE_RUN_BCF2},
                 {0x0006, DR_TONGUE_RUN_BCFC},
                 {0x0038, DR_TONGUE_RUN_BD01}};
  bool player = false;
  for (int i = 0; i < 3 && !player; i++) {
    at_least(s, id, PLAYERS[i].id);
    spent(s, PLAYERS[i].run);
    player = took(s, id == PLAYERS[i].id);
  }
  if (!player) {
    spent(s, DR_TONGUE_RUN_BD06);
    took(s, true);
    return nobody_near(s);
  }
  PORT_COVER(dr_tongue_nearest_player);
  push16(s->w, s->c, who);
  spent(s, DR_TONGUE_RUN_BD08);
  jsr(s, 0xbd10, 0xbd1d);
  s->c->a = bearing(s, record_word(s, who, REC_X), record_word(s, who, REC_Y));
  back_to(s, 0xbd13);
  s->c->x = pull16(s->w, s->c);
  s->c->y = field(s, DP_TEMP);
  spent(s, DR_TONGUE_RUN_BD13);
  return rts(s);
}

// After `$83:BCE8`: someone near is its target, and their way doubled its
// way (and the way it faces, `facing`).
static void take_target(DrTongue* s, int run_none, int run_set, bool facing) {
  const uint16_t who = s->c->x;
  at_least(s, who, 0);
  spent(s, run_none);
  if (took(s, who == 0)) return;
  set_field(s, DP_TARGET, who);
  const uint16_t way = twice(s, s->c->a);
  set_field(s, DP_WAY, way);
  if (facing) set_field(s, DP_FACING, way);
  spent(s, run_set);
}

// --- `$83:BD55`: it goes where it would, if two probes say it may -------------------

static uint32_t probe(DrTongue* s) {
  const uint16_t at = field(s, DP_COUNT);
  set_field(s, DP_PROBE_X,
            plus(s, field(s, DP_TO_X), data(s, (uint16_t)(T_PROBES + at))));
  set_field(s, DP_PROBE_Y,
            plus(s, field(s, DP_TO_Y), data(s, (uint16_t)(T_PROBES_Y + at))));
  spent(s, DR_TONGUE_RUN_BD5A);
  if (took(s, (data(s, W_TICK) & 0x001fu) != 0)) return AT(0xbd7b);
  PORT_COVER(dr_tongue_probe_told);
  s->c->x = field(s, DP_PROBE_X);
  s->c->y = field(s, DP_PROBE_Y);
  spent(s, DR_TONGUE_RUN_BD74);
  return jsr(s, 0xbd78, 0xbedd);
}

// `JSR $BD55` at `at`: carry set, it may not.
static uint32_t moves(DrTongue* s, uint16_t at) {
  jsr(s, at, 0xbd55);
  set_field(s, DP_COUNT, 0x0004);
  spent(s, DR_TONGUE_RUN_BD55);
  return probe(s);
}

static uint32_t cannot_move(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BDC7);
  return rts(s);
}

static uint32_t probe_ground(DrTongue* s) {
  const uint16_t x = field(s, DP_PROBE_X), y = field(s, DP_PROBE_Y);
  spent(s, DR_TONGUE_RUN_BD7B);
  push16(s->w, s->c, 0xbd81);  // `JSR $BDD0`, the wide test
  const bool blocked = wide(s, x, y);
  pull16(s->w, s->c);          // ...and its `RTS`
  spent(s, DR_TONGUE_RUN_BD82);
  if (took(s, blocked)) return cannot_move(s);
  PORT_COVER(dr_tongue_probe_open);
  spent(s, DR_TONGUE_RUN_BD84);
  return stop_xy(s, 0xbd88, x, y);
}

// On the map: the next probe; both, and it is there, and so are its six
// records.
static uint32_t probe_on_map(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BD8C);
  if (took(s, carry(s))) return cannot_move(s);
  PORT_COVER(dr_tongue_probe_on_map);
  const uint16_t count = less(s, field(s, DP_COUNT), 0x0004);
  set_field(s, DP_COUNT, count);
  spent(s, DR_TONGUE_RUN_BD8E);
  if (took(s, !negative(count))) return probe(s);
  PORT_COVER(dr_tongue_moves);
  const uint16_t x = field(s, DP_TO_X), y = field(s, DP_TO_Y);
  set_field(s, DP_X, x);
  set_field(s, DP_Y, y);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, DR_TONGUE_RUN_BD98);
  for (;;) {
    const uint16_t i = field(s, DP_COUNT);
    const uint16_t part = field(s, (uint16_t)(DP_RECORD + i));
    const uint16_t at = twice(s, i);
    set_record(s, part, REC_X, plus(s, x, data(s, (uint16_t)(T_PART_AT + at))));
    set_record(s, part, REC_Y, plus(s, y, data(s, (uint16_t)(T_PART_AT_Y + at))));
    const uint16_t next = (uint16_t)(i - 2);
    set_field(s, DP_COUNT, next);
    spent(s, DR_TONGUE_RUN_BDA5);
    if (negative(next)) break;
    took(s, true);
  }
  set_c(s->c, false);
  spent(s, DR_TONGUE_RUN_BDC6);
  return cannot_move(s);
}

// `$83:BEDD`: what is in a box of 36 about the point in X and Y told about
// it (`actor_notify_box`).
static uint32_t box_told(DrTongue* s) {
  const uint16_t x = s->c->x, y = s->c->y;
  const uint16_t left = less(s, x, 0x0012);
  set_data(s, W_BOX, left);
  set_data(s, W_BOX_RIGHT, plus(s, left, 0x0024));
  const uint16_t top = less(s, y, 0x0012);
  set_data(s, W_BOX_TOP, top);
  set_data(s, W_BOX_BOTTOM, plus(s, top, 0x0024));
  set_data(s, W_BOX_KIND, 0x0003);
  spent(s, DR_TONGUE_RUN_BEDD);
  return stop_a(s, 0xbf01, 0x0003);
}

static uint32_t box_done(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BF05);
  return rts(s);
}

// --- `$83:BF06`: its picture for the way it faces and the life it is on --------------

static uint32_t facing(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6B4);
  jsr(s, 0xc6b4, 0xbf06);
  uint16_t way = field(s, DP_FACING);
  spent(s, DR_TONGUE_RUN_BF06);
  if (!took(s, way != 0)) {
    PORT_COVER(dr_tongue_facing_none);
    way = 0x000a;
    set_field(s, DP_FACING, way);
    spent(s, DR_TONGUE_RUN_BF0A);
  }
  set_field(s, DP_PICTURE,
            plus(s, data(s, (uint16_t)(T_FACING_PICTURE + way)), field(s, DP_LIFE)));
  const bool mirrored = at_least(s, way, 0x000c);
  spent(s, DR_TONGUE_RUN_BF0F);
  if (took(s, mirrored)) {
    PORT_COVER(dr_tongue_facing_mirrored);
    set_field(s, DP_MIRRORED, 0x8000);
    spent(s, DR_TONGUE_RUN_BF20);
  } else {
    PORT_COVER(dr_tongue_facing_plain);
    set_field(s, DP_MIRRORED, 0);
    spent(s, DR_TONGUE_RUN_BF1C);
    took(s, true);
  }
  spent(s, DR_TONGUE_RUN_BF25);
  back_to(s, 0xc6b7);
  spent(s, DR_TONGUE_RUN_C6B7);
  return sleeps(s, 0xc6ba, 1);
}

// --- `$83:BF38`: broken, on its first three lives: another -----------------------------

static uint32_t life_done(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BFAE);
  return rts(s);
}

static uint32_t life(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6BE);
  jsr(s, 0xc6be, 0xbf38);
  spent(s, DR_TONGUE_RUN_BF38);
  if (took(s, field(s, DP_BROKEN) == 0)) return life_done(s);
  PORT_COVER(dr_tongue_broken);
  const uint16_t next = (uint16_t)(field(s, DP_LIFE) + 1);
  const bool last = at_least(s, next, 0x0004);
  spent(s, DR_TONGUE_RUN_BF3C);
  if (took(s, last)) return life_done(s);
  PORT_COVER(dr_tongue_life_gone);
  set_field(s, DP_LIFE, next);
  set_field(s, DP_BROKEN, 0);
  set_field(s, DP_HEALTH, 0x0023);
  spent(s, DR_TONGUE_RUN_BF44);
  return stop_ay(s, 0xbf51, 0, 0);  // `LDA #0 : TAY`: no handler
}

// Its cry, while `$1F52` is 3.
static uint32_t life_puffs(DrTongue* s);

static uint32_t life_unhandled(DrTongue* s) {
  const uint16_t sounds = data(s, W_SOUNDS);
  at_least(s, sounds, 0x0003);
  spent(s, DR_TONGUE_RUN_BF55);
  if (took(s, sounds != 0x0003)) return life_puffs(s);
  PORT_COVER(dr_tongue_life_cry);
  spent(s, DR_TONGUE_RUN_BF5D);
  return sleeps(s, 0xbf60, 0x0027);
}

// Three puffs about it, a little apart by draws.
static uint32_t life_puff(DrTongue* s) {
  const uint16_t i = field(s, DP_COUNT);
  spent(s, DR_TONGUE_RUN_BF69);
  const uint16_t across = plus(s, draw(s, 0xbf6b) & 0x000fu,
                               data(s, (uint16_t)(T_PUFFS_AT + i)));
  set_field(s, DP_AT_X, adc(s, across, field(s, DP_X)));
  spent(s, DR_TONGUE_RUN_BF6F);
  const uint16_t down = plus(s, draw(s, 0xbf7a) & 0x000fu,
                             data(s, (uint16_t)(T_PUFFS_AT_Y + i)));
  set_field(s, DP_AT_Y, adc(s, down, field(s, DP_Y)));
  spent(s, DR_TONGUE_RUN_BF7E);
  return begins(s, 0xbf8f, 0xb1dd);
}

static uint32_t life_puffs(DrTongue* s) {
  set_field(s, DP_COUNT, 0x0008);
  spent(s, DR_TONGUE_RUN_BF64);
  return life_puff(s);
}

static uint32_t life_puff_begun(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_BF93);
  return sleeps(s, 0xbf96, 0x0004);
}

// ...and its handler again.
static uint32_t life_puff_waited(DrTongue* s) {
  const uint16_t count = less(s, field(s, DP_COUNT), 0x0004);
  set_field(s, DP_COUNT, count);
  spent(s, DR_TONGUE_RUN_BF9A);
  if (took(s, !negative(count))) return life_puff(s);
  spent(s, DR_TONGUE_RUN_BFA4);
  return begins(s, 0xbfaa, 0xc994);
}

// --- Its states' questions ----------------------------------------------------------

// `$83:BFBB`: how many players there are, in Y, and how many are above it,
// in A; or `$83:BFDB`, to its left.
static uint32_t players_about(DrTongue* s, bool left) {
  static const int RUNS[2][7] = {
      {DR_TONGUE_RUN_BFBB, DR_TONGUE_RUN_BFC2, DR_TONGUE_RUN_BFC7,
       DR_TONGUE_RUN_BFCE, DR_TONGUE_RUN_BFD0, DR_TONGUE_RUN_BFD2,
       DR_TONGUE_RUN_BFD6},
      {DR_TONGUE_RUN_BFDB, DR_TONGUE_RUN_BFE2, DR_TONGUE_RUN_BFE7,
       DR_TONGUE_RUN_BFEE, DR_TONGUE_RUN_BFF0, DR_TONGUE_RUN_BFF2,
       DR_TONGUE_RUN_BFF6}};
  const int* run = RUNS[left];
  set_field(s, DP_COUNT, 0);
  set_field(s, DP_TEMP, 0);
  spent(s, run[0]);
  for (uint16_t at = 0x0002;; at = (uint16_t)(at - 2)) {
    const uint16_t player = data(s, (uint16_t)(W_PLAYER_RECORDS + at));
    spent(s, run[1]);
    if (!took(s, player == 0)) {
      if (!left) PORT_COVER(dr_tongue_player_counted);
      const uint16_t where = record_word(s, player, left ? REC_X : REC_Y);
      const bool past = at_least(s, where, field(s, left ? DP_X : DP_Y));
      spent(s, run[2]);
      if (!took(s, past)) {
        if (left) PORT_COVER(dr_tongue_player_left);
        else PORT_COVER(dr_tongue_player_above);
        inc_field(s, DP_TEMP);
        spent(s, run[3]);
      }
      inc_field(s, DP_COUNT);
      spent(s, run[4]);
    }
    spent(s, run[5]);
    if (!took(s, at != 0)) break;
  }
  s->c->a = field(s, DP_TEMP);
  s->c->y = field(s, DP_COUNT);
  spent(s, run[6]);
  return rts(s);
}

// `$83:BFFB`: carry set: five or more damage since it last charged.
static uint32_t stung(DrTongue* s) {
  at_least(s, field(s, DP_STUNG), 0x0005);
  spent(s, DR_TONGUE_RUN_BFFB);
  return rts(s);
}

// `$83:C001`: its six records' collision id.
static uint32_t collide_ids(DrTongue* s, uint16_t id) {
  set_field(s, DP_TEMP, id);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, DR_TONGUE_RUN_C001);
  for (;;) {
    const uint16_t i = field(s, DP_COUNT);
    set_record(s, field(s, (uint16_t)(DP_RECORD + i)), REC_COLLIDE_ID,
               field(s, DP_TEMP));
    const uint16_t next = (uint16_t)(i - 2);
    set_field(s, DP_COUNT, next);
    spent(s, DR_TONGUE_RUN_C008);
    if (negative(next)) break;
    took(s, true);
  }
  spent(s, DR_TONGUE_RUN_C019);
  return rts(s);
}

// `$83:C0B9`: carry set: the player is within 12 across. `$83:C2FC`: within
// 12 of its level, less 18.
static uint32_t within_12(DrTongue* s, bool level) {
  const uint16_t target = field(s, DP_TARGET);
  uint16_t d;
  if (level) {
    d = less(s, less(s, record_word(s, target, REC_Y), 0x0012), field(s, DP_Y));
    spent(s, DR_TONGUE_RUN_C2FC);
    d = distance(s, d, DR_TONGUE_RUN_C308);
  } else {
    d = less(s, record_word(s, target, REC_X), field(s, DP_X));
    spent(s, DR_TONGUE_RUN_C0B9);
    d = distance(s, d, DR_TONGUE_RUN_C0C1);
  }
  const bool far = at_least(s, d, 0x000c);
  spent(s, level ? DR_TONGUE_RUN_C30C : DR_TONGUE_RUN_C0C5);
  if (took(s, far)) {
    set_c(s->c, false);
    spent(s, level ? DR_TONGUE_RUN_C313 : DR_TONGUE_RUN_C0CC);
    return rts(s);
  }
  set_c(s->c, true);
  spent(s, level ? DR_TONGUE_RUN_C311 : DR_TONGUE_RUN_C0CA);
  return rts(s);
}

// --- It sweeps from side to side above them ------------------------------------------

// `$83:C01A`: it sweeps next, rightwards first.
static uint32_t to_sweeping(DrTongue* s) {
  PORT_COVER(dr_tongue_sweeps);
  set_field(s, DP_FACING, 0x000a);
  set_field(s, DP_MIRRORED, 0);
  set_field(s, DP_STATE, 0xc030);
  set_field(s, DP_LEFT, 0);
  set_field(s, DP_STEP_Y, 0);
  set_field(s, DP_STEP_X, 0x0001);
  spent(s, DR_TONGUE_RUN_C01A);
  return rts(s);
}

#define NO_RUN (-1)

static uint32_t to_charge(DrTongue* s, int run) {
  PORT_COVER(dr_tongue_to_charge);
  if (run != NO_RUN) spent(s, run);
  spent(s, DR_TONGUE_RUN_C0B3);
  return AT(0xc4e5);
}

static uint32_t to_side(DrTongue* s, int run) {
  PORT_COVER(dr_tongue_to_side);
  spent(s, run);
  spent(s, DR_TONGUE_RUN_C0B6);
  return AT(0xc22f);
}

// `$83:C030`, a state: a player above sends it to a side; five damage, a
// charge; whoever is nearest is its target.
static uint32_t sweeping(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C030);
  jsr(s, 0xc030, 0xbfbb);
  return players_about(s, false);
}

static uint32_t sweep_counted(DrTongue* s) {
  const bool above = at_least(s, s->c->a, 0x0001);
  spent(s, DR_TONGUE_RUN_C033);
  if (!took(s, !above)) {
    PORT_COVER(dr_tongue_sweep_player_above);
    return to_side(s, DR_TONGUE_RUN_C038);
  }
  spent(s, DR_TONGUE_RUN_C03B);
  jsr(s, 0xc03b, 0xbffb);
  return stung(s);
}

static uint32_t sweep_stung(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C03E);
  if (!took(s, !carry(s))) {
    PORT_COVER(dr_tongue_sweep_stung);
    return to_charge(s, DR_TONGUE_RUN_C040);
  }
  return nearest(s, DR_TONGUE_RUN_C043, 0xc04a, 0xffff);
}

static uint32_t sweep_aimed(DrTongue* s) {
  if (s->c->x != 0) PORT_COVER(dr_tongue_sweep_target);
  take_target(s, DR_TONGUE_RUN_C04D, DR_TONGUE_RUN_C052, false);
  spent(s, DR_TONGUE_RUN_C057);
  jsr(s, 0xc05b, 0xc0b9);
  return within_12(s, false);
}

static uint32_t sweep_step(DrTongue* s);

// Within 12 across, it means to lick; above it, to a side; else how far
// below the player it is.
static uint32_t sweep_near(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C05E);
  if (!took(s, !carry(s))) {
    PORT_COVER(dr_tongue_sweep_close);
    spent(s, DR_TONGUE_RUN_C060);
    set_field(s, DP_STATE, 0xc0d4);
    spent(s, DR_TONGUE_RUN_C0CE);
    return rts(s);
  }
  const uint16_t below =
      less(s, record_word(s, field(s, DP_TARGET), REC_Y), field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C063);
  if (!took(s, !negative(below))) {
    PORT_COVER(dr_tongue_sweep_target_above);
    return to_side(s, DR_TONGUE_RUN_C06B);
  }
  set_field(s, DP_TEMP, below);
  spent(s, DR_TONGUE_RUN_C06E);
  return sweep_step(s);
}

// Its step: across, one a frame faster on each life; and then to keep 85 to
// 105 above the player. A wall turns it; within twenty, it charges.
static uint32_t sweep_step(DrTongue* s) {
  const uint16_t step = field(s, DP_STEP_X);
  uint16_t by;
  spent(s, DR_TONGUE_RUN_C070);
  if (took(s, negative(step))) {
    PORT_COVER(dr_tongue_sweep_left);
    by = less(s, step, field(s, DP_LIFE));
    spent(s, DR_TONGUE_RUN_C079);
  } else {
    by = plus(s, step, field(s, DP_LIFE));
    spent(s, DR_TONGUE_RUN_C074);
    took(s, true);
  }
  set_field(s, DP_TO_X, plus(s, by, field(s, DP_X)));
  set_field(s, DP_TO_Y, field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C07C);
  return moves(s, 0xc085);
}

static uint32_t sweep_moved(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C088);
  if (took(s, carry(s))) {
    PORT_COVER(dr_tongue_sweep_turns);
    set_field(s, DP_STEP_X, (uint16_t)(0 - field(s, DP_STEP_X)));
    spent(s, DR_TONGUE_RUN_C0AA);
    spent(s, DR_TONGUE_RUN_C0B2);
    return rts(s);
  }
  const uint16_t below = field(s, DP_TEMP);
  const bool near = !at_least(s, below, 0x0014);
  spent(s, DR_TONGUE_RUN_C08A);
  if (took(s, near)) return to_charge(s, NO_RUN);
  PORT_COVER(dr_tongue_sweep_far);
  const bool high = !at_least(s, below, 0x0055);
  spent(s, DR_TONGUE_RUN_C091);
  if (took(s, high)) {
    PORT_COVER(dr_tongue_sweep_up);
    dec_field(s, DP_TO_Y);
    spent(s, DR_TONGUE_RUN_C09D);
  } else {
    const bool low = at_least(s, below, 0x0069);
    spent(s, DR_TONGUE_RUN_C096);
    if (took(s, low)) {
      PORT_COVER(dr_tongue_sweep_down);
      inc_field(s, DP_TO_Y);
      spent(s, DR_TONGUE_RUN_C0A1);
    } else {
      PORT_COVER(dr_tongue_sweep_level);
      spent(s, DR_TONGUE_RUN_C09B);
    }
  }
  took(s, true);
  spent(s, DR_TONGUE_RUN_C0A5);
  return moves(s, 0xc0a5);
}

static uint32_t sweep_rose(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C0A8);
  took(s, true);
  spent(s, DR_TONGUE_RUN_C0B2);
  return rts(s);
}

// --- It licks down --------------------------------------------------------------------

// A tongue down as far as the player is, the way `$02` says: `$83:BC0A`.
static uint32_t lick_tongue(DrTongue* s, uint16_t far, uint16_t way, int run,
                            uint16_t jsr_at) {
  set_field(s, DP_AT_X, quarter(s, far));
  set_field(s, DP_AT_Y, way);
  spent(s, run);
  jsr(s, jsr_at, 0xbc0a);
  return send_tongue(s);
}

// ...and its picture with its tongue out, the life's own, `$0A` or `$0C`
// on.
static uint32_t lick_picture(DrTongue* s, uint16_t from, int run,
                             uint16_t jsr_at) {
  const uint16_t shown = plus(s, from, field(s, DP_LIFE));
  set_field(s, DP_SHOWN, shown);
  spent(s, run);
  jsr(s, jsr_at, 0xba17);
  return picture(s, shown);
}

// A pair of shots, the two places by `$30`, which counts from 4 to 0 four
// at a time; `ARG` is their way.
static uint32_t spit(DrTongue* s, int run, uint16_t at) {
  const uint16_t i = field(s, DP_SPIT_LEFT);
  set_field(s, DP_AT_X, plus(s, field(s, DP_X), data(s, (uint16_t)(T_SPIT_AT + i))));
  set_field(s, DP_AT_Y, plus(s, field(s, DP_Y), data(s, (uint16_t)(T_SPIT_AT_Y + i))));
  set_field(s, DP_ARG, 0x000a);
  spent(s, run);
  return begins(s, at, 0xca4a);
}

// `$83:C0D4`, a state: it sweeps on until a draw of 15 in 256, then licks.
static uint32_t lick_down(DrTongue* s) {
  return nearest(s, DR_TONGUE_RUN_C0D4, 0xc0db, 0xffff);
}

static uint32_t lick_aimed(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C0DE, DR_TONGUE_RUN_C0E3, false);
  const uint16_t target = field(s, DP_TARGET);
  const uint16_t at = twice(s, field(s, DP_WAY));
  set_field(s, DP_STEP_X, twice(s, data(s, (uint16_t)(T_WAY_STEP + at))));
  const uint16_t below = less(s, record_word(s, target, REC_Y), field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C0E8);
  if (!took(s, !negative(below))) {
    PORT_COVER(dr_tongue_lick_above);
    spent(s, DR_TONGUE_RUN_C0FC);
    took(s, true);
    return to_charge(s, NO_RUN);
  }
  set_field(s, DP_TEMP, below);
  spent(s, DR_TONGUE_RUN_C0FE);
  const bool waits = at_least(s, draw(s, 0xc100), 0x000f);
  spent(s, DR_TONGUE_RUN_C104);
  if (!took(s, !waits)) {
    PORT_COVER(dr_tongue_lick_waits);
    spent(s, DR_TONGUE_RUN_C109);
    return sweep_step(s);
  }
  spent(s, DR_TONGUE_RUN_C10C);
  if (took(s, field(s, DP_TONGUES) == 0)) {
    PORT_COVER(dr_tongue_lick_begins);
    set_field(s, DP_STATE, 0xc199);
    set_field(s, DP_STEP_X, fours(s, field(s, DP_STEP_X)));
    set_field(s, DP_LEFT, 0x0014);
    spent(s, DR_TONGUE_RUN_C188);
    return rts(s);
  }
  uint16_t across = less(s, record_word(s, target, REC_X), field(s, DP_X));
  spent(s, DR_TONGUE_RUN_C110);
  across = distance(s, across, DR_TONGUE_RUN_C118);
  const bool far = at_least(s, across, 0x0028);
  spent(s, DR_TONGUE_RUN_C11C);
  if (!took(s, !far)) {
    PORT_COVER(dr_tongue_lick_far);
    spent(s, DR_TONGUE_RUN_C121);
    return sweep_step(s);
  }
  const bool spits = at_least(s, field(s, DP_LIFE), 0x0002);
  spent(s, DR_TONGUE_RUN_C124);
  if (!took(s, spits)) {
    PORT_COVER(dr_tongue_lick_tongue);
    return lick_tongue(s, below, 0x0005, DR_TONGUE_RUN_C12B, 0xc136);
  }
  PORT_COVER(dr_tongue_lick_spits);
  const uint16_t left = dec_field(s, DP_SPIT_LEFT);
  spent(s, DR_TONGUE_RUN_C14C);
  if (took(s, !negative(left))) {
    spent(s, DR_TONGUE_RUN_C185);
    return sweep_step(s);
  }
  PORT_COVER(dr_tongue_spit_pair);
  set_field(s, DP_SPIT_LEFT, 0x0004);
  spent(s, DR_TONGUE_RUN_C150);
  return spit(s, DR_TONGUE_RUN_C155, 0xc172);
}

static uint32_t lick_sent(DrTongue* s) {
  return lick_picture(s, 0x000a, DR_TONGUE_RUN_C139, 0xc141);
}

static uint32_t lick_shown(DrTongue* s) {
  set_field(s, DP_PICTURE_TICKS, 0x0014);
  spent(s, DR_TONGUE_RUN_C144);
  return sweep_step(s);
}

static uint32_t spat(DrTongue* s, int run, int last_run, int done_run,
                     uint16_t at, uint32_t (*after)(DrTongue*)) {
  const uint16_t left = less(s, field(s, DP_SPIT_LEFT), 0x0004);
  set_field(s, DP_SPIT_LEFT, left);
  spent(s, run);
  if (took(s, !negative(left))) return spit(s, at == 0xc172 ? DR_TONGUE_RUN_C155
                                                            : DR_TONGUE_RUN_C1FA,
                                            at);
  set_field(s, DP_SPIT_LEFT, 0x000a);
  spent(s, last_run);
  spent(s, done_run);
  return after(s);
}

static uint32_t licking_on(DrTongue* s);

static uint32_t lick_spat(DrTongue* s) {
  return spat(s, DR_TONGUE_RUN_C176, DR_TONGUE_RUN_C180, DR_TONGUE_RUN_C185,
              0xc172, sweep_step);
}

// `$83:C199`, a state: twenty frames of licking, every fourth a tongue
// down, or shots on its last two lives.
static uint32_t licking(DrTongue* s) {
  const uint16_t left = (uint16_t)(field(s, DP_LEFT) - 1);
  spent(s, DR_TONGUE_RUN_C199);
  if (!took(s, !negative(left))) {
    PORT_COVER(dr_tongue_licking_done);
    spent(s, DR_TONGUE_RUN_C19E);
    PORT_COVER(dr_tongue_back_to_sweep);
    spent(s, DR_TONGUE_RUN_C22C);
    return to_sweeping(s);
  }
  set_field(s, DP_LEFT, left);
  spent(s, DR_TONGUE_RUN_C1A1);
  if (took(s, (left & 0x0003u) != 0)) return licking_on(s);
  PORT_COVER(dr_tongue_licking_aim);
  return nearest(s, DR_TONGUE_RUN_C1A8, 0xc1af, 0xffff);
}

static uint32_t licking_on(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C1EE);
  return sweep_step(s);
}

static uint32_t licking_aimed(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C1B2, DR_TONGUE_RUN_C1B7, false);
  const uint16_t below =
      less(s, record_word(s, field(s, DP_TARGET), REC_Y), field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C1BC);
  if (!took(s, !negative(below))) {
    PORT_COVER(dr_tongue_licking_above);
    return to_charge(s, DR_TONGUE_RUN_C1C6);
  }
  set_field(s, DP_AT_X, quarter(s, below));
  set_field(s, DP_AT_Y, 0x0005);
  const bool spits = at_least(s, field(s, DP_LIFE), 0x0002);
  spent(s, DR_TONGUE_RUN_C1C9);
  if (!took(s, spits)) {
    PORT_COVER(dr_tongue_licking_tongue);
    spent(s, DR_TONGUE_RUN_C1D9);
    jsr(s, 0xc1d9, 0xbc0a);
    return send_tongue(s);
  }
  PORT_COVER(dr_tongue_licking_spits);
  const uint16_t left = dec_field(s, DP_SPIT_LEFT);
  spent(s, DR_TONGUE_RUN_C1F1);
  if (took(s, !negative(left))) {
    spent(s, DR_TONGUE_RUN_C22A);
    took(s, true);
    return licking_on(s);
  }
  PORT_COVER(dr_tongue_licking_spit_pair);
  set_field(s, DP_SPIT_LEFT, 0x0004);
  spent(s, DR_TONGUE_RUN_C1F5);
  return spit(s, DR_TONGUE_RUN_C1FA, 0xc217);
}

static uint32_t licking_sent(DrTongue* s) {
  return lick_picture(s, 0x000a, DR_TONGUE_RUN_C1DC, 0xc1e4);
}

static uint32_t licking_shown(DrTongue* s) {
  set_field(s, DP_SHOWN, 0);
  set_field(s, DP_PICTURE_TICKS, 0x0014);
  spent(s, DR_TONGUE_RUN_C1E7);
  return licking_on(s);
}

static uint32_t licking_tick_on(DrTongue* s) {
  took(s, true);
  return licking_on(s);
}

static uint32_t licking_spat(DrTongue* s) {
  return spat(s, DR_TONGUE_RUN_C21B, DR_TONGUE_RUN_C225, DR_TONGUE_RUN_C22A,
              0xc217, licking_tick_on);
}

// --- It goes up and down at a side -------------------------------------------------

static uint32_t side_charge(DrTongue* s, int run) {
  if (run != NO_RUN) spent(s, run);
  spent(s, DR_TONGUE_RUN_C2F6);
  return AT(0xc4e5);
}

// `$83:C22F`: at a side next: whoever is nearest is its target, and it faces
// them, going down first.
static uint32_t to_side_state(DrTongue* s) {
  PORT_COVER(dr_tongue_sides);
  set_field(s, DP_STATE, 0xc256);
  return nearest(s, DR_TONGUE_RUN_C22F, 0xc23b, 0xffff);
}

static uint32_t side_begun(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C23E, DR_TONGUE_RUN_C243, true);
  set_field(s, DP_STEP_X, 0);
  set_field(s, DP_STEP_Y, 0x0001);
  spent(s, DR_TONGUE_RUN_C24A);
  return rts(s);
}

// `$83:C256`, a state: two players on its two sides, or five damage, a
// charge; whoever is nearest is its target.
static uint32_t at_side(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C256);
  jsr(s, 0xc256, 0xbfdb);
  return players_about(s, true);
}

static uint32_t side_counted(DrTongue* s) {
  const uint16_t left = s->c->a, players = s->c->y;
  const bool two = at_least(s, players, 0x0002);
  spent(s, DR_TONGUE_RUN_C259);
  if (!took(s, !two)) {
    PORT_COVER(dr_tongue_side_two_players);
    const bool one_left = at_least(s, left, 0x0001);
    spent(s, DR_TONGUE_RUN_C25E);
    if (!took(s, !one_left)) {
      PORT_COVER(dr_tongue_side_split);
      return side_charge(s, DR_TONGUE_RUN_C263);
    }
  }
  spent(s, DR_TONGUE_RUN_C266);
  jsr(s, 0xc266, 0xbffb);
  return stung(s);
}

static uint32_t side_stung(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C269);
  if (!took(s, !carry(s))) {
    PORT_COVER(dr_tongue_side_stung);
    return side_charge(s, DR_TONGUE_RUN_C26B);
  }
  return nearest(s, DR_TONGUE_RUN_C26E, 0xc275, 0xffff);
}

static uint32_t side_aimed(DrTongue* s) {
  if (s->c->x != 0) PORT_COVER(dr_tongue_side_target);
  take_target(s, DR_TONGUE_RUN_C278, DR_TONGUE_RUN_C27D, false);
  spent(s, DR_TONGUE_RUN_C282);
  jsr(s, 0xc286, 0xc2fc);
  return within_12(s, true);
}

static uint32_t side_step(DrTongue* s);

// Within 12 of its level, it means to lick; else it faces them, and how far
// across it is.
static uint32_t side_near(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C289);
  if (!took(s, !carry(s))) {
    PORT_COVER(dr_tongue_side_level);
    spent(s, DR_TONGUE_RUN_C28B);
    set_field(s, DP_STATE, 0xc31b);
    spent(s, DR_TONGUE_RUN_C315);
    return rts(s);
  }
  set_field(s, DP_MIRRORED, 0);
  uint16_t across =
      less(s, record_word(s, field(s, DP_TARGET), REC_X), field(s, DP_X));
  spent(s, DR_TONGUE_RUN_C28E);
  if (!took(s, !negative(across))) {
    PORT_COVER(dr_tongue_side_player_left);
    across = (uint16_t)(0 - across);
    set_field(s, DP_MIRRORED, 0x8000);
    spent(s, DR_TONGUE_RUN_C298);
  }
  set_field(s, DP_TEMP, across);
  spent(s, DR_TONGUE_RUN_C2A1);
  return side_step(s);
}

// Its step: up or down, one a frame faster on each life; and then to keep
// 85 to 105 across from the player. A wall turns it; within twenty, it
// charges.
static uint32_t side_step(DrTongue* s) {
  const uint16_t step = field(s, DP_STEP_Y);
  uint16_t by;
  spent(s, DR_TONGUE_RUN_C2A3);
  if (took(s, negative(step))) {
    PORT_COVER(dr_tongue_side_rises);
    by = less(s, step, field(s, DP_LIFE));
    spent(s, DR_TONGUE_RUN_C2AC);
  } else {
    by = plus(s, step, field(s, DP_LIFE));
    spent(s, DR_TONGUE_RUN_C2A7);
    took(s, true);
  }
  set_field(s, DP_TO_Y, plus(s, by, field(s, DP_Y)));
  set_field(s, DP_TO_X, field(s, DP_X));
  spent(s, DR_TONGUE_RUN_C2AF);
  return moves(s, 0xc2b8);
}

static uint32_t side_moved(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C2BB);
  if (took(s, carry(s))) {
    PORT_COVER(dr_tongue_side_turns);
    set_field(s, DP_STEP_Y, (uint16_t)(0 - field(s, DP_STEP_Y)));
    spent(s, DR_TONGUE_RUN_C2ED);
    spent(s, DR_TONGUE_RUN_C2F5);
    return rts(s);
  }
  const uint16_t across = field(s, DP_TEMP);
  const bool near = !at_least(s, across, 0x0014);
  spent(s, DR_TONGUE_RUN_C2BD);
  if (took(s, near)) return side_charge(s, NO_RUN);
  PORT_COVER(dr_tongue_side_far);
  const bool mirrored = negative(field(s, DP_MIRRORED));
  const bool close = !at_least(s, across, 0x0055);
  spent(s, DR_TONGUE_RUN_C2C4);
  if (took(s, close)) {
    // Too close: away from them.
    PORT_COVER(dr_tongue_side_away);
    spent(s, DR_TONGUE_RUN_C2D0);
    if (took(s, !mirrored)) {
      dec_field(s, DP_TO_X);
      spent(s, DR_TONGUE_RUN_C2D8);
    } else {
      inc_field(s, DP_TO_X);
      spent(s, DR_TONGUE_RUN_C2D4);
    }
  } else {
    const bool far = at_least(s, across, 0x0069);
    spent(s, DR_TONGUE_RUN_C2C9);
    if (took(s, far)) {
      PORT_COVER(dr_tongue_side_closer);
      spent(s, DR_TONGUE_RUN_C2DC);
      if (took(s, !mirrored)) {
        inc_field(s, DP_TO_X);
        spent(s, DR_TONGUE_RUN_C2E4);
      } else {
        dec_field(s, DP_TO_X);
        spent(s, DR_TONGUE_RUN_C2E0);
      }
    } else {
      PORT_COVER(dr_tongue_side_between);
      spent(s, DR_TONGUE_RUN_C2CE);
    }
  }
  took(s, true);
  spent(s, DR_TONGUE_RUN_C2E8);
  return moves(s, 0xc2e8);
}

static uint32_t side_rose(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C2EB);
  took(s, true);
  spent(s, DR_TONGUE_RUN_C2F5);
  return rts(s);
}

// --- It licks across --------------------------------------------------------------

// A pair of shots from a side, their way by the way it faces: `ARG` is X,
// the places Y on.
static uint32_t side_spit(DrTongue* s, int pick, int right, bool cover_right,
                          int run, uint16_t at) {
  uint16_t way = 0x000e, from = 0x0008;
  spent(s, pick);
  if (!took(s, negative(field(s, DP_MIRRORED)))) {
    if (cover_right) PORT_COVER(dr_tongue_side_spit_right);
    way = 0x0006;
    from = 0x000c;
    spent(s, right);
  }
  set_field(s, DP_ARG, way);
  set_field(s, DP_AT_X,
            plus(s, field(s, DP_X), data(s, (uint16_t)(T_SPIT_AT + from))));
  set_field(s, DP_AT_Y,
            plus(s, field(s, DP_Y), data(s, (uint16_t)(T_SPIT_AT_Y + from))));
  spent(s, run);
  return begins(s, at, 0xca4a);
}

// ...the second, eight lower.
static uint32_t side_spat(DrTongue* s, int run, uint16_t at) {
  set_field(s, DP_AT_Y, plus(s, field(s, DP_AT_Y), 0x0008));
  spent(s, run);
  return begins(s, at, 0xca4a);
}

// The tongue's way across, by the way it faces: 7 or 3.
static uint16_t side_way(DrTongue* s, int run, int right) {
  uint16_t way = 0x0007;
  spent(s, run);
  if (!took(s, negative(field(s, DP_MIRRORED)))) {
    way = 0x0003;
    spent(s, right);
  }
  return way;
}

// `$83:C31B`, a state: it goes up and down until a draw of 15 in 256, then
// licks.
static uint32_t lick_across(DrTongue* s) {
  return nearest(s, DR_TONGUE_RUN_C31B, 0xc322, 0xffff);
}

static uint32_t across_aimed(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C325, DR_TONGUE_RUN_C32A, false);
  const uint16_t target = field(s, DP_TARGET);
  const uint16_t at = twice(s, field(s, DP_WAY));
  set_field(s, DP_STEP_Y, twice(s, data(s, (uint16_t)(T_WAY_STEP_Y + at))));
  uint16_t across = less(s, record_word(s, target, REC_X), field(s, DP_X));
  spent(s, DR_TONGUE_RUN_C32F);
  across = distance(s, across, DR_TONGUE_RUN_C343);
  set_field(s, DP_TEMP, across);
  spent(s, DR_TONGUE_RUN_C347);
  const bool waits = at_least(s, draw(s, 0xc349), 0x000f);
  spent(s, DR_TONGUE_RUN_C34D);
  if (!took(s, !waits)) {
    PORT_COVER(dr_tongue_side_lick_waits);
    spent(s, DR_TONGUE_RUN_C352);
    return side_step(s);
  }
  spent(s, DR_TONGUE_RUN_C355);
  if (!took(s, field(s, DP_TONGUES) != 0)) {
    PORT_COVER(dr_tongue_side_lick_begins);
    spent(s, DR_TONGUE_RUN_C359);
    set_field(s, DP_STATE, 0xc3fd);
    set_field(s, DP_STEP_Y, fours(s, field(s, DP_STEP_Y)));
    set_field(s, DP_LEFT, 0x0014);
    spent(s, DR_TONGUE_RUN_C3EC);
    return rts(s);
  }
  uint16_t below = less(s, record_word(s, target, REC_Y), field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C35C);
  below = distance(s, below, DR_TONGUE_RUN_C364);
  const bool far = at_least(s, half(s, below), 0x0028);
  spent(s, DR_TONGUE_RUN_C368);
  if (!took(s, !far)) {
    PORT_COVER(dr_tongue_side_lick_far);
    spent(s, DR_TONGUE_RUN_C36E);
    return side_step(s);
  }
  set_field(s, DP_AT_X, quarter(s, field(s, DP_TEMP)));
  const bool facing_right = !negative(field(s, DP_MIRRORED));
  const uint16_t way = side_way(s, DR_TONGUE_RUN_C371, DR_TONGUE_RUN_C37E);
  if (facing_right) PORT_COVER(dr_tongue_side_lick_right);
  set_field(s, DP_AT_Y, way);
  const bool spits = at_least(s, field(s, DP_LIFE), 0x0002);
  spent(s, DR_TONGUE_RUN_C381);
  if (!took(s, spits)) {
    PORT_COVER(dr_tongue_side_lick_tongue);
    spent(s, DR_TONGUE_RUN_C38A);
    jsr(s, 0xc38a, 0xbc0a);
    return send_tongue(s);
  }
  PORT_COVER(dr_tongue_side_lick_spits);
  const uint16_t left = dec_field(s, DP_SPIT_LEFT);
  spent(s, DR_TONGUE_RUN_C3A2);
  if (took(s, !negative(left))) {
    spent(s, DR_TONGUE_RUN_C3E9);
    return side_step(s);
  }
  PORT_COVER(dr_tongue_side_spit_pair);
  return side_spit(s, DR_TONGUE_RUN_C3A6, DR_TONGUE_RUN_C3B0, true,
                   DR_TONGUE_RUN_C3B6, 0xc3ce);
}

static uint32_t across_sent(DrTongue* s) {
  return lick_picture(s, 0x000c, DR_TONGUE_RUN_C38D, 0xc395);
}

static uint32_t across_shown(DrTongue* s) {
  set_field(s, DP_SHOWN, 0);
  set_field(s, DP_PICTURE_TICKS, 0x0014);
  spent(s, DR_TONGUE_RUN_C398);
  return side_step(s);
}

static uint32_t across_spat(DrTongue* s) {
  set_field(s, DP_SPIT_LEFT, 0x000a);
  spent(s, DR_TONGUE_RUN_C3E4);
  spent(s, DR_TONGUE_RUN_C3E9);
  return side_step(s);
}

// `$83:C3FD`, a state: twenty frames of licking across.
static uint32_t side_licking_on(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C45A);
  return side_step(s);
}

static uint32_t side_licking(DrTongue* s) {
  const uint16_t left = (uint16_t)(field(s, DP_LEFT) - 1);
  spent(s, DR_TONGUE_RUN_C3FD);
  if (!took(s, !negative(left))) {
    PORT_COVER(dr_tongue_side_licking_done);
    spent(s, DR_TONGUE_RUN_C402);
    spent(s, DR_TONGUE_RUN_C4A6);
    return to_side_state(s);
  }
  set_field(s, DP_LEFT, left);
  spent(s, DR_TONGUE_RUN_C405);
  if (took(s, (left & 0x0003u) != 0)) return side_licking_on(s);
  PORT_COVER(dr_tongue_side_licking_aim);
  return nearest(s, DR_TONGUE_RUN_C40C, 0xc413, 0xffff);
}

static uint32_t side_licking_aimed(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C416, DR_TONGUE_RUN_C41B, false);
  uint16_t across =
      less(s, record_word(s, field(s, DP_TARGET), REC_X), field(s, DP_X));
  spent(s, DR_TONGUE_RUN_C420);
  across = distance(s, across, DR_TONGUE_RUN_C42A);
  set_field(s, DP_AT_X, quarter(s, across));
  set_field(s, DP_AT_Y, side_way(s, DR_TONGUE_RUN_C42E, DR_TONGUE_RUN_C439));
  const bool spits = at_least(s, field(s, DP_LIFE), 0x0002);
  spent(s, DR_TONGUE_RUN_C43C);
  if (!took(s, spits)) {
    PORT_COVER(dr_tongue_side_licking_tongue);
    spent(s, DR_TONGUE_RUN_C445);
    jsr(s, 0xc445, 0xbc0a);
    return send_tongue(s);
  }
  PORT_COVER(dr_tongue_side_licking_spits);
  const uint16_t left = dec_field(s, DP_SPIT_LEFT);
  spent(s, DR_TONGUE_RUN_C45D);
  if (took(s, !negative(left))) {
    spent(s, DR_TONGUE_RUN_C4A4);
    took(s, true);
    return side_licking_on(s);
  }
  PORT_COVER(dr_tongue_side_licking_spit_pair);
  return side_spit(s, DR_TONGUE_RUN_C461, DR_TONGUE_RUN_C46B, false,
                   DR_TONGUE_RUN_C471, 0xc489);
}

static uint32_t side_licking_sent(DrTongue* s) {
  return lick_picture(s, 0x000c, DR_TONGUE_RUN_C448, 0xc450);
}

static uint32_t side_licking_shown(DrTongue* s) {
  set_field(s, DP_SHOWN, 0);
  set_field(s, DP_PICTURE_TICKS, 0x0014);
  spent(s, DR_TONGUE_RUN_C453);
  return side_licking_on(s);
}

static uint32_t side_licking_spat(DrTongue* s) {
  set_field(s, DP_SPIT_LEFT, 0x000a);
  spent(s, DR_TONGUE_RUN_C49F);
  spent(s, DR_TONGUE_RUN_C4A4);
  took(s, true);
  return side_licking_on(s);
}

// --- It charges -------------------------------------------------------------------

// `$83:C4A9`: off a way at random of the three about the way back from the
// one it went, for 65 to 96 frames, its records hurting what they touch.
// Its handler does the same when a player touches it.
static uint32_t bounces(DrTongue* s) {
  PORT_COVER(dr_tongue_bounces);
  spent(s, DR_TONGUE_RUN_C4A9);
  jsr(s, 0xc4ac, 0xc001);
  return collide_ids(s, DR_TONGUE_CHARGING_ID);
}

static uint32_t bounced(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C4AF);
  const uint16_t turn = draw(s, 0xc4af) & 0x0003u;
  set_field(s, DP_TEMP, turn);
  // `LDA $3C : LSR : DEC : CLC : ADC #3 : ADC $62`.
  const uint16_t back = plus(s, (uint16_t)(half(s, field(s, DP_WAY)) - 1), 0x0003);
  const uint16_t way =
      twice(s, (uint16_t)((adc(s, back, turn) & 0x0007u) + 1));
  set_field(s, DP_FACING, way);
  set_field(s, DP_WAY, way);
  spent(s, DR_TONGUE_RUN_C4B3);
  set_field(s, DP_LEFT, plus(s, draw(s, 0xc4cb) & 0x001fu, 0x0041));
  set_field(s, DP_TARGET, 0xffff);
  set_field(s, DP_STUNG, 0);
  set_field(s, DP_STATE, 0xc518);
  spent(s, DR_TONGUE_RUN_C4CF);
  return rts(s);
}

// `$83:C4E5`: at the nearest player, for 80 to 111 frames.
static uint32_t charges(DrTongue* s) {
  PORT_COVER(dr_tongue_charges);
  spent(s, DR_TONGUE_RUN_C4E5);
  jsr(s, 0xc4e8, 0xc001);
  return collide_ids(s, DR_TONGUE_CHARGING_ID);
}

static uint32_t charge_ids_set(DrTongue* s) {
  return nearest(s, DR_TONGUE_RUN_C4EB, 0xc4f2, 0xffff);
}

static uint32_t charge_aimed(DrTongue* s) {
  take_target(s, DR_TONGUE_RUN_C4F5, DR_TONGUE_RUN_C4FA, true);
  spent(s, DR_TONGUE_RUN_C501);
  set_field(s, DP_LEFT, plus(s, draw(s, 0xc503) & 0x001fu, 0x0050));
  set_field(s, DP_STUNG, 0);
  set_field(s, DP_STATE, 0xc518);
  spent(s, DR_TONGUE_RUN_C507);
  return rts(s);
}

// A step its way, if it may go there.
static uint32_t charge_step(DrTongue* s, uint16_t way) {
  const uint16_t at = twice(s, way);
  set_field(s, DP_TO_X,
            plus(s, data(s, (uint16_t)(T_WAY_STEP + at)), field(s, DP_X)));
  set_field(s, DP_TO_Y,
            plus(s, data(s, (uint16_t)(T_WAY_STEP_Y + at)), field(s, DP_Y)));
  spent(s, DR_TONGUE_RUN_C542);
  return moves(s, 0xc554);
}

// `$83:C518`, a state: two steps a frame, at its target, or its way. Each
// is a `JSR` to the step whose `RTS` comes back to make the other.
static uint32_t charging(DrTongue* s) {
  set_field(s, DP_TEMP, 0x0001);
  const uint16_t target = field(s, DP_TARGET);
  at_least(s, target, 0xffff);
  spent(s, DR_TONGUE_RUN_C518);
  if (took(s, target != 0xffff)) {
    PORT_COVER(dr_tongue_charge_aims);
    spent(s, DR_TONGUE_RUN_C52D);
    return jsr(s, 0xc52d, 0xc530);
  }
  PORT_COVER(dr_tongue_charge_wanders);
  spent(s, DR_TONGUE_RUN_C524);
  jsr(s, 0xc526, 0xc542);
  return charge_step(s, field(s, DP_WAY));
}

static uint32_t charge_again(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C529);
  took(s, true);
  return charge_step(s, field(s, DP_WAY));
}

// `$83:C530`: the way to the target, and a step.
static uint32_t charge_at(DrTongue* s) {
  const uint16_t target = field(s, DP_TARGET);
  spent(s, DR_TONGUE_RUN_C530);
  jsr(s, 0xc53a, 0xbd1d);
  const uint16_t way =
      bearing(s, record_word(s, target, REC_X), record_word(s, target, REC_Y));
  back_to(s, 0xc53d);
  const uint16_t facing = twice(s, way);
  set_field(s, DP_FACING, facing);
  set_field(s, DP_WAY, facing);
  spent(s, DR_TONGUE_RUN_C53D);
  return charge_step(s, facing);
}

static uint32_t charge_stepped(DrTongue* s) {
  dec_field(s, DP_TEMP);
  spent(s, DR_TONGUE_RUN_C55D);
  return rts(s);
}

// Stopped by a wall, or out of frames: the first step goes on to the second;
// after both, back to sweeping, or bounced off.
static uint32_t charge_moved(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C557);
  if (!took(s, carry(s))) {
    PORT_COVER(dr_tongue_charge_steps);
    const uint16_t left = dec_field(s, DP_LEFT);
    spent(s, DR_TONGUE_RUN_C559);
    if (!took(s, negative(left))) return charge_stepped(s);
  }
  PORT_COVER(dr_tongue_charge_stops);
  spent(s, DR_TONGUE_RUN_C560);
  if (took(s, field(s, DP_TEMP) != 0)) return charge_stepped(s);
  const uint16_t target = field(s, DP_TARGET);
  at_least(s, target, 0xffff);
  spent(s, DR_TONGUE_RUN_C564);
  if (took(s, target != 0xffff)) {
    PORT_COVER(dr_tongue_charge_bounce);
    spent(s, DR_TONGUE_RUN_C574);
    return bounces(s);
  }
  PORT_COVER(dr_tongue_charge_done);
  spent(s, DR_TONGUE_RUN_C56B);
  jsr(s, 0xc56e, 0xc001);
  return collide_ids(s, 0x0003);
}

static uint32_t charge_over(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C571);
  return to_sweeping(s);
}

// --- The head ----------------------------------------------------------------------

// `$83:C577`: its six records, about its place, wearing nothing.
static uint32_t part_made(DrTongue* s) {
  const uint16_t part = s->c->a;
  const uint16_t count = field(s, DP_COUNT);
  set_field(s, (uint16_t)(DP_RECORD + count), part);
  const uint16_t at = twice(s, count);
  set_record(s, part, REC_X, plus(s, field(s, DP_X), data(s, (uint16_t)(T_PART_AT + at))));
  set_record(s, part, REC_X_FRACTION, 0);
  set_record(s, part, REC_Y,
             plus(s, field(s, DP_Y), data(s, (uint16_t)(T_PART_AT_Y + at))));
  set_record(s, part, REC_PICTURES, data(s, (uint16_t)(T_PART_PICTURES + at)));
  set_record(s, part, REC_PICTURES_BANK, 0);
  set_record(s, part, REC_COLLIDE_ID, 0x0003);
  set_record(s, part, REC_BORN, data(s, W_FRAME));
  set_record(s, part, REC_PALETTE, 0x0c00);
  set_record(s, part, REC_FLAGS,
             (uint16_t)(data(s, (uint16_t)(T_PART_FLAGS + at)) |
                        record_word(s, part, REC_FLAGS)));
  const uint16_t next = (uint16_t)(count - 2);
  set_field(s, DP_COUNT, next);
  spent(s, DR_TONGUE_RUN_C580);
  if (took(s, !negative(next))) return stop_nz(s, 0xc57c, next);
  spent(s, DR_TONGUE_RUN_C5CD);
  return rts(s);
}

// `$83:C5E6`: its colours, both rows, its tiles sent a frame at a time, and
// where it is.
static uint32_t colours_set(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C5F0);
  return stop_ay(s, 0xc5f6, 0xffd1, 0x0092);
}

static uint32_t sprite_colours_set(DrTongue* s) {
  set_data(s, W_ONE_SRC, 0x8000);
  set_data(s, W_ONE_BANK, 0x0094);
  set_data(s, W_ONE_BYTES, 0x2300);
  set_data(s, W_ONE_VRAM, 0x5000);
  spent(s, DR_TONGUE_RUN_C5FA);
  return stop_ay(s, 0xc618, 0x8259, 0x0082);
}

static uint32_t tiles_wait(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C61C);
  return sleeps(s, 0xc61f, 1);
}

static uint32_t tiles_waited(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C623);
  if (took(s, data(s, W_ONE_BYTES) != 0)) return tiles_wait(s);
  PORT_COVER(dr_tongue_tiles_sent);
  set_data(s, W_PLANE_AT_X, 0x0020);
  set_data(s, W_PLANE_AT_Y, 0x0048);
  set_field(s, DP_X, field(s, DP_AT_X));
  set_field(s, DP_Y, field(s, DP_AT_Y));
  set_field(s, DP_COUNT, 0);
  set_field(s, DP_PICTURE_TICKS, 0);
  set_field(s, DP_SPIT_LEFT, 0);
  set_field(s, DP_MIRRORED, 0);
  set_field(s, DP_BROKEN, 0);
  set_field(s, DP_HIT, 0);
  set_field(s, DP_FLASH, 0);
  set_field(s, DP_PICTURE, 0);
  set_field(s, DP_SHOWN, 0);
  set_field(s, DP_STEP_X, 0);
  set_field(s, DP_STEP_Y, 0);
  set_field(s, DP_FACING, 0);
  set_field(s, DP_LIFE, 0);
  spent(s, DR_TONGUE_RUN_C628);
  return rts(s);
}

// `$83:C657`: no tongue out, its records, its colours' turning begun when
// there is room, its health and its handler.
static uint32_t head(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6A1);
  jsr(s, 0xc6a1, 0xc657);
  spent(s, DR_TONGUE_RUN_C657);
  jsr(s, 0xc657, 0xbb31);
  return no_tongues(s);
}

static uint32_t head_records(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C65A);
  jsr(s, 0xc65a, 0xc577);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, DR_TONGUE_RUN_C577);
  return stop_nz(s, 0xc57c, 0x000a);
}

static uint32_t turning_wait(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C65D);
  return sleeps(s, 0xc660, 1);
}

static uint32_t turning_waited(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C664);
  return stop_ay(s, 0xc66a, 0xa36e, 0x0080);
}

// Begun, or not: `thread_spawn`'s Z.
static uint32_t turning_begun(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C66E);
  if (took(s, flag(s->c, PORT_P_Z))) return turning_wait(s);
  PORT_COVER(dr_tongue_colours_begun);
  set_field(s, DP_HEALTH, 0x0023);
  spent(s, DR_TONGUE_RUN_C670);
  return sleeps(s, 0xc678, 0x000f);
}

static uint32_t head_waited(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C67C);
  return begins(s, 0xc682, 0xc994);
}

static uint32_t head_handled(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C686);
  back_to(s, 0xc6a4);
  spent(s, DR_TONGUE_RUN_C6A4);
  jsr(s, 0xc6a4, 0xc01a);
  return to_sweeping(s);
}

// --- Dr. Tongue ---------------------------------------------------------------------

// `$83:C687`: his weight on the level's load, and his record.
static uint32_t dr_begins(DrTongue* s) {
  PORT_COVER(dr_tongue_begins);
  set_c(s->c, false);
  const uint16_t load = adc(s, data(s, W_LOAD), 0x0023);
  set_data(s, W_LOAD, load);
  spent(s, DR_TONGUE_RUN_C687);
  jsr(s, 0xc691, 0xc793);
  return stop_nz(s, 0xc793, load);
}

// `$83:C793`: his record, in A, at the point he was given.
static uint32_t dr_made(DrTongue* s) {
  const uint16_t r = s->c->a;
  set_field(s, DP_RECORD, r);
  set_record(s, r, REC_X, field(s, DP_AT_X));
  set_record(s, r, REC_X_FRACTION, 0);
  set_record(s, r, REC_Y, field(s, DP_AT_Y));
  set_record(s, r, REC_PICTURES_BANK, 0x008f);
  set_record(s, r, REC_PICTURES, 0xf9e8);
  set_record(s, r, REC_COLLIDE_ID, 0x0003);
  set_record(s, r, REC_BORN, data(s, W_FRAME));
  set_record(s, r, REC_PALETTE, 0x00c0);
  set_record(s, r, REC_FLAGS, (uint16_t)(0x8000u | record_word(s, r, REC_FLAGS)));
  spent(s, DR_TONGUE_RUN_C797);
  return stop_ay(s, 0xc7d2, 0, 0);  // `LDA #0 : TAY`: no handler
}

// A second, and the head's colours and tiles.
static uint32_t dr_handled(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C7D6);
  back_to(s, 0xc694);
  spent(s, DR_TONGUE_RUN_C694);
  return sleeps(s, 0xc697, 0x003c);
}

static uint32_t dr_waited(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C69B);
  jsr(s, 0xc69b, 0xc5e6);
  spent(s, DR_TONGUE_RUN_C5E6);
  return stop_ay(s, 0xc5ec, 0xffd1, 0x0092);
}

// `$83:C6F3`: he blinks every five frames until a player is within 65.
static uint32_t dr_looks(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6F3);
  return stop_axy(s, 0xc6fa, 0x0041, field(s, DP_X), field(s, DP_Y));
}

static uint32_t tiles_sent(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C69E);
  jsr(s, 0xc69e, 0xc6f3);
  return dr_looks(s);
}

static uint32_t blink(DrTongue* s, uint16_t count) {
  set_field(s, DP_COUNT, count);
  const uint16_t i = quarter(s, count & 0x0008u);
  set_record(s, field(s, DP_RECORD), REC_PICTURES, data(s, (uint16_t)(T_BLINK + i)));
  spent(s, DR_TONGUE_RUN_C70C);
  return sleeps(s, 0xc71f, 0x0005);
}

// `$83:C7D7`: a cry, while `$1F52` is 3.
static uint32_t cry(DrTongue* s, int run, uint16_t jsr_at) {
  spent(s, run);
  jsr(s, jsr_at, 0xc7d7);
  const uint16_t sounds = data(s, W_SOUNDS);
  at_least(s, sounds, 0x0003);
  spent(s, DR_TONGUE_RUN_C7D7);
  if (took(s, sounds != 0x0003)) {
    spent(s, DR_TONGUE_RUN_C7E6);
    return rts(s);
  }
  PORT_COVER(dr_tongue_cry);
  spent(s, DR_TONGUE_RUN_C7DF);
  return sleeps(s, 0xc7e2, 0x0027);
}

static uint32_t cried(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C7E6);
  return rts(s);
}

static uint32_t dr_looked(DrTongue* s) {
  const uint16_t near = s->c->a;
  spent(s, DR_TONGUE_RUN_C6FE);
  if (took(s, near != 0)) {
    PORT_COVER(dr_tongue_drinks);
    spent(s, DR_TONGUE_RUN_C725);
    return sleeps(s, 0xc728, 0x0005);
  }
  PORT_COVER(dr_tongue_blinks);
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 1);
  spent(s, DR_TONGUE_RUN_C701);
  if (took(s, !negative(count))) return blink(s, count);
  PORT_COVER(dr_tongue_blink_cry);
  return cry(s, DR_TONGUE_RUN_C706, 0xc706);
}

static uint32_t blink_cried(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C709);
  return blink(s, 0x002c);
}

static uint32_t blinked(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C723);
  took(s, true);
  return dr_looks(s);
}

// He drinks the potion: a sound, a list of pictures, the head's picture 0
// up, his record freed.
static uint32_t potion_heard(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C72C);
  return stop_a(s, 0xc72f, 0xb65a);
}

static uint32_t potion_drunk(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C733);
  jsr(s, 0xc736, 0xba17);
  return picture(s, 0);
}

static uint32_t head_shown(DrTongue* s) {
  set_data(s, W_PLANE_X, field(s, DP_X));
  set_data(s, W_PLANE_Y, field(s, DP_Y));
  spent(s, DR_TONGUE_RUN_C739);
  jsr(s, 0xc743, 0xbb0a);
  return scroll(s);
}

static uint32_t head_scrolled(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C746);
  return stop_a(s, 0xc748, field(s, DP_RECORD));
}

// `$83:C7E7`: the mosaic finer, from coarse, in fifteen steps of three
// frames; `$83:C80D`: coarser in sixteen.
static uint32_t mosaic_step(DrTongue* s, bool finer) {
  uint16_t next;
  bool over;
  if (finer) {
    next = (uint16_t)(mosaic(s) - 1);
    over = negative(next);
    spent(s, DR_TONGUE_RUN_C7EE);
  } else {
    next = (uint16_t)(mosaic(s) + 1);
    over = at_least(s, next, 0x0011);
    spent(s, DR_TONGUE_RUN_C814);
  }
  if (took(s, over)) {
    spent(s, finer ? DR_TONGUE_RUN_C80C : DR_TONGUE_RUN_C835);
    return rts(s);
  }
  set_mosaic(s, next);
  spent(s, finer ? DR_TONGUE_RUN_C7F5 : DR_TONGUE_RUN_C81E);
  return stop_ay(s, finer ? 0xc7ff : 0xc828, 0xc949, DR_TONGUE_BANK);
}

static uint32_t finer(DrTongue* s, int run, uint16_t jsr_at) {
  spent(s, run);
  jsr(s, jsr_at, 0xc7e7);
  set_mosaic(s, 0x000f);
  spent(s, DR_TONGUE_RUN_C7E7);
  return mosaic_step(s, true);
}

static uint32_t coarser(DrTongue* s, int run, uint16_t jsr_at) {
  spent(s, run);
  jsr(s, jsr_at, 0xc80d);
  set_mosaic(s, 0);
  spent(s, DR_TONGUE_RUN_C80D);
  return mosaic_step(s, false);
}

static uint32_t mosaic_asked(DrTongue* s, bool finer_) {
  spent(s, finer_ ? DR_TONGUE_RUN_C803 : DR_TONGUE_RUN_C82C);
  return sleeps(s, finer_ ? 0xc806 : 0xc82f, 0x0003);
}

static uint32_t mosaic_waited(DrTongue* s, bool finer_) {
  spent(s, finer_ ? DR_TONGUE_RUN_C80A : DR_TONGUE_RUN_C833);
  took(s, true);
  return mosaic_step(s, finer_);
}

// Pictures 1 and 2 by the same: twelve frames, a cry, coarse, a sound, the
// picture, fine.
static uint32_t head_turn_waited(DrTongue* s, int run, uint16_t jsr_at) {
  return cry(s, run, jsr_at);
}

static uint32_t head_turn_cried(DrTongue* s, int run, uint16_t jsr_at) {
  return coarser(s, run, jsr_at);
}

static uint32_t head_turn_coarse(DrTongue* s, int run, uint16_t at) {
  spent(s, run);
  return sleeps(s, at, 0x0005);
}

static uint32_t head_turn_heard(DrTongue* s, uint16_t pic, int run,
                                uint16_t jsr_at) {
  spent(s, run);
  jsr(s, jsr_at, 0xba17);
  return picture(s, pic);
}

static uint32_t head_turn_shown(DrTongue* s, int run, uint16_t jsr_at) {
  return finer(s, run, jsr_at);
}

static uint32_t head_turn_fine(DrTongue* s, int run, uint16_t at) {
  spent(s, run);
  return sleeps(s, at, 0x000c);
}

// The last: the count cleared, and on to the head.
static uint32_t head_done(DrTongue* s) {
  set_field(s, DP_COUNT, 0);
  spent(s, DR_TONGUE_RUN_C78C);
  return rts(s);
}

// --- Each frame --------------------------------------------------------------------

static uint32_t frame(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6A7);
  jsr(s, 0xc6a7, 0xbb27);
  return place(s);
}

// Its state, by `PEA $C6B3 : LDA $40 : DEC : PHA : RTS`.
static uint32_t frame_placed(DrTongue* s) {
  set_field(s, DP_HIT_BY, 0);
  push16(s->w, s->c, 0xc6b3);
  s->c->a = (uint16_t)(field(s, DP_STATE) - 1);
  push16(s->w, s->c, s->c->a);
  spent(s, DR_TONGUE_RUN_C6AA);
  return dispatched(s, rts(s));
}

static uint32_t frame_tongues(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6C1);
  jsr(s, 0xc6c1, 0xbb44);
  return tongues(s);
}

// Broken for good, it waits for its tongues to be in.
static uint32_t frame_done(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6C4);
  if (took(s, field(s, DP_BROKEN) == 0)) return frame(s);
  spent(s, DR_TONGUE_RUN_C6C8);
  if (took(s, field(s, DP_TONGUES) == 0)) return AT(0xc6d5);
  PORT_COVER(dr_tongue_tongues_wait);
  spent(s, DR_TONGUE_RUN_C6CC);
  return sleeps(s, 0xc6cf, 1);
}

static uint32_t tongues_waited(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6D3);
  took(s, true);
  return frame_tongues(s);
}

// --- Its death ----------------------------------------------------------------------

// Whoever hit it last is paid 20,000; its six records are freed.
static uint32_t records_free(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C96B);
  return stop_a(s, 0xc96f, field(s, (uint16_t)(DP_RECORD + field(s, DP_COUNT))));
}

static uint32_t dies(DrTongue* s) {
  PORT_COVER(dr_tongue_dies);
  const uint16_t killer = field(s, DP_HIT_BY);
  spent(s, DR_TONGUE_RUN_C6D5);
  if (!took(s, killer == 0)) {
    PORT_COVER(dr_tongue_pays);
    s->c->x = 0x2000;  // `score_add`'s worth
    s->c->a = killer;
    return stop_nz(s, 0xc6dc, killer);
  }
  return AT(0xc6e0);
}

static uint32_t paid(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C6E0);
  jsr(s, 0xc6e0, 0xc966);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, DR_TONGUE_RUN_C966);
  return records_free(s);
}

static uint32_t death(DrTongue* s);

// ...and its weight off the load. Under nought, `BMI *` hangs.
static uint32_t record_freed(DrTongue* s) {
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 2);
  set_field(s, DP_COUNT, count);
  spent(s, DR_TONGUE_RUN_C973);
  if (took(s, !negative(count))) return records_free(s);
  spent(s, DR_TONGUE_RUN_C97B);
  back_to(s, 0xc6e3);
  set_c(s->c, true);
  const uint16_t load = less(s, data(s, W_LOAD), 0x0023);
  set_data(s, W_LOAD, load);
  spent(s, DR_TONGUE_RUN_C6E3);
  if (negative(load)) {
    s->k->lost = true;
    return stop_nz(s, 0xc6ed, load);
  }
  spent(s, DR_TONGUE_RUN_C6EF);
  jsr(s, 0xc6ef, 0xc836);
  return death(s);
}

// `$83:C836`: twelve puffs about it, its colours flashing.
static uint32_t death_puff(DrTongue* s) {
  const uint16_t at = field(s, DP_COUNT);
  set_field(s, DP_AT_X,
            plus(s, data(s, (uint16_t)(T_DEATH_PUFFS_AT + at)), field(s, DP_X)));
  set_field(s, DP_AT_Y,
            plus(s, data(s, (uint16_t)(T_DEATH_PUFFS_AT_Y + at)), field(s, DP_Y)));
  spent(s, DR_TONGUE_RUN_C83B);
  return begins(s, 0xc853, 0xb1dd);
}

static uint32_t death(DrTongue* s) {
  PORT_COVER(dr_tongue_death);
  set_field(s, DP_COUNT, 0x002c);
  spent(s, DR_TONGUE_RUN_C836);
  return death_puff(s);
}

static uint32_t death_flash(DrTongue* s, int run, uint16_t at) {
  spent(s, run);
  return stop_ay(s, at, 0xffd1, 0x0097);
}

static uint32_t death_unflash(DrTongue* s, int run, uint16_t at) {
  spent(s, run);
  return stop_ay(s, at, 0xfafc, DR_TONGUE_BANK);
}

static uint32_t death_wait(DrTongue* s, int run, uint16_t at) {
  spent(s, run);
  return sleeps(s, at, 0x0006);
}

// ...then the mosaic coarser in fifteen steps of two frames, puffs and
// flashes by turns.
static uint32_t death_coarser(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C88F);
  return stop_ay(s, 0xc895, 0xc949, DR_TONGUE_BANK);
}

static uint32_t death_unflash_waited(DrTongue* s) {
  const uint16_t count = less(s, field(s, DP_COUNT), 0x0004);
  set_field(s, DP_COUNT, count);
  spent(s, DR_TONGUE_RUN_C879);
  if (took(s, !negative(count))) return death_puff(s);
  set_mosaic(s, 0);
  set_field(s, DP_COUNT, 0x000f);
  spent(s, DR_TONGUE_RUN_C883);
  return death_coarser(s);
}

static uint32_t death_coarser_asked(DrTongue* s) {
  set_mosaic(s, (uint16_t)(mosaic(s) + 1));
  spent(s, DR_TONGUE_RUN_C899);
  return sleeps(s, 0xc8a5, 0x0002);
}

static uint32_t death_coarser_waited(DrTongue* s) {
  const uint16_t count = field(s, DP_COUNT);
  spent(s, DR_TONGUE_RUN_C8A9);
  if (took(s, (count & 0x0001u) != 0)) {
    PORT_COVER(dr_tongue_death_puff);
    const uint16_t at = fours(s, count);
    set_field(s, DP_AT_X,
              plus(s, data(s, (uint16_t)(T_DEATH_PUFFS_AT + at)), field(s, DP_X)));
    set_field(s, DP_AT_Y,
              plus(s, data(s, (uint16_t)(T_DEATH_PUFFS_AT_Y + at)), field(s, DP_Y)));
    spent(s, DR_TONGUE_RUN_C8BC);
    return begins(s, 0xc8d7, 0xb1dd);
  }
  PORT_COVER(dr_tongue_death_flash);
  return death_flash(s, DR_TONGUE_RUN_C8B0, 0xc8b6);
}

static uint32_t death_step(DrTongue* s) {
  const uint16_t count = dec_field(s, DP_COUNT);
  spent(s, DR_TONGUE_RUN_C8E5);
  if (took(s, count != 0)) return death_coarser(s);
  spent(s, DR_TONGUE_RUN_C8E9);
  return sleeps(s, 0xc8ec, 0x0005);
}

static uint32_t death_flashed2(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C8BA);
  took(s, true);
  return death_step(s);
}

// After `boss_bg_clear`: no Snakeoid up, and the map's block at (4, 2) put
// down as the block after it.
static uint32_t blanked(DrTongue* s) {
  wram_w16(s->w, W7E_SNAKEOID_UP, 0);
  set_nz16(s->c, 0);
  spent(s, DR_TONGUE_RUN_C8F4);
  jsr(s, 0xc8fb, 0xc97c);
  PORT_COVER(dr_tongue_door);
  spent(s, DR_TONGUE_RUN_C97C);
  return stop_xy(s, 0xc982, 0x0004, 0x0002);
}

static uint32_t cell_found(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C986);
  return stop_axy(s, 0xc98f, 0x002b, 0x0004, 0x0002);
}

// ...and the mosaic ended.
static uint32_t block_begun(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C993);
  back_to(s, 0xc8fe);
  spent(s, DR_TONGUE_RUN_C8FE);
  return stop_ay(s, 0xc904, 0xc95d, DR_TONGUE_BANK);
}

static uint32_t mosaic_ended(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_C908);
  back_to(s, 0xc6f2);
  return STOP | AT(0xc6f2);
}

// --- Its shot ----------------------------------------------------------------------
//
// `$83:CA4A`, a thread of its own: half a second hidden, then for three
// seconds it flies, homing in each fourth frame on the nearest player, until
// the ground stops it.

static uint32_t shot_begins(DrTongue* s) {
  PORT_COVER(dr_tongue_shot_begins);
  set_c(s->c, false);
  const uint16_t load = adc(s, data(s, W_LOAD), 0x0008);
  set_data(s, W_LOAD, load);
  spent(s, DR_TONGUE_RUN_CA4A);
  jsr(s, 0xca54, 0xcb7d);
  return stop_nz(s, 0xcb7d, load);
}

// `$83:CB7D`: its record, in A, at `$00` and `$02`, the way `$04` says.
static uint32_t shot_made(DrTongue* s) {
  const uint16_t r = s->c->a;
  push16(s->w, s->c, r);
  const uint16_t x = field(s, DP_AT_X), y = field(s, DP_AT_Y);
  set_field(s, SHOT_X, x);
  set_record(s, r, REC_X, x);
  set_record(s, r, REC_X_FRACTION, 0x000c);
  set_field(s, SHOT_Y, y);
  set_record(s, r, REC_Y, y);
  const uint16_t way = twice(s, field(s, DP_ARG));
  set_field(s, SHOT_WAY, way);
  set_field(s, SHOT_DX, data(s, (uint16_t)(T_SHOT_WAY + way)));
  set_field(s, SHOT_DY, data(s, (uint16_t)(T_SHOT_WAY_DY + way)));
  set_record(s, r, REC_PICTURES_BANK, 0x008f);
  set_record(s, r, REC_PICTURES, 0xfc4b);
  set_record(s, r, REC_BORN, data(s, W_FRAME));
  set_record(s, r, REC_COLLIDE_ID, 0x0003);
  set_record(s, r, REC_FLAGS, (uint16_t)(0x8000u | record_word(s, r, REC_FLAGS)));
  set_field(s, SHOT_LEFT, 0x00b4);
  set_field(s, SHOT_GONE, 0);
  set_field(s, SHOT_FRAME, 0);
  set_field(s, SHOT_FRAME_LEFT, 0);
  spent(s, DR_TONGUE_RUN_CB81);
  return begins(s, 0xcbd9, 0xcc03);
}

static uint32_t shot_hidden_wait(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_CA68);
  return sleeps(s, 0xca6b, 1);
}

// Hidden for half a second.
static uint32_t shot_handled(DrTongue* s) {
  const uint16_t r = pull16(s->w, s->c);
  spent(s, DR_TONGUE_RUN_CBDD);
  back_to(s, 0xca57);
  set_field(s, SHOT_RECORD, r);
  set_record(s, r, REC_FLAGS, (uint16_t)(0x0008u | record_word(s, r, REC_FLAGS)));
  set_field(s, SHOT_FLASH, 0x001e);
  spent(s, DR_TONGUE_RUN_CA57);
  return shot_hidden_wait(s);
}

// `$83:CB58`: its next picture, every four frames.
static uint32_t shot_frame(DrTongue* s, int run, uint16_t jsr_at) {
  spent(s, run);
  jsr(s, jsr_at, 0xcb58);
  const uint16_t left = dec_field(s, SHOT_FRAME_LEFT);
  spent(s, DR_TONGUE_RUN_CB58);
  if (!took(s, !negative(left))) {
    PORT_COVER(dr_tongue_shot_frame);
    set_field(s, SHOT_FRAME_LEFT, 0x0003);
    const uint16_t frame = inc_field(s, SHOT_FRAME);
    set_record(s, field(s, SHOT_RECORD), REC_PICTURES,
               data(s, (uint16_t)(T_SHOT_FRAMES + twice(s, frame & 0x0001u))));
    spent(s, DR_TONGUE_RUN_CB5C);
  }
  spent(s, DR_TONGUE_RUN_CB73);
  return rts(s);
}

static uint32_t shot_hidden_waited(DrTongue* s) {
  return shot_frame(s, DR_TONGUE_RUN_CA6F, 0xca6f);
}

static uint32_t shot_wait(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_CA81);
  return sleeps(s, 0xca84, 1);
}

static uint32_t shot_hidden_framed(DrTongue* s) {
  const uint16_t left = dec_field(s, SHOT_FLASH);
  spent(s, DR_TONGUE_RUN_CA72);
  if (took(s, !negative(left))) return shot_hidden_wait(s);
  PORT_COVER(dr_tongue_shot_shown);
  const uint16_t r = field(s, SHOT_RECORD);
  set_record(s, r, REC_FLAGS, (uint16_t)(0xfff7u & record_word(s, r, REC_FLAGS)));
  spent(s, DR_TONGUE_RUN_CA76);
  return shot_wait(s);
}

static uint32_t shot_waited(DrTongue* s) {
  return shot_frame(s, DR_TONGUE_RUN_CA88, 0xca88);
}

// `$83:CAC6`: each fourth frame, the nearest...
static uint32_t shot_framed(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_CA8B);
  jsr(s, 0xca8b, 0xcac6);
  spent(s, DR_TONGUE_RUN_CAC6);
  if (took(s, (data(s, W_TICK) & 0x0003u) != 0)) return AT(0xcb08);
  PORT_COVER(dr_tongue_shot_homes);
  spent(s, DR_TONGUE_RUN_CACE);
  return stop_xy(s, 0xcad2, field(s, SHOT_X), field(s, SHOT_Y));
}

// ...and the way to them, from its record.
static uint32_t shot_nearest(DrTongue* s) {
  const uint16_t who = s->c->x, r = field(s, SHOT_RECORD);
  spent(s, DR_TONGUE_RUN_CAD6);
  s->c->y = who;
  s->c->x = r;
  return stop_nz(s, 0xcad9, r);
}

// A turn toward that way, each axis only while it keeps under four a frame.
static void shot_turn(DrTongue* s, uint16_t at, bool down) {
  const uint16_t step = plus(s, field(s, down ? SHOT_DY : SHOT_DX),
                             data(s, (uint16_t)((down ? T_SHOT_TURN_DY : T_SHOT_TURN) + at)));
  spent(s, down ? DR_TONGUE_RUN_CAF4 : DR_TONGUE_RUN_CADD);
  const uint16_t size = distance(s, step, down ? DR_TONGUE_RUN_CAFD : DR_TONGUE_RUN_CAE9);
  const bool fast = at_least(s, size, 0x0004);
  spent(s, down ? DR_TONGUE_RUN_CB01 : DR_TONGUE_RUN_CAED);
  if (!took(s, fast)) {
    if (down) PORT_COVER(dr_tongue_shot_turns_y);
    else PORT_COVER(dr_tongue_shot_turns_x);
    set_field(s, down ? SHOT_DY : SHOT_DX, step);
    spent(s, down ? DR_TONGUE_RUN_CB06 : DR_TONGUE_RUN_CAF2);
  }
}

// It flies, and the ground is asked.
static uint32_t shot_flies(DrTongue* s) {
  const uint16_t x = plus(s, field(s, SHOT_X), field(s, SHOT_DX));
  set_field(s, SHOT_X, x);
  const uint16_t y = plus(s, field(s, SHOT_Y), field(s, SHOT_DY));
  set_field(s, SHOT_Y, y);
  spent(s, DR_TONGUE_RUN_CB08);
  return stop_xy(s, 0xcb1a, x, y);
}

static uint32_t shot_bearing(DrTongue* s) {
  const uint16_t at = fours(s, s->c->a);
  shot_turn(s, at, false);
  shot_turn(s, at, true);
  return shot_flies(s);
}

// Open ground: on, until its three seconds are out. The ground, or out:
// it is gone.
static uint32_t shot_ground(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_CB1E);
  if (!took(s, carry(s))) {
    PORT_COVER(dr_tongue_shot_flies);
    const uint16_t r = field(s, SHOT_RECORD);
    set_record(s, r, REC_X, field(s, SHOT_X));
    set_record(s, r, REC_Y, field(s, SHOT_Y));
    const uint16_t left = dec_field(s, SHOT_LEFT);
    spent(s, DR_TONGUE_RUN_CB20);
    if (!took(s, negative(left))) {
      spent(s, DR_TONGUE_RUN_CB30);
      return rts(s);
    }
  }
  PORT_COVER(dr_tongue_shot_ends);
  dec_field(s, SHOT_GONE);
  spent(s, DR_TONGUE_RUN_CB31);
  return rts(s);
}

// Gone: a pop, and its record freed.
static uint32_t shot_on(DrTongue* s) {
  spent(s, DR_TONGUE_RUN_CA8E);
  if (took(s, field(s, SHOT_GONE) == 0)) return shot_wait(s);
  PORT_COVER(dr_tongue_shot_gone);
  set_record(s, field(s, SHOT_RECORD), REC_PICTURES_BANK, 0x008f);
  spent(s, DR_TONGUE_RUN_CA92);
  return stop_a(s, 0xca9d, 0xcab4);
}

static uint32_t shot_popped(DrTongue* s) {
  set_c(s->c, true);
  const uint16_t load = less(s, data(s, W_LOAD), 0x0008);
  set_data(s, W_LOAD, load);
  spent(s, DR_TONGUE_RUN_CAA1);
  if (negative(load)) {
    s->k->lost = true;
    return stop_nz(s, 0xcaab, load);
  }
  spent(s, DR_TONGUE_RUN_CAAD);
  return stop_a(s, 0xcaaf, field(s, SHOT_RECORD));
}

// --- Where each stretch, and each return, goes on -------------------------------------

static uint32_t block(DrTongue* s, uint32_t pc) {
  switch (pc & 0xffffu) {
    // The head's picture, its flash and its scroll.
    case 0xba05: return picture_up(s);
    case 0xba16: return picture_flip_up(s);
    case 0xbb09: return placed(s);
    case 0xbb2a: return flash(s);
    case 0xbac9: return unflashed(s);
    case 0xbadf: return flashed(s);
    case 0xbb2d: return flash_done(s);
    case 0xbb30: return frame_shown(s);
    // Its tongues.
    case 0xbb55: return tongues_on(s);
    case 0xbb8f: return tongue_told(s);
    case 0xbbc8: return tongue_ground(s);
    case 0xbbef: return tongue_freed(s);
    case 0xbc2b: return tongue_made(s);
    // Who is near, and where it may go.
    case 0xbcee: return nearest_found(s);
    case 0xbd7b: return probe_ground(s);
    case 0xbd8c: return probe_on_map(s);
    case 0xbf05: return box_done(s);
    case 0xbedd: return box_told(s);
    // Its lives.
    case 0xbf55: return life_unhandled(s);
    case 0xbf64: return life_puffs(s);
    case 0xbf93: return life_puff_begun(s);
    case 0xbf9a: return life_puff_waited(s);
    case 0xbfae: return life_done(s);
    // Sweeping, and licking down.
    case 0xc030: return sweeping(s);
    case 0xc033: return sweep_counted(s);
    case 0xc03e: return sweep_stung(s);
    case 0xc04d: return sweep_aimed(s);
    case 0xc05e: return sweep_near(s);
    case 0xc088: return sweep_moved(s);
    case 0xc0a8: return sweep_rose(s);
    case 0xc0d4: return lick_down(s);
    case 0xc0de: return lick_aimed(s);
    case 0xc139: return lick_sent(s);
    case 0xc144: return lick_shown(s);
    case 0xc176: return lick_spat(s);
    case 0xc199: return licking(s);
    case 0xc1b2: return licking_aimed(s);
    case 0xc1dc: return licking_sent(s);
    case 0xc1e7: return licking_shown(s);
    case 0xc21b: return licking_spat(s);
    // At a side, and licking across.
    case 0xc22f: return to_side_state(s);
    case 0xc23e: return side_begun(s);
    case 0xc256: return at_side(s);
    case 0xc259: return side_counted(s);
    case 0xc269: return side_stung(s);
    case 0xc278: return side_aimed(s);
    case 0xc289: return side_near(s);
    case 0xc2bb: return side_moved(s);
    case 0xc2eb: return side_rose(s);
    case 0xc31b: return lick_across(s);
    case 0xc325: return across_aimed(s);
    case 0xc38d: return across_sent(s);
    case 0xc398: return across_shown(s);
    case 0xc3d2: return side_spat(s, DR_TONGUE_RUN_C3D2, 0xc3e0);
    case 0xc3e4: return across_spat(s);
    case 0xc3fd: return side_licking(s);
    case 0xc416: return side_licking_aimed(s);
    case 0xc448: return side_licking_sent(s);
    case 0xc453: return side_licking_shown(s);
    case 0xc48d: return side_spat(s, DR_TONGUE_RUN_C48D, 0xc49b);
    case 0xc49f: return side_licking_spat(s);
    // Charging.
    case 0xc4a9: return bounces(s);
    case 0xc4af: return bounced(s);
    case 0xc4e5: return charges(s);
    case 0xc4eb: return charge_ids_set(s);
    case 0xc4f5: return charge_aimed(s);
    case 0xc518: return charging(s);
    case 0xc529: return charge_again(s);
    case 0xc530: return charge_at(s);
    case 0xc557: return charge_moved(s);
    case 0xc571: return charge_over(s);
    // The head.
    case 0xc580: return part_made(s);
    case 0xc5f0: return colours_set(s);
    case 0xc5fa: return sprite_colours_set(s);
    case 0xc61c: return tiles_wait(s);
    case 0xc623: return tiles_waited(s);
    case 0xc65a: return head_records(s);
    case 0xc65d: return turning_wait(s);
    case 0xc664: return turning_waited(s);
    case 0xc66e: return turning_begun(s);
    case 0xc67c: return head_waited(s);
    case 0xc686: return head_handled(s);
    // Dr. Tongue.
    case 0xc687: return dr_begins(s);
    case 0xc797: return dr_made(s);
    case 0xc7d6: return dr_handled(s);
    case 0xc69b: return dr_waited(s);
    case 0xc69e: return tiles_sent(s);
    case 0xc6a1: return head(s);
    case 0xc6fe: return dr_looked(s);
    case 0xc709: return blink_cried(s);
    case 0xc723: return blinked(s);
    case 0xc7e6: return cried(s);
    case 0xc72c: return potion_heard(s);
    case 0xc733: return potion_drunk(s);
    case 0xc739: return head_shown(s);
    case 0xc746: return head_scrolled(s);
    case 0xc74c: return head_turn_waited(s, DR_TONGUE_RUN_C74C, 0xc74c);
    case 0xc74f: return head_turn_shown(s, DR_TONGUE_RUN_C74F, 0xc74f);
    case 0xc752: return head_turn_fine(s, DR_TONGUE_RUN_C752, 0xc755);
    case 0xc759: return head_turn_waited(s, DR_TONGUE_RUN_C759, 0xc759);
    case 0xc75c: return head_turn_cried(s, DR_TONGUE_RUN_C75C, 0xc75c);
    case 0xc75f: return head_turn_coarse(s, DR_TONGUE_RUN_C75F, 0xc762);
    case 0xc766: return head_turn_heard(s, 1, DR_TONGUE_RUN_C766, 0xc769);
    case 0xc76c: return head_turn_shown(s, DR_TONGUE_RUN_C76C, 0xc76c);
    case 0xc76f: return head_turn_fine(s, DR_TONGUE_RUN_C76F, 0xc772);
    case 0xc776: return head_turn_waited(s, DR_TONGUE_RUN_C776, 0xc776);
    case 0xc779: return head_turn_cried(s, DR_TONGUE_RUN_C779, 0xc779);
    case 0xc77c: return head_turn_coarse(s, DR_TONGUE_RUN_C77C, 0xc77f);
    case 0xc783: return head_turn_heard(s, 2, DR_TONGUE_RUN_C783, 0xc786);
    case 0xc789: return head_turn_shown(s, DR_TONGUE_RUN_C789, 0xc789);
    case 0xc78c: return head_done(s);
    case 0xc803: return mosaic_asked(s, true);
    case 0xc80a: return mosaic_waited(s, true);
    case 0xc80c:
      spent(s, DR_TONGUE_RUN_C80C);
      return rts(s);
    case 0xc82c: return mosaic_asked(s, false);
    case 0xc833: return mosaic_waited(s, false);
    case 0xc835:
      spent(s, DR_TONGUE_RUN_C835);
      return rts(s);
    // Each frame.
    case 0xc6a7: return frame(s);
    case 0xc6aa: return frame_placed(s);
    case 0xc6b4: return facing(s);
    case 0xc6be: return life(s);
    case 0xc6c1: return frame_tongues(s);
    case 0xc6c4: return frame_done(s);
    case 0xc6d3: return tongues_waited(s);
    // Its death.
    case 0xc6d5: return dies(s);
    case 0xc6e0: return paid(s);
    case 0xc973: return record_freed(s);
    case 0xc857: return death_flash(s, DR_TONGUE_RUN_C857, 0xc85d);
    case 0xc861: return death_wait(s, DR_TONGUE_RUN_C861, 0xc864);
    case 0xc868: return death_unflash(s, DR_TONGUE_RUN_C868, 0xc86e);
    case 0xc872: return death_wait(s, DR_TONGUE_RUN_C872, 0xc875);
    case 0xc879: return death_unflash_waited(s);
    case 0xc899: return death_coarser_asked(s);
    case 0xc8a9: return death_coarser_waited(s);
    case 0xc8ba: return death_flashed2(s);
    case 0xc8db: return death_unflash(s, DR_TONGUE_RUN_C8DB, 0xc8e1);
    case 0xc8e5: return death_step(s);
    case 0xc8f4: return blanked(s);
    case 0xc986: return cell_found(s);
    case 0xc993: return block_begun(s);
    case 0xc908: return mosaic_ended(s);
    // Its shot.
    case 0xca4a: return shot_begins(s);
    case 0xcb81: return shot_made(s);
    case 0xcbdd: return shot_handled(s);
    case 0xca6f: return shot_hidden_waited(s);
    case 0xca72: return shot_hidden_framed(s);
    case 0xca88: return shot_waited(s);
    case 0xca8b: return shot_framed(s);
    case 0xcad6: return shot_nearest(s);
    case 0xcadd: return shot_bearing(s);
    case 0xcb08: return shot_flies(s);
    case 0xcb1e: return shot_ground(s);
    case 0xca8e: return shot_on(s);
    case 0xcaa1: return shot_popped(s);
  }
  s->k->lost = true;
  return STOP | pc;
}

// The registers the routine at each stop reads, which are all a stop answers
// for, with the status byte: their shims' `in`.
static uint8_t stop_reads(uint32_t pc) {
  switch (pc & 0xffffu) {
    // `thread_yield`, `apu_play_sfx`, `pictures_play`, `actor_slot_free`
    // (and the `JML` to it), `actor_notify_box`.
    case 0xc61f: case 0xc660: case 0xc678: case 0xc697: case 0xc6ba:
    case 0xc6cf: case 0xc71f: case 0xc755: case 0xc772: case 0xc806:
    case 0xc82f: case 0xc864: case 0xc875: case 0xc8a5: case 0xc8ec:
    case 0xca6b: case 0xca84: case 0xbf96:
    case 0xbf60: case 0xc728: case 0xc762: case 0xc77f: case 0xc7e2:
    case 0xc72f: case 0xca9d:
    case 0xbbeb: case 0xc748: case 0xc96f: case 0xcaaf:
    case 0xbf01:
      return DR_TONGUE_READS_A;
    // `palette_copy_a` and `_b`, `thread_set_handler`, `thread_spawn`,
    // `vbl_queue_a_add`.
    case 0xbac5: case 0xbadb: case 0xc5ec: case 0xc5f6: case 0xc85d:
    case 0xc86e: case 0xc8b6: case 0xc8e1:
    case 0xbf51: case 0xbfaa: case 0xc682: case 0xc7d2: case 0xcbd9:
    case 0xbf8f: case 0xc172: case 0xc217: case 0xc3ce: case 0xc3e0:
    case 0xc489: case 0xc49b: case 0xc66a: case 0xc853: case 0xc8d7:
    case 0xc618: case 0xc7ff: case 0xc828: case 0xc895: case 0xc904:
      return DR_TONGUE_READS_A | DR_TONGUE_READS_Y;
    // `player_bearing`, `tile_block_begin`; and the `RTL`, which nothing
    // here changes on the way to.
    case 0xc6fa: case 0xc98f: case 0xc6f2:
      return DR_TONGUE_READS_AXY;
    // `terrain_point_bit2`, `actor_nearest`, `terrain_out_of_bounds`,
    // `blockmap_cell_ptr`, `actor_bearing`.
    case 0xbbc4: case 0xcb1a: case 0xbcea: case 0xcad2: case 0xbd88:
    case 0xc982: case 0xcad9:
      return DR_TONGUE_READS_X | DR_TONGUE_READS_Y;
    // `score_add`: the worth.
    case 0xc6dc:
      return DR_TONGUE_READS_X;
  }
  // `boss_bg_queue` and its flip, `actor_slot_alloc`: none.
  return 0;
}

// --- The machine --------------------------------------------------------------

void dr_tongue_work_init(DrTongueWork* k) {
  k->trace.n = 0;
  k->trace.cap = DR_TONGUE_TRACE_STEPS;
  k->trace.full = false;
  k->trace.step = k->steps;
  k->lost = false;
  k->v_unknown = false;
  k->reads = DR_TONGUE_READS_AXY;
}

void dr_tongue_run(Wram* w, const Rom* rom, PortCpu* c, DrTongueWork* k) {
  DrTongue s = {w, rom, c, k};
  uint32_t pc = c->pc & 0xffffffu;
  for (int i = 0; i < 2048; i++) {
    pc = block(&s, pc);
    if (k->lost || (pc & STOP)) {
      c->pc = pc & 0xffffffu;
      if (!k->lost) k->reads = stop_reads(c->pc);
      return;
    }
  }
  k->lost = true;
}

// --- `$83:C994`, the head's handler -------------------------------------------

#define HANDLER_SELF_OFF 0x0000u
#define HANDLER_SELF_TONGUE 0x0009u
#define HANDLER_TOUCH_A 0x0005u   // a player's touch, with the top bit
#define HANDLER_TOUCH_B 0x0006u
#define HANDLER_WAYS_LEFT 0x0041u // 65 frames, and a draw of 32 more

static void piece(HandlerPieces* p, HandlerPiece what) {
  if (p && p->count < HANDLER_PIECES_MAX) p->piece[p->count++] = (uint8_t)what;
}

static uint16_t dp_r(const Wram* w, uint16_t dp, uint16_t at) {
  return wram_r16(w, (uint16_t)(dp + at));
}

static void dp_w(Wram* w, uint16_t dp, uint16_t at, uint16_t v) {
  wram_w16(w, (uint16_t)(dp + at), v);
}

// `$83:C4A9`, by the `JSR` at `$83:CA37`: its records hurt what they touch,
// and it goes off a way at random of the three about the way back from the
// one it went, for 65 to 96 frames. The first draw takes the carry the
// handler's `CMP` left, set; the second the `ASL`'s, clear.
static void bounce(Wram* w, uint16_t dp, ActorHandlerRegs* r,
                   HandlerPieces* pieces) {
  for (uint16_t i = 0; i <= 0x0a; i += 2) {  // `$83:C001`
    const uint16_t record = dp_r(w, dp, (uint16_t)(DR_TONGUE_DP_RECORD + i));
    wram_w16(w, (uint32_t)record + ACTOR_COLLIDE_ID, DR_TONGUE_CHARGING_ID);
  }
  dp_w(w, dp, DR_TONGUE_DP_TEMP, DR_TONGUE_CHARGING_ID);
  r->x = 0;
  r->y = dp_r(w, dp, DR_TONGUE_DP_RECORD);

  RngResult first, second;
  rng_next(w, true, &first);
  piece(pieces, first.v ? HP_DR_TONGUE_DRAW_TWICE : HP_DR_TONGUE_DRAW_ONCE);
  const uint16_t turn = first.a & 0x0003u;
  dp_w(w, dp, DR_TONGUE_DP_TEMP, turn);
  // `LDA $3C : LSR : DEC : CLC : ADC #$0003 : ADC $62`: the carry of the
  // first sum goes into the second, which matters only for a way of none.
  const uint16_t half = (uint16_t)((dp_r(w, dp, DR_TONGUE_DP_WAY) >> 1) - 1);
  const uint32_t sum = (uint32_t)half + 3u;
  const uint16_t way =
      (uint16_t)(((((uint16_t)sum + turn + (sum >> 16)) & 0x0007u) + 1u) << 1);
  dp_w(w, dp, DR_TONGUE_DP_FACING, way);
  dp_w(w, dp, DR_TONGUE_DP_WAY, way);

  rng_next(w, false, &second);
  piece(pieces, second.v ? HP_DR_TONGUE_DRAW_TWICE : HP_DR_TONGUE_DRAW_ONCE);
  dp_w(w, dp, DR_TONGUE_DP_LEFT,
       (uint16_t)((second.a & 0x001fu) + HANDLER_WAYS_LEFT));
  dp_w(w, dp, DR_TONGUE_DP_TARGET, DR_TONGUE_NO_TARGET);
  dp_w(w, dp, DR_TONGUE_DP_STUNG, 0);
  dp_w(w, dp, DR_TONGUE_DP_STATE, DR_TONGUE_CHARGE_STATE);
  // `LDA #$C518 : STA $40 : RTS`, `RTL`: the carry is the `ADC #$0041`'s.
  r->a = DR_TONGUE_CHARGE_STATE;
  r->n = true;
  r->z = false;
  r->c = false;
}

bool dr_tongue_collide(Wram* w, const Rom* rom, uint16_t dp, uint16_t arg,
                       ActorHandlerRegs* r, HandlerPieces* pieces) {
  // `LDY $0078 : LDX $000E,Y`, and two `CPX`.
  const uint16_t record = wram_r16(w, W_HANDLER_SELF);
  const uint16_t self_id = wram_r16(w, (uint32_t)record + ACTOR_COLLIDE_ID);
  r->a = arg;
  r->x = self_id;
  r->y = record;
  if (self_id == HANDLER_SELF_OFF || self_id == HANDLER_SELF_TONGUE) {
    PORT_COVER(dr_tongue_hit_self);
    piece(pieces, self_id == HANDLER_SELF_OFF ? HP_DR_TONGUE_SELF_OFF
                                              : HP_DR_TONGUE_SELF_TONGUE);
    r->n = false;
    r->z = true;
    r->c = false;
    return true;
  }
  // `LDX $50 : BNE`: it is flashing.
  const uint16_t flash = dp_r(w, dp, DR_TONGUE_DP_FLASH);
  r->x = flash;
  if (flash != 0) {
    PORT_COVER(dr_tongue_hit_flashing);
    piece(pieces, HP_DR_TONGUE_FLASHING);
    r->n = (flash & 0x8000u) != 0;
    r->z = false;
    r->c = false;
    return true;
  }
  if (arg < COLLIDE_ID_PLAYER) {
    PORT_COVER(dr_tongue_hit_ignore);
    piece(pieces, HP_DR_TONGUE_IGNORE);
    r->n = ((uint16_t)(arg - COLLIDE_ID_PLAYER) & 0x8000u) != 0;
    r->z = false;
    r->c = false;
    return true;
  }

  // `$83:C9AF  STA $52 : AND #$7FFF`, and a player's touch.
  dp_w(w, dp, DR_TONGUE_DP_HIT_BY, arg);
  uint16_t id = arg & ENEMY_COLLIDE_ID_MASK;
  r->a = id;
  if (id == HANDLER_TOUCH_A || id == HANDLER_TOUCH_B) {
    PORT_COVER(dr_tongue_hit_touched);
    piece(pieces, id == HANDLER_TOUCH_A ? HP_DR_TONGUE_TOUCHED_5
                                        : HP_DR_TONGUE_TOUCHED_6);
    bounce(w, dp, r, pieces);
    return true;
  }

  // The ids it answers as others.
  const uint16_t tick = wram_r16(w, W_SCHED_TICK);
  if (id == 0x0060 || id == 0x0070) {
    const bool on = (tick & (id == 0x0060 ? 0x0007u : 0x000fu)) == 0;
    PORT_COVER(dr_tongue_hit_tossed);
    if (id == 0x0060)
      piece(pieces, on ? HP_DR_TONGUE_60_5C : HP_DR_TONGUE_60_5D);
    else
      piece(pieces, on ? HP_DR_TONGUE_70_5C : HP_DR_TONGUE_70_5D);
    id = on ? 0x005c : 0x005d;
  } else if (id == 0x006f) {
    PORT_COVER(dr_tongue_hit_6f);
    if (tick & 0x0007u) {
      piece(pieces, HP_DR_TONGUE_6F_5D);
      id = 0x005d;
    } else if (tick & 0x0008u) {
      piece(pieces, HP_DR_TONGUE_6F_63);
      id = 0x0063;
    } else {
      piece(pieces, HP_DR_TONGUE_6F_5C);
      id = 0x005c;
    }
  } else if (id == 0x0061) {
    PORT_COVER(dr_tongue_hit_as_5c);
    piece(pieces, HP_DR_TONGUE_61);
    id = 0x005c;
  } else if (id == 0x0062) {
    PORT_COVER(dr_tongue_hit_62);
    const bool on = (tick & 0x0003u) == 0x0003u;
    piece(pieces, on ? HP_DR_TONGUE_62_5C : HP_DR_TONGUE_62_5D);
    id = on ? 0x005c : 0x005d;
  } else if (id == 0x0067) {
    PORT_COVER(dr_tongue_hit_as_5c);
    piece(pieces, HP_DR_TONGUE_67);
    id = 0x005c;
  } else {
    piece(pieces, HP_DR_TONGUE_OTHER);
  }

  // `$83:CA11  SEC : SBC #$005C : ASL : TAX : DEC $4E`, and the damage added
  // to `$5C`.
  const uint16_t index = (uint16_t)((id - COLLIDE_ID_PLAYER) * 2);
  const uint16_t damage = rom_word(rom, ENEMY_DAMAGE_TABLE + (uint32_t)index);
  r->x = index;
  dp_w(w, dp, DR_TONGUE_DP_HIT, (uint16_t)(dp_r(w, dp, DR_TONGUE_DP_HIT) - 1));
  dp_w(w, dp, DR_TONGUE_DP_STUNG,
       (uint16_t)(dp_r(w, dp, DR_TONGUE_DP_STUNG) + damage));

  // `SEC : LDA $4C : SBC $818561,X : BMI`.
  const uint16_t health = dp_r(w, dp, DR_TONGUE_DP_HEALTH);
  const uint16_t left = (uint16_t)(health - damage);
  r->a = left;
  if (left & 0x8000u) {
    // `DEC $4A : SEC : RTL`.
    PORT_COVER(dr_tongue_hit_broken);
    piece(pieces, HP_DR_TONGUE_DIED);
    const uint16_t broken = (uint16_t)(dp_r(w, dp, DR_TONGUE_DP_BROKEN) - 1);
    dp_w(w, dp, DR_TONGUE_DP_BROKEN, broken);
    r->n = (broken & 0x8000u) != 0;
    r->z = broken == 0;
    r->c = true;
    return true;
  }
  // `CMP $4C : BEQ`, then `STA $4C`: N and Z are the compare's.
  r->n = ((uint16_t)(left - health) & 0x8000u) != 0;
  r->z = left == health;
  r->c = true;
  if (left == health) {
    PORT_COVER(dr_tongue_hit_no_damage);
    piece(pieces, HP_DR_TONGUE_NO_DAMAGE);
    return true;
  }
  PORT_COVER(dr_tongue_hit_hurt);
  piece(pieces, HP_DR_TONGUE_SURVIVED);
  dp_w(w, dp, DR_TONGUE_DP_HEALTH, left);
  return true;
}

// --- `$83:CC03`, its shot's handler -------------------------------------------

bool dr_tongue_shot_collide(Wram* w, uint16_t dp, uint16_t arg,
                            ActorHandlerRegs* r, HandlerPieces* pieces) {
  // `TAY`, and three compares.
  r->a = arg;
  r->y = arg;
  HandlerPiece way;
  if (arg == 0x0001) {
    way = HP_DR_TONGUE_SHOT_1;
  } else if (arg == 0x0005) {
    way = HP_DR_TONGUE_SHOT_5;
  } else if (arg == 0x0006) {
    way = HP_DR_TONGUE_SHOT_6;
  } else {
    // `AND #$7FFF : CMP #$005C : BCS`.
    r->a = arg & ENEMY_COLLIDE_ID_MASK;
    if (r->a < COLLIDE_ID_PLAYER) {
      PORT_COVER(dr_tongue_shot_hit_ignore);
      piece(pieces, HP_DR_TONGUE_SHOT_IGNORE);
      r->n = ((uint16_t)(r->a - COLLIDE_ID_PLAYER) & 0x8000u) != 0;
      r->z = false;
      r->c = false;
      return true;
    }
    way = HP_DR_TONGUE_SHOT_HIT;
  }
  // `LDY $08 : LDA #$0000 : STA $000E,Y : DEC $14`, and the carry the
  // compare left, set.
  PORT_COVER(dr_tongue_shot_hit);
  piece(pieces, way);
  const uint16_t record = dp_r(w, dp, DR_TONGUE_SHOT_DP_RECORD);
  r->y = record;
  r->a = 0;
  wram_w16(w, (uint32_t)record + ACTOR_COLLIDE_ID, 0);
  const uint16_t gone = (uint16_t)(dp_r(w, dp, DR_TONGUE_SHOT_DP_GONE) - 1);
  dp_w(w, dp, DR_TONGUE_SHOT_DP_GONE, gone);
  r->n = (gone & 0x8000u) != 0;
  r->z = gone == 0;
  r->c = true;
  return true;
}
