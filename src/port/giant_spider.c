// The giant spider of levels 36 and 48 -- see port/giant_spider.h.
//
// What is written here is what the spider does, and beside it what the ROM
// spends doing it, in order: `spent` names each run of the listing as it is
// gone through, and `took` a branch taken. A stop answers for the flags,
// and for the registers the routine it calls reads, which `stop_reads`
// lists.

#include "port/giant_spider.h"

#include "port/coverage.h"
#include "port/oam.h"
#include "port/rng.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  GiantSpiderWork* k;
} GiantSpider;

// A block hands back the 24-bit address it goes to next, or `STOP` and the
// instruction it stopped on.
#define STOP 0x01000000u
#define AT(a) (0x830000u | (a))

// --- Its words ---------------------------------------------------------------

#define W_LOAD 0x00deu           // the level's load
#define W_FRAME 0x0008u          // copied into a record as it is made
#define W_TICK 0x0020u
#define W_RECORDS 0x0006u        // how many records there are
#define W_LEVEL 0x1e7cu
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
#define W_BEARING_X 0x00a2u      // `$83:A8B5`'s two words
#define W_BEARING_Y 0x00a4u
#define W_BOX 0x0038u            // `actor_notify_box`'s box: four words...
#define W_BOX_KIND 0x0040u       // ...and what it is
#define W7E_MOSAIC 0x6db2u       // in bank `$7E`
#define W7E_SNAKEOID_UP 0x6058u
#define LEVEL_36 0x0024u

// Its page.
#define DP_AT_X 0x00             // the point it was given, and a place to
#define DP_AT_Y 0x02             // begin a thread at
#define DP_SCRATCH 0x04
#define DP_SCRATCH2 0x06
#define DP_RECORD GIANT_SPIDER_DP_RECORD
#define DP_PART 0x0a             // the record its mouth is
#define DP_LIVES GIANT_SPIDER_DP_LIVES
#define DP_WEBS GIANT_SPIDER_DP_WEBS
#define DP_WEB GIANT_SPIDER_DP_WEB   // the record, or none
#define DP_WEB_LEFT 0x1a         // frames to fly; negative, of its spreading
#define DP_WEB_DX 0x1c
#define DP_WEB_DY 0x1e
#define DP_SCRIPT 0x30           // the mouth's script, and its frames
#define DP_SCRIPT_LEFT 0x32
#define DP_PLAYS 0x34            // the part a little script plays on...
#define DP_PLAYS_SCRIPT 0x36
#define DP_PLAYS_LEFT 0x38
#define DP_WEBBING 0x3a            // frames of webbing left
#define DP_X GIANT_SPIDER_DP_X
#define DP_Y GIANT_SPIDER_DP_Y
#define DP_COUNT 0x40
#define DP_WAY 0x42              // of eight, doubled, and one on
#define DP_STATE GIANT_SPIDER_DP_STATE
#define DP_PICTURE 0x48          // which of four it wants...
#define DP_SHOWN 0x4a            // ...and which is up
#define DP_PICTURE_TICKS 0x4c
#define DP_PICTURE_LEFT 0x4e
#define DP_FACING 0x50
#define DP_BROKEN GIANT_SPIDER_DP_BROKEN
#define DP_HEALTH GIANT_SPIDER_DP_HEALTH
#define DP_HIT GIANT_SPIDER_DP_HIT
#define DP_FLASH GIANT_SPIDER_DP_FLASH
#define DP_HIT_BY GIANT_SPIDER_DP_HIT_BY
#define DP_TO_X 0x5c             // where it would go, or a tile
#define DP_TO_Y 0x5e
#define DP_PROBE_X 0x60
#define DP_PROBE_Y 0x62
#define DP_STUNG GIANT_SPIDER_DP_STUNG
#define DP_TEMP 0x66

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
#define T_WAY_STEP 0xa3cau       // a way's step across and down, 4 apart...
#define T_WAY_PICTURE 0xa3eau    // ...and the mouth's picture for it
#define T_PART_AT 0xa40eu        // each part's place, 4 apart
#define T_FIGURES 0xa478u        // a far address a picture
#define T_FIGURE_AT 0xa48cu      // and its offsets
#define T_PICTURE_FIGURE 0xa512u
#define T_PLAYS_PART 0xa613u     // the part a little script plays on...
#define T_PLAYS_SCRIPT 0xa615u   // ...and the script
#define T_WEB_TILES 0xa755u      // four tiles about a web, 8 apart...
#define T_WEB_TILE 0xa759u       // ...and the web tile, by level
#define T_SPREAD_PICTURES 0xa795u
#define T_WEB_WAY 0xa814u       // a way's step, pictures and flags, 8 apart
#define T_BEARING 0x83a8e0u      // long: a way of eight by the two signs
#define T_PROBES 0xa970u         // its five probes, 4 apart
#define T_SPIDERS_AT 0xaba5u
#define T_MOUTH_SCRIPT 0xabb5u
#define T_PART_PICTURES 0xac8du  // each part's pictures, and its flags
#define T_BLINK 0xaef7u
#define T_RISE 0xaefbu
#define T_PUFFS_AT 0xb0acu

// --- Memory -------------------------------------------------------------------

static uint16_t field(const GiantSpider* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(GiantSpider* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word through the data bank, `$83`: low memory, or a table of its own.
static uint16_t data(const GiantSpider* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)s->c->db << 16 | at);
}

// ...and one written, which is always low memory.
static void set_data(GiantSpider* s, uint16_t at, uint16_t v) {
  if (at >= 0x1fffu) {
    s->k->lost = true;  // somewhere this file does not write
    return;
  }
  wram_w16(s->w, at, v);
}

static void set_record(GiantSpider* s, uint16_t record, uint16_t at,
                       uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

static uint16_t record_word(const GiantSpider* s, uint16_t record,
                            uint16_t at) {
  return data(s, (uint16_t)(record + at));
}

static uint16_t mosaic(const GiantSpider* s) { return wram_r16(s->w, W7E_MOSAIC); }
static void set_mosaic(GiantSpider* s, uint16_t v) { wram_w16(s->w, W7E_MOSAIC, v); }

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// --- What the ROM spends, and the flags it leaves -------------------------------
//
// The carry and overflow are kept as the ROM leaves them: a sleep saves them
// on the thread's stack, and a draw adds the carry in. N and Z are set at
// each stop, as the last instruction before it leaves them.

static void spent(GiantSpider* s, int run) { hw_run(&s->k->trace, run); }

static bool took(GiantSpider* s, bool taken) {
  if (taken) hw_run(&s->k->trace, GIANT_SPIDER_RUN_TAKEN);
  return taken;
}

static bool carry(const GiantSpider* s) { return flag(s->c, PORT_P_C); }

// `CMP`: the carry is whether `a` is at least `b`.
static bool at_least(GiantSpider* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a >= b;
}

// `ADC` with the carry as it stands; `CLC : ADC`; `SEC : SBC`.
static uint16_t adc(GiantSpider* s, uint16_t a, uint16_t b) {
  s->k->v_unknown = false;
  return adc16(s->c, a, b);
}

static uint16_t plus(GiantSpider* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  return adc(s, a, b);
}

static uint16_t less(GiantSpider* s, uint16_t a, uint16_t b) {
  set_c(s->c, true);
  s->k->v_unknown = false;
  return sbc16(s->c, a, b);
}

// `ASL` and `LSR`, and the carry each leaves.
static uint16_t twice(GiantSpider* s, uint16_t v) {
  set_c(s->c, negative(v));
  return (uint16_t)(v << 1);
}

static uint16_t half(GiantSpider* s, uint16_t v) {
  set_c(s->c, (v & 1u) != 0);
  return (uint16_t)(v >> 1);
}

// `ASL : ASL`, a word of four bytes apiece.
static uint16_t fours(GiantSpider* s, uint16_t v) { return twice(s, twice(s, v)); }

// `LSR : LSR : LSR`: pixels to tiles.
static uint16_t tiles(GiantSpider* s, uint16_t v) {
  return half(s, half(s, half(s, v)));
}

// --- Calls, returns and stops -----------------------------------------------------

// A `JSR` at `at`, going to `to`: its return is left on the stack.
static uint32_t jsr(GiantSpider* s, uint16_t at, uint16_t to) {
  push16(s->w, s->c, (uint16_t)(at + 2));
  return AT(to);
}

// An `RTS`: where it goes is what it pulls, and one on.
static uint32_t rts(GiantSpider* s) {
  return AT((uint16_t)(pull16(s->w, s->c) + 1));
}

// ...where the thread goes on at `at`. Any other return is one this file
// does not know, and the stretch is turned down.
static void back_to(GiantSpider* s, uint16_t at) {
  if (rts(s) != AT(at)) s->k->lost = true;
}

// A `JSL` at `at` made here, and its `RTL`.
static void jsl(GiantSpider* s, uint16_t at) {
  push8(s->w, s->c, GIANT_SPIDER_BANK);
  push16(s->w, s->c, (uint16_t)(at + 3));
}

static void rtl(GiantSpider* s) {
  pull16(s->w, s->c);
  pull8(s->w, s->c);
}

// A stop at `at`, a `JSL` to a routine the harness makes. Which registers
// that routine reads is `stop_reads`'s, below; N and Z are `nz`'s, as the
// last instruction before the call leaves them.
static uint32_t stop_nz(GiantSpider* s, uint16_t at, uint16_t nz) {
  set_nz16(s->c, nz);
  return STOP | AT(at);
}

// ...with A, which it loaded last.
static uint32_t stop_a(GiantSpider* s, uint16_t at, uint16_t a) {
  s->c->a = a;
  return stop_nz(s, at, a);
}

// ...with A and Y, Y last: `LDA #pc : LDY #bank` and the like.
static uint32_t stop_ay(GiantSpider* s, uint16_t at, uint16_t a, uint16_t y) {
  s->c->a = a;
  s->c->y = y;
  return stop_nz(s, at, y);
}

// ...with X and Y, Y last: a point.
static uint32_t stop_xy(GiantSpider* s, uint16_t at, uint16_t x, uint16_t y) {
  s->c->x = x;
  s->c->y = y;
  return stop_nz(s, at, y);
}

static uint32_t stop_axy(GiantSpider* s, uint16_t at, uint16_t a, uint16_t x,
                         uint16_t y) {
  s->c->a = a;
  return stop_xy(s, at, x, y);
}

// `JSL rng_next` at `at`, which adds the carry in.
static uint16_t draw(GiantSpider* s, uint16_t at) {
  RngResult r;
  jsl(s, at);
  rng_next(s->w, carry(s), &r);
  rtl(s);
  spent(s, r.v ? GIANT_SPIDER_RUN_RNG_TWICE : GIANT_SPIDER_RUN_RNG_ONCE);
  set_c(s->c, r.c);
  set_v(s->c, r.v);
  s->k->v_unknown = false;
  return r.a;
}

// `$83:A97C`, by the `JSR` at `$83:A917`: would a probe stand at a point?
// The Snakeoid's `$82:A214`, which pushes its page and the point less 17,
// and pulls both. Carry set: no.
static bool wide(GiantSpider* s, uint16_t x, uint16_t y) {
  PortCpu* c = s->c;
  TerrainRegs r;
  TerrainWideWork work = {{0}};
  push16(s->w, c, c->d);
  push16(s->w, c, (uint16_t)(x - 0x0011u));
  pull16(s->w, c);
  terrain_blocked_wide_low_counted(s->w, x, y, &r, &work);
  pull16(s->w, c);
  for (int i = 0; i < WIDE_BLOCK_COUNT; i++)
    hw_run_n(&s->k->trace, GIANT_SPIDER_RUN_WIDE + i, work.blocks[i]);
  set_c(c, r.blocked);
  s->k->v_unknown = true;
  return r.blocked;
}

// `LDA table,X : CLC : ADC $3C : STA $00`, and the same down: a place about
// it, at offsets four bytes apart, where a thread is begun.
static void place_about(GiantSpider* s, uint16_t table, uint16_t at) {
  set_field(s, DP_AT_X,
            plus(s, data(s, (uint16_t)(table + at)), field(s, DP_X)));
  set_field(s, DP_AT_Y,
            plus(s, data(s, (uint16_t)(table + 2 + at)), field(s, DP_Y)));
}

// `LDA $40 : SEC : SBC #by : STA $40 : BPL`, a loop's count.
static bool count_down(GiantSpider* s, uint16_t by) {
  const uint16_t left = less(s, field(s, DP_COUNT), by);
  set_field(s, DP_COUNT, left);
  return !negative(left);
}

// `DEC` of a word on the page.
static uint16_t dec_field(GiantSpider* s, uint16_t at) {
  const uint16_t v = (uint16_t)(field(s, at) - 1);
  set_field(s, at, v);
  return v;
}

// --- It rises ---------------------------------------------------------------------

// `$83:AD36`: its weight on the level's load, and `$83:ACA5`.
static uint32_t woken(GiantSpider* s) {
  PORT_COVER(giant_spider_wakes);
  set_c(s->c, false);
  set_data(s, W_LOAD, adc(s, data(s, W_LOAD), 0x0028));
  spent(s, GIANT_SPIDER_RUN_AD36);
  return jsr(s, 0xad40, 0xaca5);
}

// `$83:ACA5`: its colours, both rows, and its tiles sent a tick at a time.
static uint32_t colours(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ACA5);
  return stop_ay(s, 0xacab, 0xfafc, GIANT_SPIDER_BANK);
}

static uint32_t coloured(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ACAF);
  return stop_ay(s, 0xacb5, 0xfafc, GIANT_SPIDER_BANK);
}

static uint32_t sprite_coloured(GiantSpider* s) {
  set_data(s, W_ONE_SRC, 0xa800);
  set_data(s, W_ONE_BANK, 0x0092);
  set_data(s, W_ONE_BYTES, 0x2800);
  set_data(s, W_ONE_VRAM, 0x5000);
  spent(s, GIANT_SPIDER_RUN_ACB9);
  return stop_ay(s, 0xacd7, 0x8259, 0x0082);
}

static uint32_t tiles_wait(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ACDB);
  return stop_a(s, 0xacde, 1);
}

// ...and they are through: where it is drawn, and all it keeps cleared.
static uint32_t tiles_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ACE2);
  if (took(s, data(s, W_ONE_BYTES) != 0)) {
    PORT_COVER(giant_spider_tiles_wait);
    return tiles_wait(s);
  }
  PORT_COVER(giant_spider_tiles_sent);
  set_data(s, W_PLANE_AT_X, 0x003c);
  set_data(s, W_PLANE_AT_Y, 0x005a);
  set_field(s, DP_X, field(s, DP_AT_X));
  set_field(s, DP_Y, field(s, DP_AT_Y));
  set_field(s, DP_COUNT, 0);
  set_field(s, DP_FACING, 0);
  set_field(s, DP_BROKEN, 0);
  set_field(s, DP_HIT, 0);
  set_field(s, DP_FLASH, 0);
  set_field(s, DP_PICTURE_LEFT, 0);
  set_field(s, DP_PLAYS, 0);
  set_field(s, DP_SCRIPT, 0);
  set_field(s, DP_PICTURE_TICKS, 0x0002);
  set_field(s, DP_LIVES, 0x0008);
  set_nz16(s->c, 0x0008);
  spent(s, GIANT_SPIDER_RUN_ACE7);
  return rts(s);
}

// `$83:AD98`: a record of its own at the point, blinking until a player is
// near.
static uint32_t record_ask(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD43);
  jsr(s, 0xad43, 0xad98);
  spent(s, GIANT_SPIDER_RUN_AD98);
  jsr(s, 0xad98, 0xaeff);
  return STOP | AT(0xaeff);  // N and Z as they came
}

static uint32_t record_made(GiantSpider* s) {
  PORT_COVER(giant_spider_record_made);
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
  set_record(s, r, REC_FLAGS, (uint16_t)(0x8008u | record_word(s, r, REC_FLAGS)));
  spent(s, GIANT_SPIDER_RUN_AF03);
  return stop_ay(s, 0xaf3e, 0, 0);  // `LDA #0 : TAY`
}

// Is a player within 65?
static uint32_t look(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD9D);
  return stop_axy(s, 0xada4, 0x0041, field(s, DP_X), field(s, DP_Y));
}

static uint32_t record_handled(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AF42);
  back_to(s, 0xad9b);
  set_field(s, DP_COUNT, 0);
  spent(s, GIANT_SPIDER_RUN_AD9B);
  return look(s);
}

// Its two pictures by turns, forty ticks each, five ticks at a time.
static uint32_t blink(GiantSpider* s, uint16_t count) {
  set_field(s, DP_COUNT, count);
  const uint16_t i = half(s, half(s, count & 0x0008u));
  set_record(s, field(s, DP_RECORD), REC_PICTURES,
             data(s, (uint16_t)(T_BLINK + i)));
  spent(s, GIANT_SPIDER_RUN_ADB6);
  return stop_a(s, 0xadc9, 0x0005);
}

static uint32_t cry(GiantSpider* s);

// A player near, or the next blink; every 225 ticks a sound.
static uint32_t looked(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADA8);
  if (took(s, s->c->a != 0)) {
    PORT_COVER(giant_spider_seen);
    return cry(s);
  }
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 1);
  spent(s, GIANT_SPIDER_RUN_ADAB);
  if (took(s, !negative(count))) {
    PORT_COVER(giant_spider_blinks);
    return blink(s, count);
  }
  PORT_COVER(giant_spider_blink_heard);
  spent(s, GIANT_SPIDER_RUN_ADB0);
  return jsr(s, 0xadb0, 0xaf43);
}

// `$83:AF43`: sound `$27`, only while `$1F52` is 3.
static uint32_t calls_out(GiantSpider* s) {
  const uint16_t sounds = data(s, W_SOUNDS);
  at_least(s, sounds, 0x0003);
  spent(s, GIANT_SPIDER_RUN_AF43);
  if (took(s, sounds != 0x0003)) {
    PORT_COVER(giant_spider_quiet);
    spent(s, GIANT_SPIDER_RUN_AF52);
    return rts(s);
  }
  PORT_COVER(giant_spider_heard);
  spent(s, GIANT_SPIDER_RUN_AF4B);
  return stop_a(s, 0xaf4e, 0x0027);
}

static uint32_t called_out(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AF52);
  return rts(s);
}

static uint32_t blink_heard(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADB3);
  return blink(s, 0x002c);
}

static uint32_t blinked(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADCD);
  took(s, true);
  return look(s);
}

// A player near: two sounds and two lists of pictures, and it is put up on
// its layer.
static uint32_t cry(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADCF);
  return stop_a(s, 0xadd2, 0x0005);
}

static uint32_t cry_heard(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADD6);
  return stop_a(s, 0xadd9, 0xb65a);
}

static uint32_t rise_played(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADDD);
  return stop_a(s, 0xade0, 0x0023);
}

static uint32_t cry2_heard(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ADE4);
  return stop_a(s, 0xade7, 0xb678);
}

static uint32_t rise2_played(GiantSpider* s) {
  set_data(s, W_PLANE_X, less(s, field(s, DP_X), 0x0011));
  set_data(s, W_PLANE_Y, less(s, field(s, DP_Y), 0x0012));
  spent(s, GIANT_SPIDER_RUN_ADEB);
  return jsr(s, 0xadfd, 0xa51a);
}

// `$83:A51A`: the layer's scroll, from where it is and where it is drawn.
static uint32_t scroll(GiantSpider* s) {
  set_data(s, W_PLANE_SCROLL_X,
           less(s, plus(s, data(s, W_PLANE_DX), data(s, W_PLANE_X)),
                data(s, W_PLANE_AT_X)));
  set_data(s, W_PLANE_SCROLL_Y,
           less(s, plus(s, data(s, W_PLANE_DY), data(s, W_PLANE_Y)),
                data(s, W_PLANE_AT_Y)));
  spent(s, GIANT_SPIDER_RUN_A51A);
  return rts(s);
}

// `$83:A448`: picture `picture` on its layer, mirrored when `$50` is
// negative, and sent: by `boss_bg_queue`, or `boss_bg_queue_flip` when it
// faces any way but the first.
static uint32_t picture(GiantSpider* s, uint16_t picture) {
  const uint16_t at = fours(s, picture);
  set_data(s, W_FIGURE, data(s, (uint16_t)(T_FIGURES + at)));
  set_data(s, W_FIGURE_BANK, data(s, (uint16_t)(T_FIGURES + 2 + at)));
  uint16_t dx = data(s, (uint16_t)(T_FIGURE_AT + at));
  const uint16_t facing = field(s, DP_FACING);
  s->c->a = dx;
  bit16(s->c, facing);  // `BIT $50`: N and V
  s->k->v_unknown = false;
  spent(s, GIANT_SPIDER_RUN_A448);
  if (!took(s, !negative(facing))) {
    PORT_COVER(giant_spider_picture_mirrored);
    dx = (uint16_t)(0 - dx);
    spent(s, GIANT_SPIDER_RUN_A45E);
  }
  set_data(s, W_PLANE_DX, dx);
  set_data(s, W_PLANE_DY, data(s, (uint16_t)(T_FIGURE_AT + 2 + at)));
  spent(s, GIANT_SPIDER_RUN_A462);
  const bool flips = took(s, facing != 0);
  if (flips) {
    PORT_COVER(giant_spider_picture_flips);
    spent(s, GIANT_SPIDER_RUN_A474);
    jsr(s, 0xa474, 0xa437);
  } else {
    PORT_COVER(giant_spider_picture_shown);
    spent(s, GIANT_SPIDER_RUN_A46F);
    jsr(s, 0xa46f, 0xa426);
  }
  set_data(s, W_PLANE_AT_X, 0x0050);
  set_data(s, W_PLANE_AT_Y, 0x0050);
  spent(s, flips ? GIANT_SPIDER_RUN_A437 : GIANT_SPIDER_RUN_A426);
  s->c->a = 0x0050;
  return stop_nz(s, flips ? 0xa443 : 0xa432, 0x0050);
}

// ...sent: back from it.
static uint32_t picture_up(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A436);
  back_to(s, 0xa472);
  spent(s, GIANT_SPIDER_RUN_A472);
  took(s, true);
  spent(s, GIANT_SPIDER_RUN_A477);
  return rts(s);
}

static uint32_t picture_flip_up(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A447);
  back_to(s, 0xa477);
  spent(s, GIANT_SPIDER_RUN_A477);
  return rts(s);
}

static uint32_t risen(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AE00);
  jsr(s, 0xae03, 0xa448);
  return picture(s, 0x0004);
}

// Its record shows two pictures, twelve ticks each, with its cry.
static uint32_t turn_heard(GiantSpider* s);

static uint32_t rise_turns(GiantSpider* s) {
  set_field(s, DP_COUNT, 0x0002);
  spent(s, GIANT_SPIDER_RUN_AE06);
  spent(s, GIANT_SPIDER_RUN_AE0B);
  return stop_a(s, 0xae0e, 0x0023);
}

static uint32_t turn_heard(GiantSpider* s) {
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 1);
  spent(s, GIANT_SPIDER_RUN_AE12);
  if (took(s, negative(count))) {
    spent(s, GIANT_SPIDER_RUN_AE2F);
    return jsr(s, 0xae2f, 0xaf43);
  }
  PORT_COVER(giant_spider_rise_turn);
  set_field(s, DP_COUNT, count);
  const uint16_t i = twice(s, count & 0x0001u);
  set_record(s, field(s, DP_RECORD), REC_PICTURES,
             data(s, (uint16_t)(T_RISE + i)));
  spent(s, GIANT_SPIDER_RUN_AE17);
  return stop_a(s, 0xae29, 0x000c);
}

static uint32_t turned(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AE2D);
  took(s, true);
  return turn_heard(s);
}

// The mosaic a step coarser every five ticks for fifteen, or finer, with a
// puff about it by a draw: 200 in 256 coarser, 160 finer.
static uint32_t mosaic_step(GiantSpider* s, bool coarser) {
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 1);
  spent(s, coarser ? GIANT_SPIDER_RUN_AE3E : GIANT_SPIDER_RUN_AEA3);
  if (took(s, negative(count))) {
    if (coarser) {
      spent(s, GIANT_SPIDER_RUN_AE8F);
      return jsr(s, 0xae8f, 0xa537);
    }
    set_field(s, DP_COUNT, 0);
    spent(s, GIANT_SPIDER_RUN_AEF4);
    return rts(s);
  }
  set_field(s, DP_COUNT, count);
  spent(s, coarser ? GIANT_SPIDER_RUN_AE43 : GIANT_SPIDER_RUN_AEA8);
  return stop_ay(s, coarser ? 0xae4b : 0xaeb0, 0xb0ec, GIANT_SPIDER_BANK);
}

static uint32_t rise_mosaic(GiantSpider* s) {
  set_mosaic(s, 0);
  set_field(s, DP_COUNT, 0x000f);
  spent(s, GIANT_SPIDER_RUN_AE32);
  return mosaic_step(s, true);
}

static uint32_t mosaic_asked(GiantSpider* s, bool coarser) {
  set_mosaic(s, (uint16_t)(mosaic(s) + (coarser ? 1 : -1)));
  spent(s, coarser ? GIANT_SPIDER_RUN_AE4F : GIANT_SPIDER_RUN_AEB4);
  return stop_a(s, coarser ? 0xae5b : 0xaec0, 0x0005);
}

static uint32_t mosaic_waited(GiantSpider* s, bool coarser) {
  spent(s, coarser ? GIANT_SPIDER_RUN_AE5F : GIANT_SPIDER_RUN_AEC4);
  const uint16_t r = draw(s, coarser ? 0xae5f : 0xaec4);
  const bool none = at_least(s, r, coarser ? 0x00c8 : 0x00a0);
  spent(s, coarser ? GIANT_SPIDER_RUN_AE63 : GIANT_SPIDER_RUN_AEC8);
  if (took(s, none)) {
    PORT_COVER(giant_spider_rise_no_puff);
    return mosaic_step(s, coarser);
  }
  PORT_COVER(giant_spider_rise_puff);
  place_about(s, T_PUFFS_AT, fours(s, field(s, DP_COUNT)));
  spent(s, coarser ? GIANT_SPIDER_RUN_AE68 : GIANT_SPIDER_RUN_AECD);
  return stop_nz(s, coarser ? 0xae7d : 0xaee2, field(s, DP_AT_Y));
}

static uint32_t puff_room(GiantSpider* s, bool coarser) {
  spent(s, coarser ? GIANT_SPIDER_RUN_AE81 : GIANT_SPIDER_RUN_AEE6);
  if (took(s, carry(s))) {
    PORT_COVER(giant_spider_rise_no_room);
    spent(s, coarser ? GIANT_SPIDER_RUN_AE8D : GIANT_SPIDER_RUN_AEF2);
    took(s, true);
    return mosaic_step(s, coarser);
  }
  spent(s, coarser ? GIANT_SPIDER_RUN_AE83 : GIANT_SPIDER_RUN_AEE8);
  return stop_ay(s, coarser ? 0xae89 : 0xaeee, 0xb1dd, GIANT_SPIDER_BANK);
}

static uint32_t puff_begun(GiantSpider* s, bool coarser) {
  spent(s, coarser ? GIANT_SPIDER_RUN_AE8D : GIANT_SPIDER_RUN_AEF2);
  took(s, true);
  return mosaic_step(s, coarser);
}

// Risen: its picture 0, its record freed, and the mosaic finer.
static uint32_t unflashed(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AE92);
  jsr(s, 0xae95, 0xa448);
  return picture(s, 0);
}

static uint32_t flashed(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AE98);
  return stop_a(s, 0xae9a, field(s, DP_RECORD));
}

static uint32_t record_freed(GiantSpider* s) {
  set_field(s, DP_COUNT, 0x000f);
  spent(s, GIANT_SPIDER_RUN_AE9E);
  return mosaic_step(s, false);
}

// --- `$83:AD16`: its six parts, its health and its handler -------------------------

static uint32_t parts_begin(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD46);
  jsr(s, 0xad46, 0xad16);
  spent(s, GIANT_SPIDER_RUN_AD16);
  jsr(s, 0xad16, 0xa661);
  // `$83:A661`: no webs, from the last.
  spent(s, GIANT_SPIDER_RUN_A661);
  for (uint16_t at = 0x0010;; ) {
    set_field(s, (uint16_t)(DP_WEB + at), GIANT_SPIDER_WEB_NONE);
    at = less(s, at, 0x0008);
    spent(s, GIANT_SPIDER_RUN_A669);
    if (negative(at)) break;
    took(s, true);
  }
  spent(s, GIANT_SPIDER_RUN_A673);
  back_to(s, 0xad19);
  spent(s, GIANT_SPIDER_RUN_AD19);
  jsr(s, 0xad19, 0xac36);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, GIANT_SPIDER_RUN_AC36);
  return stop_nz(s, 0xac3b, 0x000a);
}

// A part's record, in A, about its place, from the last.
static uint32_t part_made(GiantSpider* s) {
  const uint16_t part = s->c->a;
  const uint16_t count = field(s, DP_COUNT);
  set_field(s, (uint16_t)(DP_RECORD + count), part);
  const uint16_t at = twice(s, count);
  set_record(s, part, REC_X,
             plus(s, field(s, DP_X), data(s, (uint16_t)(T_PART_AT + at))));
  set_record(s, part, REC_X_FRACTION, 0);
  set_record(s, part, REC_Y,
             plus(s, field(s, DP_Y), data(s, (uint16_t)(T_PART_AT + 2 + at))));
  set_record(s, part, REC_PICTURES, data(s, (uint16_t)(T_PART_PICTURES + at)));
  set_record(s, part, REC_PICTURES_BANK, 0x008f);
  set_record(s, part, REC_COLLIDE_ID, 0x0003);
  set_record(s, part, REC_BORN, data(s, W_FRAME));
  set_record(s, part, REC_PALETTE, 0x0c00);
  set_record(s, part, REC_FLAGS,
             (uint16_t)(data(s, (uint16_t)(T_PART_PICTURES + 2 + at)) |
                        record_word(s, part, REC_FLAGS)));
  const uint16_t next = (uint16_t)(count - 2);
  set_field(s, DP_COUNT, next);
  spent(s, GIANT_SPIDER_RUN_AC3F);
  if (took(s, !negative(next))) return stop_nz(s, 0xac3b, next);
  PORT_COVER(giant_spider_parts_made);
  spent(s, GIANT_SPIDER_RUN_AC8C);
  back_to(s, 0xad1c);
  set_field(s, DP_HEALTH, 0x0014);
  spent(s, GIANT_SPIDER_RUN_AD1C);
  return stop_a(s, 0xad24, 0x001e);
}

static uint32_t parts_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD28);
  return stop_ay(s, 0xad2e, 0xb13d, GIANT_SPIDER_BANK);
}

// --- `$83:AAD2`: waiting, and a way chosen ------------------------------------

// Three frames still, from the next.
static uint32_t to_waiting(GiantSpider* s) {
  set_field(s, DP_PICTURE_LEFT, 0x0003);
  set_field(s, DP_STATE, 0xaadc);
  spent(s, GIANT_SPIDER_RUN_AAD2);
  return AT(0xaadc);
}

static uint32_t handled(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD32);
  back_to(s, 0xad49);
  spent(s, GIANT_SPIDER_RUN_AD49);
  jsr(s, 0xad49, 0xaad2);
  return to_waiting(s);
}

static uint32_t waiting(GiantSpider* s) {
  const uint16_t left = dec_field(s, DP_PICTURE_LEFT);
  spent(s, GIANT_SPIDER_RUN_AADC);
  if (!took(s, negative(left))) {
    PORT_COVER(giant_spider_waits);
    spent(s, GIANT_SPIDER_RUN_AAE0);
    return rts(s);
  }
  // `$83:AAE1`: a way at random of eight, and going.
  PORT_COVER(giant_spider_chooses);
  spent(s, GIANT_SPIDER_RUN_AAE1);
  set_field(s, DP_WAY,
            twice(s, (uint16_t)((draw(s, 0xaae1) & 0x0007u) + 1)));
  spent(s, GIANT_SPIDER_RUN_AAE5);
  set_field(s, DP_STUNG, 0);
  set_field(s, DP_PICTURE_TICKS, 0x0002);
  set_field(s, DP_STATE, 0xaafc);
  spent(s, GIANT_SPIDER_RUN_AAEF);
  return rts(s);
}

// --- Each frame ---------------------------------------------------------------------

// Its state, by `PEA $AD58 : LDA $44 : DEC : PHA : RTS`.
static uint32_t frame(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD4C);
  return jsr(s, 0xad4c, 0xa537);
}

static uint32_t picture_flashed(GiantSpider* s) {
  set_field(s, DP_HIT_BY, 0);
  push16(s->w, s->c, 0xad58);
  s->c->a = (uint16_t)(field(s, DP_STATE) - 1);
  push16(s->w, s->c, s->c->a);
  spent(s, GIANT_SPIDER_RUN_AD4F);
  const uint32_t state = rts(s);
  if (state != AT(0xaadc) && state != AT(0xaafc) && state != AT(0xab58) &&
      state != AT(0xac13))
    s->k->lost = true;
  return state;
}

static uint32_t state_done(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD59);
  return stop_a(s, 0xad5c, 1);
}

// `$83:A541`: the next of its four pictures, every `$4C` frames.
static uint32_t frame_woke(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD60);
  jsr(s, 0xad60, 0xa541);
  const uint16_t left = dec_field(s, DP_PICTURE_LEFT);
  spent(s, GIANT_SPIDER_RUN_A541);
  if (!took(s, !negative(left))) {
    PORT_COVER(giant_spider_next_picture);
    set_field(s, DP_PICTURE_LEFT, field(s, DP_PICTURE_TICKS));
    set_field(s, DP_PICTURE, (uint16_t)((field(s, DP_PICTURE) + 1) & 0x0003u));
    spent(s, GIANT_SPIDER_RUN_A545);
  }
  spent(s, GIANT_SPIDER_RUN_A551);
  back_to(s, 0xad63);
  spent(s, GIANT_SPIDER_RUN_AD63);
  return jsr(s, 0xad63, 0xa580);
}

// `$83:A580`: a part's little script, or a life gone.
static uint32_t plays_next(GiantSpider* s);

static uint32_t plays_or_life(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A580);
  if (!took(s, field(s, DP_BROKEN) == 0)) {
    spent(s, GIANT_SPIDER_RUN_A584);
    return AT(0xa5c9);
  }
  spent(s, GIANT_SPIDER_RUN_A587);
  if (took(s, field(s, DP_PLAYS) == 0)) return AT(0xa5ab);
  return plays_next(s);
}

// The script's next picture, when its frames are out; a picture of nought
// ends it.
static uint32_t plays_next(GiantSpider* s) {
  const uint16_t left = dec_field(s, DP_PLAYS_LEFT);
  spent(s, GIANT_SPIDER_RUN_A58B);
  if (took(s, !negative(left))) {
    spent(s, GIANT_SPIDER_RUN_A5A7);
    return rts(s);
  }
  const uint16_t part = field(s, DP_PLAYS);
  const uint16_t script = field(s, DP_PLAYS_SCRIPT);
  const uint16_t pictures = data(s, script);
  spent(s, GIANT_SPIDER_RUN_A58F);
  if (took(s, pictures == 0)) {
    PORT_COVER(giant_spider_plays_ends);
    set_field(s, DP_PLAYS, 0);
    spent(s, GIANT_SPIDER_RUN_A5A8);
    return rts(s);
  }
  PORT_COVER(giant_spider_plays);
  set_record(s, part, REC_PICTURES, pictures);
  set_field(s, DP_PLAYS_LEFT, data(s, (uint16_t)(script + 2)));
  set_field(s, DP_PLAYS_SCRIPT, plus(s, script, 0x0004));
  spent(s, GIANT_SPIDER_RUN_A595);
  return rts(s);
}

// `$83:A5AB`: one of its parts, by a draw, begins a script, if it wears a
// picture.
static uint32_t plays_begin(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A5AB);
  const uint16_t which = draw(s, 0xa5ab) & 0x001cu;
  const uint16_t part = field(s, data(s, (uint16_t)(T_PLAYS_PART + which)));
  spent(s, GIANT_SPIDER_RUN_A5AF);
  if (took(s, record_word(s, part, REC_PICTURES) == 0)) {
    PORT_COVER(giant_spider_plays_gone);
    spent(s, GIANT_SPIDER_RUN_A5A7);
    return rts(s);
  }
  PORT_COVER(giant_spider_plays_begins);
  set_field(s, DP_PLAYS, part);
  set_field(s, DP_PLAYS_SCRIPT, data(s, (uint16_t)(T_PLAYS_SCRIPT + which)));
  set_field(s, DP_PLAYS_LEFT, 0);
  spent(s, GIANT_SPIDER_RUN_A5BE);
  took(s, true);
  return plays_next(s);
}

// A life gone: a part's pictures cleared, its colours another set's, and
// its health again. The last time, the colours alone; past it, nothing.
static uint32_t life_lost(GiantSpider* s) {
  const uint16_t lives = field(s, DP_LIVES);
  spent(s, GIANT_SPIDER_RUN_A5C9);
  if (took(s, lives == 0)) {
    PORT_COVER(giant_spider_last_life);
    spent(s, GIANT_SPIDER_RUN_A5DA);
    jsr(s, 0xa5da, 0xa608);
    spent(s, GIANT_SPIDER_RUN_A608);
    return stop_ay(s, 0xa60e, 0xfb1c, GIANT_SPIDER_BANK);
  }
  spent(s, GIANT_SPIDER_RUN_A5CD);
  if (took(s, !negative(lives))) {
    PORT_COVER(giant_spider_life_lost);
    spent(s, GIANT_SPIDER_RUN_A5D2);
    jsr(s, 0xa5d2, 0xa5fd);
    const uint16_t part = field(s, (uint16_t)(DP_PART + lives));
    set_record(s, part, REC_PICTURES, 0);
    set_record(s, part, REC_PICTURES_BANK, 0);
    spent(s, GIANT_SPIDER_RUN_A5FD);
    return stop_ay(s, 0xa60e, 0xfb1c, GIANT_SPIDER_BANK);
  }
  PORT_COVER(giant_spider_dies);
  spent(s, GIANT_SPIDER_RUN_A5CF);
  spent(s, GIANT_SPIDER_RUN_A5A7);
  return rts(s);
}

static uint32_t life_coloured(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A612);
  return rts(s);
}

// ...20 health, or the last time 45; ten less on level 36. And a script.
static uint32_t health_again(GiantSpider* s, uint16_t health) {
  set_field(s, DP_HEALTH, health);
  const bool on_36 = data(s, W_LEVEL) == LEVEL_36;
  at_least(s, data(s, W_LEVEL), LEVEL_36);
  spent(s, GIANT_SPIDER_RUN_A5E0);
  if (!took(s, !on_36)) {
    PORT_COVER(giant_spider_life_36);
    set_field(s, DP_HEALTH, less(s, health, 0x000a));
    spent(s, GIANT_SPIDER_RUN_A5EA);
  }
  set_field(s, DP_BROKEN, 0);
  set_field(s, DP_LIVES, (uint16_t)(field(s, DP_LIVES) - 2));
  set_field(s, DP_PLAYS, 0);
  spent(s, GIANT_SPIDER_RUN_A5F0);
  return plays_begin(s);
}

static uint32_t life_part_gone(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A5D5);
  took(s, true);
  return health_again(s, 0x0014);
}

static uint32_t life_last_gone(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A5DD);
  return health_again(s, 0x002d);
}

// `$83:A674`: its three webs, from the last.
static uint32_t web_next(GiantSpider* s);

static uint32_t webs(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD66);
  jsr(s, 0xad66, 0xa674);
  set_field(s, DP_COUNT, 0x0010);
  spent(s, GIANT_SPIDER_RUN_A674);
  return web_next(s);
}

static uint32_t web(GiantSpider* s);

static uint32_t web_next(GiantSpider* s) {
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t web_record = field(s, (uint16_t)(DP_WEB + at));
  at_least(s, web_record, GIANT_SPIDER_WEB_NONE);
  spent(s, GIANT_SPIDER_RUN_A679);
  if (took(s, web_record == GIANT_SPIDER_WEB_NONE)) return AT(0xa685);
  spent(s, GIANT_SPIDER_RUN_A682);
  jsr(s, 0xa682, 0xa690);
  return web(s);
}

static uint32_t webs_on(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A685);
  if (took(s, count_down(s, 0x0008))) return web_next(s);
  spent(s, GIANT_SPIDER_RUN_A68F);
  return rts(s);
}

// `$83:A6ED`: spread: of four tiles about it, those that may take one are
// webbed, the first of them now.
static uint32_t web_tile(GiantSpider* s);

static uint32_t web_spread(GiantSpider* s, uint16_t web_record) {
  set_field(s, DP_TO_X, tiles(s, record_word(s, web_record, REC_X)));
  set_field(s, DP_TO_Y, tiles(s, record_word(s, web_record, REC_Y)));
  set_field(s, DP_TEMP, 0x0018);
  spent(s, GIANT_SPIDER_RUN_A6ED);
  return web_tile(s);
}

// `$83:A690`: a web flies, lands, spreads, and is spread.
static uint32_t web(GiantSpider* s) {
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t web_record = field(s, (uint16_t)(DP_WEB + at));
  uint16_t left = field(s, (uint16_t)(DP_WEB_LEFT + at));
  spent(s, GIANT_SPIDER_RUN_A690);
  if (took(s, !negative(left))) {
    // Flying, or landed: it spreads for sixteen frames.
    left = (uint16_t)(left - 1);
    set_field(s, (uint16_t)(DP_WEB_LEFT + at), left);
    spent(s, GIANT_SPIDER_RUN_A6C2);
    if (took(s, negative(left))) {
      PORT_COVER(giant_spider_web_lands);
      set_field(s, (uint16_t)(DP_WEB_LEFT + at), 0xfff0);
      set_record(s, web_record, REC_PICTURES, 0xa2bd);
      set_record(s, web_record, REC_PICTURES_BANK, 0x0090);
      spent(s, GIANT_SPIDER_RUN_A6DB);
    } else {
      PORT_COVER(giant_spider_web_flies);
      set_record(s, web_record, REC_X,
                 plus(s, record_word(s, web_record, REC_X),
                      field(s, (uint16_t)(DP_WEB_DX + at))));
      set_record(s, web_record, REC_Y,
                 plus(s, record_word(s, web_record, REC_Y),
                      field(s, (uint16_t)(DP_WEB_DY + at))));
      spent(s, GIANT_SPIDER_RUN_A6C7);
      took(s, true);
    }
    spent(s, GIANT_SPIDER_RUN_A6EC);
    return rts(s);
  }
  left = (uint16_t)(left + 1);
  set_field(s, (uint16_t)(DP_WEB_LEFT + at), left);
  spent(s, GIANT_SPIDER_RUN_A696);
  if (!took(s, negative(left))) {
    PORT_COVER(giant_spider_web_spread);
    spent(s, GIANT_SPIDER_RUN_A69B);
    return web_spread(s, web_record);
  }
  // Spreading: a picture and a box told, every fourth frame.
  const uint16_t gone = (uint16_t)(0 - left);
  spent(s, GIANT_SPIDER_RUN_A6A0);
  if ((gone & 0x0003u) != 0) {
    spent(s, GIANT_SPIDER_RUN_A6A9);
    spent(s, GIANT_SPIDER_RUN_A6EC);
    return rts(s);
  }
  PORT_COVER(giant_spider_web_spreads);
  took(s, true);
  set_record(s, web_record, REC_PICTURES,
             data(s, (uint16_t)(T_SPREAD_PICTURES + half(s, gone))));
  const uint16_t x = record_word(s, web_record, REC_X);
  const uint16_t y = record_word(s, web_record, REC_Y);
  spent(s, GIANT_SPIDER_RUN_A6AC);
  s->c->x = x;
  s->c->y = y;
  return jsr(s, 0xa6bc, 0xaa89);
}

// `$83:AA89`: a box 48 by 56 about the point in X and Y, told.
static uint32_t box_told(GiantSpider* s) {
  const uint16_t x = s->c->x, y = s->c->y;
  const uint16_t left = less(s, x, 0x0018);
  set_data(s, W_BOX, left);
  set_data(s, (uint16_t)(W_BOX + 2), plus(s, left, 0x0030));
  const uint16_t top = less(s, y, 0x0018);
  set_data(s, (uint16_t)(W_BOX + 4), top);
  set_data(s, (uint16_t)(W_BOX + 6), plus(s, top, 0x0038));
  set_data(s, W_BOX_KIND, 0x0003);
  spent(s, GIANT_SPIDER_RUN_AA89);
  return stop_a(s, 0xaaad, 0x0003);
}

static uint32_t web_told(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AAB1);
  return rts(s);
}

// The next of the four tiles: where it may take a web (bit 12), it does.
static uint32_t web_tile(GiantSpider* s) {
  const uint16_t i = field(s, DP_TEMP);
  set_field(s, DP_TO_X,
            plus(s, field(s, DP_TO_X), data(s, (uint16_t)(T_WEB_TILES + i))));
  set_field(s, DP_TO_Y,
            plus(s, field(s, DP_TO_Y), data(s, (uint16_t)(T_WEB_TILES + 2 + i))));
  spent(s, GIANT_SPIDER_RUN_A702);
  return stop_xy(s, 0xa718, field(s, DP_TO_X), field(s, DP_TO_Y));
}

static uint32_t web_tile_next(GiantSpider* s) {
  const uint16_t i = less(s, field(s, DP_TEMP), 0x0008);
  set_field(s, DP_TEMP, i);
  spent(s, GIANT_SPIDER_RUN_A73B);
  if (took(s, !negative(i))) return web_tile(s);
  // All four: the web's record freed.
  const uint16_t at = field(s, DP_COUNT);
  const uint16_t web_record = field(s, (uint16_t)(DP_WEB + at));
  set_field(s, (uint16_t)(DP_WEB + at), GIANT_SPIDER_WEB_NONE);
  spent(s, GIANT_SPIDER_RUN_A745);
  return stop_a(s, 0xa74e, web_record);
}

static uint32_t tile_read(GiantSpider* s) {
  const uint16_t attrs = s->c->a;
  spent(s, GIANT_SPIDER_RUN_A71C);
  if (took(s, (attrs & 0x1000u) == 0)) {
    PORT_COVER(giant_spider_tile_bare);
    return web_tile_next(s);
  }
  PORT_COVER(giant_spider_tile_webbed);
  uint16_t i = field(s, DP_TEMP);
  at_least(s, data(s, W_LEVEL), LEVEL_36);
  spent(s, GIANT_SPIDER_RUN_A721);
  if (!took(s, data(s, W_LEVEL) == LEVEL_36)) {
    i = plus(s, i, 0x0020);
    spent(s, GIANT_SPIDER_RUN_A72B);
  }
  spent(s, GIANT_SPIDER_RUN_A72F);
  return stop_axy(s, 0xa737, data(s, (uint16_t)(T_WEB_TILE + i)),
                  field(s, DP_TO_X), field(s, DP_TO_Y));
}

static uint32_t tile_put(GiantSpider* s) { return web_tile_next(s); }

static uint32_t web_freed(GiantSpider* s) {
  dec_field(s, DP_WEBS);
  spent(s, GIANT_SPIDER_RUN_A752);
  return rts(s);
}

// Broken, it waits for its webs to be gone.
static uint32_t webs_done(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD69);
  if (took(s, field(s, DP_BROKEN) == 0)) return frame(s);
  const uint16_t out = field(s, DP_WEBS);
  spent(s, GIANT_SPIDER_RUN_AD6D);
  if (took(s, out == 0)) return AT(0xad7a);
  PORT_COVER(giant_spider_webs_wait);
  spent(s, GIANT_SPIDER_RUN_AD71);
  return stop_a(s, 0xad74, 1);
}

static uint32_t webs_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD78);
  took(s, true);
  return webs(s);
}

// --- Its death ----------------------------------------------------------------------

// Whoever killed it paid 20,000; its six records freed, from the last.
static uint32_t parts_free(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B10E);
  return stop_a(s, 0xb112, field(s, (uint16_t)(DP_RECORD + field(s, DP_COUNT))));
}

static uint32_t paid(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AD85);
  jsr(s, 0xad85, 0xb109);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, GIANT_SPIDER_RUN_B109);
  return parts_free(s);
}

static uint32_t dead(GiantSpider* s) {
  PORT_COVER(giant_spider_dead);
  const uint16_t killer = field(s, DP_HIT_BY);
  spent(s, GIANT_SPIDER_RUN_AD7A);
  if (took(s, killer == 0)) {
    PORT_COVER(giant_spider_unpaid);
    return paid(s);
  }
  s->c->x = 0x2000;  // `score_add`'s worth
  s->c->a = killer;
  return stop_nz(s, 0xad81, killer);
}

static uint32_t puffs(GiantSpider* s);

// ...and its weight comes off the load. Under nought, `BMI *` hangs.
static uint32_t part_freed(GiantSpider* s) {
  const uint16_t count = (uint16_t)(field(s, DP_COUNT) - 2);
  set_field(s, DP_COUNT, count);
  spent(s, GIANT_SPIDER_RUN_B116);
  if (took(s, !negative(count))) return parts_free(s);
  spent(s, GIANT_SPIDER_RUN_B11E);
  back_to(s, 0xad88);
  const uint16_t load = less(s, data(s, W_LOAD), 0x0028);
  set_data(s, W_LOAD, load);
  spent(s, GIANT_SPIDER_RUN_AD88);
  if (negative(load)) {
    s->k->lost = true;
    return stop_nz(s, 0xad92, load);
  }
  spent(s, GIANT_SPIDER_RUN_AD94);
  jsr(s, 0xad94, 0xaf53);
  // `$83:AF53`: twelve puffs, its colours flashing.
  set_field(s, DP_COUNT, 0x002c);
  spent(s, GIANT_SPIDER_RUN_AF53);
  return puffs(s);
}

static uint32_t puffs(GiantSpider* s) {
  place_about(s, T_PUFFS_AT, field(s, DP_COUNT));
  spent(s, GIANT_SPIDER_RUN_AF58);
  return stop_nz(s, 0xaf6a, field(s, DP_AT_Y));
}

// After `spawn_has_room`: a puff, or a small spider, if there is room.
static uint32_t death_room(GiantSpider* s, int which) {
  static const int RUNS[3] = {GIANT_SPIDER_RUN_AF6E, GIANT_SPIDER_RUN_AFF8,
                              GIANT_SPIDER_RUN_B02D};
  static const int BEGINS[3] = {GIANT_SPIDER_RUN_AF70, GIANT_SPIDER_RUN_AFFA,
                                GIANT_SPIDER_RUN_B02F};
  static const uint32_t PAST[3] = {AT(0xaf7a), AT(0xb004), AT(0xb039)};
  static const uint16_t CALLS[3] = {0xaf76, 0xb000, 0xb035};
  spent(s, RUNS[which]);
  if (took(s, carry(s))) {
    PORT_COVER(giant_spider_death_no_room);
    return PAST[which];
  }
  spent(s, BEGINS[which]);
  return stop_ay(s, CALLS[which], which == 2 ? 0xb277 : 0xb1dd,
                 GIANT_SPIDER_BANK);
}

// Its colours flashed, and put back.
static uint32_t flash_on(GiantSpider* s, bool second) {
  spent(s, second ? GIANT_SPIDER_RUN_AFD3 : GIANT_SPIDER_RUN_AF7A);
  return stop_ay(s, second ? 0xafd9 : 0xaf80, 0xffd1, 0x0097);
}

static uint32_t flash_wait(GiantSpider* s, bool second) {
  spent(s, second ? GIANT_SPIDER_RUN_AF95 : GIANT_SPIDER_RUN_AF84);
  return stop_a(s, second ? 0xaf98 : 0xaf87, 0x0006);
}

static uint32_t flash_off(GiantSpider* s, bool second) {
  spent(s, second ? GIANT_SPIDER_RUN_B004 : GIANT_SPIDER_RUN_AF8B);
  return stop_ay(s, second ? 0xb00a : 0xaf91, 0xfafc, GIANT_SPIDER_BANK);
}

static uint32_t death_coarser(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AFB2);
  return stop_ay(s, 0xafb8, 0xb0ec, GIANT_SPIDER_BANK);
}

// ...the next of the twelve; then the mosaic coarser in fifteen steps of
// two ticks.
static uint32_t death_unflash_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AF9C);
  if (took(s, count_down(s, 0x0004))) return puffs(s);
  set_mosaic(s, 0);
  set_field(s, DP_COUNT, 0x000f);
  spent(s, GIANT_SPIDER_RUN_AFA6);
  return death_coarser(s);
}

static uint32_t death_coarser_asked(GiantSpider* s) {
  set_mosaic(s, (uint16_t)(mosaic(s) + 1));
  spent(s, GIANT_SPIDER_RUN_AFBC);
  return stop_a(s, 0xafc8, 0x0002);
}

static uint32_t death_steps(GiantSpider* s);

// A puff on odd steps, a flash on even.
static uint32_t death_coarser_waited(GiantSpider* s) {
  const uint16_t count = field(s, DP_COUNT);
  spent(s, GIANT_SPIDER_RUN_AFCC);
  if (took(s, (count & 0x0001u) != 0)) {
    PORT_COVER(giant_spider_death_puff);
    place_about(s, T_PUFFS_AT, fours(s, count));
    spent(s, GIANT_SPIDER_RUN_AFDF);
    return stop_nz(s, 0xaff4, field(s, DP_AT_Y));
  }
  PORT_COVER(giant_spider_death_flash);
  return flash_on(s, true);
}

static uint32_t death_flashed2(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AFDD);
  took(s, true);
  return death_steps(s);
}

static uint32_t spiders_about(GiantSpider* s);

static uint32_t death_steps(GiantSpider* s) {
  const uint16_t count = dec_field(s, DP_COUNT);
  spent(s, GIANT_SPIDER_RUN_B00E);
  if (took(s, count != 0)) return death_coarser(s);
  // Five small spiders.
  set_field(s, DP_COUNT, 0x0010);
  spent(s, GIANT_SPIDER_RUN_B012);
  return spiders_about(s);
}

static uint32_t spiders_about(GiantSpider* s) {
  place_about(s, T_PUFFS_AT, field(s, DP_COUNT));
  spent(s, GIANT_SPIDER_RUN_B017);
  return stop_nz(s, 0xb029, field(s, DP_AT_Y));
}

static uint32_t spider_begun(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B039);
  if (took(s, count_down(s, 0x0004))) return spiders_about(s);
  spent(s, GIANT_SPIDER_RUN_B043);
  return stop_a(s, 0xb046, 0x0014);
}

// What it leaves: on level 36 a gold sparkle at its place, tried every
// tick; on 48 what comes next, once there are fewer than 18 records.
static uint32_t sparkle_wait(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B05A);
  return stop_a(s, 0xb05d, 1);
}

static uint32_t after_wait(GiantSpider* s) {
  const uint16_t records = data(s, W_RECORDS);
  const bool full = at_least(s, records, 0x0012);
  spent(s, GIANT_SPIDER_RUN_B06F);
  if (took(s, !full)) {
    spent(s, GIANT_SPIDER_RUN_B080);
    return stop_ay(s, 0xb086, 0xc687, GIANT_SPIDER_BANK);
  }
  PORT_COVER(giant_spider_after_waits);
  spent(s, GIANT_SPIDER_RUN_B077);
  return stop_a(s, 0xb07a, 0x0004);
}

static uint32_t left_behind(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B08C);
  return stop_a(s, 0xb08f, 0x0005);
}

static uint32_t death_waited(GiantSpider* s) {
  set_field(s, DP_AT_X, field(s, DP_X));
  set_field(s, DP_AT_Y, field(s, DP_Y));
  const uint16_t level = data(s, W_LEVEL);
  at_least(s, level, LEVEL_36);
  spent(s, GIANT_SPIDER_RUN_B04A);
  if (took(s, level != LEVEL_36)) {
    PORT_COVER(giant_spider_leaves_48);
    return after_wait(s);
  }
  PORT_COVER(giant_spider_leaves_36);
  return sparkle_wait(s);
}

static uint32_t sparkle_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B061);
  return stop_ay(s, 0xb067, 0xb55e, GIANT_SPIDER_BANK);
}

// Begun, or not: `thread_spawn`'s Z.
static uint32_t sparkle_begun(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B06B);
  if (took(s, flag(s->c, PORT_P_Z))) {
    PORT_COVER(giant_spider_sparkle_again);
    return sparkle_wait(s);
  }
  spent(s, GIANT_SPIDER_RUN_B06D);
  took(s, true);
  return left_behind(s);
}

static uint32_t after_waited(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B07E);
  took(s, true);
  return after_wait(s);
}

static uint32_t after_begun(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B08A);
  if (took(s, flag(s->c, PORT_P_Z))) {
    PORT_COVER(giant_spider_after_again);
    return after_wait(s);
  }
  return left_behind(s);
}

// After `boss_bg_clear`: no Snakeoid up; on level 36 the map's block at
// (6, 1) put down as the one after it; the mosaic ended.
static uint32_t blanked(GiantSpider* s) {
  wram_w16(s->w, W7E_SNAKEOID_UP, 0);
  spent(s, GIANT_SPIDER_RUN_B097);
  jsr(s, 0xb09e, 0xb11f);
  const uint16_t level = data(s, W_LEVEL);
  at_least(s, level, LEVEL_36);
  spent(s, GIANT_SPIDER_RUN_B11F);
  if (took(s, level != LEVEL_36)) {
    spent(s, GIANT_SPIDER_RUN_B13C);
    back_to(s, 0xb0a1);
    spent(s, GIANT_SPIDER_RUN_B0A1);
    return stop_ay(s, 0xb0a7, 0xb100, GIANT_SPIDER_BANK);
  }
  PORT_COVER(giant_spider_tile_36);
  spent(s, GIANT_SPIDER_RUN_B127);
  return stop_xy(s, 0xb12d, 0x0006, 0x0001);
}

static uint32_t tile_looked(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B131);
  return stop_axy(s, 0xb138, (uint16_t)(s->c->a + 1), 0x0006, 0x0001);
}

static uint32_t tile_set(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_B13C);
  back_to(s, 0xb0a1);
  spent(s, GIANT_SPIDER_RUN_B0A1);
  return stop_ay(s, 0xb0a7, 0xb100, GIANT_SPIDER_BANK);
}

static uint32_t mosaic_ended(GiantSpider* s) {
  PORT_COVER(giant_spider_ends);
  spent(s, GIANT_SPIDER_RUN_B0AB);
  back_to(s, 0xad97);
  return STOP | AT(0xad97);
}

// --- `$83:A537`: its picture on its layer, and its flash -----------------------------

// When its layer's DMA is free and the picture it wants is not up, it goes
// up.
static uint32_t picture_put(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A537);
  jsr(s, 0xa537, 0xa4f1);
  set_data(s, W_PLANE_X, field(s, DP_X));
  set_data(s, W_PLANE_Y, field(s, DP_Y));
  spent(s, GIANT_SPIDER_RUN_A4F1);
  jsl(s, 0xa4fb);
  const uint16_t busy = data(s, W_BG_DMA_CURSOR);
  spent(s, GIANT_SPIDER_RUN_80E0);
  rtl(s);
  spent(s, GIANT_SPIDER_RUN_A4FF);
  if (took(s, busy != 0)) {
    PORT_COVER(giant_spider_picture_waits);
    spent(s, GIANT_SPIDER_RUN_A511);
    return rts(s);
  }
  const uint16_t want = field(s, DP_PICTURE);
  at_least(s, want, field(s, DP_SHOWN));
  spent(s, GIANT_SPIDER_RUN_A501);
  if (took(s, want == field(s, DP_SHOWN))) {
    spent(s, GIANT_SPIDER_RUN_A511);
    return rts(s);
  }
  PORT_COVER(giant_spider_picture_put);
  set_field(s, DP_SHOWN, want);
  const uint16_t figure = data(s, (uint16_t)(T_PICTURE_FIGURE + twice(s, want)));
  spent(s, GIANT_SPIDER_RUN_A507);
  jsr(s, 0xa50e, 0xa448);
  return picture(s, figure);
}

static uint32_t picture_back(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A511);
  return rts(s);
}

// `$83:A4A0`: its flash: two frames with each part's bit 4 set, and its
// colours the flash's on its last life; then off.
static uint32_t set_parts(GiantSpider* s, bool on, int first, int each) {
  spent(s, first);
  for (uint16_t at = 0x000a;;) {
    const uint16_t part = field(s, (uint16_t)(DP_RECORD + at));
    const uint16_t flags = record_word(s, part, REC_FLAGS);
    set_record(s, part, REC_FLAGS,
               on ? (uint16_t)(flags | 0x0010u) : (uint16_t)(flags & 0xffefu));
    at = (uint16_t)(at - 2);
    spent(s, each);
    if (negative(at)) break;
    took(s, true);
  }
  return 0;
}

static uint32_t flash(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A53A);
  jsr(s, 0xa53a, 0xa4a0);
  spent(s, GIANT_SPIDER_RUN_A4A0);
  if (!took(s, field(s, DP_FLASH) == 0)) {
    const uint16_t left = dec_field(s, DP_FLASH);
    spent(s, GIANT_SPIDER_RUN_A4A4);
    if (took(s, left != 0)) {
      PORT_COVER(giant_spider_flashing);
      spent(s, GIANT_SPIDER_RUN_A4F0);
      return rts(s);
    }
    PORT_COVER(giant_spider_unflash);
    set_parts(s, false, GIANT_SPIDER_RUN_A4A8, GIANT_SPIDER_RUN_A4AB);
    spent(s, GIANT_SPIDER_RUN_A4BA);
    return stop_ay(s, 0xa4c0, 0xfafc, GIANT_SPIDER_BANK);
  }
  const uint16_t hit = field(s, DP_HIT);
  s->c->a = 0;
  bit16(s->c, hit);  // `BIT $56`: N and V
  s->k->v_unknown = false;
  spent(s, GIANT_SPIDER_RUN_A4C5);
  if (took(s, !negative(hit))) {
    spent(s, GIANT_SPIDER_RUN_A4F0);
    return rts(s);
  }
  PORT_COVER(giant_spider_flash);
  set_field(s, DP_HIT, 0);
  set_field(s, DP_FLASH, 0x0002);
  spent(s, GIANT_SPIDER_RUN_A4C9);
  if (took(s, field(s, DP_LIVES) != 0)) return AT(0xa4de);
  PORT_COVER(giant_spider_flash_last);
  spent(s, GIANT_SPIDER_RUN_A4D4);
  return stop_ay(s, 0xa4da, 0xfb1c, GIANT_SPIDER_BANK);
}

static uint32_t flash_parts(GiantSpider* s) {
  set_parts(s, true, GIANT_SPIDER_RUN_A4DE, GIANT_SPIDER_RUN_A4E1);
  spent(s, GIANT_SPIDER_RUN_A4F0);
  return rts(s);
}

static uint32_t flash_coloured(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A4C4);
  return rts(s);
}

static uint32_t flash_done(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A53D);
  return jsr(s, 0xa53d, 0xa51a);
}

static uint32_t picture_flash_done(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A540);
  return rts(s);
}

// --- `$83:AAFC`: going its way ----------------------------------------------------

// `$83:A87B`: the nearest within A of the point in X and Y, if it is a
// player; and then which way.
static uint32_t nearest(GiantSpider* s, uint16_t within, uint16_t x,
                        uint16_t y) {
  set_field(s, DP_TEMP, within);
  spent(s, GIANT_SPIDER_RUN_A87B);
  return stop_xy(s, 0xa87d, x, y);
}

static uint32_t going(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AAFC);
  jsr(s, 0xab03, 0xa87b);
  return nearest(s, 0x0008, field(s, DP_X), field(s, DP_Y));
}

static uint32_t nobody(GiantSpider* s) {
  s->c->a = 0;
  s->c->x = 0;
  s->c->y = 0;
  spent(s, GIANT_SPIDER_RUN_A8AF);
  return rts(s);
}

// `$83:A8B5`: which way the point is from it, of eight, by the signs of the
// differences. `ADC` with the carry each `CMP` left.
static uint16_t bearing(GiantSpider* s, uint16_t x, uint16_t y) {
  set_data(s, W_BEARING_X, x);
  set_data(s, W_BEARING_Y, y);
  uint16_t at = 0;
  at_least(s, field(s, DP_Y), y);
  spent(s, GIANT_SPIDER_RUN_A8B5);
  if (!took(s, field(s, DP_Y) == y)) {
    at = fours(s, adc(s, at, 0x0001));
    spent(s, GIANT_SPIDER_RUN_A8C5);
  }
  at_least(s, field(s, DP_X), x);
  spent(s, GIANT_SPIDER_RUN_A8CC);
  if (!took(s, field(s, DP_X) == x)) {
    at = adc(s, at, 0x0001);
    spent(s, GIANT_SPIDER_RUN_A8D3);
  }
  const uint16_t way = bus_r16(s->w, s->rom, T_BEARING + at) & 0x00ffu;
  spent(s, GIANT_SPIDER_RUN_A8D8);
  return way;
}

// Back from `actor_nearest`: who, in X, and how far, in A.
static uint32_t bearing_found(GiantSpider* s) {
  const uint16_t gap = s->c->a, who = s->c->x;
  const bool far = at_least(s, gap, field(s, DP_TEMP));
  spent(s, GIANT_SPIDER_RUN_A881);
  if (took(s, far)) {
    PORT_COVER(giant_spider_nobody_near);
    return nobody(s);
  }
  set_field(s, DP_TEMP, gap);
  const uint16_t id = record_word(s, who, REC_COLLIDE_ID);
  static const struct {
    uint16_t id;
    int run;
  } PLAYERS[] = {{0x0005, GIANT_SPIDER_RUN_A885},
                 {0x0006, GIANT_SPIDER_RUN_A88F},
                 {0x0038, GIANT_SPIDER_RUN_A894},
                 {0x0001, GIANT_SPIDER_RUN_A899}};
  bool player = false;
  for (int i = 0; i < 4 && !player; i++) {
    at_least(s, id, PLAYERS[i].id);
    spent(s, PLAYERS[i].run);
    player = took(s, id == PLAYERS[i].id);
  }
  if (!player) {
    PORT_COVER(giant_spider_other_near);
    spent(s, GIANT_SPIDER_RUN_A89E);
    took(s, true);
    return nobody(s);
  }
  PORT_COVER(giant_spider_player_near);
  push16(s->w, s->c, who);
  spent(s, GIANT_SPIDER_RUN_A8A0);
  jsr(s, 0xa8a8, 0xa8b5);
  s->c->a = bearing(s, record_word(s, who, REC_X), record_word(s, who, REC_Y));
  back_to(s, 0xa8ab);
  s->c->x = pull16(s->w, s->c);
  s->c->y = field(s, DP_TEMP);
  spent(s, GIANT_SPIDER_RUN_A8AB);
  return rts(s);
}

// `$83:A8ED`: could it stand where it would go? Three probes, each asked of
// its own wide test and the map's edge. Every 32 ticks each probe tells a
// box about itself.
static uint32_t probe(GiantSpider* s) {
  const uint16_t at = field(s, DP_COUNT);
  set_field(s, DP_PROBE_X,
            plus(s, field(s, DP_TO_X), data(s, (uint16_t)(T_PROBES + at))));
  set_field(s, DP_PROBE_Y,
            plus(s, field(s, DP_TO_Y), data(s, (uint16_t)(T_PROBES + 2 + at))));
  spent(s, GIANT_SPIDER_RUN_A8F2);
  if (took(s, (data(s, W_TICK) & 0x001fu) != 0)) return AT(0xa913);
  PORT_COVER(giant_spider_probe_told);
  spent(s, GIANT_SPIDER_RUN_A90C);
  jsr(s, 0xa910, 0xaa89);
  s->c->x = field(s, DP_PROBE_X);
  s->c->y = field(s, DP_PROBE_Y);
  return AT(0xaa89);
}

static uint32_t probe_ground(GiantSpider* s) {
  const uint16_t x = field(s, DP_PROBE_X), y = field(s, DP_PROBE_Y);
  spent(s, GIANT_SPIDER_RUN_A913);
  push16(s->w, s->c, 0xa919);  // `JSR $A97C`
  const bool blocked = wide(s, x, y);
  pull16(s->w, s->c);          // ...and its `RTS`, in the blocks it ran
  spent(s, GIANT_SPIDER_RUN_A91A);
  if (took(s, blocked)) {
    PORT_COVER(giant_spider_probe_wide);
    spent(s, GIANT_SPIDER_RUN_A96F);
    return rts(s);
  }
  spent(s, GIANT_SPIDER_RUN_A91C);
  return stop_xy(s, 0xa920, x, y);
}

static uint32_t way_ahead(GiantSpider* s) {
  const uint16_t at = twice(s, field(s, DP_WAY));
  set_field(s, DP_TO_X,
            plus(s, data(s, (uint16_t)(T_WAY_STEP + at)), field(s, DP_X)));
  set_field(s, DP_TO_Y,
            plus(s, data(s, (uint16_t)(T_WAY_STEP + 2 + at)), field(s, DP_Y)));
  spent(s, GIANT_SPIDER_RUN_AB06);
  jsr(s, 0xab1a, 0xa8ed);
  set_field(s, DP_COUNT, 0x0008);
  spent(s, GIANT_SPIDER_RUN_A8ED);
  return probe(s);
}

// All three stand: it is there, and so are its parts, and its mouth's
// picture is its way's.
static uint32_t ground(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_A924);
  if (took(s, carry(s))) {
    PORT_COVER(giant_spider_probe_ground);
    spent(s, GIANT_SPIDER_RUN_A96F);
    return rts(s);
  }
  spent(s, GIANT_SPIDER_RUN_A926);
  if (took(s, count_down(s, 0x0004))) return probe(s);
  PORT_COVER(giant_spider_steps);
  const uint16_t x = field(s, DP_TO_X), y = field(s, DP_TO_Y);
  set_field(s, DP_X, x);
  set_field(s, DP_Y, y);
  set_field(s, DP_COUNT, 0x000a);
  spent(s, GIANT_SPIDER_RUN_A930);
  for (;;) {
    const uint16_t count = field(s, DP_COUNT);
    const uint16_t part = field(s, (uint16_t)(DP_RECORD + count));
    const uint16_t at = twice(s, count);
    set_record(s, part, REC_X, plus(s, x, data(s, (uint16_t)(T_PART_AT + at))));
    set_record(s, part, REC_Y, plus(s, y, data(s, (uint16_t)(T_PART_AT + 2 + at))));
    const uint16_t next = (uint16_t)(count - 2);
    set_field(s, DP_COUNT, next);
    spent(s, GIANT_SPIDER_RUN_A93D);
    if (negative(next)) break;
    took(s, true);
  }
  const uint16_t at = plus(s, twice(s, field(s, DP_WAY)), 0x0020);
  set_record(s, field(s, DP_PART), REC_PICTURES,
             data(s, (uint16_t)(T_WAY_STEP + at)));
  set_c(s->c, false);
  spent(s, GIANT_SPIDER_RUN_A95E);
  return rts(s);
}

// Stopped, and it stands and chooses again; or by a draw of 4 in 256
// spiders, or of 25 webs, or on its way.
static uint32_t probed(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AB1D);
  if (!took(s, !carry(s))) {
    PORT_COVER(giant_spider_stopped);
    spent(s, GIANT_SPIDER_RUN_AB1F);
    return to_waiting(s);
  }
  spent(s, GIANT_SPIDER_RUN_AB22);
  const bool not_spiders = at_least(s, draw(s, 0xab22), 0x0004);
  spent(s, GIANT_SPIDER_RUN_AB26);
  if (took(s, !not_spiders)) {
    PORT_COVER(giant_spider_to_spiders);
    spent(s, GIANT_SPIDER_RUN_AB39);
    return AT(0xab3f);
  }
  spent(s, GIANT_SPIDER_RUN_AB2B);
  const bool not_webs = at_least(s, draw(s, 0xab2b), 0x0019);
  spent(s, GIANT_SPIDER_RUN_AB2F);
  if (took(s, !not_webs)) {
    PORT_COVER(giant_spider_to_webs);
    spent(s, GIANT_SPIDER_RUN_AB3C);
    return AT(0xabdb);
  }
  PORT_COVER(giant_spider_goes_on);
  spent(s, GIANT_SPIDER_RUN_AB34);
  return rts(s);
}

// `$83:A552`: the mouth's script, begun with `script` if it was not
// playing. Carry set while it plays.
static uint32_t mouth(GiantSpider* s, uint16_t script) {
  set_c(s->c, false);
  spent(s, GIANT_SPIDER_RUN_A552);
  if (took(s, field(s, DP_SCRIPT) == 0)) {
    PORT_COVER(giant_spider_script_begins);
    set_field(s, DP_SCRIPT, script);
    set_field(s, DP_SCRIPT_LEFT, 0);
    spent(s, GIANT_SPIDER_RUN_A579);
  }
  const uint16_t left = dec_field(s, DP_SCRIPT_LEFT);
  spent(s, GIANT_SPIDER_RUN_A557);
  if (took(s, !negative(left))) {
    set_c(s->c, true);
    spent(s, GIANT_SPIDER_RUN_A573);
    return rts(s);
  }
  const uint16_t at = field(s, DP_SCRIPT);
  const uint16_t pictures = data(s, at);
  spent(s, GIANT_SPIDER_RUN_A55B);
  if (took(s, pictures == 0)) {
    PORT_COVER(giant_spider_script_ends);
    set_field(s, DP_SCRIPT, 0);
    set_c(s->c, false);
    spent(s, GIANT_SPIDER_RUN_A575);
    return rts(s);
  }
  PORT_COVER(giant_spider_script_plays);
  set_record(s, field(s, DP_PART), REC_PICTURES, pictures);
  set_field(s, DP_SCRIPT_LEFT, data(s, (uint16_t)(at + 2)));
  set_field(s, DP_SCRIPT, plus(s, at, 0x0004));
  set_c(s->c, true);
  spent(s, GIANT_SPIDER_RUN_A561);
  return rts(s);
}

// `$83:AB3F`: its mouth's script, if there is room for spiders.
static uint32_t to_spiders(GiantSpider* s) {
  const bool full = at_least(s, data(s, W_RECORDS), 0x000f);
  spent(s, GIANT_SPIDER_RUN_AB3F);
  if (took(s, full)) {
    PORT_COVER(giant_spider_no_spiders);
    spent(s, GIANT_SPIDER_RUN_AB57);
    return rts(s);
  }
  set_field(s, DP_PICTURE_TICKS, 0x0004);
  set_field(s, DP_STATE, 0xab58);
  spent(s, GIANT_SPIDER_RUN_AB47);
  jsr(s, 0xab54, 0xa552);
  return mouth(s, T_MOUTH_SCRIPT);
}

static uint32_t spiders_place(GiantSpider* s) {
  place_about(s, T_SPIDERS_AT, field(s, DP_COUNT));
  spent(s, GIANT_SPIDER_RUN_AB76);
  return stop_nz(s, 0xab88, field(s, DP_AT_Y));
}

// `$83:AB58`: the script plays; at its end two small spiders, one on level
// 36, about it.
static uint32_t spiders(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AB58);
  jsr(s, 0xab58, 0xa552);
  return mouth(s, s->c->a);
}

static uint32_t mouth_back(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AB5B);
  if (carry(s)) {
    spent(s, GIANT_SPIDER_RUN_AB5D);
    return rts(s);
  }
  took(s, true);
  const bool full = at_least(s, data(s, W_RECORDS), 0x000f);
  spent(s, GIANT_SPIDER_RUN_AB5E);
  if (took(s, full)) {
    PORT_COVER(giant_spider_spiders_no_room);
    spent(s, GIANT_SPIDER_RUN_ABA2);
    return to_waiting(s);
  }
  uint16_t count = 0x0004;
  const uint16_t level = data(s, W_LEVEL);
  at_least(s, level, LEVEL_36);
  spent(s, GIANT_SPIDER_RUN_AB66);
  if (!took(s, level != LEVEL_36)) {
    PORT_COVER(giant_spider_spiders_36);  // one, not two
    count = 0;
    spent(s, GIANT_SPIDER_RUN_AB71);
  }
  set_field(s, DP_COUNT, count);
  spent(s, GIANT_SPIDER_RUN_AB74);
  return spiders_place(s);
}

static uint32_t spiders_room(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AB8C);
  if (took(s, carry(s))) {
    PORT_COVER(giant_spider_spider_no_room);
    return AT(0xab98);
  }
  PORT_COVER(giant_spider_spider);
  spent(s, GIANT_SPIDER_RUN_AB8E);
  return stop_ay(s, 0xab94, 0xb277, GIANT_SPIDER_BANK);
}

static uint32_t spiders_begun(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_AB98);
  if (took(s, count_down(s, 0x0004))) return spiders_place(s);
  spent(s, GIANT_SPIDER_RUN_ABA2);
  return to_waiting(s);
}

// `$83:ABDB`: webs at the nearest player within 190: three, the first now,
// each the next way round of eight from the way the player was, for as
// many frames as the player was far, over eight.
static uint32_t to_webs(GiantSpider* s) {
  spent(s, GIANT_SPIDER_RUN_ABDB);
  jsr(s, 0xabe2, 0xa87b);
  return nearest(s, 0x00be, field(s, DP_X), field(s, DP_Y));
}

static uint32_t web_made_now(GiantSpider* s);

static uint32_t webs_aimed(GiantSpider* s) {
  const uint16_t way = s->c->a, gap = s->c->y;
  at_least(s, way, 0);
  spent(s, GIANT_SPIDER_RUN_ABE5);
  if (took(s, way == 0)) {
    PORT_COVER(giant_spider_no_webs);
    spent(s, GIANT_SPIDER_RUN_AC12);
    return rts(s);
  }
  PORT_COVER(giant_spider_webs);
  set_field(s, DP_AT_Y, (uint16_t)(((way - 2) & 0x0007u) + 1));
  set_field(s, DP_AT_X, tiles(s, gap));
  spent(s, GIANT_SPIDER_RUN_ABEA);
  jsr(s, 0xabf8, 0xa79d);
  return web_made_now(s);
}

static uint32_t webs_begun(GiantSpider* s) {
  set_record(s, field(s, DP_RECORD), REC_PICTURES, 0xf673);
  set_field(s, DP_WEBBING, 0x0010);
  set_field(s, DP_PICTURE_TICKS, 0x0004);
  set_field(s, DP_STATE, 0xac13);
  spent(s, GIANT_SPIDER_RUN_ABFB);
  spent(s, GIANT_SPIDER_RUN_AC12);
  return rts(s);
}

// `$83:AC13`: webbing, a web every eighth frame.
static uint32_t webbing(GiantSpider* s) {
  const uint16_t left = (uint16_t)(field(s, DP_WEBBING) - 1);
  set_field(s, DP_WEBBING, left);
  spent(s, GIANT_SPIDER_RUN_AC13);
  if (took(s, negative(left))) {
    PORT_COVER(giant_spider_webs_done);
    set_record(s, field(s, DP_RECORD), REC_PICTURES, 0xf684);
    spent(s, GIANT_SPIDER_RUN_AC2B);
    return to_waiting(s);
  }
  spent(s, GIANT_SPIDER_RUN_AC1A);
  if (took(s, (left & 0x0007u) != 0)) {
    spent(s, GIANT_SPIDER_RUN_AC2A);
    return rts(s);
  }
  PORT_COVER(giant_spider_webs_again);
  set_field(s, DP_AT_Y, (uint16_t)((field(s, DP_AT_Y) + 1) & 0x0007u));
  spent(s, GIANT_SPIDER_RUN_AC1F);
  jsr(s, 0xac27, 0xa79d);
  return web_made_now(s);
}

// `$83:A79D`: a web, if fewer than three are out and a place is free.
static uint32_t web_made_now(GiantSpider* s) {
  const bool full = at_least(s, field(s, DP_WEBS), 0x0003);
  spent(s, GIANT_SPIDER_RUN_A79D);
  if (took(s, full)) {
    PORT_COVER(giant_spider_webs_full);
    spent(s, GIANT_SPIDER_RUN_A7B6);
    return rts(s);
  }
  uint16_t at = 0x0010;
  spent(s, GIANT_SPIDER_RUN_A7A4);
  for (;;) {
    const uint16_t record = field(s, (uint16_t)(DP_WEB + at));
    at_least(s, record, GIANT_SPIDER_WEB_NONE);
    spent(s, GIANT_SPIDER_RUN_A7A7);
    if (took(s, record == GIANT_SPIDER_WEB_NONE)) break;
    at = less(s, at, 0x0008);
    spent(s, GIANT_SPIDER_RUN_A7AE);
    if (negative(at)) {
      PORT_COVER(giant_spider_webs_none_free);
      spent(s, GIANT_SPIDER_RUN_A7B6);
      return rts(s);
    }
    took(s, true);
  }
  PORT_COVER(giant_spider_web);
  const uint16_t out = (uint16_t)(field(s, DP_WEBS) + 1);
  set_field(s, DP_WEBS, out);
  push16(s->w, s->c, at);
  spent(s, GIANT_SPIDER_RUN_A7B7);
  return stop_nz(s, 0xa7ba, out);
}

// Its record, in A: at its place, its way's picture and steps, as a thing
// that hits (collide id 9).
static uint32_t web_made(GiantSpider* s) {
  const uint16_t record = s->c->a;
  const uint16_t at = pull16(s->w, s->c);
  set_field(s, (uint16_t)(DP_WEB + at), record);
  push16(s->w, s->c, record);
  set_field(s, (uint16_t)(DP_WEB_LEFT + at), field(s, DP_AT_X));
  const uint16_t way = twice(s, twice(s, twice(s, field(s, DP_AT_Y))));
  set_field(s, (uint16_t)(DP_WEB_DX + at), data(s, (uint16_t)(T_WEB_WAY + way)));
  set_field(s, (uint16_t)(DP_WEB_DY + at), data(s, (uint16_t)(T_WEB_WAY + 2 + way)));
  set_field(s, DP_SCRATCH, data(s, (uint16_t)(T_WEB_WAY + 4 + way)));
  set_field(s, DP_SCRATCH2, data(s, (uint16_t)(T_WEB_WAY + 6 + way)));
  pull16(s->w, s->c);
  set_record(s, record, REC_X, field(s, DP_X));
  set_record(s, record, REC_X_FRACTION, 0);
  set_record(s, record, REC_Y, field(s, DP_Y));
  set_record(s, record, REC_PICTURES, field(s, DP_SCRATCH));
  set_record(s, record, REC_PICTURES_BANK, 0x0090);
  set_record(s, record, REC_COLLIDE_ID, 0x0009);
  set_record(s, record, REC_BORN, data(s, W_FRAME));
  set_record(s, record, REC_FLAGS,
             (uint16_t)(field(s, DP_SCRATCH2) | 0x0008u |
                        record_word(s, record, REC_FLAGS)));
  spent(s, GIANT_SPIDER_RUN_A7BE);
  return rts(s);
}

// --- Where each stretch, and each return, goes on -------------------------------------

static uint32_t block(GiantSpider* s, uint32_t pc) {
  switch (pc & 0xffffu) {
    case 0xad36: return woken(s);
    case 0xaca5: return colours(s);
    case 0xacaf: return coloured(s);
    case 0xacb9: return sprite_coloured(s);
    case 0xacdb: return tiles_wait(s);
    case 0xace2: return tiles_waited(s);
    case 0xad43: return record_ask(s);
    case 0xaf03: return record_made(s);
    case 0xaf42: return record_handled(s);
    case 0xada8: return looked(s);
    case 0xaf43: return calls_out(s);
    case 0xaf52: return called_out(s);
    case 0xadb3: return blink_heard(s);
    case 0xadcd: return blinked(s);
    case 0xadd6: return cry_heard(s);
    case 0xaddd: return rise_played(s);
    case 0xade4: return cry2_heard(s);
    case 0xadeb: return rise2_played(s);
    case 0xa51a: return scroll(s);
    case 0xae00: return risen(s);
    case 0xa436: return picture_up(s);
    case 0xa447: return picture_flip_up(s);
    case 0xa477:
      spent(s, GIANT_SPIDER_RUN_A477);
      return rts(s);
    case 0xae06: return rise_turns(s);
    case 0xae12: return turn_heard(s);
    case 0xae2d: return turned(s);
    case 0xae32: return rise_mosaic(s);
    case 0xae4f: return mosaic_asked(s, true);
    case 0xaeb4: return mosaic_asked(s, false);
    case 0xae5f: return mosaic_waited(s, true);
    case 0xaec4: return mosaic_waited(s, false);
    case 0xae81: return puff_room(s, true);
    case 0xaee6: return puff_room(s, false);
    case 0xae8d: return puff_begun(s, true);
    case 0xaef2: return puff_begun(s, false);
    case 0xae92: return unflashed(s);
    case 0xae98: return flashed(s);
    case 0xae9e: return record_freed(s);
    case 0xad46: return parts_begin(s);
    case 0xac3f: return part_made(s);
    case 0xad28: return parts_waited(s);
    case 0xad32: return handled(s);
    case 0xaadc: return waiting(s);
    case 0xad4c: return frame(s);
    case 0xad4f: return picture_flashed(s);
    case 0xad59: return state_done(s);
    case 0xad60: return frame_woke(s);
    case 0xa580: return plays_or_life(s);
    case 0xa5ab: return plays_begin(s);
    case 0xa5c9: return life_lost(s);
    case 0xa612: return life_coloured(s);
    case 0xa5d5: return life_part_gone(s);
    case 0xa5dd: return life_last_gone(s);
    case 0xad66: return webs(s);
    case 0xa685: return webs_on(s);
    case 0xaa89: return box_told(s);
    case 0xaab1: return web_told(s);
    case 0xa6bf:
      spent(s, GIANT_SPIDER_RUN_A6BF);
      spent(s, GIANT_SPIDER_RUN_A6EC);
      return rts(s);
    case 0xa71c: return tile_read(s);
    case 0xa73b: return tile_put(s);
    case 0xa752: return web_freed(s);
    case 0xad69: return webs_done(s);
    case 0xad78: return webs_waited(s);
    case 0xad7a: return dead(s);
    case 0xad85: return paid(s);
    case 0xb116: return part_freed(s);
    case 0xaf6e: return death_room(s, 0);
    case 0xaff8: return death_room(s, 1);
    case 0xb02d: return death_room(s, 2);
    case 0xaf7a: return flash_on(s, false);
    case 0xaf84: return flash_wait(s, false);
    case 0xaf95: return flash_wait(s, true);
    case 0xaf8b: return flash_off(s, false);
    case 0xb004: return flash_off(s, true);
    case 0xaf9c: return death_unflash_waited(s);
    case 0xafbc: return death_coarser_asked(s);
    case 0xafcc: return death_coarser_waited(s);
    case 0xafdd: return death_flashed2(s);
    case 0xb00e: return death_steps(s);
    case 0xb039: return spider_begun(s);
    case 0xb04a: return death_waited(s);
    case 0xb061: return sparkle_waited(s);
    case 0xb06b: return sparkle_begun(s);
    case 0xb07e: return after_waited(s);
    case 0xb08a: return after_begun(s);
    case 0xb097: return blanked(s);
    case 0xb131: return tile_looked(s);
    case 0xb13c: return tile_set(s);
    case 0xb0ab: return mosaic_ended(s);
    case 0xa537: return picture_put(s);
    case 0xa511: return picture_back(s);
    case 0xa53a: return flash(s);
    case 0xa4de: return flash_parts(s);
    case 0xa4c4: return flash_coloured(s);
    case 0xa4f0:
      spent(s, GIANT_SPIDER_RUN_A4F0);
      return rts(s);
    case 0xa53d: return flash_done(s);
    case 0xa540: return picture_flash_done(s);
    case 0xaafc: return going(s);
    case 0xa881: return bearing_found(s);
    case 0xab06: return way_ahead(s);
    case 0xa913: return probe_ground(s);
    case 0xa924: return ground(s);
    case 0xa96f:
      spent(s, GIANT_SPIDER_RUN_A96F);
      return rts(s);
    case 0xab1d: return probed(s);
    case 0xab3f: return to_spiders(s);
    case 0xab57:
      spent(s, GIANT_SPIDER_RUN_AB57);
      return rts(s);
    case 0xab58: return spiders(s);
    case 0xab5b: return mouth_back(s);
    case 0xab8c: return spiders_room(s);
    case 0xab98: return spiders_begun(s);
    case 0xabdb: return to_webs(s);
    case 0xabe5: return webs_aimed(s);
    case 0xabfb: return webs_begun(s);
    case 0xac13: return webbing(s);
    case 0xac2a:
      spent(s, GIANT_SPIDER_RUN_AC2A);
      return rts(s);
    case 0xa7be: return web_made(s);
  }
  s->k->lost = true;
  return STOP | pc;
}

// The registers the routine at each stop reads, which are all a stop answers
// for, with the status byte: their shims' `in`.
static uint8_t stop_reads(uint32_t pc) {
  switch (pc & 0xffffu) {
    // `thread_yield`, `apu_play_sfx`, `pictures_play`, `actor_slot_free`,
    // `actor_notify_box`.
    case 0xacde: case 0xadc9: case 0xae29: case 0xae5b: case 0xaec0:
    case 0xad24: case 0xad5c: case 0xad74: case 0xaf87: case 0xaf98:
    case 0xafc8: case 0xb046: case 0xb05d: case 0xb07a: case 0xb08f:
    case 0xaf4e: case 0xadd2: case 0xade0: case 0xae0e:
    case 0xadd9: case 0xade7:
    case 0xae9a: case 0xa74e: case 0xb112:
    case 0xaaad:
      return GIANT_SPIDER_READS_A;
    // `figure_colours_set` and its sprites', `vbl_queue_a_add`,
    // `thread_set_handler`, `thread_spawn`.
    case 0xacab: case 0xacb5: case 0xa4c0: case 0xa4da: case 0xa60e:
    case 0xaf80: case 0xaf91: case 0xafd9: case 0xb00a:
    case 0xacd7: case 0xae4b: case 0xaeb0: case 0xafb8: case 0xb0a7:
    case 0xaf3e: case 0xad2e:
    case 0xae89: case 0xaeee: case 0xaf76: case 0xb000: case 0xb035:
    case 0xb067: case 0xb086: case 0xab94:
      return GIANT_SPIDER_READS_A | GIANT_SPIDER_READS_Y;
    // `player_bearing`, `map_tile_put`, `tile_block_begin`.
    case 0xada4: case 0xa737: case 0xb138:
      return GIANT_SPIDER_READS_AXY;
    // `tile_attrs_at_tile`, `blockmap_cell_ptr`, `actor_nearest`,
    // `terrain_out_of_bounds`.
    case 0xa718: case 0xb12d: case 0xa87d: case 0xa920:
      return GIANT_SPIDER_READS_X | GIANT_SPIDER_READS_Y;
    // `score_add`: the worth.
    case 0xad81:
      return GIANT_SPIDER_READS_X;
    // The `RTL`, which nothing here changes on the way to.
    case 0xad97:
      return GIANT_SPIDER_READS_AXY;
  }
  // `actor_slot_alloc`, `boss_bg_queue` and its flip, `spawn_has_room`,
  // `boss_bg_clear`: none.
  return 0;
}

// --- The machine --------------------------------------------------------------

void giant_spider_work_init(GiantSpiderWork* k) {
  k->trace.n = 0;
  k->trace.cap = GIANT_SPIDER_TRACE_STEPS;
  k->trace.full = false;
  k->trace.step = k->steps;
  k->lost = false;
  k->v_unknown = false;
  k->reads = GIANT_SPIDER_READS_AXY;
}

void giant_spider_run(Wram* w, const Rom* rom, PortCpu* c, GiantSpiderWork* k) {
  GiantSpider s = {w, rom, c, k};
  uint32_t pc = c->pc & 0xffffffu;
  for (int i = 0; i < 1024; i++) {
    pc = block(&s, pc);
    if (k->lost || (pc & STOP)) {
      c->pc = pc & 0xffffffu;
      if (!k->lost) k->reads = stop_reads(c->pc);
      return;
    }
  }
  k->lost = true;
}

// --- `$83:B13D`, its handler ---------------------------------------------------

#define HANDLER_SELF_OFF 0x0000u
#define HANDLER_SELF_SHOT 0x0009u

static void piece(HandlerPieces* p, HandlerPiece what) {
  if (p && p->count < HANDLER_PIECES_MAX) p->piece[p->count++] = (uint8_t)what;
}

bool giant_spider_collide(Wram* w, const Rom* rom, uint16_t dp, uint16_t arg,
                    ActorHandlerRegs* r, HandlerPieces* pieces) {
  // `LDY $0078 : LDX $000E,Y`, and two `CPX`.
  const uint16_t record = wram_r16(w, W_HANDLER_SELF);
  const uint16_t self_id = wram_r16(w, (uint32_t)record + ACTOR_COLLIDE_ID);
  r->a = arg;
  r->x = self_id;
  r->y = record;
  if (self_id == HANDLER_SELF_OFF || self_id == HANDLER_SELF_SHOT) {
    PORT_COVER(giant_spider_hit_self);
    piece(pieces, self_id == HANDLER_SELF_OFF ? HP_GIANT_SPIDER_SELF_OFF
                                              : HP_GIANT_SPIDER_SELF_SHOT);
    r->n = false;
    r->z = true;
    r->c = false;
    return true;
  }
  // `LDX $58 : BNE`: it is flashing.
  const uint16_t flash = wram_r16(w, (uint32_t)dp + GIANT_SPIDER_DP_FLASH);
  r->x = flash;
  if (flash != 0) {
    PORT_COVER(giant_spider_hit_flashing);
    piece(pieces, HP_GIANT_SPIDER_FLASHING);
    r->n = (flash & 0x8000u) != 0;
    r->z = false;
    r->c = false;
    return true;
  }
  if (arg < COLLIDE_ID_PLAYER) {
    PORT_COVER(giant_spider_hit_ignore);
    piece(pieces, HP_GIANT_SPIDER_IGNORE);
    r->n = ((uint16_t)(arg - COLLIDE_ID_PLAYER) & 0x8000u) != 0;
    r->z = false;
    r->c = false;
    return true;
  }

  // `$83:B158  STA $5A : AND #$7FFF`, and the ids it answers as others.
  wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_HIT_BY, arg);
  uint16_t id = arg & ENEMY_COLLIDE_ID_MASK;
  const uint16_t tick = wram_r16(w, W_SCHED_TICK);
  if (id == 0x0060 || id == 0x0070) {
    const bool eighth = (tick & 0x0007u) == 0;
    PORT_COVER(giant_spider_hit_tossed);
    piece(pieces, id == 0x0060 ? (eighth ? HP_GIANT_SPIDER_60_5C : HP_GIANT_SPIDER_60_5D)
                               : (eighth ? HP_GIANT_SPIDER_70_5C : HP_GIANT_SPIDER_70_5D));
    id = eighth ? 0x005c : 0x005d;
  } else if (id == 0x006f) {
    PORT_COVER(giant_spider_hit_6f);
    if (tick & 0x0007u) {
      piece(pieces, HP_GIANT_SPIDER_6F_5D);
      id = 0x005d;
    } else if (tick & 0x0008u) {
      piece(pieces, HP_GIANT_SPIDER_6F_63);
      id = 0x0063;
    } else {
      piece(pieces, HP_GIANT_SPIDER_6F_5C);
      id = 0x005c;
    }
  } else if (id == 0x0061 || id == 0x0062) {
    PORT_COVER(giant_spider_hit_as_5c);
    piece(pieces, id == 0x0061 ? HP_GIANT_SPIDER_61 : HP_GIANT_SPIDER_62);
    id = 0x005c;
  } else {
    piece(pieces, HP_GIANT_SPIDER_OTHER);
  }

  // `$83:B1A0  SEC : SBC #$005C : ASL : TAX : DEC $56`, and the damage added
  // to `$64`. At 5 it chooses a new way, by `JSR $AAE1`.
  const uint16_t index = (uint16_t)((id - COLLIDE_ID_PLAYER) * 2);
  const uint16_t damage = rom_word(rom, ENEMY_DAMAGE_TABLE + (uint32_t)index);
  r->x = index;
  wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_HIT,
           (uint16_t)(wram_r16(w, (uint32_t)dp + GIANT_SPIDER_DP_HIT) - 1));
  const uint16_t stung =
      (uint16_t)(wram_r16(w, (uint32_t)dp + GIANT_SPIDER_DP_STUNG) + damage);
  wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_STUNG, stung);
  if (stung < 0x0005u) {
    piece(pieces, HP_GIANT_SPIDER_STUNG);
  } else {
    // `$83:AAE1`: a way of eight at random, `$64` cleared, and going.
    // `rng_next` is called with the carry the `CMP #$0005` left: set.
    PORT_COVER(giant_spider_hit_turns);
    RngResult rng;
    rng_next(w, true, &rng);
    piece(pieces, rng.v ? HP_GIANT_SPIDER_TURNS_TWICE : HP_GIANT_SPIDER_TURNS_ONCE);
    wram_w16(w, (uint32_t)dp + 0x42u, (uint16_t)((((rng.a & 7u) + 1u) << 1)));
    wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_STUNG, 0);
    wram_w16(w, (uint32_t)dp + 0x4cu, 0x0002);
    wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_STATE, 0xaafc);
  }

  // `$83:B1B9  SEC : LDA $54 : SBC $818561,X : BMI`.
  const uint16_t health = wram_r16(w, (uint32_t)dp + GIANT_SPIDER_DP_HEALTH);
  const uint16_t left = (uint16_t)(health - damage);
  r->a = left;
  if (left & 0x8000u) {
    // `DEC $52 : SEC : RTL`.
    PORT_COVER(giant_spider_hit_broken);
    piece(pieces, HP_GIANT_SPIDER_DIED);
    const uint16_t broken =
        (uint16_t)(wram_r16(w, (uint32_t)dp + GIANT_SPIDER_DP_BROKEN) - 1);
    wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_BROKEN, broken);
    r->n = (broken & 0x8000u) != 0;
    r->z = broken == 0;
    r->c = true;
    return true;
  }
  // `CMP $54 : BEQ`, then `STA $54`: N and Z are the compare's.
  r->n = ((uint16_t)(left - health) & 0x8000u) != 0;
  r->z = left == health;
  r->c = true;
  if (left == health) {
    PORT_COVER(giant_spider_hit_no_damage);
    piece(pieces, HP_GIANT_SPIDER_NO_DAMAGE);
    return true;
  }
  PORT_COVER(giant_spider_hit_hurt);
  piece(pieces, HP_GIANT_SPIDER_SURVIVED);
  wram_w16(w, (uint32_t)dp + GIANT_SPIDER_DP_HEALTH, left);
  return true;
}
