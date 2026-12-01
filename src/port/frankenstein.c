// Frankenstein's monster, awake -- see port/frankenstein.h.
//
// What is written here is what the monster does, and beside it what the ROM
// spends doing it: `spent` names each run of the listing as it is gone
// through, and `took` counts a branch taken. The carry and overflow are kept
// as the ROM leaves them: a sleep saves them on the thread's stack, and a
// draw adds the carry in. At a stop A is the next routine's; nothing it
// calls reads X or Y, and they are loaded again before they are read here.

#include "port/frankenstein.h"

#include "port/coverage.h"
#include "port/rng.h"
#include "port/thread.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  FrankensteinWork* k;
} Frankenstein;

// --- Memory -------------------------------------------------------------------

static uint16_t field(const Frankenstein* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(Frankenstein* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

// A word read through the data bank, which is its own: a table of its own,
// a word of a record, or low memory.
static uint16_t data(const Frankenstein* s, uint16_t at) {
  return bus_r16(s->w, s->rom, (uint32_t)FRANKENSTEIN_CODE_BANK << 16 | at);
}

// ...and one written, which is always to a record or to low memory.
static void set_data(Frankenstein* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, at, v);
}

static uint16_t record_word(const Frankenstein* s, uint16_t record,
                            uint16_t at) {
  return data(s, (uint16_t)(record + at));
}

static void set_record(Frankenstein* s, uint16_t record, uint16_t at,
                       uint16_t v) {
  set_data(s, (uint16_t)(record + at), v);
}

// `INC` of a word of the page, or anywhere in low memory.
static void count_up(Frankenstein* s, uint16_t at) {
  set_field(s, at, (uint16_t)(field(s, at) + 1));
}

static void count_up_at(Frankenstein* s, uint16_t at) {
  set_data(s, at, (uint16_t)(data(s, at) + 1));
}

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// --- What the ROM spends, and the flags it leaves -------------------------------

static void spent(Frankenstein* s, FrankensteinRun run) { s->k->runs[run]++; }

// A branch: counted if it is taken.
static bool took(Frankenstein* s, bool taken) {
  if (taken) s->k->taken++;
  return taken;
}

// `CMP`: the carry is whether `a` is at least `b`.
static bool at_least(Frankenstein* s, uint16_t a, uint16_t b) {
  set_c(s->c, a >= b);
  return a >= b;
}

// `CLC : ADC` and `SEC : SBC`: and the carry and overflow they leave.
static uint16_t plus(Frankenstein* s, uint16_t a, uint16_t b) {
  set_c(s->c, false);
  s->k->v_known = true;
  return adc16(s->c, a, b);
}

static uint16_t less(Frankenstein* s, uint16_t a, uint16_t b) {
  set_c(s->c, true);
  s->k->v_known = true;
  return sbc16(s->c, a, b);
}

// `ASL`: twice, and the carry the top bit leaves.
static uint16_t twice(Frankenstein* s, uint16_t v) {
  set_c(s->c, negative(v));
  return (uint16_t)(v << 1);
}

static void set_flags(Frankenstein* s, bool n, bool z, bool c) {
  PortCpu* cpu = s->c;
  cpu->p = (uint8_t)(cpu->p & ~(PORT_P_N | PORT_P_Z));
  if (n) cpu->p |= PORT_P_N;
  if (z) cpu->p |= PORT_P_Z;
  set_c(cpu, c);
}

// What a routine called with `PHD` leaves in N and Z when it pulls it.
static void set_flags_pld(Frankenstein* s, bool c) {
  set_flags(s, negative(s->c->d), s->c->d == 0, c);
}

// --- Calls, returns and stops -----------------------------------------------------

// A `JSR` or a `JSL` at `at`, and coming back from one.
static void jsr(Frankenstein* s, uint16_t at) {
  push16(s->w, s->c, (uint16_t)(at + 2));
}

// An `RTS` that is a run of its own...
static void rts(Frankenstein* s) {
  (void)pull16(s->w, s->c);
  spent(s, FRANKENSTEIN_RUN_RTS);
}

// ...or its run's last instruction.
static void back(Frankenstein* s) { (void)pull16(s->w, s->c); }

static void jsl(Frankenstein* s, uint16_t at) {
  push8(s->w, s->c, FRANKENSTEIN_CODE_BANK);
  push16(s->w, s->c, (uint16_t)(at + 3));
}

static void rtl(Frankenstein* s) {
  (void)pull16(s->w, s->c);
  (void)pull8(s->w, s->c);
}

// A stop at `pc`, with A for the next routine, loaded last.
static uint32_t stop_with(Frankenstein* s, uint32_t pc, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  return pc;
}

// A frame's sleep.
static uint32_t sleeps(Frankenstein* s, uint32_t pc) {
  return stop_with(s, pc, 1);
}

// --- What it calls ----------------------------------------------------------------

// `JSL rng_next` at `at`, which adds the carry in.
static uint16_t draw(Frankenstein* s, uint16_t at) {
  RngResult r;
  jsl(s, at);
  rng_next(s->w, flag(s->c, PORT_P_C), &r);
  rtl(s);
  s->k->draws[r.v]++;
  s->c->a = r.a;
  set_flags(s, r.n, r.z, r.c);
  set_v(s->c, r.v);
  s->k->v_known = true;
  return r.a;
}

// `JSL actor_nearest` at `at`: the nearest record to a point, in `who`, and
// how far.
static uint16_t nearest(Frankenstein* s, uint16_t at, uint16_t x, uint16_t y,
                        uint16_t* who) {
  FrankensteinWork* k = s->k;
  if (k->nearest_count == FRANKENSTEIN_MAX_CALLS) k->nearest_count--;
  ActorNearestWork* work = &k->nearest[k->nearest_count++];
  jsl(s, at);
  uint16_t gap = 0;
  *who = actor_nearest_counted(s->w, x, y, &gap, work);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, false);
  return gap;
}

// `JSL actor_bearing` at `at`: the way from one record to another.
static uint16_t way_from(Frankenstein* s, uint16_t at, uint16_t from,
                         uint16_t to) {
  FrankensteinWork* k = s->k;
  if (k->bearing_count == FRANKENSTEIN_MAX_CALLS) k->bearing_count--;
  ActorBearingRegs* r = &k->bearings[k->bearing_count++];
  jsl(s, at);
  actor_bearing(s->w, s->rom, from, to, r);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, r->c);
  return r->a;
}

// `JSL player_bearing` at `at`: the way to the nearer player within
// `within` of a point.
static uint16_t player_way(Frankenstein* s, uint16_t at, uint16_t within,
                           uint16_t x, uint16_t y) {
  FrankensteinWork* k = s->k;
  if (k->player_count == FRANKENSTEIN_MAX_CALLS) k->player_count--;
  PlayerPickRegs* r = &k->players[k->player_count++];
  jsl(s, at);
  player_bearing(s->w, s->rom, within, x, y, r);
  rtl(s);
  k->v_known = false;
  set_flags_pld(s, r->c);
  return r->a;
}

// `JSL actor_snap_to` at `at`: one record onto another, where they are
// within a pixel.
static void snaps(Frankenstein* s, uint16_t at, uint16_t record,
                  uint16_t onto) {
  FrankensteinWork* k = s->k;
  if (k->snap_count == FRANKENSTEIN_MAX_CALLS) k->snap_count--;
  ActorSnapRegs* r = &k->snaps[k->snap_count++];
  jsl(s, at);
  actor_snap_to(s->w, record, onto, r);
  rtl(s);
  set_flags(s, r->n, r->z, r->c);
}

// `JSL terrain_blocked_enemy` at `at`: is the ground at a point closed to it?
static bool blocked(Frankenstein* s, uint16_t at, uint16_t x, uint16_t y) {
  FrankensteinWork* k = s->k;
  if (k->ground_count == FRANKENSTEIN_MAX_CALLS) k->ground_count--;
  TerrainRegs* r = &k->grounds[k->ground_count++];
  jsl(s, at);
  terrain_blocked_enemy(s->w, x, y, r);
  rtl(s);
  set_flags_pld(s, r->blocked);
  set_v(s->c, r->v);
  k->v_known = true;
  return r->blocked;
}

// `JSL terrain_point_bit2` at `at`: likewise, for a thing it threw.
static bool thing_blocked(Frankenstein* s, uint16_t at, uint16_t x,
                          uint16_t y) {
  FrankensteinWork* k = s->k;
  if (k->thing_ground_count == FRANKENSTEIN_MAX_CALLS) k->thing_ground_count--;
  TerrainRegs* r = &k->thing_grounds[k->thing_ground_count++];
  jsl(s, at);
  terrain_point_bit2(s->w, x, y, r);
  rtl(s);
  set_flags_pld(s, r->blocked);
  k->v_known = false;
  return r->blocked;
}

// `JSL actor_at_point` at `at`: is anybody but `who` at a point?
static bool somebody_at(Frankenstein* s, uint16_t at, uint16_t who, uint16_t x,
                        uint16_t y) {
  FrankensteinWork* k = s->k;
  if (k->at_point_count == FRANKENSTEIN_MAX_CALLS) k->at_point_count--;
  AtPointWork* work = &k->at_points[k->at_point_count++];
  AtPointRegs r;
  jsl(s, at);
  actor_at_point_counted(s->w, who, x, y, &r, work);
  rtl(s);
  set_flags_pld(s, r.found);
  if (r.v_set) set_v(s->c, r.v);
  return r.found;
}

// --- Where it goes ----------------------------------------------------------------

// `$81:A267`: it decides next, and back from the look round or the state.
static void to_deciding(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_STATE, FRANKENSTEIN_DECIDING);
  spent(s, FRANKENSTEIN_RUN_A267);
  back(s);
}

// `$81:A362`: anybody within 320 and it decides, with the caller's state
// over. Walking off a hundred stuck steps, it does not look.
static void looks_round(Frankenstein* s) {
  const uint16_t stuck = field(s, FRANKENSTEIN_DP_STUCK);
  spent(s, FRANKENSTEIN_RUN_A362);
  if (took(s, negative(stuck))) {
    PORT_COVER(frankenstein_walks_off);
    set_field(s, FRANKENSTEIN_DP_STUCK, (uint16_t)(stuck + 1));
    spent(s, FRANKENSTEIN_RUN_A385);
    back(s);
    return;
  }
  const uint16_t x = field(s, FRANKENSTEIN_DP_X), y = field(s, FRANKENSTEIN_DP_Y);
  uint16_t who;
  const uint16_t gap = nearest(s, 0xa36a, x, y, &who);
  const bool far = at_least(s, gap, FRANKENSTEIN_LOOKS);
  spent(s, FRANKENSTEIN_RUN_A366);
  if (!took(s, far)) {
    PORT_COVER(frankenstein_sees);
    spent(s, FRANKENSTEIN_RUN_A373);
    to_deciding(s);
    return;
  }
  // A question whose answer it does not keep.
  const uint16_t way = player_way(s, 0xa37d, FRANKENSTEIN_LOOKS_PLAYER, x, y);
  spent(s, FRANKENSTEIN_RUN_A376);
  took(s, way != 0);
  rts(s);
}

// The place a step from where it is, by the index into its steps, is where
// it tries.
static void try_step(Frankenstein* s, uint16_t i) {
  set_field(s, FRANKENSTEIN_DP_TRY_X,
            plus(s, field(s, FRANKENSTEIN_DP_X),
                 data(s, (uint16_t)(FRANKENSTEIN_STEPS + i))));
  set_field(s, FRANKENSTEIN_DP_TRY_Y,
            plus(s, field(s, FRANKENSTEIN_DP_Y),
                 data(s, (uint16_t)(FRANKENSTEIN_STEPS + 2 + i))));
}

// It is where it tried, and its record too.
static void goes_there(Frankenstein* s) {
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  const uint16_t x = field(s, FRANKENSTEIN_DP_TRY_X);
  set_field(s, FRANKENSTEIN_DP_X, x);
  set_record(s, record, ACTOR_X, x);
  const uint16_t y = field(s, FRANKENSTEIN_DP_TRY_Y);
  set_field(s, FRANKENSTEIN_DP_Y, y);
  set_record(s, record, ACTOR_Y, y);
}

// A way two on, of the eight it takes (2, 4, ... 16): `DEC : DEC`, the
// turn added, `AND #$0F`, `INC : INC`.
static uint16_t way_turned(Frankenstein* s, uint16_t way, bool clockwise) {
  const uint16_t from = (uint16_t)(way - 2);
  const uint16_t to = clockwise ? plus(s, from, 4) : less(s, from, 4);
  return (uint16_t)((to & 0x000fu) + 2);
}

// `$81:A1F5`: a quarter turn, and it turns next.
static void quarter_turn(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_WAY,
            way_turned(s, field(s, FRANKENSTEIN_DP_WAY), true));
  spent(s, FRANKENSTEIN_RUN_A1F5);
  set_field(s, FRANKENSTEIN_DP_STATE, FRANKENSTEIN_TURNING);
  spent(s, FRANKENSTEIN_RUN_A207);
  back(s);
}

// `$81:A1B4`: walking. A look round, and a step its way if the ground and
// nobody is there; the ground there, and it turns.
static void walking(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A1B4);
  jsr(s, 0xa1b4);
  looks_round(s);
  try_step(s, twice(s, field(s, FRANKENSTEIN_DP_WAY)));
  const uint16_t x = field(s, FRANKENSTEIN_DP_TRY_X);
  const uint16_t y = field(s, FRANKENSTEIN_DP_TRY_Y);
  const bool closed = blocked(s, 0xa1cf, x, y);
  spent(s, FRANKENSTEIN_RUN_A1B7);
  if (!took(s, !closed)) {
    PORT_COVER(frankenstein_walked_into_ground);
    spent(s, FRANKENSTEIN_RUN_A1D5);
    quarter_turn(s);
    return;
  }
  const bool met = somebody_at(s, 0xa1de, field(s, FRANKENSTEIN_DP_RECORD), x, y);
  spent(s, FRANKENSTEIN_RUN_A1D8);
  if (took(s, met)) {
    PORT_COVER(frankenstein_walked_into_somebody);
    rts(s);
    return;
  }
  PORT_COVER(frankenstein_walked);
  goes_there(s);
  spent(s, FRANKENSTEIN_RUN_A1E4);
  back(s);
}

// `$81:A1AF`: it walks next, and walks now.
static void starts_walking(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_STATE, FRANKENSTEIN_WALKING);
  spent(s, FRANKENSTEIN_RUN_A1AF);
  walking(s);
}

// `$81:A19F`: one of four ways at random, and it walks.
static void wanders(Frankenstein* s) {
  const uint16_t way = twice(s, twice(s, draw(s, 0xa19f) & 0x0003u));
  set_field(s, FRANKENSTEIN_DP_WAY, (uint16_t)(way + 2));
  spent(s, FRANKENSTEIN_RUN_A19F);
  starts_walking(s);
}

// `$81:9F33`: is the place it tried closed, or somebody there?
static bool closed_at(Frankenstein* s) {
  const uint16_t x = field(s, FRANKENSTEIN_DP_TRY_X);
  const uint16_t y = field(s, FRANKENSTEIN_DP_TRY_Y);
  const bool closed = blocked(s, 0x9f37, x, y);
  spent(s, FRANKENSTEIN_RUN_9F33);
  if (took(s, closed)) {
    rts(s);
    return true;
  }
  const bool met = somebody_at(s, 0x9f43, field(s, FRANKENSTEIN_DP_RECORD), x, y);
  spent(s, FRANKENSTEIN_RUN_9F3D);
  back(s);
  return met;
}

// `$81:A20D`: turning. A look round, and the way an eighth back and then
// its own, each tried; the first open is its way and it steps. Neither, and
// another quarter turn.
static void turning(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A20D);
  jsr(s, 0xa20d);
  looks_round(s);
  const uint16_t turn = way_turned(s, field(s, FRANKENSTEIN_DP_WAY), false);
  set_field(s, FRANKENSTEIN_DP_TURN, turn);
  try_step(s, twice(s, turn));
  spent(s, FRANKENSTEIN_RUN_A210);
  jsr(s, 0xa231);
  const bool back_closed = closed_at(s);
  spent(s, FRANKENSTEIN_RUN_A234);
  if (!took(s, back_closed)) {
    PORT_COVER(frankenstein_turned_back);
    set_field(s, FRANKENSTEIN_DP_WAY, turn);
    spent(s, FRANKENSTEIN_RUN_A236);
  }
  try_step(s, twice(s, field(s, FRANKENSTEIN_DP_WAY)));
  spent(s, FRANKENSTEIN_RUN_A23A);
  jsr(s, 0xa24e);
  const bool closed = closed_at(s);
  spent(s, FRANKENSTEIN_RUN_A251);
  if (took(s, closed)) {
    PORT_COVER(frankenstein_turned_again);
    spent(s, FRANKENSTEIN_RUN_A264);
    quarter_turn(s);
    return;
  }
  PORT_COVER(frankenstein_turned);
  goes_there(s);
  spent(s, FRANKENSTEIN_RUN_A253);
  back(s);
}

// One axis of a step to the place it tried: across, then down. Where the
// ground lets it and nobody is, it moves that way.
static void step_axis(Frankenstein* s, bool down) {
  const uint16_t want = field(s, down ? FRANKENSTEIN_DP_TRY_Y : FRANKENSTEIN_DP_TRY_X);
  const uint16_t at = field(s, down ? FRANKENSTEIN_DP_Y : FRANKENSTEIN_DP_X);
  at_least(s, want, at);
  spent(s, down ? FRANKENSTEIN_RUN_9F70 : FRANKENSTEIN_RUN_9F48);
  if (took(s, want == at)) return;
  const uint16_t x = down ? field(s, FRANKENSTEIN_DP_X) : want;
  const uint16_t y = down ? want : field(s, FRANKENSTEIN_DP_Y);
  const bool closed = blocked(s, down ? 0x9f79 : 0x9f53, x, y);
  spent(s, down ? FRANKENSTEIN_RUN_9F76 : FRANKENSTEIN_RUN_9F50);
  if (took(s, closed)) return;
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  const bool met = somebody_at(s, down ? 0x9f85 : 0x9f5f, record, x, y);
  spent(s, down ? FRANKENSTEIN_RUN_9F7F : FRANKENSTEIN_RUN_9F59);
  if (took(s, met)) return;
  count_up(s, FRANKENSTEIN_DP_MOVED);
  set_field(s, down ? FRANKENSTEIN_DP_Y : FRANKENSTEIN_DP_X, want);
  set_record(s, record, down ? ACTOR_Y : ACTOR_X, want);
  spent(s, down ? FRANKENSTEIN_RUN_9F8B : FRANKENSTEIN_RUN_9F65);
}

// `$81:9F48`: a step to the place it tried, an axis at a time. Neither, and
// it is a step stuck.
static void steps_towards(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_MOVED, 0);
  step_axis(s, false);
  step_axis(s, true);
  spent(s, FRANKENSTEIN_RUN_9F96);
  if (took(s, field(s, FRANKENSTEIN_DP_MOVED) != 0)) {
    rts(s);
    return;
  }
  PORT_COVER(frankenstein_stuck);
  count_up(s, FRANKENSTEIN_DP_STUCK);
  spent(s, FRANKENSTEIN_RUN_9F9A);
  back(s);
}

// `$81:A2D1`: nobody near enough. It can be hit as ever, and wanders off.
static void gives_up(Frankenstein* s) {
  set_record(s, field(s, FRANKENSTEIN_DP_RECORD), ACTOR_COLLIDE_ID,
             FRANKENSTEIN_COLLIDE_AWAKE);
  spent(s, FRANKENSTEIN_RUN_A2D1);
  wanders(s);
}

// `$81:A2DC`: it attacks next, by the pictures for its way.
static void starts_attacking(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_STATE, FRANKENSTEIN_ATTACKING);
  set_field(s, FRANKENSTEIN_DP_FRAMES,
            (uint16_t)(field(s, FRANKENSTEIN_DP_FRAMES) + 2));
  set_field(s, FRANKENSTEIN_DP_ATTACK,
            data(s, (uint16_t)(FRANKENSTEIN_ATTACKS_BY_WAY +
                               field(s, FRANKENSTEIN_DP_WAY))));
  set_field(s, FRANKENSTEIN_DP_ATTACK_TICKS, 0);
  set_field(s, FRANKENSTEIN_DP_PICTURE, 0);
  spent(s, FRANKENSTEIN_RUN_A2DC);
  back(s);
}

// `$81:A26D`: deciding. Whoever is nearest, and how far: under 80 it
// attacks, from 300 it gives up, and between it makes a step their way, an
// axis at a time. A hundred stuck, and it walks.
static void deciding(Frankenstein* s) {
  uint16_t who;
  const uint16_t gap = nearest(s, 0xa271, field(s, FRANKENSTEIN_DP_X),
                               field(s, FRANKENSTEIN_DP_Y), &who);
  const bool too_far = at_least(s, gap, FRANKENSTEIN_GIVES_UP);
  spent(s, FRANKENSTEIN_RUN_A26D);
  if (took(s, too_far)) {
    PORT_COVER(frankenstein_gives_up);
    gives_up(s);
    return;
  }
  const bool near = !at_least(s, gap, FRANKENSTEIN_ATTACKS);
  spent(s, FRANKENSTEIN_RUN_A27A);
  if (!took(s, !near)) {
    PORT_COVER(frankenstein_attacks);
    spent(s, FRANKENSTEIN_RUN_A27F);
    starts_attacking(s);
    return;
  }
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  snaps(s, 0xa287, record, who);
  const uint16_t bearing = way_from(s, 0xa28b, record, who);
  spent(s, FRANKENSTEIN_RUN_A284);
  if (took(s, bearing == 0)) {
    PORT_COVER(frankenstein_on_top);
    gives_up(s);
    return;
  }
  PORT_COVER(frankenstein_makes_for);
  const uint16_t way = twice(s, bearing);
  set_field(s, FRANKENSTEIN_DP_WAY, way);
  set_field(s, FRANKENSTEIN_DP_TURN, twice(s, way));
  // Half the time from the other half of the steps' table.
  const uint16_t odd = draw(s, 0xa298) & 0x0002u;
  spent(s, FRANKENSTEIN_RUN_A292);
  if (!took(s, odd != 0)) {
    set_field(s, FRANKENSTEIN_DP_TURN,
              plus(s, 0x0020, field(s, FRANKENSTEIN_DP_TURN)));
    spent(s, FRANKENSTEIN_RUN_A2A1);
  }
  try_step(s, field(s, FRANKENSTEIN_DP_TURN));
  spent(s, FRANKENSTEIN_RUN_A2A9);
  jsr(s, 0xa2bd);
  steps_towards(s);
  const uint16_t stuck = field(s, FRANKENSTEIN_DP_STUCK);
  const bool too_long = at_least(s, stuck, FRANKENSTEIN_STUCK_LIMIT);
  spent(s, FRANKENSTEIN_RUN_A2C0);
  if (took(s, !too_long)) {
    rts(s);
    return;
  }
  // As many frames walking off, counted up from minus that.
  PORT_COVER(frankenstein_stuck_too_long);
  set_field(s, FRANKENSTEIN_DP_STUCK, (uint16_t)(0 - stuck));
  spent(s, FRANKENSTEIN_RUN_A2C7);
  starts_walking(s);
}

// `$81:A2F1`: attacking. The next of its pictures every third tick, and
// from 96 away it decides again.
static void attacking(Frankenstein* s) {
  set_field(s, FRANKENSTEIN_DP_FRAMES,
            (uint16_t)(field(s, FRANKENSTEIN_DP_FRAMES) + 2));
  const uint16_t ticks = (uint16_t)(field(s, FRANKENSTEIN_DP_ATTACK_TICKS) - 1);
  set_field(s, FRANKENSTEIN_DP_ATTACK_TICKS, ticks);
  spent(s, FRANKENSTEIN_RUN_A2F1);
  if (!took(s, !negative(ticks))) {
    set_field(s, FRANKENSTEIN_DP_ATTACK_TICKS, FRANKENSTEIN_ATTACK_FRAMES);
    const uint16_t next = (uint16_t)(field(s, FRANKENSTEIN_DP_PICTURE) + 2);
    set_field(s, FRANKENSTEIN_DP_PICTURE, next);
    const uint16_t list = field(s, FRANKENSTEIN_DP_ATTACK);
    uint16_t picture = data(s, (uint16_t)(list + next));
    spent(s, FRANKENSTEIN_RUN_A2F9);
    if (!took(s, picture != 0)) {
      PORT_COVER(frankenstein_attack_again);
      set_field(s, FRANKENSTEIN_DP_PICTURE, 0);
      picture = data(s, list);
      spent(s, FRANKENSTEIN_RUN_A308);
    }
    set_record(s, field(s, FRANKENSTEIN_DP_RECORD), ACTOR_META, picture);
    spent(s, FRANKENSTEIN_RUN_A30C);
  }
  uint16_t who;
  const uint16_t gap = nearest(s, 0xa315, field(s, FRANKENSTEIN_DP_X),
                               field(s, FRANKENSTEIN_DP_Y), &who);
  const bool gone = at_least(s, gap, FRANKENSTEIN_ATTACK_ENDS);
  spent(s, FRANKENSTEIN_RUN_A311);
  if (took(s, !gone)) {
    rts(s);
    return;
  }
  PORT_COVER(frankenstein_attack_over);
  set_field(s, FRANKENSTEIN_DP_PICTURE, 0);
  set_field(s, FRANKENSTEIN_DP_FRAMES, 0);
  spent(s, FRANKENSTEIN_RUN_A31E);
  to_deciding(s);
}

// --- Its frame ----------------------------------------------------------------------

// `$81:9FA9`: back from a throw, and a sound if it is on the screen. The
// stretch stops at the sound, or comes back.
static bool heard_if_seen(Frankenstein* s) {
  const uint16_t x = field(s, FRANKENSTEIN_DP_X), y = field(s, FRANKENSTEIN_DP_Y);
  const uint16_t left = data(s, W_FRANKENSTEIN_SCREEN_X);
  const uint16_t top = data(s, W_FRANKENSTEIN_SCREEN_Y);
  bool seen = false;
  spent(s, FRANKENSTEIN_RUN_9FA9);
  if (!took(s, at_least(s, left, x))) {
    spent(s, FRANKENSTEIN_RUN_9FB0);
    if (!took(s, !at_least(s, plus(s, left, FRANKENSTEIN_SCREEN_W), x))) {
      spent(s, FRANKENSTEIN_RUN_9FB8);
      if (!took(s, at_least(s, top, y))) {
        spent(s, FRANKENSTEIN_RUN_9FBF);
        seen = !took(s, !at_least(s, plus(s, top, FRANKENSTEIN_SCREEN_H), y));
      }
    }
  }
  if (!seen) {
    PORT_COVER(frankenstein_throw_unseen);
    rts(s);
    return false;
  }
  PORT_COVER(frankenstein_throw_heard);
  spent(s, FRANKENSTEIN_RUN_9FC7);
  s->c->pc = stop_with(s, FRANKENSTEIN_THROW_SOUND_PC, FRANKENSTEIN_THROW_SOUND);
  return true;
}

static uint32_t rest_of_frame(Frankenstein* s);

// `$81:9F9D`: a draw of 12 in 256, and it throws, if one of its four things
// is free; the stretch stops for its record, or for the sound.
static bool throws(Frankenstein* s) {
  const uint16_t r = draw(s, 0x9f9d);
  const bool not_now = at_least(s, r, FRANKENSTEIN_THROWS_UNDER);
  spent(s, FRANKENSTEIN_RUN_9F9D);
  if (took(s, not_now)) {
    rts(s);
    return false;
  }
  spent(s, FRANKENSTEIN_RUN_9FA6);
  jsr(s, 0x9fa6);
  // A free place among its things, from the last.
  uint16_t at = FRANKENSTEIN_THING_LAST;
  spent(s, FRANKENSTEIN_RUN_9FCF);
  for (;;) {
    const uint16_t thing = field(s, (uint16_t)(FRANKENSTEIN_DP_THINGS + at));
    at_least(s, thing, FRANKENSTEIN_NO_THING);
    spent(s, FRANKENSTEIN_RUN_9FD2);
    if (took(s, thing == FRANKENSTEIN_NO_THING)) break;
    at = less(s, at, FRANKENSTEIN_THING_STRIDE);
    spent(s, FRANKENSTEIN_RUN_9FDA);
    if (!took(s, !negative(at))) {
      PORT_COVER(frankenstein_throws_none_free);
      rts(s);
      return heard_if_seen(s);
    }
  }
  PORT_COVER(frankenstein_throws);
  set_field(s, FRANKENSTEIN_DP_THING_AT, at);
  const uint16_t out = (uint16_t)(field(s, FRANKENSTEIN_DP_THINGS_OUT) + 1);
  set_field(s, FRANKENSTEIN_DP_THINGS_OUT, out);
  spent(s, FRANKENSTEIN_RUN_9FE2);
  // A is still the free place's `$FFFF`; N and Z are the count's.
  s->c->a = FRANKENSTEIN_NO_THING;
  set_nz16(s->c, out);
  s->c->pc = FRANKENSTEIN_RECORD_PC;
  return true;
}

// `$81:A388`: the next picture of its walk every ninth frame, by its way;
// past the middle of the table, mirrored.
static void shows_walk(Frankenstein* s) {
  const uint16_t frames = (uint16_t)(field(s, FRANKENSTEIN_DP_FRAMES) - 1);
  set_field(s, FRANKENSTEIN_DP_FRAMES, frames);
  spent(s, FRANKENSTEIN_RUN_A388);
  if (took(s, !negative(frames))) {
    rts(s);
    return;
  }
  set_field(s, FRANKENSTEIN_DP_FRAMES, FRANKENSTEIN_PICTURE_FRAMES);
  const uint16_t picture =
      (uint16_t)((field(s, FRANKENSTEIN_DP_PICTURE) + 2) & 0x0007u);
  set_field(s, FRANKENSTEIN_DP_PICTURE, picture);
  const uint16_t i =
      (uint16_t)(twice(s, twice(s, field(s, FRANKENSTEIN_DP_WAY))) | picture);
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  set_record(s, record, ACTOR_META, data(s, (uint16_t)(FRANKENSTEIN_PICTURES + i)));
  set_record(s, record, ACTOR_META_BANK, FRANKENSTEIN_PICTURE_BANK_AWAKE);
  const bool mirrored = at_least(s, i, FRANKENSTEIN_MIRRORED_FROM);
  spent(s, FRANKENSTEIN_RUN_A38C);
  const uint16_t flags = record_word(s, record, ACTOR_FLAGS);
  if (took(s, mirrored)) {
    set_record(s, record, ACTOR_FLAGS, flags | FRANKENSTEIN_MIRROR);
    spent(s, FRANKENSTEIN_RUN_A3BE);
  } else {
    set_record(s, record, ACTOR_FLAGS, flags & (uint16_t)~FRANKENSTEIN_MIRROR);
    spent(s, FRANKENSTEIN_RUN_A3B4);
  }
  back(s);
}

// `$81:A115`: the thing in hand is freed; the stretch stops for it.
static uint32_t frees_thing(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A115);
  return stop_with(s, FRANKENSTEIN_FREE_PC, field(s, FRANKENSTEIN_DP_THING));
}

// `$81:A084`: the thing at `$4E` moves, if there is one. Its turns run out
// and it turns towards whoever is nearest it, and with nobody it is freed.
// Its life runs out, and it is freed; it moves, and the ground stops it, and
// it is freed. Nought is that it moved, or there was none.
static uint32_t moves_thing(Frankenstein* s) {
  const uint16_t at = field(s, FRANKENSTEIN_DP_THING_AT);
  const uint16_t thing = field(s, (uint16_t)(FRANKENSTEIN_DP_THINGS + at));
  at_least(s, thing, FRANKENSTEIN_NO_THING);
  spent(s, FRANKENSTEIN_RUN_A084);
  if (!took(s, thing != FRANKENSTEIN_NO_THING)) {
    spent(s, FRANKENSTEIN_RUN_A08D);
    rts(s);
    return 0;
  }
  set_field(s, FRANKENSTEIN_DP_THING, thing);
  const uint16_t turns_at = (uint16_t)(FRANKENSTEIN_DP_THING_TURNS + at);
  const uint16_t turns = (uint16_t)(field(s, turns_at) - 1);
  set_field(s, turns_at, turns);
  spent(s, FRANKENSTEIN_RUN_A090);
  if (!took(s, !negative(turns))) {
    // A few moves more, and turned towards whoever is nearest it.
    set_field(s, turns_at, (uint16_t)((draw(s, 0xa096) & 0x0007u) + 1));
    uint16_t who;
    nearest(s, 0xa0aa, record_word(s, thing, ACTOR_X),
            record_word(s, thing, ACTOR_Y), &who);
    const uint16_t bearing = way_from(s, 0xa0b1, thing, who);
    spent(s, FRANKENSTEIN_RUN_A096);
    if (took(s, bearing == 0)) {
      PORT_COVER(frankenstein_thing_lost);
      return frees_thing(s);
    }
    PORT_COVER(frankenstein_thing_turns);
    const uint16_t way = twice(s, twice(s, bearing));
    set_field(s, (uint16_t)(FRANKENSTEIN_DP_THING_WAY + at), way);
    set_record(s, thing, ACTOR_FLAGS,
               (uint16_t)((record_word(s, thing, ACTOR_FLAGS) &
                           FRANKENSTEIN_THING_FLIPS) |
                          data(s, (uint16_t)(FRANKENSTEIN_THINGS_LOOK + 2 + way))));
    spent(s, FRANKENSTEIN_RUN_A0B8);
  }
  const uint16_t life_at = (uint16_t)(FRANKENSTEIN_DP_THING_LIFE + at);
  const uint16_t life = (uint16_t)(field(s, life_at) - 1);
  spent(s, FRANKENSTEIN_RUN_A0CD);
  if (took(s, negative(life))) {
    PORT_COVER(frankenstein_thing_spent);
    return frees_thing(s);
  }
  set_field(s, life_at, life);
  // Its picture turns over with its life, two bytes a turn.
  const uint16_t turn = twice(s, life & 0x0003u);
  set_field(s, FRANKENSTEIN_DP_MOVED, turn);
  const uint16_t way = field(s, (uint16_t)(FRANKENSTEIN_DP_THING_WAY + at));
  const uint16_t x = plus(s, data(s, (uint16_t)(FRANKENSTEIN_THING_STEPS + way)),
                          record_word(s, thing, ACTOR_X));
  set_field(s, FRANKENSTEIN_DP_TRY_X, x);
  const uint16_t y = plus(s, data(s, (uint16_t)(FRANKENSTEIN_THING_STEPS + 2 + way)),
                          record_word(s, thing, ACTOR_Y));
  set_field(s, FRANKENSTEIN_DP_TRY_Y, y);
  const uint16_t i = (uint16_t)(twice(s, way) | turn);
  set_record(s, thing, ACTOR_META,
             data(s, (uint16_t)(FRANKENSTEIN_THING_PICTURES + i)));
  const bool closed = thing_blocked(s, 0xa102, x, y);
  spent(s, FRANKENSTEIN_RUN_A0D4);
  if (took(s, closed)) {
    PORT_COVER(frankenstein_thing_landed);
    return frees_thing(s);
  }
  PORT_COVER(frankenstein_thing_moved);
  set_record(s, thing, ACTOR_X, x);
  set_record(s, thing, ACTOR_Y, y);
  spent(s, FRANKENSTEIN_RUN_A108);
  back(s);
  return 0;
}

// `$81:A4D3`: alive, and to sleep a frame; or dying, and its things' lives
// ended first.
static uint32_t frame_ends(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A4D3);
  if (took(s, field(s, FRANKENSTEIN_DP_DEAD) == 0)) {
    set_field(s, FRANKENSTEIN_DP_HIT_ID, 0);
    spent(s, FRANKENSTEIN_RUN_A4B1);
    return sleeps(s, FRANKENSTEIN_SLEEP_PC);
  }
  PORT_COVER(frankenstein_dies);
  for (uint16_t i = 0; i <= FRANKENSTEIN_THING_LAST; i += FRANKENSTEIN_THING_STRIDE)
    set_field(s, (uint16_t)(FRANKENSTEIN_DP_THING_LIFE + i), 0);
  spent(s, FRANKENSTEIN_RUN_A4D7);
  return sleeps(s, FRANKENSTEIN_DIES_SLEEP_PC);
}

// `$81:A4D0`: one of its things moves, by the frame, and the frame ends.
static uint32_t moves_one(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A4D0);
  jsr(s, 0xa4d0);
  const uint16_t i = twice(s, data(s, W_SCHED_TICK) & 0x0003u);
  set_field(s, FRANKENSTEIN_DP_THING_AT,
            data(s, (uint16_t)(FRANKENSTEIN_THING_ORDER + i)));
  spent(s, FRANKENSTEIN_RUN_A06B);
  jsr(s, 0xa078);
  const uint32_t stop = moves_thing(s);
  if (stop) return stop;
  rts(s);
  return frame_ends(s);
}

// `$81:A4BD`: every other frame its state, and every frame its walk's
// picture and a thing moved. The state is a routine of its own, gone to by
// `PEA $A4CC : LDA $14 : DEC : PHA : RTS`.
static uint32_t rest_of_frame(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A4BD);
  if (!took(s, (data(s, W_SCHED_TICK) & 0x0001u) != 0)) {
    push16(s->w, s->c, 0xa4cc);
    const uint16_t state = field(s, FRANKENSTEIN_DP_STATE);
    push16(s->w, s->c, (uint16_t)(state - 1));
    spent(s, FRANKENSTEIN_RUN_A4C5);
    (void)pull16(s->w, s->c);
    switch (state) {
      case FRANKENSTEIN_WALKING: walking(s); break;
      case FRANKENSTEIN_TURNING: turning(s); break;
      case FRANKENSTEIN_DECIDING: deciding(s); break;
      case FRANKENSTEIN_ATTACKING: attacking(s); break;
    }
  }
  spent(s, FRANKENSTEIN_RUN_A4CD);
  jsr(s, 0xa4cd);
  shows_walk(s);
  return moves_one(s);
}

// --- The stretches ------------------------------------------------------------------

// `$81:A484`: a player came near. Its handler for being hit, and its entry
// in the list is marked; the stretch stops for that.
static uint32_t found(Frankenstein* s) {
  s->c->a = FRANKENSTEIN_HANDLER_AWAKE;
  s->c->y = FRANKENSTEIN_CODE_BANK;
  set_nz16(s->c, s->c->y);
  thread_set_handler(s->w, s->c);
  s->k->handlers_set++;
  set_field(s, FRANKENSTEIN_DP_DEAD, 0);
  spent(s, FRANKENSTEIN_RUN_A484);
  return stop_with(s, FRANKENSTEIN_MARK_PC, field(s, FRANKENSTEIN_DP_LISTED));
}

// `$81:A496`: a way at random and a step, its health, and it can be hit and
// is drawn among the rest. Then a frame's sleep.
static uint32_t marked(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A496);
  jsr(s, 0xa496);
  wanders(s);
  set_field(s, FRANKENSTEIN_DP_HEALTH, FRANKENSTEIN_HEALTH);
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  set_record(s, record, ACTOR_COLLIDE_ID, FRANKENSTEIN_COLLIDE_AWAKE);
  set_field(s, FRANKENSTEIN_DP_FRAMES, 0);
  set_field(s, FRANKENSTEIN_DP_PICTURE, 0);
  set_data(s, record, FRANKENSTEIN_NOT_ON_TOP & data(s, record));
  spent(s, FRANKENSTEIN_RUN_A499);
  set_field(s, FRANKENSTEIN_DP_HIT_ID, 0);
  spent(s, FRANKENSTEIN_RUN_A4B1);
  return sleeps(s, FRANKENSTEIN_SLEEP_PC);
}

// `$81:A4BA`: a frame.
static uint32_t woke(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A4BA);
  jsr(s, 0xa4ba);
  if (throws(s)) return s->c->pc;
  return rest_of_frame(s);
}

// `$81:9FEA`: a record for a thing, in A. At one of eight places about it,
// by a way drawn, with its turns drawn, and drawn itself. Then the sound, if
// it is seen.
static uint32_t made(Frankenstein* s) {
  const uint16_t thing = s->c->a;
  const uint16_t at = field(s, FRANKENSTEIN_DP_THING_AT);
  set_field(s, (uint16_t)(FRANKENSTEIN_DP_THINGS + at), thing);
  set_field(s, (uint16_t)(FRANKENSTEIN_DP_THING_LIFE + at), FRANKENSTEIN_THING_LIVES);
  set_record(s, thing, ACTOR_THREAD, data(s, W_FRANKENSTEIN_OWNER));
  set_record(s, thing, ACTOR_COLLIDE_ID, FRANKENSTEIN_THING_COLLIDE);
  set_record(s, thing, ACTOR_META_BANK, FRANKENSTEIN_THING_BANK);
  set_field(s, (uint16_t)(FRANKENSTEIN_DP_THING_TURNS + at),
            draw(s, 0xa006) & 0x0003u);
  const uint16_t way =
      twice(s, twice(s, (uint16_t)((draw(s, 0xa00f) & 0x0007u) + 1)));
  set_field(s, (uint16_t)(FRANKENSTEIN_DP_THING_WAY + at), way);
  set_record(s, thing, ACTOR_META,
             data(s, (uint16_t)(FRANKENSTEIN_THINGS_LOOK + way)));
  set_record(s, thing, ACTOR_FLAGS,
             (uint16_t)(data(s, (uint16_t)(FRANKENSTEIN_THINGS_LOOK + 2 + way)) |
                        record_word(s, thing, ACTOR_FLAGS) |
                        FRANKENSTEIN_THING_DRAWN));
  set_record(s, thing, ACTOR_X,
             plus(s, field(s, FRANKENSTEIN_DP_X),
                  data(s, (uint16_t)(FRANKENSTEIN_THINGS_FROM + way))));
  set_record(s, thing, ACTOR_Z, 0);
  set_record(s, thing, ACTOR_Y,
             plus(s, field(s, FRANKENSTEIN_DP_Y),
                  data(s, (uint16_t)(FRANKENSTEIN_THINGS_FROM + 2 + way))));
  spent(s, FRANKENSTEIN_RUN_9FEA);
  back(s);
  if (heard_if_seen(s)) return s->c->pc;
  return rest_of_frame(s);
}

// `$81:9FCE`: after the sound of a throw, the rest of the frame.
static uint32_t heard(Frankenstein* s) {
  rts(s);
  return rest_of_frame(s);
}

// `$81:A11B`: a thing freed. Its place is free, one fewer is out, and the
// frame ends.
static uint32_t freed(Frankenstein* s) {
  set_field(s,
            (uint16_t)(FRANKENSTEIN_DP_THINGS + field(s, FRANKENSTEIN_DP_THING_AT)),
            FRANKENSTEIN_NO_THING);
  set_field(s, FRANKENSTEIN_DP_THINGS_OUT,
            (uint16_t)(field(s, FRANKENSTEIN_DP_THINGS_OUT) - 1));
  spent(s, FRANKENSTEIN_RUN_A11B);
  back(s);
  rts(s);
  return frame_ends(s);
}

// `$81:A4E6`: a frame of its death. Its things move until none is out, and
// then it is paid for.
static uint32_t dies_woke(Frankenstein* s) {
  const uint16_t out = field(s, FRANKENSTEIN_DP_THINGS_OUT);
  spent(s, FRANKENSTEIN_RUN_A4E6);
  if (took(s, out != 0)) return moves_one(s);
  PORT_COVER(frankenstein_died);
  return stop_with(s, FRANKENSTEIN_DIES_PC, out);
}

// `$81:A4F5`: paid for. Its kind's count and its killer's tally, it can no
// longer be touched, and it is heard.
static uint32_t scored(Frankenstein* s) {
  count_up_at(s, FRANKENSTEIN_KILLS);
  // `AND #$8000 : ASL : ROL : ROL`: the killer's side, bit 15, as 0 or 2,
  // and the carry clear.
  const uint16_t side = (field(s, FRANKENSTEIN_DP_HIT_ID) & 0x8000u) ? 2 : 0;
  set_c(s->c, false);
  spent(s, FRANKENSTEIN_RUN_A4F5);
  // `JSL $80:9D6A`: which score slot that side is.
  jsl(s, 0xa500);
  uint16_t slot = 0;
  const uint16_t first_side = data(s, W_SCORE_SLOT_SIDE);
  at_least(s, side, first_side);
  spent(s, FRANKENSTEIN_RUN_9D6A);
  if (!took(s, side == first_side)) {
    slot = 2;
    spent(s, FRANKENSTEIN_RUN_9D72);
  }
  spent(s, FRANKENSTEIN_RUN_9D74);
  rtl(s);
  count_up_at(s, (uint16_t)(W_FRANKENSTEIN_TALLY + slot));
  const uint16_t record = field(s, FRANKENSTEIN_DP_RECORD);
  set_record(s, record, ACTOR_COLLIDE_ID, 0);
  set_record(s, record, ACTOR_META_BANK, FRANKENSTEIN_DEAD_BANK);
  spent(s, FRANKENSTEIN_RUN_A504);
  return stop_with(s, FRANKENSTEIN_CRY_PC, FRANKENSTEIN_CRY);
}

// `$81:A51C`: its last pictures.
static uint32_t cried(Frankenstein* s) {
  spent(s, FRANKENSTEIN_RUN_A51C);
  return stop_with(s, FRANKENSTEIN_LAST_PC, FRANKENSTEIN_LAST_PICTURES);
}

static const struct {
  uint32_t pc;
  uint32_t (*run)(Frankenstein* s);
} STRETCHES[] = {
    {FRANKENSTEIN_FOUND_PC, found},         {FRANKENSTEIN_MARKED_PC, marked},
    {FRANKENSTEIN_WOKE_PC, woke},           {FRANKENSTEIN_MADE_PC, made},
    {FRANKENSTEIN_HEARD_PC, heard},         {FRANKENSTEIN_FREED_PC, freed},
    {FRANKENSTEIN_DIES_WOKE_PC, dies_woke}, {FRANKENSTEIN_SCORED_PC, scored},
    {FRANKENSTEIN_CRIED_PC, cried},
};

bool frankenstein_state_known(uint16_t state) {
  return state == FRANKENSTEIN_WALKING || state == FRANKENSTEIN_TURNING ||
         state == FRANKENSTEIN_DECIDING || state == FRANKENSTEIN_ATTACKING;
}

// The word `at` bytes under the top of the stack.
static uint16_t stacked(const Wram* w, uint16_t s, int at) {
  return wram_r16(w, (uint16_t)(s + 1 + at));
}

bool frankenstein_stack_known(const Wram* w, uint32_t pc, uint16_t s) {
  switch (pc) {
    case FRANKENSTEIN_MADE_PC:
      return stacked(w, s, 0) == FRANKENSTEIN_RET_MAKES &&
             stacked(w, s, 2) == FRANKENSTEIN_RET_THROWS;
    case FRANKENSTEIN_HEARD_PC:
      return stacked(w, s, 0) == FRANKENSTEIN_RET_THROWS;
    case FRANKENSTEIN_FREED_PC:
      return stacked(w, s, 0) == FRANKENSTEIN_RET_MOVE &&
             stacked(w, s, 2) == FRANKENSTEIN_RET_MOVES;
  }
  return true;
}

void frankenstein_run(Wram* w, const Rom* rom, PortCpu* c, FrankensteinWork* k) {
  Frankenstein s = {w, rom, c, k};
  k->v_known = true;
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++) {
    if (STRETCHES[i].pc != c->pc) continue;
    c->pc = STRETCHES[i].run(&s);
    return;
  }
}
