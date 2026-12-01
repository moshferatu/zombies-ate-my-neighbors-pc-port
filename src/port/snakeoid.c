// The Snakeoid's thread -- see port/snakeoid.h.

#include "port/snakeoid.h"

#include "port/begin.h"  // where its thread's last `RTL` goes
#include "port/bossbg.h"  // the upload's four words, and the picture's
#include "port/coverage.h"
#include "port/frontend.h"  // W_FRAME_COUNT
#include "port/rng.h"
#include "port/thread.h"
#include "port/vblank.h"  // the jobs its bite queues

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  SnakeoidWork* k;
} Snakeoid;

// --- Memory -------------------------------------------------------------------

static uint16_t field(const Snakeoid* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(Snakeoid* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word read through the data bank, which is its own: a table of its own,
// a word of a record, or low memory.
static uint16_t data(const Snakeoid* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)SNAKEOID_BANK << 16 | at);
}

// ...and one written, which is always to a record or to low memory.
static void set_data(Snakeoid* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, at, v);
}

static uint16_t record_word(const Snakeoid* s, uint16_t record, uint16_t at) {
  return data(s, (uint16_t)(record + at));
}

static void set_record(Snakeoid* s, uint16_t record, uint16_t at, uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// `DEC` of a word of the direct page.
static uint16_t count_down(Snakeoid* s, uint16_t at) {
  const uint16_t v = (uint16_t)(field(s, at) - 1);
  set_field(s, at, v);
  return v;
}

// --- What the ROM spends, and the flags it leaves -------------------------------
//
// The carry and overflow are kept as the ROM leaves them: a sleep saves them
// on the thread's stack, and a draw adds the carry in. N and Z are set at
// each stop, as the last instruction before it leaves them.

static void spent(Snakeoid* s, SnakeoidRun run) { s->k->runs[run]++; }

// A branch: counted if it is taken.
static bool took(Snakeoid* s, bool taken) {
  if (taken) s->k->taken++;
  return taken;
}

static bool carry(const Snakeoid* s) { return flag(s->c, PORT_P_C); }

// `CMP`: the carry is whether `a` is at least `b`.
static bool at_least(Snakeoid* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a >= b;
}

// `ADC` with the carry as it stands; `CLC : ADC`; `SEC : SBC`.
static uint16_t adc(Snakeoid* s, uint16_t a, uint16_t b) {
  s->k->v_known = true;
  return adc16(s->c, a, b);
}

static uint16_t plus(Snakeoid* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  return adc(s, a, b);
}

static uint16_t less(Snakeoid* s, uint16_t a, uint16_t b) {
  set_c(s->c, true);
  s->k->v_known = true;
  return sbc16(s->c, a, b);
}

// `ASL` and `LSR`, and the carry each leaves.
static uint16_t twice(Snakeoid* s, uint16_t v) {
  set_c(s->c, negative(v));
  return (uint16_t)(v << 1);
}

static uint16_t half(Snakeoid* s, uint16_t v) {
  set_c(s->c, (v & 1u) != 0);
  return (uint16_t)(v >> 1);
}

static uint16_t fours(Snakeoid* s, uint16_t v) { return twice(s, twice(s, v)); }

// `BPL` over `EOR #$FFFF : INC`: how far, either way, with its run.
static uint16_t distance(Snakeoid* s, uint16_t d, SnakeoidRun negate) {
  if (took(s, !negative(d))) return d;
  spent(s, negate);
  return (uint16_t)(0 - d);
}

// `BIT` of a word of the page: N and V from its top bits, Z from what it
// shares with `a`.
static void bit_field(Snakeoid* s, uint16_t at, uint16_t a) {
  PortCpu* c = s->c;
  const uint16_t v = field(s, at);
  c->p = (uint8_t)(c->p & ~(PORT_P_N | PORT_P_Z));
  if (negative(v)) c->p |= PORT_P_N;
  if ((a & v) == 0) c->p |= PORT_P_Z;
  set_v(c, (v & 0x4000u) != 0);
  s->k->v_known = true;
}

static void set_flags(Snakeoid* s, bool n, bool z, bool c) {
  PortCpu* cpu = s->c;
  cpu->p = (uint8_t)(cpu->p & ~(PORT_P_N | PORT_P_Z));
  if (n) cpu->p |= PORT_P_N;
  if (z) cpu->p |= PORT_P_Z;
  set_c(cpu, c);
}

// What a routine called with `PHD` leaves in N and Z when it pulls it.
static void set_flags_pld(Snakeoid* s, bool c) {
  set_flags(s, negative(s->c->d), s->c->d == 0, c);
}

// --- Calls, returns and stops -----------------------------------------------------

// A `JSR` or a `JSL` at `at`, and coming back from one.
static void jsr(Snakeoid* s, uint16_t at) {
  push16(s->w, s->c, (uint16_t)(at + 2));
}

// An `RTS` that is a run of its own...
static void rts(Snakeoid* s) {
  (void)pull16(s->w, s->c);
  spent(s, SNAKEOID_RUN_RTS);
}

// ...or its run's last instruction.
static void back(Snakeoid* s) { (void)pull16(s->w, s->c); }

static void jsl(Snakeoid* s, uint16_t at) {
  push8(s->w, s->c, SNAKEOID_BANK);
  push16(s->w, s->c, (uint16_t)(at + 3));
}

static void rtl(Snakeoid* s) {
  (void)pull16(s->w, s->c);
  (void)pull8(s->w, s->c);
}

static void push(Snakeoid* s, uint16_t v) { push16(s->w, s->c, v); }
static uint16_t pull(Snakeoid* s) { return pull16(s->w, s->c); }

// A stop at `pc`: N and Z as `nz` leaves them. Which registers the routine
// there reads is `stop_reads`'s, below.
static uint32_t stop_nz(Snakeoid* s, uint32_t pc, uint16_t nz) {
  set_nz16(s->c, nz);
  return pc;
}

// ...with A, loaded last: a sleep, a sound, a record freed.
static uint32_t stop_a(Snakeoid* s, uint32_t pc, uint16_t a) {
  s->c->a = a;
  return stop_nz(s, pc, a);
}

// ...with A and Y, Y last: `LDA #pc : LDY #bank`.
static uint32_t stop_ay(Snakeoid* s, uint32_t pc, uint16_t a, uint16_t y) {
  s->c->a = a;
  s->c->y = y;
  return stop_nz(s, pc, y);
}

// --- What it calls ----------------------------------------------------------------

// `JSL rng_next` at `at`, which adds the carry in.
static uint16_t draw(Snakeoid* s, uint16_t at) {
  RngResult r;
  jsl(s, at);
  rng_next(s->w, carry(s), &r);
  rtl(s);
  s->k->draws[r.v]++;
  set_flags(s, r.n, r.z, r.c);
  set_v(s->c, r.v);
  s->k->v_known = true;
  return r.a;
}

// `JSL terrain_footprint_bit12` at `at`: is a point off the ground it keeps
// to?
static bool off_its_ground(Snakeoid* s, uint16_t at, uint16_t x, uint16_t y) {
  TerrainRegs r;
  jsl(s, at);
  terrain_footprint_bit12(s->w, x, y, &r);
  rtl(s);
  s->k->grounds[r.blocked][r.probes]++;
  set_flags_pld(s, r.blocked);
  set_v(s->c, r.v);
  s->k->v_known = true;
  return r.blocked;
}

// `JSL terrain_out_of_bounds` at `at`: is a point past the level's edge?
static bool off_the_level(Snakeoid* s, uint16_t at, uint16_t x, uint16_t y) {
  BoundsRegs r;
  jsl(s, at);
  terrain_out_of_bounds(s->w, x, y, &r);
  rtl(s);
  s->k->edges[r.exit]++;
  set_flags(s, r.n, r.z, r.c);
  return r.c;
}

// `JSL tile_attrs_at_tile` at `at`: what a tile is.
static uint16_t reads_tile(Snakeoid* s, uint16_t at, uint16_t x, uint16_t y) {
  TileAttrsRegs r;
  jsl(s, at);
  tile_attrs_at_tile(s->w, x, y, &r);
  rtl(s);
  s->k->tiles_read++;
  s->k->v_known = false;
  // Its last pull is of the data bank.
  set_flags(s, (s->c->db & 0x80u) != 0, s->c->db == 0, r.c);
  return r.a;
}

// `JSL map_tile_put` at `at`: a tile becomes another.
static void puts_tile(Snakeoid* s, uint16_t at, uint16_t tile, uint16_t x,
                      uint16_t y) {
  SnakeoidWork* k = s->k;
  if (k->churn_count == SNAKEOID_CHURNS) k->churn_count--;
  TilePutRegs* r = &k->churned[k->churn_count++];
  jsl(s, at);
  map_tile_put(s->w, s->rom, tile, x, y, r);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, r->c);
}

// `JSL player_in_range` at `at`: the nearer player within `within` of a
// point, or 0, and how far.
static PlayerPickRegs players_near(Snakeoid* s, uint16_t at, uint16_t within,
                                   uint16_t x, uint16_t y) {
  SnakeoidWork* k = s->k;
  if (k->player_count == SNAKEOID_MAX_PLAYER_ASKS) k->player_count--;
  PlayerPickRegs* r = &k->players[k->player_count++];
  jsl(s, at);
  player_in_range(s->w, within, x, y, r);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, r->c);
  return *r;
}

// `JSL actor_nearest` at `at`: the nearest record to a point, in `who`, and
// how far.
static uint16_t nearest(Snakeoid* s, uint16_t at, uint16_t x, uint16_t y,
                        uint16_t* who) {
  SnakeoidWork* k = s->k;
  if (k->nearest_count == SNAKEOID_MAX_NEAREST) k->nearest_count--;
  ActorNearestWork* work = &k->nearest[k->nearest_count++];
  jsl(s, at);
  uint16_t gap = 0;
  *who = actor_nearest_counted(s->w, x, y, &gap, work);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, false);
  return gap;
}

// --- Who it goes for --------------------------------------------------------------

// Whom it found: the way to a place beside them, who, and how far; or 0 in
// all three.
typedef struct {
  uint16_t way, who, gap;
} Found;

// `$82:9FFB`: the way from where it is to a point. 0 is no way: it is there.
// Each `ADC` takes the carry its `CMP` left: a row for above, one for below.
static uint16_t way_to(Snakeoid* s, uint16_t x, uint16_t y) {
  set_data(s, W_SNAKEOID_TO_X, x);
  set_data(s, W_SNAKEOID_TO_Y, y);
  uint16_t at = 0;
  at_least(s, field(s, SNAKEOID_DP_Y), y);
  spent(s, SNAKEOID_RUN_9FFB);
  if (!took(s, field(s, SNAKEOID_DP_Y) == y)) {
    at = fours(s, adc(s, at, 1));
    spent(s, SNAKEOID_RUN_A00B);
  }
  at_least(s, field(s, SNAKEOID_DP_X), x);
  spent(s, SNAKEOID_RUN_A012);
  if (!took(s, field(s, SNAKEOID_DP_X) == x)) {
    at = adc(s, at, 1);
    spent(s, SNAKEOID_RUN_A019);
  }
  const uint16_t way = bus_r16(s->w, s->rom, SNAKEOID_WAYS + at) & 0x00ffu;
  spent(s, SNAKEOID_RUN_A01E);
  back(s);
  return way;
}

// `$82:9F59`: nobody.
static Found nobody(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_9F59);
  back(s);
  return (Found){0, 0, 0};
}

// `$82:9F36`: it makes for a place beside `who`, by which way they are from
// it.
static Found makes_for(Snakeoid* s, uint16_t who) {
  push(s, who);
  const uint16_t y = record_word(s, who, ACTOR_Y);
  push(s, y);
  const uint16_t x = record_word(s, who, ACTOR_X);
  push(s, x);
  jsr(s, 0x9f40);
  const uint16_t at = fours(s, way_to(s, x, y));
  const uint16_t beside_x = less(s, pull(s), data(s, (uint16_t)(SNAKEOID_BESIDE + at)));
  const uint16_t beside_y =
      less(s, pull(s), data(s, (uint16_t)(SNAKEOID_BESIDE + 2 + at)));
  jsr(s, 0x9f52);
  const uint16_t way = way_to(s, beside_x, beside_y);
  const Found f = {way, pull(s), field(s, SNAKEOID_DP_GAP)};
  spent(s, SNAKEOID_RUN_9F36);
  back(s);
  return f;
}

// `$82:9F1A`: no player is marked. The nearest record, if it is within the
// range and of a kind it eats.
static Found looks_for_prey(Snakeoid* s, uint16_t x, uint16_t y) {
  set_field(s, SNAKEOID_DP_GAP, pull(s));
  uint16_t who;
  const uint16_t gap = nearest(s, 0x9f1d, x, y, &who);
  const bool far = at_least(s, gap, field(s, SNAKEOID_DP_GAP));
  spent(s, SNAKEOID_RUN_9F1A);
  if (took(s, far)) return nobody(s);
  set_field(s, SNAKEOID_DP_GAP, gap);
  const uint16_t kind = record_word(s, who, ACTOR_COLLIDE_ID);
  at_least(s, kind, SNAKEOID_EATS_A);
  spent(s, SNAKEOID_RUN_9F25);
  if (!took(s, kind == SNAKEOID_EATS_A)) {
    at_least(s, kind, SNAKEOID_EATS_B);
    spent(s, SNAKEOID_RUN_9F2F);
    if (!took(s, kind == SNAKEOID_EATS_B)) {
      PORT_COVER(snakeoid_not_prey);
      took(s, true);
      spent(s, SNAKEOID_RUN_9F34);
      return nobody(s);
    }
  }
  PORT_COVER(snakeoid_finds_prey);
  return makes_for(s, who);
}

// `$82:9F91`: one player is marked, and `who` is theirs. Within the range,
// by the sum of how far across and how far down?
static Found looks_for_one_player(Snakeoid* s, uint16_t who) {
  uint16_t across = less(s, field(s, SNAKEOID_DP_TRY_X), record_word(s, who, ACTOR_X));
  spent(s, SNAKEOID_RUN_9F91);
  across = distance(s, across, SNAKEOID_RUN_9F99);
  set_field(s, SNAKEOID_DP_GAP, across);
  uint16_t down = less(s, field(s, SNAKEOID_DP_TRY_Y), record_word(s, who, ACTOR_Y));
  spent(s, SNAKEOID_RUN_9F9D);
  down = distance(s, down, SNAKEOID_RUN_9FA7);
  const uint16_t gap = plus(s, down, field(s, SNAKEOID_DP_GAP));
  set_field(s, SNAKEOID_DP_GAP, gap);
  const bool within = at_least(s, pull(s), gap);
  spent(s, SNAKEOID_RUN_9FAB);
  if (took(s, within)) {
    PORT_COVER(snakeoid_finds_one_player);
    return makes_for(s, who);
  }
  took(s, true);
  spent(s, SNAKEOID_RUN_9FB5);
  return nobody(s);
}

// `$82:9F16`: who is there to go for, within `within` of a point? The
// players a marked side has, by `$1FE...`; with neither marked, prey.
static Found looks_for(Snakeoid* s, uint16_t within, uint16_t x, uint16_t y) {
  push(s, within);
  spent(s, SNAKEOID_RUN_9F16);
  set_field(s, SNAKEOID_DP_TRY_X, x);
  set_field(s, SNAKEOID_DP_TRY_Y, y);
  const uint16_t sides =
      plus(s, data(s, W_SNAKEOID_SIDE_A), data(s, W_SNAKEOID_SIDE_B));
  spent(s, SNAKEOID_RUN_9F5F);
  if (took(s, sides == 0)) return looks_for_prey(s, x, y);
  set_field(s, SNAKEOID_DP_GAP, sides);
  const uint16_t only_b = less(s, sides, data(s, W_SNAKEOID_SIDE_A));
  spent(s, SNAKEOID_RUN_9F6C);
  if (took(s, only_b == 0)) {
    took(s, true);
    spent(s, SNAKEOID_RUN_9F89);
    return looks_for_one_player(s, data(s, W_PLAYER_A_RECORD));
  }
  const uint16_t only_a = less(s, field(s, SNAKEOID_DP_GAP), data(s, W_SNAKEOID_SIDE_B));
  spent(s, SNAKEOID_RUN_9F74);
  if (took(s, only_a == 0)) {
    spent(s, SNAKEOID_RUN_9F8E);
    return looks_for_one_player(s, data(s, W_PLAYER_B_RECORD));
  }
  const PlayerPickRegs r = players_near(s, 0x9f7d, pull(s), x, y);
  spent(s, SNAKEOID_RUN_9F7C);
  if (took(s, r.a == 0)) return nobody(s);
  PORT_COVER(snakeoid_finds_nearer_player);
  set_field(s, SNAKEOID_DP_GAP, r.x);
  took(s, true);
  spent(s, SNAKEOID_RUN_9F84);
  return makes_for(s, r.a);
}

// `$82:A34A`: is anybody beside one of the four places it bites from? Which
// place is left in `$3A`, or what is negative for none.
static uint16_t looks_beside(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_BITE_LAST);
  spent(s, SNAKEOID_RUN_A34A);
  uint16_t place;
  for (;;) {
    const uint16_t at = field(s, SNAKEOID_DP_COUNT);
    const uint16_t x =
        plus(s, data(s, (uint16_t)(SNAKEOID_BITES_FROM + at)), field(s, SNAKEOID_DP_X));
    set_field(s, SNAKEOID_DP_TRY_X, x);
    const uint16_t y =
        plus(s, data(s, (uint16_t)(SNAKEOID_BITES_FROM + 2 + at)), field(s, SNAKEOID_DP_Y));
    set_field(s, SNAKEOID_DP_TRY_Y, y);
    jsr(s, 0xa368);
    const Found f = looks_for(s, SNAKEOID_BESIDE_AT, x, y);
    spent(s, SNAKEOID_RUN_A34F);
    if (took(s, f.way != 0)) {
      set_field(s, SNAKEOID_DP_TARGET, f.who);
      set_field(s, SNAKEOID_DP_SIDE, at);
      spent(s, SNAKEOID_RUN_A37B);
      back(s);
      return at;
    }
    place = less(s, at, 0x0004);
    set_field(s, SNAKEOID_DP_COUNT, place);
    spent(s, SNAKEOID_RUN_A36E);
    if (!took(s, !negative(place))) break;
  }
  set_field(s, SNAKEOID_DP_SIDE, place);
  spent(s, SNAKEOID_RUN_A378);
  back(s);
  return place;
}

// --- Where it can go --------------------------------------------------------------

// One axis of `$82:A088`: may it be at a point? `ground` and `edge` are the
// two runs, and their calls are 4 and 14 bytes in.
static bool may_be_at(Snakeoid* s, uint16_t x, uint16_t y, uint16_t at,
                      SnakeoidRun ground, SnakeoidRun edge) {
  const bool off = off_its_ground(s, (uint16_t)(at + 4), x, y);
  spent(s, ground);
  if (took(s, off)) return false;
  const bool out = off_the_level(s, (uint16_t)(at + 14), x, y);
  spent(s, edge);
  return !took(s, out);
}

// It is at `x` across, or `y` down, and so is its record.
static void moves_across(Snakeoid* s, uint16_t x) {
  set_field(s, SNAKEOID_DP_X, x);
  set_record(s, field(s, SNAKEOID_DP_RECORD), ACTOR_X, x);
}

static void moves_down(Snakeoid* s, uint16_t y) {
  set_field(s, SNAKEOID_DP_Y, y);
  set_record(s, field(s, SNAKEOID_DP_RECORD), ACTOR_Y, y);
}

// `$82:A088`: a step to a point, an axis at a time: across if it may, and
// then down from wherever that left it.
static void steps_to(Snakeoid* s, uint16_t x, uint16_t y) {
  set_field(s, SNAKEOID_DP_TRY_X, x);
  set_field(s, SNAKEOID_DP_TRY_Y, y);
  if (may_be_at(s, x, field(s, SNAKEOID_DP_Y), 0xa08c, SNAKEOID_RUN_A088,
                SNAKEOID_RUN_A096)) {
    moves_across(s, x);
    spent(s, SNAKEOID_RUN_A0A0);
  }
  if (may_be_at(s, field(s, SNAKEOID_DP_X), y, 0xa0a9, SNAKEOID_RUN_A0A9,
                SNAKEOID_RUN_A0B3)) {
    moves_down(s, y);
    spent(s, SNAKEOID_RUN_A0BD);
  }
  rts(s);
}

// `$82:A1AF`: it goes to the point at `$30` and `$32`, if it may be there.
static bool lands(Snakeoid* s) {
  const uint16_t x = field(s, SNAKEOID_DP_TRY_X), y = field(s, SNAKEOID_DP_TRY_Y);
  if (may_be_at(s, x, y, 0xa1af, SNAKEOID_RUN_A1AF, SNAKEOID_RUN_A1B9)) {
    moves_across(s, x);
    moves_down(s, y);
    spent(s, SNAKEOID_RUN_A1C3);
  }
  rts(s);
  return !carry(s);
}

// The runs of a step, which each state has a copy of.
typedef struct {
  SnakeoidRun aims, missed_x, compares_y, missed_y, asks;
  uint16_t call;  // its `JSR $A088`
} StepRuns;

static const StepRuns WANDER_STEP = {SNAKEOID_RUN_A477, SNAKEOID_RUN_A498,
                                     SNAKEOID_RUN_A49A, SNAKEOID_RUN_A4A0,
                                     SNAKEOID_RUN_A4A2, 0xa48d};
static const StepRuns CHASE_STEP = {SNAKEOID_RUN_A4FA, SNAKEOID_RUN_A51B,
                                    SNAKEOID_RUN_A51D, SNAKEOID_RUN_A523,
                                    SNAKEOID_RUN_A525, 0xa510};

// A step its way. True if it was stopped, on either axis.
static bool step_is_stopped(Snakeoid* s, const StepRuns* r) {
  const uint16_t at = twice(s, field(s, SNAKEOID_DP_WAY));
  const uint16_t y =
      plus(s, field(s, SNAKEOID_DP_Y), data(s, (uint16_t)(SNAKEOID_STEPS + 2 + at)));
  set_field(s, SNAKEOID_DP_AIM_Y, y);
  const uint16_t x =
      plus(s, field(s, SNAKEOID_DP_X), data(s, (uint16_t)(SNAKEOID_STEPS + at)));
  set_field(s, SNAKEOID_DP_AIM_X, x);
  jsr(s, r->call);
  steps_to(s, x, y);

  set_field(s, SNAKEOID_DP_GAP, 0);
  at_least(s, field(s, SNAKEOID_DP_X), x);
  spent(s, r->aims);
  if (!took(s, field(s, SNAKEOID_DP_X) == x)) {
    set_field(s, SNAKEOID_DP_GAP, (uint16_t)(field(s, SNAKEOID_DP_GAP) + 1));
    spent(s, r->missed_x);
  }
  at_least(s, field(s, SNAKEOID_DP_Y), y);
  spent(s, r->compares_y);
  if (!took(s, field(s, SNAKEOID_DP_Y) == y)) {
    set_field(s, SNAKEOID_DP_GAP, (uint16_t)(field(s, SNAKEOID_DP_GAP) + 1));
    spent(s, r->missed_y);
  }
  spent(s, r->asks);
  return took(s, field(s, SNAKEOID_DP_GAP) != 0);
}

// `$82:9E57`: the four tiles about it that can be churned are, unless the
// list of tile changes is long already.
static void churns(Snakeoid* s) {
  const bool full = at_least(s, data(s, W_TILE_PUT_BYTES), SNAKEOID_CHURN_LIST_FULL);
  spent(s, SNAKEOID_RUN_9E57);
  if (took(s, full)) {
    PORT_COVER(snakeoid_list_full);
    rts(s);
    return;
  }
  uint16_t tx = field(s, SNAKEOID_DP_X), ty = field(s, SNAKEOID_DP_Y);
  for (int i = 0; i < TILE_ATTRS_PIXEL_SHIFT; i++) tx = half(s, tx);
  set_field(s, SNAKEOID_DP_TRY_X, tx);
  for (int i = 0; i < TILE_ATTRS_PIXEL_SHIFT; i++) ty = half(s, ty);
  set_field(s, SNAKEOID_DP_TRY_Y, ty);
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_CHURN_LAST_ROW);
  spent(s, SNAKEOID_RUN_9E5F);
  uint16_t left;
  do {
    const uint16_t row =
        plus(s, field(s, SNAKEOID_DP_COUNT), field(s, SNAKEOID_DP_GROUND));
    tx = plus(s, data(s, (uint16_t)(SNAKEOID_CHURN + row)), field(s, SNAKEOID_DP_TRY_X));
    set_field(s, SNAKEOID_DP_TRY_X, tx);
    ty = plus(s, data(s, (uint16_t)(SNAKEOID_CHURN + 2 + row)),
              field(s, SNAKEOID_DP_TRY_Y));
    set_field(s, SNAKEOID_DP_TRY_Y, ty);
    const uint16_t attrs = reads_tile(s, 0x9e8c, tx, ty);
    spent(s, SNAKEOID_RUN_9E72);
    if (!took(s, (attrs & SNAKEOID_TILE_SOFT) == 0)) {
      PORT_COVER(snakeoid_churns);
      const uint16_t again =
          plus(s, field(s, SNAKEOID_DP_COUNT), field(s, SNAKEOID_DP_GROUND));
      puts_tile(s, 0x9ea2, data(s, (uint16_t)(SNAKEOID_CHURN + 4 + again)), tx, ty);
      spent(s, SNAKEOID_RUN_9E95);
    }
    left = less(s, field(s, SNAKEOID_DP_COUNT), 0x0008);
    set_field(s, SNAKEOID_DP_COUNT, left);
    spent(s, SNAKEOID_RUN_9EA6);
  } while (took(s, !negative(left)));
  rts(s);
}

// --- What can stop ----------------------------------------------------------------
//
// From here down a routine may stop on a call the harness makes, so each
// hands back the address it stopped on. One that ends in an `RTS` goes on
// with whatever the address it pulls is the return to.

static uint32_t goes_back(Snakeoid* s);
static uint32_t rises_on(Snakeoid* s);
static uint32_t shows_next(Snakeoid* s);
static uint32_t bites_under(Snakeoid* s);
static uint32_t bites_beside(Snakeoid* s);

static uint32_t returns(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_RTS);
  return goes_back(s);
}

// `$82:9DC0`: the piece before, if there is one.
static bool piece_before(Snakeoid* s, uint16_t* at) {
  *at = less(s, *at, SNAKEOID_TRACK_STRIDE);
  spent(s, SNAKEOID_RUN_9DC0);
  return took(s, !negative(*at));
}

// `$82:9DAD`: the pieces of track from `at` down grow a frame older. One in
// eight frames a piece is shown flatter, and at the end it is freed.
static uint32_t ages_pieces(Snakeoid* s, uint16_t at) {
  do {
    const uint16_t piece = field(s, (uint16_t)(SNAKEOID_DP_TRACK + at));
    at_least(s, piece, SNAKEOID_NO_PIECE);
    spent(s, SNAKEOID_RUN_9DAD);
    if (took(s, piece == SNAKEOID_NO_PIECE)) continue;
    const uint16_t age = (uint16_t)(field(s, (uint16_t)(SNAKEOID_DP_TRACK_AGE + at)) - 1);
    set_field(s, (uint16_t)(SNAKEOID_DP_TRACK_AGE + at), age);
    spent(s, SNAKEOID_RUN_9DB4);
    if (took(s, age == 0)) {
      PORT_COVER(snakeoid_piece_goes);
      push(s, at);
      set_field(s, (uint16_t)(SNAKEOID_DP_TRACK + at), SNAKEOID_NO_PIECE);
      spent(s, SNAKEOID_RUN_9DDB);
      return stop_a(s, SNAKEOID_FREE_PC, piece);
    }
    spent(s, SNAKEOID_RUN_9DBB);
    if (took(s, (age & 0x0007u) == 0)) {
      PORT_COVER(snakeoid_piece_flattens);
      const uint16_t look = (uint16_t)(half(s, half(s, age)) - 2);
      set_record(s, piece, ACTOR_META,
                 data(s, (uint16_t)(SNAKEOID_TRACK_PICTURES + look)));
      spent(s, SNAKEOID_RUN_9DC9);
    }
  } while (piece_before(s, &at));
  return returns(s);
}

// `$82:9DA7`.
static uint32_t ages_track(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_9DA7);
  return ages_pieces(s, (SNAKEOID_TRACK_PIECES - 1) * SNAKEOID_TRACK_STRIDE);
}

// `$82:9DE7`: the piece is freed, and the ones before it are seen to.
static uint32_t freed(Snakeoid* s) {
  uint16_t at = pull(s);
  spent(s, SNAKEOID_RUN_9DE7);
  if (piece_before(s, &at)) return ages_pieces(s, at);
  return returns(s);
}

// `$82:9DF7`: every other step, a piece of track where it is, if one of the
// four is not in use.
static uint32_t drops_track(Snakeoid* s) {
  const uint16_t left = count_down(s, SNAKEOID_DP_DROP_IN);
  spent(s, SNAKEOID_RUN_9DF7);
  if (took(s, !negative(left))) return returns(s);
  uint16_t at = (SNAKEOID_TRACK_PIECES - 1) * SNAKEOID_TRACK_STRIDE;
  spent(s, SNAKEOID_RUN_9DFB);
  for (;;) {
    const uint16_t piece = field(s, (uint16_t)(SNAKEOID_DP_TRACK + at));
    at_least(s, piece, SNAKEOID_NO_PIECE);
    spent(s, SNAKEOID_RUN_9DFE);
    if (took(s, piece == SNAKEOID_NO_PIECE)) break;
    at = less(s, at, SNAKEOID_TRACK_STRIDE);
    spent(s, SNAKEOID_RUN_9E05);
    if (!took(s, !negative(at))) {
      PORT_COVER(snakeoid_track_full);
      return returns(s);
    }
  }
  set_field(s, SNAKEOID_DP_DROP_IN, 0x0001);
  push(s, at);
  spent(s, SNAKEOID_RUN_9E0E);
  return stop_nz(s, SNAKEOID_RECORD_PC, 0x0001);
}

// `$82:9E18`: the record in A is the piece. It lies a pixel above where the
// mound is, for 32 frames, and the ground about it is churned.
static uint32_t dropped(Snakeoid* s) {
  PORT_COVER(snakeoid_drops_track);
  const uint16_t piece = s->c->a;
  const uint16_t at = pull(s);
  set_field(s, (uint16_t)(SNAKEOID_DP_TRACK + at), piece);
  set_field(s, (uint16_t)(SNAKEOID_DP_TRACK_AGE + at), SNAKEOID_TRACK_FRAMES);
  set_record(s, piece, ACTOR_X, field(s, SNAKEOID_DP_X));
  set_record(s, piece, ACTOR_Z, 0);
  set_record(s, piece, ACTOR_Y, (uint16_t)(field(s, SNAKEOID_DP_Y) - 1));
  set_record(s, piece, ACTOR_META, SNAKEOID_MOUND_PICTURE);
  set_record(s, piece, ACTOR_META_BANK, SNAKEOID_META_BANK);
  set_record(s, piece, ACTOR_COLLIDE_ID, 0);
  set_record(s, piece, ACTOR_THREAD, data(s, W_SCHED_CUR_TASK));
  set_record(s, piece, ACTOR_FLAGS,
             (uint16_t)(ACTOR_DRAW | record_word(s, piece, ACTOR_FLAGS)));
  jsr(s, 0x9e53);
  spent(s, SNAKEOID_RUN_9E18);
  churns(s);
  return returns(s);
}

// `$82:A1EC`: a tick of the picture it is coming up in.
static uint32_t rises_on(Snakeoid* s) {
  const uint16_t left = (uint16_t)(pull(s) - 1);
  spent(s, SNAKEOID_RUN_A1EC);
  if (took(s, negative(left))) {
    took(s, true);
    spent(s, SNAKEOID_RUN_A1FD);
    return shows_next(s);
  }
  push(s, left);
  spent(s, SNAKEOID_RUN_A1F0);
  return stop_a(s, SNAKEOID_RISE_PC, 0x0001);
}

// `$82:A1D8`: the next of the four pictures it comes up in, and for how
// long; the place in the list and the ticks are kept on the stack.
static uint32_t shows_next(Snakeoid* s) {
  uint16_t at = pull(s);
  const uint16_t picture = data(s, (uint16_t)(SNAKEOID_RISE + at));
  spent(s, SNAKEOID_RUN_A1D8);
  if (took(s, picture == 0)) {
    PORT_COVER(snakeoid_is_up);
    return returns(s);
  }
  set_record(s, field(s, SNAKEOID_DP_RECORD), ACTOR_META, picture);
  at = (uint16_t)(at + 2);
  const uint16_t ticks = data(s, (uint16_t)(SNAKEOID_RISE + at));
  push(s, (uint16_t)(at + 2));
  push(s, ticks);
  spent(s, SNAKEOID_RUN_A1DE);
  return rises_on(s);
}

// `$82:A1D4`: it comes up where it now is.
static uint32_t rises(Snakeoid* s) {
  push(s, 0);
  spent(s, SNAKEOID_RUN_A1D4);
  return shows_next(s);
}

// `$82:A0C7`: a hop. The first place along its way it could be, 8 pixels at
// a time from 24 off, and it comes up there. Carry is left set if there is
// none.
static uint32_t hops(Snakeoid* s) {
  const uint16_t at = twice(s, field(s, SNAKEOID_DP_WAY));
  set_field(s, SNAKEOID_DP_AIM_X, data(s, (uint16_t)(SNAKEOID_HOP_STRIDE + at)));
  set_field(s, SNAKEOID_DP_AIM_Y, data(s, (uint16_t)(SNAKEOID_HOP_STRIDE + 2 + at)));
  set_field(s, SNAKEOID_DP_TRY_X,
            plus(s, field(s, SNAKEOID_DP_X), data(s, (uint16_t)(SNAKEOID_HOP_FROM + at))));
  set_field(s, SNAKEOID_DP_TRY_Y,
            plus(s, field(s, SNAKEOID_DP_Y),
                 data(s, (uint16_t)(SNAKEOID_HOP_FROM + 2 + at))));
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_HOP_TRIES);
  spent(s, SNAKEOID_RUN_A0C7);
  for (;;) {
    const uint16_t x = plus(s, field(s, SNAKEOID_DP_TRY_X), field(s, SNAKEOID_DP_AIM_X));
    set_field(s, SNAKEOID_DP_LANDS_X, x);
    set_field(s, SNAKEOID_DP_TRY_X, x);
    const uint16_t y = plus(s, field(s, SNAKEOID_DP_TRY_Y), field(s, SNAKEOID_DP_AIM_Y));
    set_field(s, SNAKEOID_DP_LANDS_Y, y);
    set_field(s, SNAKEOID_DP_TRY_Y, y);
    jsr(s, 0xa0fe);
    const bool landed = lands(s);
    spent(s, SNAKEOID_RUN_A0EA);
    if (!took(s, !landed)) {
      PORT_COVER(snakeoid_hops);
      jsr(s, 0xa103);
      spent(s, SNAKEOID_RUN_A103);
      return rises(s);
    }
    const uint16_t left = count_down(s, SNAKEOID_DP_COUNT);
    spent(s, SNAKEOID_RUN_A108);
    if (!took(s, !negative(left))) break;
  }
  PORT_COVER(snakeoid_nowhere_to_hop);
  set_c(s->c, true);
  spent(s, SNAKEOID_RUN_A10C);
  return goes_back(s);
}

// A draw of 16 to 47, or of 24 to 55, and that far one side of them or the
// other by its low bit. `bias` is what is added and `at` the `JSL`.
static uint16_t draws_offset(Snakeoid* s, uint16_t at, uint16_t bias,
                             SnakeoidRun run, SnakeoidRun flipped) {
  const uint16_t by = plus(s, draw(s, at) & 0x001fu, bias);
  spent(s, run);
  if (!took(s, (by & 0x0001u) != 0)) return by;
  spent(s, flipped);
  return (uint16_t)(0 - by);
}

// `$82:A156`: it comes up beside a player, one or the other by a draw, if
// that player is about and it may be where the draws put it.
static uint32_t leaps_at_a_player(Snakeoid* s) {
  const uint16_t which = draw(s, 0xa156) & 0x0002u;
  const uint16_t who = data(s, (uint16_t)(W_PLAYER_A_RECORD + which));
  spent(s, SNAKEOID_RUN_A156);
  if (took(s, who == 0)) return returns(s);
  const uint16_t kind = record_word(s, who, ACTOR_COLLIDE_ID);
  at_least(s, kind, SNAKEOID_PLAYER_KIND_A);
  spent(s, SNAKEOID_RUN_A163);
  if (!took(s, kind == SNAKEOID_PLAYER_KIND_A)) {
    at_least(s, kind, SNAKEOID_PLAYER_KIND_B);
    spent(s, SNAKEOID_RUN_A16C);
    if (!took(s, kind == SNAKEOID_PLAYER_KIND_B)) return returns(s);
  }
  const uint16_t dx =
      draws_offset(s, 0xa172, 0x0010, SNAKEOID_RUN_A172, SNAKEOID_RUN_A182);
  set_field(s, SNAKEOID_DP_TRY_X, plus(s, dx, record_word(s, who, ACTOR_X)));
  const uint16_t dy =
      draws_offset(s, 0xa18c, 0x0018, SNAKEOID_RUN_A186, SNAKEOID_RUN_A19C);
  set_field(s, SNAKEOID_DP_TRY_Y, plus(s, dy, record_word(s, who, ACTOR_Y)));
  jsr(s, 0xa1a6);
  const bool landed = lands(s);
  spent(s, SNAKEOID_RUN_A1A0);
  if (took(s, !landed)) return returns(s);
  PORT_COVER(snakeoid_leaps);
  jsr(s, 0xa1ab);
  spent(s, SNAKEOID_RUN_A1AB);
  return rises(s);
}

// `$82:A44B`: it will wander.
static uint32_t will_wander(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_STATE, SNAKEOID_STATE_WANDERING);
  spent(s, SNAKEOID_RUN_A44B);
  return goes_back(s);
}

// `$82:A43D`: one of the eight ways by a draw, and it wanders.
static uint32_t picks_a_way(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_WAY,
            twice(s, (uint16_t)((draw(s, 0xa43d) & 0x0007u) + 1)));
  spent(s, SNAKEOID_RUN_A43D);
  return will_wander(s);
}

// `$82:A418`: a frame nearer its next step, and its track a frame older.
static uint32_t ticks(Snakeoid* s) {
  const uint16_t left = count_down(s, SNAKEOID_DP_PAUSE);
  spent(s, SNAKEOID_RUN_A418);
  if (!took(s, !negative(left))) {
    set_field(s, SNAKEOID_DP_PAUSE, SNAKEOID_STEP_FRAMES);
    spent(s, SNAKEOID_RUN_A41C);
  }
  jsr(s, 0xa421);
  spent(s, SNAKEOID_RUN_A421);
  return ages_track(s);
}

// --- Wandering --------------------------------------------------------------------

// `$82:A451`.
static uint32_t wanders(Snakeoid* s) {
  jsr(s, 0xa451);
  spent(s, SNAKEOID_RUN_A451);
  return ticks(s);
}

// `$82:A454`: anybody within `$B4` and it will chase. Else, on the frame it
// steps, a draw: a leap at a player, or a step.
static uint32_t wanders_on(Snakeoid* s) {
  jsr(s, 0xa45b);
  const Found f = looks_for(s, SNAKEOID_SEES, field(s, SNAKEOID_DP_X),
                            field(s, SNAKEOID_DP_Y));
  spent(s, SNAKEOID_RUN_A454);
  if (took(s, f.way != 0)) {
    PORT_COVER(snakeoid_sees_someone);
    set_field(s, SNAKEOID_DP_TARGET, f.who);
    spent(s, SNAKEOID_RUN_A4B8);
    set_field(s, SNAKEOID_DP_STATE, SNAKEOID_STATE_CHASING);
    spent(s, SNAKEOID_RUN_A4BD);
    return goes_back(s);
  }
  spent(s, SNAKEOID_RUN_A461);
  if (took(s, field(s, SNAKEOID_DP_PAUSE) != 0)) return returns(s);
  const bool steps = at_least(s, draw(s, 0xa465), SNAKEOID_LEAPS_UNDER);
  spent(s, SNAKEOID_RUN_A465);
  if (!took(s, steps)) {
    jsr(s, 0xa46e);
    spent(s, SNAKEOID_RUN_A46E);
    return leaps_at_a_player(s);
  }
  jsr(s, 0xa474);
  spent(s, SNAKEOID_RUN_A474);
  return drops_track(s);
}

// `$82:A477`: the step. Stopped, a draw: a hop, or a new way.
static uint32_t wanders_a_step(Snakeoid* s) {
  if (!step_is_stopped(s, &WANDER_STEP)) {
    PORT_COVER(snakeoid_wanders);
    return returns(s);
  }
  PORT_COVER(snakeoid_wander_stopped);
  const bool turns = at_least(s, draw(s, 0xa4a7), SNAKEOID_HOPS_UNDER);
  spent(s, SNAKEOID_RUN_A4A7);
  if (!took(s, turns)) {
    jsr(s, 0xa4b0);
    spent(s, SNAKEOID_RUN_A4B0);
    return hops(s);
  }
  spent(s, SNAKEOID_RUN_A4B5);
  return picks_a_way(s);
}

// `$82:A4B3`: the hop is over, or there was nowhere to.
static uint32_t wander_hopped(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A4B3);
  if (took(s, !carry(s))) return returns(s);
  spent(s, SNAKEOID_RUN_A4B5);
  return picks_a_way(s);
}

// --- Chasing ----------------------------------------------------------------------

// `$82:A4C3`.
static uint32_t chases(Snakeoid* s) {
  jsr(s, 0xa4c3);
  spent(s, SNAKEOID_RUN_A4C3);
  return ticks(s);
}

// `$82:A4C6`: nobody within `$DC` and it wanders. Within 12 of them, or
// with somebody beside it, it comes up to bite. Else, on the frame it
// steps, a step, and it steps sooner for being near.
static uint32_t chases_on(Snakeoid* s) {
  jsr(s, 0xa4cd);
  const Found f = looks_for(s, SNAKEOID_KEEPS, field(s, SNAKEOID_DP_X),
                            field(s, SNAKEOID_DP_Y));
  at_least(s, f.way, 0);
  spent(s, SNAKEOID_RUN_A4C6);
  if (took(s, f.way == 0)) {
    PORT_COVER(snakeoid_loses_them);
    spent(s, SNAKEOID_RUN_A52F);
    return will_wander(s);
  }
  set_field(s, SNAKEOID_DP_WAY, twice(s, f.way));
  set_field(s, SNAKEOID_DP_TARGET, f.who);
  const bool near = !at_least(s, f.gap, SNAKEOID_BITES_AT);
  spent(s, SNAKEOID_RUN_A4D5);
  if (took(s, near)) {
    PORT_COVER(snakeoid_bites);
    spent(s, SNAKEOID_RUN_A532);
    return bites_under(s);
  }
  push(s, f.gap);
  jsr(s, 0xa4e0);
  const uint16_t side = looks_beside(s);
  const uint16_t gap = pull(s);
  spent(s, SNAKEOID_RUN_A4DF);
  if (took(s, !negative(side))) {
    PORT_COVER(snakeoid_bites_beside);
    spent(s, SNAKEOID_RUN_A535);
    return bites_beside(s);
  }
  const bool hurries = !at_least(s, gap, SNAKEOID_HURRIES_AT);
  spent(s, SNAKEOID_RUN_A4E7);
  if (took(s, hurries)) {
    const uint16_t pause = field(s, SNAKEOID_DP_PAUSE);
    spent(s, SNAKEOID_RUN_A4EC);
    if (!took(s, pause == 0)) {
      PORT_COVER(snakeoid_hurries);
      set_field(s, SNAKEOID_DP_PAUSE, (uint16_t)(pause - 1));
      spent(s, SNAKEOID_RUN_A4F0);
    }
  }
  spent(s, SNAKEOID_RUN_A4F3);
  if (took(s, field(s, SNAKEOID_DP_PAUSE) != 0)) return returns(s);
  jsr(s, 0xa4f7);
  spent(s, SNAKEOID_RUN_A4F7);
  return drops_track(s);
}

// `$82:A4FA`: the step. Stopped, it hops.
static uint32_t chases_a_step(Snakeoid* s) {
  if (!step_is_stopped(s, &CHASE_STEP)) {
    PORT_COVER(snakeoid_chases);
    return returns(s);
  }
  PORT_COVER(snakeoid_chase_stopped);
  jsr(s, 0xa52a);
  spent(s, SNAKEOID_RUN_A52A);
  return hops(s);
}

// `$82:A52D`: the hop is over. With nowhere to hop to, it wanders.
static uint32_t chase_hopped(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A52D);
  if (took(s, !carry(s))) return returns(s);
  spent(s, SNAKEOID_RUN_A52F);
  return will_wander(s);
}

// --- Its bite ------------------------------------------------------------------------
//
// `$82:A538` and `$82:A56E`, from a chase. Stack and all, see the header.

static uint32_t plays(Snakeoid* s, uint16_t script);
static uint32_t lunges(Snakeoid* s, uint16_t script);
static uint32_t goes_under(Snakeoid* s);
static uint32_t clears_track(Snakeoid* s);

// A word written through the data bank where a record of its body would be,
// which is `$FFFF` when it bit from under them: the cartridge takes the low
// byte, and the high byte crosses into the next bank's low WRAM.
static void set_bank_word(Snakeoid* s, uint16_t at, uint16_t v) {
  for (int i = 0; i < 2; i++) {
    const uint32_t a = (((uint32_t)SNAKEOID_BANK << 16) + at + (uint32_t)i);
    if ((a & 0xffffu) < 0x2000u)
      wram_w8(s->w, a & 0xffffu, (uint8_t)(i ? v >> 8 : v));
    else if ((a & 0xffffu) >= 0x8000u)
      s->k->rom_bytes++;
  }
}

// ...and read.
static uint16_t bank_word(Snakeoid* s, uint16_t at) {
  for (int i = 0; i < 2; i++)
    if ((uint16_t)(at + i) >= 0x8000u) s->k->rom_bytes++;
  return data(s, at);
}

// `LDA ($01,S),Y`: a word `at` bytes into the script whose address is on top
// of the stack, in its own bank.
static uint16_t script_word(const Snakeoid* s, uint16_t at) {
  const uint16_t list = wram_r16(s->w, (uint16_t)(s->c->s + 1));
  return data(s, (uint16_t)(list + at));
}

// `JSL vbl_queue_a_remove` at `at`: the job in `slot` taken out. X is the
// slot, A nought, and N and Z the count's.
static void unqueues(Snakeoid* s, uint16_t at, uint16_t slot) {
  PortCpu* c = s->c;
  jsl(s, at);
  vbl_queue_a_remove(s->w, slot);
  rtl(s);
  s->k->unqueued++;
  c->x = slot;
  c->a = 0;
  set_nz16(c, wram_r16(s->w, W_VBL_QUEUE_A_COUNT));
}

// `$82:A214`, by `JSR` at `at`: could it come up at a point?
static bool ground_blocked(Snakeoid* s, uint16_t at, uint16_t x, uint16_t y) {
  TerrainRegs r;
  jsr(s, at);
  terrain_blocked_wide_low_counted(s->w, x, y, &r, &s->k->wide);
  back(s);
  set_flags_pld(s, r.blocked);
  s->k->v_known = false;
  return r.blocked;
}

// `$82:A3BE`: where its plane is drawn, from where it came up.
static void places_plane(Snakeoid* s) {
  set_data(s, W_SNAKEOID_PLANE_X,
           less(s, plus(s, data(s, W_SNAKEOID_PICTURE_X), data(s, W_SNAKEOID_UP_X)),
                data(s, W_SNAKEOID_SPAN_X)));
  set_data(s, W_SNAKEOID_PLANE_Y,
           less(s, plus(s, data(s, W_SNAKEOID_PICTURE_Y), data(s, W_SNAKEOID_UP_Y)),
                data(s, W_SNAKEOID_SPAN_Y)));
  spent(s, SNAKEOID_RUN_A3BE);
  back(s);
}

// --- Its pictures --------------------------------------------------------------------

// `$82:9AD2` and `$82:9AE3`: the plane's place off the picture's, by the way
// it faces, and the picture queued, or queued mirrored.
static uint32_t queues_picture(Snakeoid* s, bool mirrored) {
  set_data(s, W_SNAKEOID_SPAN_X,
           mirrored ? SNAKEOID_SPAN_MIRRORED_X : SNAKEOID_SPAN_PLAIN_X);
  set_data(s, W_SNAKEOID_SPAN_Y, SNAKEOID_SPAN_Y);
  if (mirrored) {
    PORT_COVER(snakeoid_picture_mirrored);
    spent(s, SNAKEOID_RUN_9AE3);
    return stop_nz(s, SNAKEOID_PICTURE_FLIP_PC, SNAKEOID_SPAN_Y);
  }
  PORT_COVER(snakeoid_picture_up);
  spent(s, SNAKEOID_RUN_9AD2);
  return stop_nz(s, SNAKEOID_PICTURE_PC, SNAKEOID_SPAN_Y);
}

// `$82:9AF4`: a picture. Its far address for the upload, in page nought's
// `$28`, and its offset on the plane, mirrored with it.
static uint32_t puts_picture(Snakeoid* s, uint16_t picture) {
  const uint16_t at = fours(s, picture);
  set_data(s, BOSS_BG_DP_SRC, data(s, (uint16_t)(SNAKEOID_PICTURES + at)));
  set_data(s, BOSS_BG_DP_SRC_BANK, data(s, (uint16_t)(SNAKEOID_PICTURES + 2 + at)));
  uint16_t dx = data(s, (uint16_t)(SNAKEOID_PICTURE_AT + at));
  const uint16_t facing = field(s, SNAKEOID_DP_FACING);
  bit_field(s, SNAKEOID_DP_FACING, dx);
  spent(s, SNAKEOID_RUN_9AF4);
  if (!took(s, !negative(facing))) {
    dx = (uint16_t)(0 - dx);
    spent(s, SNAKEOID_RUN_9B0A);
  }
  set_data(s, W_SNAKEOID_PICTURE_X, dx);
  set_data(s, W_SNAKEOID_PICTURE_Y, data(s, (uint16_t)(SNAKEOID_PICTURE_AT + 2 + at)));
  spent(s, SNAKEOID_RUN_9B0E);
  if (!took(s, facing != 0)) {
    jsr(s, 0x9b1b);
    spent(s, SNAKEOID_RUN_9B1B);
    return queues_picture(s, false);
  }
  jsr(s, 0x9b20);
  spent(s, SNAKEOID_RUN_9B20);
  return queues_picture(s, true);
}

// `$82:8113`, by the `JSL` at `at`: the layer blanked, by a job of its own.
static uint32_t blanks(Snakeoid* s, uint16_t at, SnakeoidRun call) {
  PORT_COVER(snakeoid_blanks);
  jsl(s, at);
  spent(s, call);
  set_data(s, W_BOSS_BG_ONE_SRC, SNAKEOID_BLANK_SOURCE);
  set_data(s, W_BOSS_BG_ONE_BANK, SNAKEOID_BLANK_BANK);
  set_data(s, W_BOSS_BG_ONE_VRAM, SNAKEOID_BLANK_VRAM);
  set_data(s, W_BOSS_BG_ONE_BYTES, SNAKEOID_BLANK_BYTES);
  spent(s, SNAKEOID_RUN_8113);
  return stop_ay(s, SNAKEOID_BLANK_QUEUE_PC, BOSS_BG_CLEAR_JOB_PC & 0xffffu,
                 SNAKEOID_BANK);
}

// `$82:A392`: the picture it wants put up, if it is not up and the uploads
// are through.
static uint32_t picks_picture(Snakeoid* s) {
  jsl(s, 0xa392);
  const uint16_t busy = data(s, W_BG_DMA_CURSOR);
  spent(s, SNAKEOID_RUN_80E0);
  rtl(s);
  spent(s, SNAKEOID_RUN_A392);
  if (took(s, busy != 0)) {
    PORT_COVER(snakeoid_uploads_busy);
    return returns(s);
  }
  const uint16_t want = field(s, SNAKEOID_DP_PICTURE);
  at_least(s, want, field(s, SNAKEOID_DP_SHOWN));
  spent(s, SNAKEOID_RUN_A398);
  if (took(s, want == field(s, SNAKEOID_DP_SHOWN))) return returns(s);
  set_field(s, SNAKEOID_DP_SHOWN, want);
  const uint16_t at = twice(s, want);
  spent(s, SNAKEOID_RUN_A39E);
  if (took(s, at == 0)) return blanks(s, 0xa3ab, SNAKEOID_RUN_A3AB);
  const uint16_t picture = data(s, (uint16_t)(SNAKEOID_PICTURE_OF + at));
  jsr(s, 0xa3a7);
  spent(s, SNAKEOID_RUN_A3A4);
  return puts_picture(s, picture);
}

// Its record and its body's first, flashing or not (`ACTOR_ATTR_SET`).
static void flash_records(Snakeoid* s, bool on) {
  const uint16_t record = field(s, SNAKEOID_DP_RECORD);
  const uint16_t flags = data(s, record);
  set_data(s, record, on ? (uint16_t)(flags | ACTOR_ATTR_SET)
                         : (uint16_t)(flags & ~ACTOR_ATTR_SET));
  const uint16_t body = field(s, SNAKEOID_DP_BODY);
  const uint16_t body_flags = bank_word(s, body);
  set_bank_word(s, body, on ? (uint16_t)(body_flags | ACTOR_ATTR_SET)
                            : (uint16_t)(body_flags & ~ACTOR_ATTR_SET));
}

// `$82:A033`: its flash. Two frames after a hit its colours go back, and a
// hit since the last turns them, and both records, to the flash's.
static uint32_t flashes(Snakeoid* s) {
  const uint16_t flash = field(s, SNAKEOID_DP_FLASH);
  spent(s, SNAKEOID_RUN_A033);
  if (took(s, flash == 0)) {
    const uint16_t hit = field(s, SNAKEOID_DP_HIT);
    bit_field(s, SNAKEOID_DP_HIT, 0);
    spent(s, SNAKEOID_RUN_A05C);
    if (took(s, !negative(hit))) return returns(s);
    PORT_COVER(snakeoid_flashes);
    set_field(s, SNAKEOID_DP_HIT, 0);
    set_field(s, SNAKEOID_DP_FLASH, SNAKEOID_FLASH_FRAMES);
    flash_records(s, true);
    spent(s, SNAKEOID_RUN_A060);
    return stop_ay(s, SNAKEOID_FLASH_PC, SNAKEOID_FLASH_COLOURS,
                   SNAKEOID_COLOURS_BANK);
  }
  const uint16_t left = count_down(s, SNAKEOID_DP_FLASH);
  spent(s, SNAKEOID_RUN_A037);
  if (took(s, left != 0)) return returns(s);
  PORT_COVER(snakeoid_unflashes);
  flash_records(s, false);
  spent(s, SNAKEOID_RUN_A03B);
  return stop_ay(s, SNAKEOID_UNFLASH_PC, SNAKEOID_COLOURS, SNAKEOID_COLOURS_BANK);
}

// `$82:A3DB`, by `JSR`: a frame of its picture.
static uint32_t shows(Snakeoid* s) {
  jsr(s, 0xa3db);
  spent(s, SNAKEOID_RUN_A3DB);
  return picks_picture(s);
}

// ...after the picture, its flash.
static uint32_t shows_flash(Snakeoid* s) {
  jsr(s, 0xa3de);
  spent(s, SNAKEOID_RUN_A3DE);
  return flashes(s);
}

// ...and the plane's place, with the `RTS`.
static uint32_t shown(Snakeoid* s) {
  jsr(s, 0xa3e1);
  places_plane(s);
  spent(s, SNAKEOID_RUN_A3E1);
  return goes_back(s);
}

// `$82:A321`, by `JSR`: a box 48 by 56 about a point, to be told.
static uint32_t tells_box(Snakeoid* s, uint16_t x, uint16_t y) {
  const uint16_t left = less(s, x, 0x0018);
  set_data(s, W_SNAKEOID_BOX, left);
  set_data(s, (uint16_t)(W_SNAKEOID_BOX + 2), plus(s, left, 0x0030));
  const uint16_t top = less(s, y, 0x0018);
  set_data(s, (uint16_t)(W_SNAKEOID_BOX + 4), top);
  set_data(s, (uint16_t)(W_SNAKEOID_BOX + 6), plus(s, top, 0x0038));
  set_data(s, (uint16_t)(W_SNAKEOID_BOX + 8), SNAKEOID_BOX_KIND);
  spent(s, SNAKEOID_RUN_A321);
  return stop_a(s, SNAKEOID_TELL_PC, SNAKEOID_BOX_KIND);
}

// --- The two scripts ------------------------------------------------------------------
//
// A script is pairs of words: a picture, and for how many frames. Its
// address is kept on the stack, and under it the frames left of the
// picture shown.

// `$82:9B57`: the next picture of the script, or the script is over.
static uint32_t plays_next(Snakeoid* s) {
  uint16_t at = field(s, SNAKEOID_DP_COUNT);
  uint16_t picture = script_word(s, at);
  spent(s, SNAKEOID_RUN_9B57);
  if (took(s, picture == 0)) {
    pull(s);
    spent(s, SNAKEOID_RUN_9B81);
    return goes_back(s);
  }
  spent(s, SNAKEOID_RUN_9B5D);
  if (!took(s, !negative(picture))) {
    picture = (uint16_t)(picture + 1);
    spent(s, SNAKEOID_RUN_9B5F);
  }
  set_field(s, SNAKEOID_DP_PICTURE, picture);
  at = (uint16_t)(at + 2);
  const uint16_t frames = script_word(s, at);
  set_field(s, SNAKEOID_DP_COUNT, (uint16_t)(at + 2));
  push(s, frames);
  jsr(s, 0x9b6b);
  spent(s, SNAKEOID_RUN_9B60);
  return shows(s);
}

// `$82:9B6E`: a frame less of this picture, and sleep, or the next.
static uint32_t plays_on(Snakeoid* s) {
  const uint16_t left = (uint16_t)(pull(s) - 1);
  spent(s, SNAKEOID_RUN_9B6E);
  if (took(s, negative(left))) {
    took(s, true);
    spent(s, SNAKEOID_RUN_9B7F);
    return plays_next(s);
  }
  push(s, left);
  spent(s, SNAKEOID_RUN_9B72);
  return stop_a(s, SNAKEOID_PLAY_WAIT_PC, 0x0001);
}

// `$82:9B54`, by `JSR`: a script.
static uint32_t plays(Snakeoid* s, uint16_t script) {
  push(s, script);
  set_field(s, SNAKEOID_DP_COUNT, 0);
  spent(s, SNAKEOID_RUN_9B54);
  return plays_next(s);
}

// `$82:9B7A`: a frame of a picture is over.
static uint32_t played(Snakeoid* s) {
  jsr(s, 0x9b7a);
  places_plane(s);
  took(s, true);
  spent(s, SNAKEOID_RUN_9B7A);
  return plays_on(s);
}

// `$82:9B8E`: the next of its lunge's pictures, on its body's first record,
// or the lunge is over and that record shows nothing.
static uint32_t lunges_next(Snakeoid* s) {
  uint16_t at = field(s, SNAKEOID_DP_COUNT);
  const uint16_t picture = script_word(s, at);
  spent(s, SNAKEOID_RUN_9B8E);
  const uint16_t body = field(s, SNAKEOID_DP_BODY);
  if (took(s, picture == 0)) {
    PORT_COVER(snakeoid_lunge_ends);
    pull(s);
    set_record(s, body, ACTOR_META, 0);
    set_record(s, body, ACTOR_META_BANK, 0);
    spent(s, SNAKEOID_RUN_9BD8);
    return goes_back(s);
  }
  set_record(s, body, ACTOR_META, picture);
  at = (uint16_t)(at + 2);
  const uint16_t frames = script_word(s, at);
  set_field(s, SNAKEOID_DP_COUNT, (uint16_t)(at + 2));
  push(s, frames);
  jsr(s, 0x9ba2);
  spent(s, SNAKEOID_RUN_9B94);
  return shows(s);
}

// `$82:9BA5`: a frame less of this one.
static uint32_t lunges_on(Snakeoid* s) {
  const uint16_t left = (uint16_t)(pull(s) - 1);
  spent(s, SNAKEOID_RUN_9BA5);
  if (took(s, negative(left))) {
    took(s, true);
    spent(s, SNAKEOID_RUN_9BD6);
    return lunges_next(s);
  }
  push(s, left);
  spent(s, SNAKEOID_RUN_9BA9);
  return stop_a(s, SNAKEOID_LUNGE_WAIT_PC, 0x0001);
}

// `$82:9B83`, by `JSR`: a lunge.
static uint32_t lunges(Snakeoid* s, uint16_t script) {
  push(s, script);
  set_record(s, field(s, SNAKEOID_DP_BODY), ACTOR_META_BANK, SNAKEOID_META_BANK);
  set_field(s, SNAKEOID_DP_COUNT, 0);
  spent(s, SNAKEOID_RUN_9B83);
  return lunges_next(s);
}

// `$82:9BB1`: a frame of its lunge is over. On a frame whose count has no
// bit of `$2F`, the box at its mouth is told.
static uint32_t lunged(Snakeoid* s) {
  jsr(s, 0x9bb1);
  places_plane(s);
  spent(s, SNAKEOID_RUN_9BB1);
  if (took(s, (data(s, W_FRAME_COUNT) & SNAKEOID_LUNGE_FRAMES) != 0))
    return lunges_on(s);
  PORT_COVER(snakeoid_lunge_tells);
  const uint16_t side = field(s, SNAKEOID_DP_SIDE);
  const uint16_t body = field(s, SNAKEOID_DP_BODY);
  const uint16_t x =
      plus(s, record_word(s, body, ACTOR_X), data(s, (uint16_t)(SNAKEOID_LUNGE_BOX + side)));
  push(s, x);
  const uint16_t y = plus(s, record_word(s, body, ACTOR_Y),
                          data(s, (uint16_t)(SNAKEOID_LUNGE_BOX + 2 + side)));
  pull(s);
  jsr(s, 0x9bd1);
  spent(s, SNAKEOID_RUN_9BBC);
  return tells_box(s, x, y);
}

// --- Coming up ---------------------------------------------------------------------

// `$82:9C56`, by `JSR`: unless it is dying, four records under its mouth
// that hurt, the last first.
static uint32_t hurts(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_9C56);
  if (took(s, field(s, SNAKEOID_DP_DYING) != 0)) {
    PORT_COVER(snakeoid_rises_dying);
    return returns(s);
  }
  set_field(s, SNAKEOID_DP_GAP,
            plus(s, SNAKEOID_HURTS_DOWN, field(s, SNAKEOID_DP_Y)));
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_HURT_LAST);
  spent(s, SNAKEOID_RUN_9C5A);
  return stop_nz(s, SNAKEOID_HURT_RECORD_PC, SNAKEOID_HURT_LAST);
}

// `$82:9C6B`: the record in A is one that hurts.
static uint32_t hurt_made(Snakeoid* s) {
  const uint16_t record = s->c->a;
  const uint16_t at = field(s, SNAKEOID_DP_COUNT);
  set_field(s, (uint16_t)(SNAKEOID_DP_HURTS + at), record);
  set_record(s, record, ACTOR_X,
             plus(s, data(s, (uint16_t)(SNAKEOID_HURTS_X + at)), field(s, SNAKEOID_DP_X)));
  set_record(s, record, ACTOR_Z, 0);
  set_record(s, record, ACTOR_Y, field(s, SNAKEOID_DP_GAP));
  set_record(s, record, ACTOR_META, 0);
  set_record(s, record, ACTOR_META_BANK, 0);
  set_record(s, record, ACTOR_COLLIDE_ID, SNAKEOID_HURT_KIND);
  set_record(s, record, ACTOR_THREAD, data(s, W_SCHED_CUR_TASK));
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) | ACTOR_DRAW));
  const uint16_t next = (uint16_t)(at - 2);
  set_field(s, SNAKEOID_DP_COUNT, next);
  spent(s, SNAKEOID_RUN_9C6B);
  if (took(s, !negative(next))) return stop_nz(s, SNAKEOID_HURT_RECORD_PC, next);
  return returns(s);
}

// `$82:9F0D`: the piece of track before, if there is one.
static bool clears_before(Snakeoid* s, uint16_t* at) {
  *at = less(s, *at, SNAKEOID_TRACK_STRIDE);
  spent(s, SNAKEOID_RUN_9F0D);
  return took(s, !negative(*at));
}

// `$82:9EF9`: each piece of its track from `at` down is freed.
static uint32_t clears_pieces(Snakeoid* s, uint16_t at) {
  do {
    const uint16_t piece = field(s, (uint16_t)(SNAKEOID_DP_TRACK + at));
    at_least(s, piece, SNAKEOID_NO_PIECE);
    spent(s, SNAKEOID_RUN_9EF9);
    if (!took(s, piece == SNAKEOID_NO_PIECE)) {
      PORT_COVER(snakeoid_clears_piece);
      push(s, at);
      spent(s, SNAKEOID_RUN_9F00);
      // N and Z are the `CMP`'s.
      s->c->a = piece;
      return stop_nz(s, SNAKEOID_CLEAR_FREE_PC,
                     (uint16_t)(piece - SNAKEOID_NO_PIECE));
    }
  } while (clears_before(s, &at));
  return returns(s);
}

// `$82:9EF1`, by `JSR`: its track, all four pieces, and a piece due on its
// next step.
static uint32_t clears_track(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_DROP_IN, 0x0001);
  spent(s, SNAKEOID_RUN_9EF1);
  return clears_pieces(s, (SNAKEOID_TRACK_PIECES - 1) * SNAKEOID_TRACK_STRIDE);
}

// `$82:9F05`: a piece is freed, and its place is empty.
static uint32_t cleared(Snakeoid* s) {
  uint16_t at = pull(s);
  set_field(s, (uint16_t)(SNAKEOID_DP_TRACK + at), SNAKEOID_NO_PIECE);
  set_field(s, (uint16_t)(SNAKEOID_DP_TRACK_AGE + at), 0);
  spent(s, SNAKEOID_RUN_9F05);
  if (clears_before(s, &at)) return clears_pieces(s, at);
  return returns(s);
}

// Room in the queue of jobs for one more? Then `job` is queued; else a
// frame's sleep. `queue`, `waits` and `full` are the runs, and the stops.
static uint32_t queues_job(Snakeoid* s, SnakeoidRun test, uint16_t job,
                           SnakeoidRun queue, uint32_t queue_pc,
                           SnakeoidRun wait, uint32_t wait_pc) {
  const bool room = !at_least(s, data(s, W_VBL_QUEUE_A_COUNT), SNAKEOID_QUEUE_ROOM);
  spent(s, test);
  if (took(s, room)) {
    spent(s, queue);
    return stop_ay(s, queue_pc, job, SNAKEOID_BANK);
  }
  spent(s, wait);
  return stop_a(s, wait_pc, 0x0001);
}

// `$82:9C20`: it waits for room in the queue of jobs, then queues the shake.
static uint32_t rise_waits(Snakeoid* s) {
  if (data(s, W_VBL_QUEUE_A_COUNT) >= SNAKEOID_QUEUE_ROOM)
    PORT_COVER(snakeoid_queue_full);
  return queues_job(s, SNAKEOID_RUN_9C20, SNAKEOID_SHAKE_JOB_PC & 0xffffu,
                    SNAKEOID_RUN_9C31, SNAKEOID_RISE_QUEUE_PC,
                    SNAKEOID_RUN_9C28, SNAKEOID_RISE_WAIT_PC);
}

// `$82:9C16`: the four records made. The uploads' queue is emptied, the
// plane placed, and its track cleared.
static uint32_t rise_hurts(Snakeoid* s) {
  jsl(s, 0x9c16);
  set_data(s, W_BG_DMA_CURSOR, 0);
  spent(s, SNAKEOID_RUN_80E4);
  rtl(s);
  jsr(s, 0x9c1a);
  places_plane(s);
  jsr(s, 0x9c1d);
  spent(s, SNAKEOID_RUN_9C16);
  return clears_track(s);
}

// `$82:9C02`, by `JSR`: it comes up.
static uint32_t comes_up(Snakeoid* s) {
  PORT_COVER(snakeoid_comes_up);
  wram_w16(s->w, W_SNAKEOID_UP, 0xffff);
  set_data(s, W_SNAKEOID_UP_X, field(s, SNAKEOID_DP_X));
  set_data(s, W_SNAKEOID_UP_Y, field(s, SNAKEOID_DP_Y));
  jsr(s, 0x9c13);
  spent(s, SNAKEOID_RUN_9C02);
  return hurts(s);
}

// `$82:9C49`: it has come up. The shake is taken out, and the box about it
// told.
static uint32_t has_come_up(Snakeoid* s) {
  unqueues(s, 0x9c4a, pull(s));
  jsr(s, 0x9c52);
  spent(s, SNAKEOID_RUN_9C49);
  return tells_box(s, field(s, SNAKEOID_DP_X), field(s, SNAKEOID_DP_Y));
}

// --- Going under ---------------------------------------------------------------------

// `$82:9D3C`: the record that hurts at `$34`.
static uint32_t frees_hurt(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_9D3C);
  return stop_a(s, SNAKEOID_HURT_FREE_PC,
                field(s, (uint16_t)(SNAKEOID_DP_HURTS + field(s, SNAKEOID_DP_COUNT))));
}

// `$82:9D44`: one freed, and the one before.
static uint32_t hurt_freed(Snakeoid* s) {
  const uint16_t next = (uint16_t)(field(s, SNAKEOID_DP_COUNT) - 2);
  set_field(s, SNAKEOID_DP_COUNT, next);
  spent(s, SNAKEOID_RUN_9D44);
  if (took(s, !negative(next))) return frees_hurt(s);
  return returns(s);
}

// `$82:9CEC`, by `JSR`: it waits for room in the queue, as it did coming up,
// and queues the shake's other copy.
static uint32_t goes_under(Snakeoid* s) {
  if (data(s, W_VBL_QUEUE_A_COUNT) < SNAKEOID_QUEUE_ROOM)
    PORT_COVER(snakeoid_goes_under);
  return queues_job(s, SNAKEOID_RUN_9CEC, SNAKEOID_SINK_JOB_PC & 0xffffu,
                    SNAKEOID_RUN_9CFD, SNAKEOID_SINK_QUEUE_PC,
                    SNAKEOID_RUN_9CF4, SNAKEOID_SINK_WAIT_PC);
}

// `$82:9D0E`: its record no longer flashing, it sinks.
static uint32_t sinks(Snakeoid* s) {
  const uint16_t record = field(s, SNAKEOID_DP_RECORD);
  set_data(s, record, (uint16_t)(data(s, record) & ~ACTOR_ATTR_SET));
  jsr(s, 0x9d1c);
  spent(s, SNAKEOID_RUN_9D0E);
  return plays(s, SNAKEOID_SINKS);
}

// `$82:9D1F`: sunk. The shake is taken out, and a vblank waited for.
static uint32_t has_sunk(Snakeoid* s) {
  unqueues(s, 0x9d20, pull(s));
  spent(s, SNAKEOID_RUN_9D1F);
  return SNAKEOID_SINK_WAI_PC;
}

// `$82:9D25`: it is where it came up, and no Snakeoid is up.
static uint32_t sunk(Snakeoid* s) {
  PORT_COVER(snakeoid_sunk);
  set_field(s, SNAKEOID_DP_X, data(s, W_SNAKEOID_UP_X));
  set_field(s, SNAKEOID_DP_Y, data(s, W_SNAKEOID_UP_Y));
  wram_w16(s->w, W_SNAKEOID_UP, 0);
  spent(s, SNAKEOID_RUN_9D25);
  return goes_back(s);
}

// --- Beside them --------------------------------------------------------------------

// `$82:A6A8`, by `JSR`: four records of its body, the last first.
static uint32_t grows_body(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_BODY_LAST);
  const uint16_t row = plus(s, field(s, SNAKEOID_DP_SIDE), SNAKEOID_BODY_LAST_ROW);
  set_field(s, SNAKEOID_DP_GAP, row);
  spent(s, SNAKEOID_RUN_A6A8);
  return stop_nz(s, SNAKEOID_BODY_RECORD_PC, row);
}

// `$82:A6B9`: the record in A is a piece of its body, by its row of the
// table for the side.
static uint32_t body_made(Snakeoid* s) {
  const uint16_t record = s->c->a;
  set_field(s, (uint16_t)(SNAKEOID_DP_BODY + field(s, SNAKEOID_DP_COUNT)), record);
  set_record(s, record, ACTOR_Z, 0);
  set_record(s, record, ACTOR_META, 0);
  set_record(s, record, ACTOR_META_BANK, 0);
  const uint16_t row = field(s, SNAKEOID_DP_GAP);
  set_record(s, record, ACTOR_X,
             plus(s, data(s, (uint16_t)(SNAKEOID_BODY_AT + row)), field(s, SNAKEOID_DP_X)));
  set_record(s, record, ACTOR_Y,
             plus(s, data(s, (uint16_t)(SNAKEOID_BODY_AT + 2 + row)),
                  field(s, SNAKEOID_DP_Y)));
  set_record(s, record, ACTOR_COLLIDE_ID, SNAKEOID_BODY_KIND);
  set_record(s, record, ACTOR_THREAD, data(s, W_SCHED_CUR_TASK));
  set_record(s, record, ACTOR_ATTR, SNAKEOID_ATTR);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(ACTOR_DRAW | record_word(s, record, ACTOR_FLAGS)));
  set_field(s, SNAKEOID_DP_GAP, less(s, row, SNAKEOID_BODY_ROW));
  const uint16_t next = less(s, field(s, SNAKEOID_DP_COUNT), SNAKEOID_TRACK_STRIDE);
  set_field(s, SNAKEOID_DP_COUNT, next);
  spent(s, SNAKEOID_RUN_A6B9);
  if (took(s, !negative(next))) return stop_nz(s, SNAKEOID_BODY_RECORD_PC, next);
  return returns(s);
}

// `$82:A660`: its body made. Its own record and the body's first take the
// side's place and flags, and its own the side's picture.
static uint32_t body_placed(Snakeoid* s) {
  PORT_COVER(snakeoid_body_made);
  set_field(s, SNAKEOID_DP_COUNT, 0x0001);
  uint16_t record = field(s, SNAKEOID_DP_RECORD);
  set_record(s, record, ACTOR_META,
             data(s, (uint16_t)(SNAKEOID_BODY_FLAGS + 2 + field(s, SNAKEOID_DP_SIDE))));
  set_record(s, record, ACTOR_META_BANK, SNAKEOID_META_BANK);
  spent(s, SNAKEOID_RUN_A660);
  do {
    const uint16_t side = field(s, SNAKEOID_DP_SIDE);
    set_record(s, record, ACTOR_COLLIDE_ID, SNAKEOID_BODY_KIND);
    set_record(s, record, ACTOR_X,
               plus(s, data(s, (uint16_t)(SNAKEOID_BODY_AT + side)), field(s, SNAKEOID_DP_X)));
    set_record(s, record, ACTOR_Y,
               plus(s, data(s, (uint16_t)(SNAKEOID_BODY_AT + 2 + side)),
                    field(s, SNAKEOID_DP_Y)));
    set_record(s, record, ACTOR_FLAGS,
               (uint16_t)(record_word(s, record, ACTOR_FLAGS) & SNAKEOID_BODY_CLEARS));
    set_record(s, record, ACTOR_FLAGS,
               (uint16_t)(data(s, (uint16_t)(SNAKEOID_BODY_FLAGS + side)) |
                          record_word(s, record, ACTOR_FLAGS)));
    record = field(s, SNAKEOID_DP_BODY);
    spent(s, SNAKEOID_RUN_A675);
  } while (took(s, !negative(count_down(s, SNAKEOID_DP_COUNT))));
  return returns(s);
}

// A frame of its mouth working: every eighth, the other of its two
// pictures. `low` is from below, where `$3E` follows the picture.
static uint32_t strikes(Snakeoid* s, bool low) {
  spent(s, low ? SNAKEOID_RUN_A5BC : SNAKEOID_RUN_A615);
  if (!took(s, (field(s, SNAKEOID_DP_COUNT) & 0x0007u) != 0)) {
    const uint16_t first = low ? SNAKEOID_STRIKE_LOW_A : SNAKEOID_STRIKE_HIGH_A;
    const uint16_t record = field(s, SNAKEOID_DP_RECORD);
    const uint16_t shown = record_word(s, record, ACTOR_META);
    at_least(s, shown, first);
    spent(s, low ? SNAKEOID_RUN_A5C3 : SNAKEOID_RUN_A61C);
    uint16_t picture;
    if (!took(s, shown == first)) {
      if (low) set_field(s, SNAKEOID_DP_PICTURE, SNAKEOID_STRIKE_LOW_PICTURE);
      picture = first;
      took(s, true);
      spent(s, low ? SNAKEOID_RUN_A5CD : SNAKEOID_RUN_A626);
    } else if (low) {
      set_field(s, SNAKEOID_DP_PICTURE, SNAKEOID_STRIKE_LOW_PICTURE + 1);
      picture = SNAKEOID_STRIKE_LOW_B;
      spent(s, SNAKEOID_RUN_A5D9);
    } else {
      picture = SNAKEOID_STRIKE_HIGH_B;
      spent(s, SNAKEOID_RUN_A62B);
    }
    set_record(s, record, ACTOR_META, picture);
    spent(s, low ? SNAKEOID_RUN_A5E1 : SNAKEOID_RUN_A630);
  }
  jsr(s, low ? 0xa5e4 : 0xa633);
  spent(s, low ? SNAKEOID_RUN_A5E4 : SNAKEOID_RUN_A633);
  return shows(s);
}

// `$82:A5B2` and `$82:A60B`, by `JSR`: 80 frames of its mouth working.
static uint32_t starts_strike(Snakeoid* s, bool low) {
  PORT_COVER_IF(low, snakeoid_strikes_low, snakeoid_strikes_high);
  set_field(s, SNAKEOID_DP_PICTURE,
            low ? SNAKEOID_STRIKE_LOW_PICTURE : SNAKEOID_STRIKE_HIGH_PICTURE);
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_STRIKE_FRAMES);
  spent(s, low ? SNAKEOID_RUN_A5B2 : SNAKEOID_RUN_A60B);
  return strikes(s, low);
}

// `$82:A5E7` and `$82:A636`: the picture is up. By a draw, on the second
// of its two pictures, its mouth stops working early. Then sleep a frame.
static uint32_t struck(Snakeoid* s, bool low) {
  const bool goes_on = at_least(s, draw(s, low ? 0xa5e7 : 0xa636),
                                SNAKEOID_STRIKE_ENDS_UNDER);
  spent(s, low ? SNAKEOID_RUN_A5E7 : SNAKEOID_RUN_A636);
  if (!took(s, goes_on)) {
    // From below it stops on the first picture; from above, on the second.
    bool on_it;
    if (low) {
      on_it = field(s, SNAKEOID_DP_PICTURE) == SNAKEOID_STRIKE_LOW_PICTURE;
      at_least(s, field(s, SNAKEOID_DP_PICTURE), SNAKEOID_STRIKE_LOW_PICTURE);
    } else {
      const uint16_t shown = record_word(s, field(s, SNAKEOID_DP_RECORD), ACTOR_META);
      on_it = shown == SNAKEOID_STRIKE_HIGH_B;
      at_least(s, shown, SNAKEOID_STRIKE_HIGH_B);
    }
    spent(s, low ? SNAKEOID_RUN_A5F0 : SNAKEOID_RUN_A63F);
    if (!took(s, !on_it)) {
      PORT_COVER(snakeoid_strike_ends);
      set_field(s, SNAKEOID_DP_COUNT, 0);
      spent(s, low ? SNAKEOID_RUN_A5F7 : SNAKEOID_RUN_A649);
    }
  }
  spent(s, low ? SNAKEOID_RUN_A5F9 : SNAKEOID_RUN_A64B);
  return stop_a(s, low ? SNAKEOID_STRIKE_LOW_WAIT_PC : SNAKEOID_STRIKE_HIGH_WAIT_PC,
                0x0001);
}

// `$82:A600` and `$82:A652`: a frame is over. Another, or its lunge.
static uint32_t strike_ticked(Snakeoid* s, bool low) {
  const uint16_t left = count_down(s, SNAKEOID_DP_COUNT);
  spent(s, low ? SNAKEOID_RUN_A600 : SNAKEOID_RUN_A652);
  if (took(s, !negative(left))) return strikes(s, low);
  jsr(s, low ? 0xa607 : 0xa659);
  spent(s, low ? SNAKEOID_RUN_A604 : SNAKEOID_RUN_A656);
  return lunges(s, low ? SNAKEOID_LUNGES_LOW : SNAKEOID_LUNGES_HIGH);
}

static uint32_t struck_low(Snakeoid* s) { return strike_ticked(s, true); }
static uint32_t struck_high(Snakeoid* s) { return strike_ticked(s, false); }

// `$82:A709`, by `JSR`: a mound again, where it is.
static void settles(Snakeoid* s) {
  const uint16_t record = field(s, SNAKEOID_DP_RECORD);
  set_record(s, record, ACTOR_META, SNAKEOID_MOUND_PICTURE);
  set_record(s, record, ACTOR_META_BANK, SNAKEOID_META_BANK);
  set_record(s, record, ACTOR_COLLIDE_ID, 0);
  set_record(s, record, ACTOR_X, field(s, SNAKEOID_DP_X));
  set_record(s, record, ACTOR_Y, field(s, SNAKEOID_DP_Y));
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) & ~ACTOR_SORT_FIRST));
  spent(s, SNAKEOID_RUN_A709);
  back(s);
}

// `$82:A59F`: its mouth has done. A mound again, and it goes under.
static uint32_t has_struck(Snakeoid* s) {
  jsr(s, 0xa59f);
  settles(s);
  jsr(s, 0xa5a2);
  spent(s, SNAKEOID_RUN_A59F);
  return goes_under(s);
}

// `$82:A590`: its body made, its mouth works by the side it bites from.
static uint32_t strikes_by_side(Snakeoid* s) {
  const bool from_below = at_least(s, field(s, SNAKEOID_DP_SIDE), SNAKEOID_SIDE_LOW);
  spent(s, SNAKEOID_RUN_A590);
  if (!took(s, !from_below)) {
    jsr(s, 0xa597);
    spent(s, SNAKEOID_RUN_A597);
    return starts_strike(s, true);
  }
  jsr(s, 0xa59c);
  spent(s, SNAKEOID_RUN_A59C);
  return starts_strike(s, false);
}

// --- The bite ----------------------------------------------------------------------

// Where it may not come up: a draw, and a leap at a player under 35.
static uint32_t cannot_bite(Snakeoid* s, uint16_t at, SnakeoidRun run,
                            SnakeoidRun jump) {
  PORT_COVER(snakeoid_cannot_bite);
  const bool stays = at_least(s, draw(s, at), SNAKEOID_BITE_LEAPS_UNDER);
  spent(s, run);
  if (took(s, stays)) return returns(s);
  spent(s, jump);
  return leaps_at_a_player(s);
}

// It turns to face who it bites: `$44` negative if they are not to its
// left, and then its pictures are mirrored.
static void faces_them(Snakeoid* s, SnakeoidRun run, SnakeoidRun turned) {
  set_field(s, SNAKEOID_DP_FACING, 0);
  const bool right = at_least(
      s, record_word(s, field(s, SNAKEOID_DP_TARGET), ACTOR_X), field(s, SNAKEOID_DP_X));
  spent(s, run);
  if (!took(s, !right)) {
    count_down(s, SNAKEOID_DP_FACING);
    spent(s, turned);
  }
}

// `$82:A538`: under them.
static uint32_t bites_under(Snakeoid* s) {
  const bool blocked =
      ground_blocked(s, 0xa53c, field(s, SNAKEOID_DP_X), field(s, SNAKEOID_DP_Y));
  spent(s, SNAKEOID_RUN_A538);
  if (took(s, blocked))
    return cannot_bite(s, 0xa562, SNAKEOID_RUN_A562, SNAKEOID_RUN_A56B);
  spent(s, SNAKEOID_RUN_A541);
  if (took(s, wram_r16(s->w, W_SNAKEOID_UP) != 0))
    return cannot_bite(s, 0xa562, SNAKEOID_RUN_A562, SNAKEOID_RUN_A56B);
  faces_them(s, SNAKEOID_RUN_A547, SNAKEOID_RUN_A552);
  jsr(s, 0xa554);
  spent(s, SNAKEOID_RUN_A554);
  return comes_up(s);
}

// `$82:A56E`: beside them.
static uint32_t bites_beside(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A56E);
  if (took(s, wram_r16(s->w, W_SNAKEOID_UP) != 0))
    return cannot_bite(s, 0xa5a6, SNAKEOID_RUN_A5A6, SNAKEOID_RUN_A5AF);
  const bool blocked =
      ground_blocked(s, 0xa578, field(s, SNAKEOID_DP_X), field(s, SNAKEOID_DP_Y));
  spent(s, SNAKEOID_RUN_A574);
  if (took(s, blocked))
    return cannot_bite(s, 0xa5a6, SNAKEOID_RUN_A5A6, SNAKEOID_RUN_A5AF);
  faces_them(s, SNAKEOID_RUN_A57D, SNAKEOID_RUN_A588);
  jsr(s, 0xa58a);
  spent(s, SNAKEOID_RUN_A58A);
  return comes_up(s);
}

// What an `RTS` of its bite goes on with, by the address it pulls, or 0 for
// one that is not its bite's.
static uint32_t bite_goes_back(Snakeoid* s, uint16_t pulled) {
  switch (pulled) {
    case SNAKEOID_RET_UNDER_RISES:
      spent(s, SNAKEOID_RUN_A557);
      return stop_a(s, SNAKEOID_BITE_WAIT_PC, SNAKEOID_BITE_WAIT);
    case SNAKEOID_RET_UNDER_SINKS:
    case SNAKEOID_RET_BESIDE_SINKS:
    case SNAKEOID_RET_RISE_TELLS:
    case SNAKEOID_RET_PUTS:
    case SNAKEOID_RET_PICTURE_FLIP:
    case SNAKEOID_RET_LOW_LUNGES:
    case SNAKEOID_RET_HIGH_LUNGES:
      return returns(s);
    case SNAKEOID_RET_BESIDE_RISES:
      jsr(s, 0xa58d);
      jsr(s, 0xa65d);
      spent(s, SNAKEOID_RUN_A58D);
      spent(s, SNAKEOID_RUN_A65D);
      return grows_body(s);
    case SNAKEOID_RET_BODY_MADE:
      return body_placed(s);
    case SNAKEOID_RET_BODY:
      return strikes_by_side(s);
    case SNAKEOID_RET_STRIKE_LOW:
      took(s, true);
      spent(s, SNAKEOID_RUN_A59A);
      return has_struck(s);
    case SNAKEOID_RET_STRIKE_HIGH:
      return has_struck(s);
    case SNAKEOID_RET_HURTS:
      return rise_hurts(s);
    case SNAKEOID_RET_RISE_CLEARS:
      return rise_waits(s);
    case SNAKEOID_RET_RISE_PLAYS:
      return has_come_up(s);
    case SNAKEOID_RET_SINK_FREES:
      jsr(s, 0x9d0b);
      spent(s, SNAKEOID_RUN_9D0B);
      return clears_track(s);
    case SNAKEOID_RET_SINK_CLEARS:
      return sinks(s);
    case SNAKEOID_RET_SINK_PLAYS:
      return has_sunk(s);
    case SNAKEOID_RET_LOW_SHOWS:
      return struck(s, true);
    case SNAKEOID_RET_HIGH_SHOWS:
      return struck(s, false);
    case SNAKEOID_RET_PLAY_SHOWS:
      return plays_on(s);
    case SNAKEOID_RET_LUNGE_SHOWS:
      return lunges_on(s);
    case SNAKEOID_RET_LUNGE_TELLS:
      took(s, true);
      spent(s, SNAKEOID_RUN_9BD4);
      return lunges_on(s);
    case SNAKEOID_RET_PICKS:
      return shows_flash(s);
    case SNAKEOID_RET_FLASHES:
      return shown(s);
    case SNAKEOID_RET_PICTURE:
      took(s, true);
      spent(s, SNAKEOID_RUN_9B1E);
      return returns(s);
  }
  return 0;
}

static uint32_t dies_waits(Snakeoid* s);
static uint32_t dies_up(Snakeoid* s);

// ...and of its death.
static uint32_t death_goes_back(Snakeoid* s, uint16_t pulled) {
  switch (pulled) {
    case SNAKEOID_RET_DIES_CLEARS:
      return dies_waits(s);
    case SNAKEOID_RET_DIES_RISES:
      return dies_up(s);
  }
  return 0;
}

// --- Where a stretch of its bite begins ----------------------------------------------

// `$82:9C2F` and `$82:9CFB`: a tick of waiting for room in the queue.
static uint32_t rise_waited(Snakeoid* s) {
  took(s, true);
  spent(s, SNAKEOID_RUN_9C2F);
  return rise_waits(s);
}

static uint32_t sink_waited(Snakeoid* s) {
  took(s, true);
  spent(s, SNAKEOID_RUN_9CFB);
  return goes_under(s);
}

// `$82:9C3B`: the shake queued, its slot (in X) kept, and its cry.
static uint32_t rise_queued(Snakeoid* s) {
  push(s, s->c->x);
  spent(s, SNAKEOID_RUN_9C3B);
  return stop_a(s, SNAKEOID_CRY_PC, SNAKEOID_CRY_SFX);
}

// `$82:9C43`: the pictures it comes up by.
static uint32_t cried(Snakeoid* s) {
  jsr(s, 0x9c46);
  spent(s, SNAKEOID_RUN_9C43);
  return plays(s, SNAKEOID_RISES);
}

// `$82:9D07`: the shake queued for its going under, its slot (in X) kept,
// and its four records freed.
static uint32_t sink_queued(Snakeoid* s) {
  push(s, s->c->x);
  jsr(s, 0x9d08);
  spent(s, SNAKEOID_RUN_9D07);
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_HURT_LAST);
  spent(s, SNAKEOID_RUN_9D37);
  return frees_hurt(s);
}

// `$82:A55E`: its six frames under them are over.
static uint32_t bitten(Snakeoid* s) {
  jsr(s, 0xa55e);
  spent(s, SNAKEOID_RUN_A55E);
  return goes_under(s);
}

static uint32_t dies_blanked(Snakeoid* s);

// `$82:8135`: the blanking job queued, and back by `RTL`: to its picture's
// `RTS`, or on in its death.
static uint32_t blank_queued(Snakeoid* s) {
  const uint16_t pulled = pull(s);
  (void)pull8(s->w, s->c);
  spent(s, SNAKEOID_RUN_8135);
  if (pulled == SNAKEOID_RET_DIES_BLANKS) return dies_blanked(s);
  return returns(s);
}

// --- Its death --------------------------------------------------------------

// `$82:A901`: a frame's sleep.
static uint32_t dies_waits(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A901);
  return stop_a(s, SNAKEOID_DIES_WAIT_PC, 0x0001);
}

// `$82:A8FE`: its worth paid, and its track cleared.
static uint32_t dies_scored(Snakeoid* s) {
  jsr(s, 0xa8fe);
  spent(s, SNAKEOID_RUN_A8FE);
  return clears_track(s);
}

// `$82:A908`: it comes up when no other Snakeoid is.
static uint32_t dies_waited(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A908);
  if (took(s, wram_r16(s->w, W_SNAKEOID_UP) != 0)) {
    PORT_COVER(snakeoid_dies_waits);
    return dies_waits(s);
  }
  jsr(s, 0xa90e);
  spent(s, SNAKEOID_RUN_A90E);
  return comes_up(s);
}

// `$82:A911`: up, and four ticks' sleep.
static uint32_t dies_up(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A911);
  return stop_a(s, SNAKEOID_DIES_UP_WAIT_PC, SNAKEOID_DEATH_TICK);
}

// `$82:A924`: a tick of its death.
static uint32_t dies_ticks(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A924);
  return stop_a(s, SNAKEOID_DIES_TICK_PC, SNAKEOID_DEATH_TICK);
}

// `$82:A918`: no mosaic yet, and twenty ticks to go.
static uint32_t dies_counted(Snakeoid* s) {
  PORT_COVER(snakeoid_dies_up);
  wram_w16(s->w, W_MOSAIC_SIZE, 0);
  set_field(s, SNAKEOID_DP_COUNT, SNAKEOID_DEATH_TICKS);
  spent(s, SNAKEOID_RUN_A918);
  return dies_ticks(s);
}

// `$82:A98B`: its own colours again.
static uint32_t dies_unflashes(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A98B);
  return stop_ay(s, SNAKEOID_DIES_UNFLASH_PC, SNAKEOID_COLOURS,
                 SNAKEOID_COLOURS_BANK);
}

// `$82:A956`: on an even tick a piece of it bursts off, from the place the
// table has for that tick; on an odd one its colours come back.
static uint32_t dies_bursts(Snakeoid* s) {
  const uint16_t tick = field(s, SNAKEOID_DP_COUNT) & 0x000fu;
  spent(s, SNAKEOID_RUN_A956);
  if (took(s, (tick & 0x0001u) != 0)) {
    PORT_COVER(snakeoid_dies_unflashes);
    return dies_unflashes(s);
  }
  PORT_COVER(snakeoid_dies_bursts);
  const uint16_t at = fours(s, tick);
  set_field(s, SNAKEOID_DP_PLACE_X,
            plus(s, data(s, (uint16_t)(SNAKEOID_BURSTS + at)), field(s, SNAKEOID_DP_X)));
  set_field(s, SNAKEOID_DP_PLACE_Y,
            plus(s, data(s, (uint16_t)(SNAKEOID_BURSTS + 2 + at)),
                 field(s, SNAKEOID_DP_Y)));
  spent(s, SNAKEOID_RUN_A960);
  return stop_ay(s, SNAKEOID_DIES_SPAWN_PC, SNAKEOID_PIECE, SNAKEOID_PIECE_BANK);
}

// `$82:A932`: the mosaic's job queued when the queue has room, or a frame's
// sleep.
static uint32_t dies_makes_room(Snakeoid* s) {
  if (data(s, W_VBL_QUEUE_A_COUNT) >= SNAKEOID_QUEUE_ROOM)
    PORT_COVER(snakeoid_dies_queue_full);
  return queues_job(s, SNAKEOID_RUN_A932, SNAKEOID_MOSAIC_JOB_PC & 0xffffu,
                    SNAKEOID_RUN_A943, SNAKEOID_DIES_MOSAIC_QUEUE_PC,
                    SNAKEOID_RUN_A93A, SNAKEOID_DIES_ROOM_WAIT_PC);
}

// `$82:A92B`: a tick over. From the fifth on, the mosaic grows first.
static uint32_t dies_ticked(Snakeoid* s) {
  const bool early =
      at_least(s, field(s, SNAKEOID_DP_COUNT), SNAKEOID_DEATH_MOSAIC_UNDER);
  spent(s, SNAKEOID_RUN_A92B);
  if (took(s, early)) return dies_bursts(s);
  PORT_COVER(snakeoid_dies_mosaic);
  return dies_makes_room(s);
}

// `$82:A941`.
static uint32_t dies_room_waited(Snakeoid* s) {
  took(s, true);
  spent(s, SNAKEOID_RUN_A941);
  return dies_makes_room(s);
}

// `$82:A94D`: the mosaic a step coarser.
static uint32_t dies_mosaic_queued(Snakeoid* s) {
  wram_w16(s->w, W_MOSAIC_SIZE, (uint16_t)(wram_r16(s->w, W_MOSAIC_SIZE) + 1));
  spent(s, SNAKEOID_RUN_A94D);
  return dies_bursts(s);
}

// `$82:A97D`: a piece begun, and its colours flash.
static uint32_t dies_burst(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A97D);
  return stop_ay(s, SNAKEOID_DIES_FLASH_PC, SNAKEOID_DEATH_COLOURS,
                 SNAKEOID_DEATH_COLOURS_BANK);
}

// `$82:A987`: a tick less, which from an even one is never the last.
static uint32_t dies_flashed(Snakeoid* s) {
  const uint16_t left = count_down(s, SNAKEOID_DP_COUNT);
  spent(s, SNAKEOID_RUN_A987);
  if (took(s, left != 0)) return dies_ticks(s);
  return dies_unflashes(s);
}

// `$82:A995`: a tick less, and after the last its layer blanked.
static uint32_t dies_unflashed(Snakeoid* s) {
  const uint16_t left = count_down(s, SNAKEOID_DP_COUNT);
  spent(s, SNAKEOID_RUN_A995);
  if (took(s, left != 0)) return dies_ticks(s);
  return blanks(s, 0xa999, SNAKEOID_RUN_A999);
}

// `$82:A99D`: the mosaic's end queued.
static uint32_t dies_blanked(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A99D);
  return stop_ay(s, SNAKEOID_DIES_END_QUEUE_PC,
                 SNAKEOID_MOSAIC_OFF_JOB_PC & 0xffffu, SNAKEOID_BANK);
}

// `$82:A9A7`: its record freed.
static uint32_t dies_ended(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A9A7);
  return stop_a(s, SNAKEOID_DIES_FREE_PC, field(s, SNAKEOID_DP_RECORD));
}

// `$82:A9AD`: what it leaves, put down a little above where it was.
static uint32_t dies_freed(Snakeoid* s) {
  s->c->x = field(s, SNAKEOID_DP_X);
  s->c->y = less(s, field(s, SNAKEOID_DP_Y), SNAKEOID_LEAVES_UP);
  spent(s, SNAKEOID_RUN_A9AD);
  return stop_a(s, SNAKEOID_DIES_LEAVE_PC, SNAKEOID_LEAVES);
}

// `$82:A9BD`: none up, its weight off the level's load, and its thread's
// `RTL`, to `thread_exit`, with X and Y as `object_put_back` left them. A
// load that would go below nothing stops the ROM on a branch to itself,
// which the guard leaves to the ROM.
static uint32_t dies_left(Snakeoid* s) {
  PORT_COVER(snakeoid_died);
  wram_w16(s->w, W_SNAKEOID_UP, 0);
  const uint16_t load = less(s, data(s, W_SPAWN_LOAD), SNAKEOID_LOAD);
  set_data(s, W_SPAWN_LOAD, load);
  spent(s, SNAKEOID_RUN_A9BD);
  rtl(s);
  spent(s, SNAKEOID_RUN_A9D0);
  return stop_a(s, RECORD_END_EXITED_PC, load);
}

// --- Its thread -------------------------------------------------------------

// `$82:A425`: it waits for a player within `$DC`, asking every four ticks.
static uint32_t waits(Snakeoid* s) {
  const PlayerPickRegs r = players_near(s, 0xa42c, SNAKEOID_WAKES_AT,
                                        field(s, SNAKEOID_DP_X),
                                        field(s, SNAKEOID_DP_Y));
  spent(s, SNAKEOID_RUN_A425);
  if (took(s, r.a != 0)) {
    PORT_COVER(snakeoid_wakes);
    return returns(s);
  }
  spent(s, SNAKEOID_RUN_A433);
  return stop_a(s, SNAKEOID_WAIT_PC, 0x0004);
}

// `$82:A8DE`: a frame. Nothing has hit it yet, and its state's own routine
// is gone to by an `RTS`, so the address before it is pushed, and pulled.
static uint32_t takes_its_turn(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_HIT_BY, 0);
  push(s, SNAKEOID_RET_STATE);
  push(s, (uint16_t)(field(s, SNAKEOID_DP_STATE) - 1));
  spent(s, SNAKEOID_RUN_A8DE);
  if ((uint16_t)(pull(s) + 1) == SNAKEOID_STATE_WANDERING) return wanders(s);
  return chases(s);
}

// `$82:A8EF`: is it dying?
static uint32_t wakes(Snakeoid* s) {
  const uint16_t dying = field(s, SNAKEOID_DP_DYING);
  spent(s, SNAKEOID_RUN_A8EF);
  if (took(s, dying == 0)) return takes_its_turn(s);
  PORT_COVER(snakeoid_dies);
  return stop_a(s, SNAKEOID_DIES_PC, dying);
}

// `$82:A43A`: a sleep of its wait is over.
static uint32_t waited(Snakeoid* s) {
  took(s, true);
  spent(s, SNAKEOID_RUN_A43A);
  return waits(s);
}

// What an `RTS` goes on with, by the address it pulls.
static uint32_t goes_back(Snakeoid* s) {
  const uint16_t pulled = pull(s);
  switch (pulled) {
    case SNAKEOID_RET_READY:
      jsr(s, 0xa8d8);
      spent(s, SNAKEOID_RUN_A8D8);
      return waits(s);
    case SNAKEOID_RET_WAIT:
      jsr(s, 0xa8db);
      spent(s, SNAKEOID_RUN_A8DB);
      return picks_a_way(s);
    case SNAKEOID_RET_WAY:
      return takes_its_turn(s);
    case SNAKEOID_RET_STATE:
      spent(s, SNAKEOID_RUN_A8E8);
      return stop_a(s, SNAKEOID_SLEEP_PC, 0x0001);
    case SNAKEOID_RET_AGED:
      return returns(s);
    case SNAKEOID_RET_AGED_RISING:
      took(s, true);
      spent(s, SNAKEOID_RUN_A1FB);
      return rises_on(s);
    case SNAKEOID_RET_TICK_WANDER:
      return wanders_on(s);
    case SNAKEOID_RET_TICK_CHASE:
      return chases_on(s);
    case SNAKEOID_RET_DROP_WANDER:
      return wanders_a_step(s);
    case SNAKEOID_RET_DROP_CHASE:
      return chases_a_step(s);
    case SNAKEOID_RET_RISE_HOP:
      set_c(s->c, false);
      spent(s, SNAKEOID_RUN_A106);
      return goes_back(s);
    case SNAKEOID_RET_RISE_LEAP:
      return returns(s);
    case SNAKEOID_RET_HOP_WANDER:
      return wander_hopped(s);
    case SNAKEOID_RET_HOP_CHASE:
      return chase_hopped(s);
    case SNAKEOID_RET_LEAP:
      spent(s, SNAKEOID_RUN_A471);
      return picks_a_way(s);
  }
  const uint32_t bite = bite_goes_back(s, pulled);
  if (bite != 0) return bite;
  const uint32_t death = death_goes_back(s, pulled);
  if (death != 0) return death;
  // Not one of its own, which the harness's guard has ruled out.
  return (uint32_t)SNAKEOID_BANK << 16 | (uint16_t)(pulled + 1);
}

// `$82:A1F8`: a tick of its coming up is over, and its track is a frame
// older.
static uint32_t rose(Snakeoid* s) {
  jsr(s, 0xa1f8);
  spent(s, SNAKEOID_RUN_A1F8);
  return ages_track(s);
}

// --- Its start ---------------------------------------------------------------

// `$82:A87E`: where it was given, nobody to go for and no side to bite from,
// and its record asked for.
static uint32_t takes_its_place(Snakeoid* s) {
  PORT_COVER(snakeoid_placed);
  set_data(s, W_SNAKEOID_SPAN_X, SNAKEOID_SPAN_X);
  set_data(s, W_SNAKEOID_SPAN_Y, SNAKEOID_SPAN_Y);
  set_field(s, SNAKEOID_DP_X, field(s, 0x00));
  set_field(s, SNAKEOID_DP_Y, field(s, 0x02));
  set_field(s, SNAKEOID_DP_COUNT, 0);
  set_field(s, 0x44, 0);
  set_field(s, SNAKEOID_DP_DYING, 0);
  set_field(s, 0x4a, 0);
  set_field(s, 0x4c, 0);
  set_field(s, SNAKEOID_DP_PAUSE, 0);
  set_field(s, SNAKEOID_DP_SIDE, 0xffff);
  set_field(s, 0x52, 0xffff);
  jsr(s, 0xa8a5);
  spent(s, SNAKEOID_RUN_A87E);
  return stop_nz(s, SNAKEOID_START_RECORD_PC, 0xffff);
}

// `$82:A82F`, by `JSR` from its start: the first of a level sets the
// figure's colours.
static uint32_t starts(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A82F);
  if (took(s, data(s, W_SNAKEOID_COLOURED) != 0)) return takes_its_place(s);
  PORT_COVER(snakeoid_coloured);
  set_data(s, W_SNAKEOID_COLOURED, 0xffff);
  wram_w16(s->w, W_SNAKEOID_UP, 0);
  spent(s, SNAKEOID_RUN_A834);
  return stop_ay(s, SNAKEOID_COLOURS_PC, SNAKEOID_COLOURS, SNAKEOID_COLOURS_BANK);
}

// `$82:A8BB` and `$82:A8C3`: its thread, by the ground it churns.
static uint32_t enters(Snakeoid* s, uint16_t ground) {
  PORT_COVER(snakeoid_entered);
  set_field(s, SNAKEOID_DP_GROUND, ground);
  spent(s, ground == 0 ? SNAKEOID_RUN_A8BB : SNAKEOID_RUN_A8C3);
  set_data(s, W_SPAWN_LOAD, plus(s, data(s, W_SPAWN_LOAD), SNAKEOID_LOAD));
  jsr(s, 0xa8d5);
  spent(s, SNAKEOID_RUN_A8CB);
  return starts(s);
}

static uint32_t enters_a(Snakeoid* s) { return enters(s, 0); }
static uint32_t enters_b(Snakeoid* s) { return enters(s, SNAKEOID_GROUND_B); }

// `$82:A84B`: the sprites' row too.
static uint32_t coloured(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A84B);
  return stop_ay(s, SNAKEOID_SPRITE_COLOURS_PC, SNAKEOID_COLOURS,
                 SNAKEOID_COLOURS_BANK);
}

// `$82:A855`: the background's next upload, by `boss_bg_queue_one`.
static uint32_t sprite_coloured(Snakeoid* s) {
  set_data(s, W_BOSS_BG_ONE_SRC, SNAKEOID_UPLOAD_SOURCE);
  set_data(s, W_BOSS_BG_ONE_BANK, SNAKEOID_UPLOAD_BANK);
  set_data(s, W_BOSS_BG_ONE_BYTES, SNAKEOID_UPLOAD_BYTES);
  set_data(s, W_BOSS_BG_ONE_VRAM, SNAKEOID_UPLOAD_VRAM);
  spent(s, SNAKEOID_RUN_A855);
  return stop_nz(s, SNAKEOID_UPLOAD_PC, SNAKEOID_UPLOAD_VRAM);
}

// `$82:A871`: a tick. Where the upload comes back to, this is a thread
// argument (`port/thread_stretches.h`); it is here for the wait's loop.
static uint32_t queued(Snakeoid* s) {
  spent(s, SNAKEOID_RUN_A871);
  return stop_a(s, SNAKEOID_QUEUE_WAIT_PC, 0x0001);
}

// `$82:A878`: `JSL $82:80E0`, which loads how far the background's uploads
// have got. Another tick while there are any.
static uint32_t queue_woke(Snakeoid* s) {
  jsl(s, 0xa878);
  const uint16_t busy = data(s, W_BG_DMA_CURSOR);
  spent(s, SNAKEOID_RUN_80E0);
  rtl(s);
  spent(s, SNAKEOID_RUN_A878);
  spent(s, SNAKEOID_RUN_A87C);
  if (took(s, busy != 0)) {
    PORT_COVER(snakeoid_queue_waited);
    return queued(s);
  }
  return takes_its_place(s);
}

// `$82:9D8F`, by `JSR`: no track, and a piece due on its first step.
static void lays_no_track(Snakeoid* s) {
  set_field(s, SNAKEOID_DP_DROP_IN, 0x0001);
  uint16_t at = (SNAKEOID_TRACK_PIECES - 1) * SNAKEOID_TRACK_STRIDE;
  spent(s, SNAKEOID_RUN_9D8F);
  do {
    set_field(s, (uint16_t)(SNAKEOID_DP_TRACK + at), SNAKEOID_NO_PIECE);
    set_field(s, (uint16_t)(SNAKEOID_DP_TRACK_AGE + at), 0);
    at = less(s, at, SNAKEOID_TRACK_STRIDE);
    spent(s, SNAKEOID_RUN_9D9A);
  } while (took(s, !negative(at)));
  rts(s);
}

// `$82:A7F7`: its record (in A), at its place and drawn, then its track
// cleared, its count, and its handler.
static uint32_t made(Snakeoid* s) {
  PORT_COVER(snakeoid_made);
  PortCpu* c = s->c;
  const uint16_t record = c->a;
  set_field(s, SNAKEOID_DP_RECORD, record);
  set_record(s, record, ACTOR_X, field(s, 0x00));
  set_record(s, record, ACTOR_Z, 0);
  set_record(s, record, ACTOR_Y, field(s, 0x02));
  set_record(s, record, ACTOR_META, SNAKEOID_MOUND_PICTURE);
  set_record(s, record, ACTOR_META_BANK, SNAKEOID_META_BANK);
  set_record(s, record, ACTOR_COLLIDE_ID, 0);
  set_record(s, record, ACTOR_THREAD, data(s, W_SCHED_CUR_TASK));
  set_record(s, record, ACTOR_ATTR, SNAKEOID_ATTR);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) | ACTOR_DRAW));
  back(s);
  spent(s, SNAKEOID_RUN_A7F7);

  jsr(s, 0xa8a8);
  spent(s, SNAKEOID_RUN_A8A8);
  lays_no_track(s);

  set_field(s, SNAKEOID_DP_COUNTED, SNAKEOID_COUNT);
  c->a = SNAKEOID_HANDLER;
  c->y = SNAKEOID_HANDLER_BANK;
  thread_set_handler(s->w, c);
  s->k->handlers_set++;
  spent(s, SNAKEOID_RUN_A8AB);
  return returns(s);
}

// The registers the routine at each stop reads, which are all a stop answers
// for, with the status byte: their shims' `in`.
static uint8_t stop_reads(uint32_t pc) {
  switch (pc) {
    // `thread_yield`, `apu_play_sfx`, `actor_slot_free`, `actor_notify_box`,
    // and the `WAI`'s A, which is nought.
    case SNAKEOID_QUEUE_WAIT_PC: case SNAKEOID_WAIT_PC:
    case SNAKEOID_SLEEP_PC: case SNAKEOID_RISE_PC:
    case SNAKEOID_RISE_WAIT_PC: case SNAKEOID_PLAY_WAIT_PC:
    case SNAKEOID_LUNGE_WAIT_PC: case SNAKEOID_BITE_WAIT_PC:
    case SNAKEOID_STRIKE_LOW_WAIT_PC: case SNAKEOID_STRIKE_HIGH_WAIT_PC:
    case SNAKEOID_SINK_WAIT_PC: case SNAKEOID_DIES_WAIT_PC:
    case SNAKEOID_DIES_UP_WAIT_PC: case SNAKEOID_DIES_TICK_PC:
    case SNAKEOID_DIES_ROOM_WAIT_PC:
    case SNAKEOID_CRY_PC:
    case SNAKEOID_FREE_PC: case SNAKEOID_CLEAR_FREE_PC:
    case SNAKEOID_HURT_FREE_PC: case SNAKEOID_DIES_FREE_PC:
    case SNAKEOID_TELL_PC:
    case SNAKEOID_SINK_WAI_PC:
      return SNAKEOID_READS_A;
    // `figure_colours_set` and its sprites', `vbl_queue_a_add`,
    // `thread_spawn`.
    case SNAKEOID_COLOURS_PC: case SNAKEOID_SPRITE_COLOURS_PC:
    case SNAKEOID_UNFLASH_PC: case SNAKEOID_FLASH_PC:
    case SNAKEOID_DIES_FLASH_PC: case SNAKEOID_DIES_UNFLASH_PC:
    case SNAKEOID_RISE_QUEUE_PC: case SNAKEOID_BLANK_QUEUE_PC:
    case SNAKEOID_SINK_QUEUE_PC: case SNAKEOID_DIES_MOSAIC_QUEUE_PC:
    case SNAKEOID_DIES_END_QUEUE_PC: case SNAKEOID_DIES_SPAWN_PC:
      return SNAKEOID_READS_A | SNAKEOID_READS_Y;
    // `object_put_back`; and the code its death goes on in and the thread's
    // `RTL`, which nothing here changes X or Y on the way to.
    case SNAKEOID_DIES_LEAVE_PC: case SNAKEOID_DIES_PC:
    case RECORD_END_EXITED_PC:
      return SNAKEOID_READS_AXY;
  }
  // `actor_slot_alloc`, `boss_bg_queue`, its flip and `_one`: none.
  return 0;
}

// --- The stretches ----------------------------------------------------------

static const struct {
  uint32_t pc;
  uint32_t (*run)(Snakeoid* s);
} STRETCHES[] = {
    {SNAKEOID_READY_PC, returns},   {SNAKEOID_WAITED_PC, waited},
    {SNAKEOID_WAKES_PC, wakes},     {SNAKEOID_FREED_PC, freed},
    {SNAKEOID_DROPPED_PC, dropped}, {SNAKEOID_ROSE_PC, rose},
    {SNAKEOID_ENTER_PC, enters_a},  {SNAKEOID_ENTER_B_PC, enters_b},
    {SNAKEOID_COLOURED_PC, coloured},
    {SNAKEOID_SPRITE_COLOURED_PC, sprite_coloured},
    {SNAKEOID_QUEUE_WOKE_PC, queue_woke},
    {SNAKEOID_MADE_PC, made},
    {SNAKEOID_HURT_MADE_PC, hurt_made},
    {SNAKEOID_BODY_MADE_PC, body_made},
    {SNAKEOID_CLEARED_PC, cleared},
    {SNAKEOID_HURT_FREED_PC, hurt_freed},
    {SNAKEOID_RISE_WAITED_PC, rise_waited},
    {SNAKEOID_RISE_QUEUED_PC, rise_queued},
    {SNAKEOID_CRIED_PC, cried},
    {SNAKEOID_PLAYED_PC, played},
    {SNAKEOID_LUNGED_PC, lunged},
    {SNAKEOID_PICTURE_UP_PC, returns},
    {SNAKEOID_PICTURE_FLIPPED_PC, returns},
    {SNAKEOID_BLANKED_PC, blank_queued},
    {SNAKEOID_UNFLASHED_PC, returns},
    {SNAKEOID_FLASHED_PC, returns},
    {SNAKEOID_TOLD_PC, returns},
    {SNAKEOID_BITTEN_PC, bitten},
    {SNAKEOID_STRUCK_LOW_PC, struck_low},
    {SNAKEOID_STRUCK_HIGH_PC, struck_high},
    {SNAKEOID_SINK_WAITED_PC, sink_waited},
    {SNAKEOID_SINK_QUEUED_PC, sink_queued},
    {SNAKEOID_SUNK_PC, sunk},
    {SNAKEOID_DIES_SCORED_PC, dies_scored},
    {SNAKEOID_DIES_WAITED_PC, dies_waited},
    {SNAKEOID_DIES_UP_PC, dies_counted},
    {SNAKEOID_DIES_TICKED_PC, dies_ticked},
    {SNAKEOID_DIES_ROOM_PC, dies_room_waited},
    {SNAKEOID_DIES_MOSAIC_PC, dies_mosaic_queued},
    {SNAKEOID_DIES_BURST_PC, dies_burst},
    {SNAKEOID_DIES_FLASHED_PC, dies_flashed},
    {SNAKEOID_DIES_UNFLASHED_PC, dies_unflashed},
    {SNAKEOID_DIES_ENDED_PC, dies_ended},
    {SNAKEOID_DIES_FREED_PC, dies_freed},
    {SNAKEOID_DIES_LEFT_PC, dies_left},
};

bool snakeoid_state_known(uint16_t state) {
  return state == SNAKEOID_STATE_WANDERING || state == SNAKEOID_STATE_CHASING;
}

// The word `at` bytes under the top of the stack.
static uint16_t stacked(const Wram* w, uint16_t s, int at) {
  return wram_r16(w, (uint16_t)(s + 1 + at));
}

// Is the return of its coming up, `at` bytes down, one this port follows
// back to its state's own?
static bool rise_returns_known(const Wram* w, uint16_t s, int at) {
  const uint16_t next = stacked(w, s, at + 2);
  switch (stacked(w, s, at)) {
    case SNAKEOID_RET_RISE_HOP:
      return (next == SNAKEOID_RET_HOP_WANDER ||
              next == SNAKEOID_RET_HOP_CHASE) &&
             stacked(w, s, at + 4) == SNAKEOID_RET_STATE;
    case SNAKEOID_RET_RISE_LEAP:
      // A leap the ROM's own biting jumped to comes straight back.
      return next == SNAKEOID_RET_STATE ||
             (next == SNAKEOID_RET_LEAP &&
              stacked(w, s, at + 4) == SNAKEOID_RET_STATE);
  }
  return false;
}

static bool piece_known(uint16_t at) {
  return at < SNAKEOID_TRACK_PIECES * SNAKEOID_TRACK_STRIDE &&
         at % SNAKEOID_TRACK_STRIDE == 0;
}

// --- The stack in its bite -------------------------------------------------------
//
// Each return address of its bite is under the state's own, or under one of
// a few others with a word or two between: a grammar, read from the top.

static bool one_of(uint16_t v, uint16_t a, uint16_t b) { return v == a || v == b; }

static bool state_at(const Wram* w, uint16_t s, int at) {
  return stacked(w, s, at) == SNAKEOID_RET_STATE;
}

// The slot of the shake it queued, kept for taking it out.
static bool slot_at(const Wram* w, uint16_t s, int at) {
  return vbl_queue_a_remove_supported(stacked(w, s, at));
}

// Its thread's own end, `thread_exit`'s return, which is under its death.
static bool exit_at(const Wram* w, uint16_t s, int at) {
  return stacked(w, s, at) == (RECORD_END_EXITED_PC & 0xffffu) - 1 &&
         wram_r8(w, (uint16_t)(s + 3 + at)) == (RECORD_END_EXITED_PC >> 16);
}

static bool rising_at(const Wram* w, uint16_t s, int at) {
  const uint16_t ret = stacked(w, s, at);
  if (ret == SNAKEOID_RET_DIES_RISES) return exit_at(w, s, at + 2);
  return one_of(ret, SNAKEOID_RET_UNDER_RISES, SNAKEOID_RET_BESIDE_RISES) &&
         state_at(w, s, at + 2);
}

static bool sinking_at(const Wram* w, uint16_t s, int at) {
  return one_of(stacked(w, s, at), SNAKEOID_RET_UNDER_SINKS,
                SNAKEOID_RET_BESIDE_SINKS) &&
         state_at(w, s, at + 2);
}

// A script's frame: the frames left of a picture, the script's address, and
// the return of the `JSR` that began it. `lunge` is `$82:9B83`'s.
static bool script_at(const Wram* w, uint16_t s, int at, bool lunge) {
  const uint16_t list = stacked(w, s, at + 2);
  switch (stacked(w, s, at + 4)) {
    case SNAKEOID_RET_RISE_PLAYS:
      return !lunge && list == SNAKEOID_RISES && slot_at(w, s, at + 6) &&
             rising_at(w, s, at + 8);
    case SNAKEOID_RET_SINK_PLAYS:
      return !lunge && list == SNAKEOID_SINKS && slot_at(w, s, at + 6) &&
             sinking_at(w, s, at + 8);
    case SNAKEOID_RET_LOW_LUNGES:
      return lunge && list == SNAKEOID_LUNGES_LOW &&
             stacked(w, s, at + 6) == SNAKEOID_RET_STRIKE_LOW &&
             state_at(w, s, at + 8);
    case SNAKEOID_RET_HIGH_LUNGES:
      return lunge && list == SNAKEOID_LUNGES_HIGH &&
             stacked(w, s, at + 6) == SNAKEOID_RET_STRIKE_HIGH &&
             state_at(w, s, at + 8);
  }
  return false;
}

static bool bite_known(const Wram* w, uint16_t s, int at);

// The return of a `JSR $A3DB`, a frame of its picture.
static bool shows_at(const Wram* w, uint16_t s, int at) {
  switch (stacked(w, s, at)) {
    case SNAKEOID_RET_PLAY_SHOWS:
    case SNAKEOID_RET_LUNGE_SHOWS:
    case SNAKEOID_RET_LOW_SHOWS:
    case SNAKEOID_RET_HIGH_SHOWS:
      return bite_known(w, s, at);
  }
  return false;
}

static bool bite_known(const Wram* w, uint16_t s, int at) {
  switch (stacked(w, s, at)) {
    case SNAKEOID_RET_UNDER_RISES:
    case SNAKEOID_RET_UNDER_SINKS:
    case SNAKEOID_RET_BESIDE_RISES:
    case SNAKEOID_RET_BODY:
    case SNAKEOID_RET_STRIKE_LOW:
    case SNAKEOID_RET_STRIKE_HIGH:
    case SNAKEOID_RET_BESIDE_SINKS:
      return state_at(w, s, at + 2);
    case SNAKEOID_RET_HURTS:
    case SNAKEOID_RET_RISE_CLEARS:
    case SNAKEOID_RET_RISE_TELLS:
      return rising_at(w, s, at + 2);
    case SNAKEOID_RET_RISE_PLAYS:
      return slot_at(w, s, at + 2) && rising_at(w, s, at + 4);
    case SNAKEOID_RET_SINK_FREES:
    case SNAKEOID_RET_SINK_CLEARS:
    case SNAKEOID_RET_SINK_PLAYS:
      return slot_at(w, s, at + 2) && sinking_at(w, s, at + 4);
    case SNAKEOID_RET_BODY_MADE:
      return stacked(w, s, at + 2) == SNAKEOID_RET_BODY &&
             state_at(w, s, at + 4);
    case SNAKEOID_RET_LOW_SHOWS:
    case SNAKEOID_RET_LOW_LUNGES:
      return stacked(w, s, at + 2) == SNAKEOID_RET_STRIKE_LOW &&
             state_at(w, s, at + 4);
    case SNAKEOID_RET_HIGH_SHOWS:
    case SNAKEOID_RET_HIGH_LUNGES:
      return stacked(w, s, at + 2) == SNAKEOID_RET_STRIKE_HIGH &&
             state_at(w, s, at + 4);
    case SNAKEOID_RET_PLAY_SHOWS:
      return script_at(w, s, at + 2, false);
    case SNAKEOID_RET_LUNGE_SHOWS:
    case SNAKEOID_RET_LUNGE_TELLS:
      return script_at(w, s, at + 2, true);
    case SNAKEOID_RET_PICKS:
    case SNAKEOID_RET_FLASHES:
      return shows_at(w, s, at + 2);
    case SNAKEOID_RET_PUTS:
      return stacked(w, s, at + 2) == SNAKEOID_RET_PICKS &&
             shows_at(w, s, at + 4);
    case SNAKEOID_RET_PICTURE:
    case SNAKEOID_RET_PICTURE_FLIP:
      return stacked(w, s, at + 2) == SNAKEOID_RET_PUTS &&
             stacked(w, s, at + 4) == SNAKEOID_RET_PICKS &&
             shows_at(w, s, at + 6);
    case SNAKEOID_RET_DIES_CLEARS:
    case SNAKEOID_RET_DIES_RISES:
      return exit_at(w, s, at + 2);
  }
  return false;
}

// Is the stack of a stretch of its bite that begins at `pc` one it knows?
static bool bite_stack_known(const Wram* w, uint32_t pc, uint16_t s) {
  const uint16_t top = stacked(w, s, 0);
  switch (pc) {
    case SNAKEOID_HURT_MADE_PC:
      return top == SNAKEOID_RET_HURTS && bite_known(w, s, 0);
    case SNAKEOID_BODY_MADE_PC:
      return top == SNAKEOID_RET_BODY_MADE && bite_known(w, s, 0);
    case SNAKEOID_CLEARED_PC:
      // The piece it pushed, and under it the return of the clearing.
      return piece_known(top) &&
             (one_of(stacked(w, s, 2), SNAKEOID_RET_RISE_CLEARS,
                     SNAKEOID_RET_SINK_CLEARS) ||
              stacked(w, s, 2) == SNAKEOID_RET_DIES_CLEARS) &&
             bite_known(w, s, 2);
    case SNAKEOID_HURT_FREED_PC:
      return top == SNAKEOID_RET_SINK_FREES && bite_known(w, s, 0);
    case SNAKEOID_RISE_WAITED_PC:
    case SNAKEOID_RISE_QUEUED_PC:
      return rising_at(w, s, 0);
    case SNAKEOID_CRIED_PC:
      return slot_at(w, s, 0) && rising_at(w, s, 2);
    case SNAKEOID_PLAYED_PC:
      return script_at(w, s, 0, false);
    case SNAKEOID_LUNGED_PC:
      return script_at(w, s, 0, true);
    case SNAKEOID_PICTURE_UP_PC:
      return top == SNAKEOID_RET_PICTURE && bite_known(w, s, 0);
    case SNAKEOID_PICTURE_FLIPPED_PC:
      return top == SNAKEOID_RET_PICTURE_FLIP && bite_known(w, s, 0);
    case SNAKEOID_BLANKED_PC:
      // A `JSL`'s three bytes, and under them `$82:A392`'s return, or its
      // thread's end.
      if (wram_r8(w, (uint16_t)(s + 3)) != SNAKEOID_BANK) return false;
      if (top == SNAKEOID_RET_DIES_BLANKS) return exit_at(w, s, 3);
      return top == SNAKEOID_RET_BLANKS &&
             stacked(w, s, 3) == SNAKEOID_RET_PICKS && shows_at(w, s, 5);
    case SNAKEOID_UNFLASHED_PC:
    case SNAKEOID_FLASHED_PC:
      return top == SNAKEOID_RET_FLASHES && bite_known(w, s, 0);
    case SNAKEOID_TOLD_PC:
      return one_of(top, SNAKEOID_RET_RISE_TELLS, SNAKEOID_RET_LUNGE_TELLS) &&
             bite_known(w, s, 0);
    case SNAKEOID_BITTEN_PC:
      return state_at(w, s, 0);
    case SNAKEOID_STRUCK_LOW_PC:
      return top == SNAKEOID_RET_STRIKE_LOW && state_at(w, s, 2);
    case SNAKEOID_STRUCK_HIGH_PC:
      return top == SNAKEOID_RET_STRIKE_HIGH && state_at(w, s, 2);
    case SNAKEOID_SINK_WAITED_PC:
    case SNAKEOID_SINK_QUEUED_PC:
    case SNAKEOID_SUNK_PC:
      return sinking_at(w, s, 0);
    case SNAKEOID_DIES_SCORED_PC:
    case SNAKEOID_DIES_WAITED_PC:
    case SNAKEOID_DIES_UP_PC:
    case SNAKEOID_DIES_TICKED_PC:
    case SNAKEOID_DIES_ROOM_PC:
    case SNAKEOID_DIES_MOSAIC_PC:
    case SNAKEOID_DIES_BURST_PC:
    case SNAKEOID_DIES_FLASHED_PC:
    case SNAKEOID_DIES_UNFLASHED_PC:
    case SNAKEOID_DIES_ENDED_PC:
    case SNAKEOID_DIES_FREED_PC:
      return exit_at(w, s, 0);
    case SNAKEOID_DIES_LEFT_PC: {
      // ...and the load must not go below nothing.
      const uint16_t load = wram_r16(w, W_SPAWN_LOAD);
      return exit_at(w, s, 0) && load >= SNAKEOID_LOAD &&
             ((load - SNAKEOID_LOAD) & 0x8000u) == 0;
    }
  }
  return false;
}

bool snakeoid_regs_known(uint32_t pc, uint16_t a, uint16_t x) {
  switch (pc) {
    case SNAKEOID_HURT_MADE_PC:
    case SNAKEOID_BODY_MADE_PC:
      return a < 0x1f00;
    case SNAKEOID_RISE_QUEUED_PC:
    case SNAKEOID_SINK_QUEUED_PC:
      return vbl_queue_a_remove_supported(x);
  }
  return true;
}

bool snakeoid_stack_known(const Wram* w, uint32_t pc, uint16_t s) {
  switch (pc) {
    case SNAKEOID_WAKES_PC:
    case SNAKEOID_ENTER_PC:
    case SNAKEOID_ENTER_B_PC:
      return true;
    case SNAKEOID_COLOURED_PC:
    case SNAKEOID_SPRITE_COLOURED_PC:
    case SNAKEOID_QUEUE_WOKE_PC:
      return stacked(w, s, 0) == SNAKEOID_RET_READY;
    case SNAKEOID_MADE_PC:
      return stacked(w, s, 0) == SNAKEOID_RET_RECORD &&
             stacked(w, s, 2) == SNAKEOID_RET_READY;
    case SNAKEOID_READY_PC:
      return stacked(w, s, 0) == SNAKEOID_RET_READY;
    case SNAKEOID_WAITED_PC:
      return stacked(w, s, 0) == SNAKEOID_RET_WAIT;
    case SNAKEOID_DROPPED_PC: {
      // The piece it pushed, and then the step's return.
      const uint16_t step = stacked(w, s, 2);
      return piece_known(stacked(w, s, 0)) &&
             (step == SNAKEOID_RET_DROP_WANDER ||
              step == SNAKEOID_RET_DROP_CHASE) &&
             stacked(w, s, 4) == SNAKEOID_RET_STATE;
    }
    case SNAKEOID_FREED_PC: {
      if (!piece_known(stacked(w, s, 0))) return false;
      const uint16_t tick = stacked(w, s, 4);
      switch (stacked(w, s, 2)) {
        case SNAKEOID_RET_AGED:
          return (tick == SNAKEOID_RET_TICK_WANDER ||
                  tick == SNAKEOID_RET_TICK_CHASE) &&
                 stacked(w, s, 6) == SNAKEOID_RET_STATE;
        case SNAKEOID_RET_AGED_RISING:
          // The ticks left and the place in the list are under it.
          return rise_returns_known(w, s, 8);
      }
      return false;
    }
    case SNAKEOID_ROSE_PC:
      return rise_returns_known(w, s, 4);
  }
  return bite_stack_known(w, pc, s);
}

void snakeoid_run(Wram* w, const Rom* rom, PortCpu* c, SnakeoidWork* k) {
  Snakeoid s = {w, rom, c, k};
  k->v_known = true;
  k->reads = SNAKEOID_READS_AXY;
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++) {
    if (STRETCHES[i].pc != c->pc) continue;
    c->pc = STRETCHES[i].run(&s);
    k->reads = stop_reads(c->pc);
    return;
  }
}
