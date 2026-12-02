// The big figure's thread, between its calls -- see port/boss_thread.h.

#include "port/boss_thread.h"

#include "port/bossbg.h"  // where the upload finds the picture
#include "port/coverage.h"
#include "port/frontend.h"  // W_FRAME_COUNT
#include "port/rng.h"
#include "port/vblank.h"  // W_BOSS_PLANE_X: where its plane is scrolled to

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  BossWork* k;
} Boss;

// --- Memory -------------------------------------------------------------------

static uint16_t field(const Boss* b, uint16_t at) {
  return wram_r16(b->w, (uint16_t)(b->c->d + at));
}

static void set_field(Boss* b, uint16_t at, uint16_t v) {
  wram_w16(b->w, (uint16_t)(b->c->d + at), v);
}

// A word of a thing's record.
static uint16_t record_word(const Boss* b, uint16_t record, uint16_t at) {
  return wram_r16(b->w, (uint16_t)(record + at));
}

static void set_record(Boss* b, uint16_t record, uint16_t at, uint16_t v) {
  wram_w16(b->w, (uint16_t)(record + at), v);
}

// A word of one of the thread's tables, which are in its own bank.
static uint16_t table(const Boss* b, uint16_t at) {
  return rom_word(b->rom, (uint32_t)BOSS_THREAD_BANK << 16 | at);
}

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// `EOR #$FFFF : INC`.
static uint16_t negated(uint16_t v) { return (uint16_t)(0u - v); }

static uint16_t boss_x(const Boss* b) { return wram_r16(b->w, W_BOSS_X); }
static uint16_t boss_y(const Boss* b) { return wram_r16(b->w, W_BOSS_Y); }

// `DEC` and `INC` of a word of the direct page.
static uint16_t count_down(Boss* b, uint16_t at) {
  const uint16_t v = (uint16_t)(field(b, at) - 1);
  set_field(b, at, v);
  return v;
}

static uint16_t count_up(Boss* b, uint16_t at) {
  const uint16_t v = (uint16_t)(field(b, at) + 1);
  set_field(b, at, v);
  return v;
}

// --- What the ROM spends, and the flags it leaves -------------------------------
//
// The carry and overflow are kept as the ROM leaves them: a sleep saves them
// on the thread's stack, and a draw adds the carry in. N and Z are set at
// each stop, as the last instruction before it leaves them.

static void spent(Boss* b, BossRun run) { b->k->runs[run]++; }

// A branch: counted if it is taken.
static bool took(Boss* b, bool taken) {
  if (taken) b->k->taken++;
  return taken;
}

static bool carry(const Boss* b) { return flag(b->c, PORT_P_C); }

// `CMP`: the carry is whether `a` is at least `v`...
static bool at_least(Boss* b, uint16_t a, uint16_t v) {
  set_c(b->c, a >= v);
  return a >= v;
}

// ...and the same compare, asking if they are equal.
static bool is(Boss* b, uint16_t a, uint16_t v) {
  at_least(b, a, v);
  return a == v;
}

// `ADC` with the carry as it stands; `CLC : ADC`; `SEC : SBC`.
static uint16_t adc(Boss* b, uint16_t a, uint16_t v) {
  b->k->v_known = true;
  return adc16(b->c, a, v);
}

static uint16_t plus(Boss* b, uint16_t a, uint16_t v) {
  set_c(b->c, false);
  return adc(b, a, v);
}

static uint16_t less(Boss* b, uint16_t a, uint16_t v) {
  set_c(b->c, true);
  b->k->v_known = true;
  return sbc16(b->c, a, v);
}

// `ASL`, and the carry it leaves.
static uint16_t twice(Boss* b, uint16_t v) {
  set_c(b->c, negative(v));
  return (uint16_t)(v << 1);
}

// `SEC : SBC : BPL : EOR #$FFFF : INC`: how far apart, with its two runs.
static uint16_t apart(Boss* b, uint16_t from, uint16_t to, BossRun taken_off,
                      BossRun turned) {
  uint16_t gap = less(b, from, to);
  spent(b, taken_off);
  if (!took(b, !negative(gap))) {
    gap = negated(gap);
    spent(b, turned);
  }
  return gap;
}

// `BIT` of a word: what is left of it after the stop is its overflow, bit 14.
static void bit_test(Boss* b, uint16_t v) {
  set_v(b->c, (v & 0x4000u) != 0);
  b->k->v_known = true;
}

// What a routine called with `PHD` leaves when it pulls it: its carry, and
// an overflow it does not say.
static void called_with_phd(Boss* b, bool c) {
  set_c(b->c, c);
  b->k->v_known = false;
}

// --- Calls, returns and stops -----------------------------------------------------

// A `JSR` or a `JSL` at `at`, and coming back from one.
static void jsr(Boss* b, uint16_t at) {
  push16(b->w, b->c, (uint16_t)(at + 2));
}

static void rts(Boss* b) { (void)pull16(b->w, b->c); }

static void jsl(Boss* b, uint16_t at) {
  push8(b->w, b->c, BOSS_THREAD_BANK);
  push16(b->w, b->c, (uint16_t)(at + 3));
}

static void rtl(Boss* b) {
  (void)pull16(b->w, b->c);
  (void)pull8(b->w, b->c);
}

static void push(Boss* b, uint16_t v) { push16(b->w, b->c, v); }
static uint16_t pull(Boss* b) { return pull16(b->w, b->c); }

// A stop at `pc`: N and Z as `nz` leaves them. Which registers the routine
// there reads is `stop_reads`'s, below.
static uint32_t stop(Boss* b, uint32_t pc, uint16_t nz) {
  set_nz16(b->c, nz);
  return pc;
}

// ...with N and Z given...
static void set_nz(Boss* b, bool n, bool z) {
  PortCpu* c = b->c;
  c->p = (uint8_t)(c->p & ~(PORT_P_N | PORT_P_Z));
  if (n) c->p |= PORT_P_N;
  if (z) c->p |= PORT_P_Z;
}

static uint32_t stop_flags(Boss* b, uint32_t pc, bool n, bool z) {
  set_nz(b, n, z);
  return pc;
}

// ...with A, loaded last: a sleep, a sound, a record freed...
static uint32_t stop_a(Boss* b, uint32_t pc, uint16_t a) {
  b->c->a = a;
  return stop(b, pc, a);
}

// ...and with A and Y, Y last: `LDA #job : LDY #bank`.
static uint32_t stop_ay(Boss* b, uint32_t pc, uint16_t a, uint16_t y) {
  b->c->a = a;
  b->c->y = y;
  return stop(b, pc, y);
}

// --- What it calls ----------------------------------------------------------------

// `JSL rng_next` at `at`, which adds the carry in.
static uint16_t draw(Boss* b, uint16_t at) {
  RngResult r;
  if (b->k->at_draw && b->k->draws == 0) *b->k->at_draw = *b->k;
  jsl(b, at);
  rng_next(b->w, carry(b), &r);
  rtl(b);
  b->k->draw_twice[b->k->draws++] = r.v;
  set_c(b->c, r.c);
  set_v(b->c, r.v);
  b->k->v_known = true;
  return r.a;
}

// `JSR boss_step` at `at`, `how` fast. True if it got nowhere. N and Z are
// left as it leaves them, for a stop just after.
static bool step(Boss* b, uint16_t at, uint16_t how) {
  BossStepRegs r;
  jsr(b, at);
  boss_step_counted(b->w, b->rom, b->c->d, how, &r,
                    &b->k->steps[b->k->step_count++]);
  rts(b);
  set_nz(b, r.n, r.z);
  set_c(b->c, r.c);
  // Its last sum is a pass counter of 8 or 0 less 8, which cannot overflow.
  set_v(b->c, false);
  b->k->v_known = true;
  return r.c;
}

// A stop just after a step, with the flags it left.
static uint32_t stop_after_step(Boss* b, uint32_t pc) {
  (void)b;
  return pc;
}

// `$82:897E`: the record of the nearer player within `reach` of a point, or
// nought -- and nought too if what answered is not a player.
static uint16_t player_within(Boss* b, uint16_t reach, uint16_t x, uint16_t y) {
  PlayerPickRegs* r = &b->k->looks[b->k->look_count++];
  jsl(b, 0x897e);
  player_in_range(b->w, reach, x, y, r);
  rtl(b);
  called_with_phd(b, r->c);

  // `PHA : TAY : LDX $0028,Y : PLA`.
  push(b, r->a);
  const uint16_t id = record_word(b, r->a, ACTOR_COLLIDE_ID);
  uint16_t player = pull(b);
  spent(b, BOSS_RUN_897E);
  if (!took(b, is(b, id, BOSS_ID_PLAYER_A))) {
    spent(b, BOSS_RUN_898D);
    if (!took(b, is(b, id, BOSS_ID_PLAYER_B))) {
      PORT_COVER(boss_saw_no_player);
      took(b, true);  // a `BRA` to the next instruction
      player = 0;
      spent(b, BOSS_RUN_8992);
    }
  }
  spent(b, BOSS_RUN_RTS);
  rts(b);
  return player;
}

// `JSR $897E` at `at`, from where the figure stands.
static uint16_t player_near(Boss* b, uint16_t reach, uint16_t at) {
  jsr(b, at);
  return player_within(b, reach, boss_x(b), boss_y(b));
}

// `$82:8998`: which of the eight ways a point is from the figure, or 0 for
// where it stands.
static uint16_t way_to(Boss* b, uint16_t to_x, uint16_t to_y) {
  wram_w16(b->w, 0x00a2, to_x);
  wram_w16(b->w, 0x00a4, to_y);

  // The table's row is by Y: level, the point below, the point above.
  uint16_t at = 0;
  const bool level = is(b, boss_y(b), to_y);
  spent(b, BOSS_RUN_8998);
  if (!took(b, level)) {
    at = twice(b, twice(b, adc(b, at, 1)));  // the compare's carry: 1 or 2
    spent(b, BOSS_RUN_89A9);
  }
  // ...and its column by X, the same.
  const bool in_line = is(b, boss_x(b), to_x);
  spent(b, BOSS_RUN_89B0);
  if (!took(b, in_line)) {
    at = adc(b, at, 1);
    spent(b, BOSS_RUN_89B8);
  }
  spent(b, BOSS_RUN_89BD);
  rts(b);
  return rom_word(b->rom, 0x8289c5u + at) & 0x00ffu;
}

// `$82:9204`: face the nearer player. Its facing is `$FFFF` for the first
// four ways, which are to its east, as it is drawn facing west; else nought.
static uint16_t face_player(Boss* b) {
  jsl(b, 0x920d);
  PlayerPickRegs* r = &b->k->bearings[b->k->bearing_count++];
  player_bearing(b->w, b->rom, BOSS_SIGHT, boss_x(b), boss_y(b), r);
  rtl(b);
  called_with_phd(b, r->c);

  uint16_t facing = 0xffff;
  spent(b, BOSS_RUN_9204);
  if (!took(b, !at_least(b, r->a, 5))) {
    facing = 0;
    spent(b, BOSS_RUN_9219);
  }
  set_field(b, BOSS_DP_FACING, facing);
  spent(b, BOSS_RUN_921C);
  rts(b);
  return facing;
}

// It is going to where a thing is.
static void aim_at(Boss* b, uint16_t thing) {
  set_field(b, BOSS_DP_TO_X, record_word(b, thing, ACTOR_X));
  set_field(b, BOSS_DP_TO_Y, record_word(b, thing, ACTOR_Y));
}

// --- What it does next ------------------------------------------------------
//
// Each of these names the state and stops on the `RTS` the state would
// return by.

static uint32_t begin_lining_up(Boss* b);

// `$82:8A34`: a rampage, for 48 frames and a draw more. Its way is turned to
// the next diagonal.
static uint32_t begin_rampage(Boss* b) {
  PORT_COVER(boss_rampages);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_RAMPAGING);
  set_field(b, BOSS_DP_TEMPER, BOSS_TEMPER_RAMPAGE);
  set_field(b, BOSS_DP_TIMER, plus(b, draw(b, 0x8a3e), 0x30));
  const uint16_t way =
      plus(b, plus(b, field(b, BOSS_DP_WAY), 8) & 0x0038u, 8);
  set_field(b, BOSS_DP_WAY, way);
  spent(b, BOSS_RUN_8A34);
  return stop(b, BOSS_RAMPAGE_BEGUN_RTS_PC, way);
}

// `$82:8B06`: to the point at `$20`, which is first put on the figure's own
// four-pixel grid so that a step of two can land on it.
static uint32_t begin_going(Boss* b) {
  PORT_COVER(boss_goes_to_point);
  set_field(b, BOSS_DP_SCRATCH, boss_x(b) & 3);
  set_field(b, BOSS_DP_TO_X,
            (field(b, BOSS_DP_TO_X) & 0xfffcu) | field(b, BOSS_DP_SCRATCH));
  set_field(b, BOSS_DP_SCRATCH, boss_y(b) & 3);
  set_field(b, BOSS_DP_TO_Y,
            (field(b, BOSS_DP_TO_Y) & 0xfffcu) | field(b, BOSS_DP_SCRATCH));
  set_field(b, BOSS_DP_STATE, BOSS_STATE_GOING);
  spent(b, BOSS_RUN_8B06);
  return stop(b, BOSS_GOING_BEGUN_RTS_PC, BOSS_STATE_GOING);
}

// `$82:8B85`.
static uint32_t begin_stamping(Boss* b) {
  PORT_COVER(boss_stamps);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_STAMPING);
  set_field(b, BOSS_DP_TIMER, BOSS_STAMP_FRAMES);
  spent(b, BOSS_RUN_8B85);
  return stop(b, BOSS_STAMP_BEGUN_RTS_PC, BOSS_STAMP_FRAMES);
}

// `$82:8C5F`: north or south, to its row.
static uint32_t begin_home(Boss* b) {
  PORT_COVER(boss_goes_home);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_HOME);
  uint16_t way = 0x0008;
  spent(b, BOSS_RUN_8C5F);
  if (!took(b, at_least(b, boss_y(b), field(b, BOSS_DP_HOME_Y)))) {
    way = 0x0028;
    spent(b, BOSS_RUN_8C6E);
  }
  set_field(b, BOSS_DP_WAY, way);
  set_field(b, BOSS_DP_TIMER, BOSS_HOME_FRAMES);
  spent(b, BOSS_RUN_8C71);
  return stop(b, BOSS_HOME_BEGUN_RTS_PC, BOSS_HOME_FRAMES);
}

// `$82:8CBD`: it turns to the player, and will spit from the side it faces.
static uint32_t begin_lining_up(Boss* b) {
  PORT_COVER(boss_lines_up);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_LINING_UP);
  spent(b, BOSS_RUN_8CBD);
  jsr(b, 0x8cc2);
  const uint16_t side = (face_player(b) & 0x8000u) | 0x000fu;
  set_field(b, BOSS_DP_SPIT_FACING, side);
  spent(b, BOSS_RUN_8CC5);
  return stop(b, BOSS_LINE_UP_BEGUN_RTS_PC, side);
}

// `$82:89D2`: nothing in mind. One time in thirteen it rampages; else it
// paces for up to 63 frames, east or west, or with under 8 drawn goes to spit.
static uint32_t choose(Boss* b) {
  set_field(b, BOSS_DP_STATE, BOSS_STATE_PACING);
  const uint16_t drawn = draw(b, 0x89d7);
  spent(b, BOSS_RUN_89D2);
  if (took(b, !at_least(b, drawn, 0x0014))) {
    spent(b, BOSS_RUN_8A31);
    return begin_rampage(b);
  }
  const uint16_t frames = drawn & 0x003fu;
  set_field(b, BOSS_DP_TIMER, frames);
  spent(b, BOSS_RUN_89E0);
  if (took(b, !at_least(b, frames, 0x0008))) {
    spent(b, BOSS_RUN_8A2E);
    return begin_lining_up(b);
  }
  PORT_COVER(boss_paces);
  const uint16_t way = plus(b, draw(b, 0x89ea) & 0x0020u, 0x0018);
  set_field(b, BOSS_DP_WAY, way);
  spent(b, BOSS_RUN_89EA);
  return stop(b, BOSS_CHOSE_RTS_PC, way);
}

// --- The states -------------------------------------------------------------

// `$82:8A0E`: a step the way it paces.
static uint32_t pacing_step(Boss* b) {
  step(b, 0x8a11, BOSS_STEP_PLAIN);
  spent(b, BOSS_RUN_8A0E);
  return stop_after_step(b, BOSS_PACED_RTS_PC);
}

// `$82:89F8`.
static uint32_t pacing(Boss* b) {
  const uint16_t player = player_near(b, BOSS_SIGHT, 0x8a01);
  spent(b, BOSS_RUN_89F8);
  if (took(b, player != 0)) {
    // A player in sight: three times in four it goes to them.
    const uint16_t drawn = draw(b, 0x8a15) & 0x0003u;
    spent(b, BOSS_RUN_8A15);
    if (took(b, drawn != 0)) {
      aim_at(b, player);
      spent(b, BOSS_RUN_8A21);
      return begin_going(b);
    }
    spent(b, BOSS_RUN_8A1E);
    return choose(b);
  }
  const uint16_t left = count_down(b, BOSS_DP_TIMER);
  spent(b, BOSS_RUN_8A07);
  if (!took(b, !negative(left))) return stop(b, BOSS_CHOOSE_CALL_PC, left);
  return pacing_step(b);
}

// `$82:8A79`: stuck, so another way, by the one it had and a draw.
static uint32_t turn_away(Boss* b) {
  PORT_COVER(boss_turns_away);
  const uint16_t at = plus(b, draw(b, 0x8a79) & 0x0006u, field(b, BOSS_DP_WAY));
  const uint16_t way = table(b, (uint16_t)(0x8abe + at));
  set_field(b, BOSS_DP_WAY, way);
  spent(b, BOSS_RUN_8A79);
  return stop(b, BOSS_TURNED_RTS_PC, way);
}

// `$82:8A58`.
static uint32_t rampaging(Boss* b) {
  spent(b, BOSS_RUN_8A58);
  if (took(b, negative(field(b, BOSS_DP_TEMPER)))) {
    // Stung: it goes for the nearer player.
    PORT_COVER(boss_stung_rampaging);
    set_field(b, BOSS_DP_TEMPER, BOSS_TEMPER_CALM);
    spent(b, BOSS_RUN_8A9D);
    const uint16_t player = player_near(b, BOSS_SIGHT, 0x8aab);
    set_field(b, BOSS_DP_PLAYER, player);
    aim_at(b, player);
    spent(b, BOSS_RUN_8AAE);
    return begin_lining_up(b);
  }
  const uint16_t left = count_down(b, BOSS_DP_TIMER);
  spent(b, BOSS_RUN_8A5C);
  if (took(b, negative(left))) {
    // Run out: it stamps, or goes to spit, by the frame.
    set_field(b, BOSS_DP_TEMPER, BOSS_TEMPER_CALM);
    spent(b, BOSS_RUN_8A8A);
    if (took(b, (wram_r16(b->w, W_FRAME_COUNT) & 0x0001u) != 0)) {
      spent(b, BOSS_RUN_8A9A);
      return begin_stamping(b);
    }
    spent(b, BOSS_RUN_8A97);
    return begin_lining_up(b);
  }
  static const struct {
    BossRun run;
    uint16_t call;
  } STEPS[] = {
      {BOSS_RUN_8A60, 0x8a63}, {BOSS_RUN_8A68, 0x8a6b}, {BOSS_RUN_8A70, 0x8a73}};
  for (int i = 0; i < 3; i++) {
    const bool stuck = step(b, STEPS[i].call, BOSS_STEP_FAST);
    spent(b, STEPS[i].run);
    if (took(b, stuck)) return turn_away(b);
  }
  return stop_after_step(b, BOSS_RAMPAGED_RTS_PC);
}

// `$82:8B7F`: there, or as near as it gets.
static uint32_t arrived(Boss* b) {
  spent(b, BOSS_RUN_8B7F);
  return begin_stamping(b);
}

// `$82:8B2E`.
static uint32_t going(Boss* b) {
  const uint16_t to_x = field(b, BOSS_DP_TO_X);
  const uint16_t to_y = field(b, BOSS_DP_TO_Y);
  spent(b, BOSS_RUN_8B2E);
  jsr(b, 0x8b32);
  const uint16_t way = way_to(b, to_x, to_y);
  spent(b, BOSS_RUN_8B35);
  if (took(b, way == 0)) return arrived(b);
  set_field(b, BOSS_DP_WAY, twice(b, twice(b, twice(b, way))));

  // In the same eight pixels both ways is there.
  set_field(b, BOSS_DP_SCRATCH, field(b, BOSS_DP_TO_X) & 0xfff8u);
  const bool same_x =
      is(b, boss_x(b) & 0xfff8u, field(b, BOSS_DP_SCRATCH));
  spent(b, BOSS_RUN_8B38);
  if (!took(b, !same_x)) {
    set_field(b, BOSS_DP_SCRATCH, field(b, BOSS_DP_TO_Y) & 0xfff8u);
    const bool same_y =
        is(b, boss_y(b) & 0xfff8u, field(b, BOSS_DP_SCRATCH));
    spent(b, BOSS_RUN_8B4E);
    if (took(b, same_y)) return arrived(b);
  }

  bool stuck = step(b, 0x8b62, BOSS_STEP_FAST);
  spent(b, BOSS_RUN_8B5F);
  if (!took(b, stuck)) {
    stuck = step(b, 0x8b6a, BOSS_STEP_FAST);
    spent(b, BOSS_RUN_8B67);
    if (!took(b, stuck)) return stop_after_step(b, BOSS_WENT_RTS_PC);
  }
  // Stuck. With a player right by it stamps, and else gives up for home.
  PORT_COVER(boss_stuck_going);
  const uint16_t player = player_near(b, 0x0018, 0x8b79);
  spent(b, BOSS_RUN_8B70);
  if (took(b, player == 0)) {
    spent(b, BOSS_RUN_8B82);
    return begin_home(b);
  }
  return arrived(b);
}

// `$82:8BCB`: nobody to mind. One time in four it goes home.
static uint32_t nobody_near(Boss* b) {
  const uint16_t drawn = draw(b, 0x8bcb) & 0x0003u;
  spent(b, BOSS_RUN_8BCB);
  if (took(b, drawn != 0)) {
    spent(b, BOSS_RUN_8BE2);
    return begin_rampage(b);
  }
  spent(b, BOSS_RUN_8BD4);
  return begin_home(b);
}

// One offset of a hop: 32 to 95, and the other way when its bit 1 is set.
static void hop_offset(Boss* b, uint16_t draw_at, uint16_t at, BossRun drawn,
                       BossRun turned) {
  const uint16_t off = plus(b, draw(b, draw_at) & 0x003fu, 0x0020);
  set_field(b, at, off);
  spent(b, drawn);
  if (!took(b, (off & 0x0002u) == 0)) {
    set_field(b, at, negated(off));
    spent(b, turned);
  }
}

// `$82:8C02`: somebody right under it, so it goes to a point a hop away.
static uint32_t hop(Boss* b) {
  PORT_COVER(boss_hops);
  hop_offset(b, 0x8c02, BOSS_DP_SCRATCH, BOSS_RUN_8C02, BOSS_RUN_8C14);
  hop_offset(b, 0x8c1c, BOSS_DP_SCRATCH + 2, BOSS_RUN_8C1C, BOSS_RUN_8C2E);
  set_field(b, BOSS_DP_TO_X, plus(b, boss_x(b), field(b, BOSS_DP_SCRATCH)));
  set_field(b, BOSS_DP_TO_Y,
            plus(b, boss_y(b), field(b, BOSS_DP_SCRATCH + 2)));
  spent(b, BOSS_RUN_8C36);
  return begin_going(b);
}

// Is a thing one the figure minds: a player, or the third kind it does?
static bool minded(Boss* b, uint16_t id) {
  spent(b, BOSS_RUN_8B9C);
  if (took(b, is(b, id, BOSS_ID_PLAYER_A))) return true;
  spent(b, BOSS_RUN_8BB0);
  if (took(b, is(b, id, BOSS_ID_PLAYER_B))) return true;
  spent(b, BOSS_RUN_8BB5);
  return took(b, is(b, id, BOSS_ID_MINDED));
}

// `$82:8B90`.
static uint32_t stamping(Boss* b) {
  spent(b, BOSS_RUN_8B90);
  if (took(b, negative(field(b, BOSS_DP_TEMPER)))) {
    PORT_COVER(boss_stung_stamping);
    spent(b, BOSS_RUN_8BE2);
    return begin_rampage(b);
  }
  // Its stride runs three times as fast as it stamps.
  count_down(b, BOSS_DP_STRIDE_LEFT);
  count_down(b, BOSS_DP_STRIDE_LEFT);
  const uint16_t left = count_down(b, BOSS_DP_TIMER);
  spent(b, BOSS_RUN_8B94);
  if (took(b, !negative(left))) {
    // The job that shakes the screen, for the harness to queue.
    spent(b, BOSS_RUN_8BD7);
    return stop_ay(b, BOSS_SHAKE_PC, 0x8c49, BOSS_THREAD_BANK);
  }

  // Done. What it does next is by what is nearest, and how near.
  jsl(b, 0x8ba2);
  uint16_t gap = 0;
  const uint16_t thing = actor_nearest_counted(b->w, boss_x(b), boss_y(b),
                                               &gap, &b->k->nearest);
  b->k->sought = true;
  rtl(b);
  called_with_phd(b, false);
  if (!minded(b, record_word(b, thing, ACTOR_COLLIDE_ID))) {
    took(b, true);
    spent(b, BOSS_RUN_8BBA);
    return nobody_near(b);
  }

  spent(b, BOSS_RUN_8BBC);
  if (took(b, !at_least(b, gap, 0x0020))) return hop(b);
  spent(b, BOSS_RUN_8BC1);
  if (took(b, !at_least(b, gap, 0x0068))) {
    spent(b, BOSS_RUN_8BFF);
    return begin_lining_up(b);
  }
  spent(b, BOSS_RUN_8BC6);
  if (took(b, !at_least(b, gap, 0x0078))) {
    PORT_COVER(boss_closes_in);
    aim_at(b, player_near(b, 0x0078, 0x8bee));
    spent(b, BOSS_RUN_8BE5);
    return begin_going(b);
  }
  return nobody_near(b);
}

// `$82:8C79`.
static uint32_t going_home(Boss* b) {
  spent(b, BOSS_RUN_8C79);
  if (took(b, negative(field(b, BOSS_DP_TEMPER)))) {
    PORT_COVER(boss_stung_going_home);
    spent(b, BOSS_RUN_8CAA);
    return begin_rampage(b);
  }
  const uint16_t off = apart(b, boss_y(b), field(b, BOSS_DP_HOME_Y),
                             BOSS_RUN_8C7D, BOSS_RUN_8C85);
  spent(b, BOSS_RUN_8C89);
  if (took(b, !at_least(b, off, 0x0002))) {
    PORT_COVER(boss_got_home);
    spent(b, BOSS_RUN_8CAD);
    return choose(b);
  }
  const bool stuck = step(b, 0x8c91, BOSS_STEP_PLAIN);
  spent(b, BOSS_RUN_8C8E);
  if (took(b, stuck)) {
    spent(b, BOSS_RUN_8CAA);
    return begin_rampage(b);
  }
  const uint16_t left = count_down(b, BOSS_DP_TIMER);
  spent(b, BOSS_RUN_8C96);
  if (took(b, !negative(left))) return stop(b, BOSS_HOME_RTS_PC, left);
  // Too long about it: a player within 120 and it goes to them.
  const uint16_t player = player_near(b, 0x0078, 0x8ca3);
  spent(b, BOSS_RUN_8C9A);
  if (took(b, player != 0)) {
    PORT_COVER(boss_home_gives_up);
    aim_at(b, player);
    spent(b, BOSS_RUN_8CB0);
    return begin_going(b);
  }
  return stop(b, BOSS_HOME_RTS_PC, player);
}

// `$82:8D4E`: no player, or no way to the spot.
static uint32_t lose_patience(Boss* b) {
  set_field(b, BOSS_DP_SPIT_FACING, 0);
  spent(b, BOSS_RUN_8D4E);
  return begin_rampage(b);
}

// `$82:8D53`: stung, or the player is too close beside it to spit at.
static uint32_t go_to_player(Boss* b) {
  PORT_COVER(boss_goes_to_player);
  set_field(b, BOSS_DP_TEMPER, BOSS_TEMPER_CALM);
  set_field(b, BOSS_DP_SPIT_FACING, 0);
  aim_at(b, field(b, BOSS_DP_PLAYER));
  spent(b, BOSS_RUN_8D53);
  return begin_going(b);
}

static uint32_t in_place(Boss* b);

// `$82:8CCE`.
static uint32_t lining_up(Boss* b) {
  const uint16_t player = player_near(b, BOSS_SIGHT, 0x8cd7);
  set_field(b, BOSS_DP_PLAYER, player);
  spent(b, BOSS_RUN_8CCE);
  if (took(b, player == 0)) {
    PORT_COVER(boss_lost_player);
    return lose_patience(b);
  }
  spent(b, BOSS_RUN_8CDF);
  if (took(b, negative(field(b, BOSS_DP_TEMPER)))) return go_to_player(b);

  const uint16_t gap = apart(b, record_word(b, player, ACTOR_X), boss_x(b),
                             BOSS_RUN_8CE3, BOSS_RUN_8CEC);
  spent(b, BOSS_RUN_8CF0);
  if (took(b, !at_least(b, gap, 0x0020))) return go_to_player(b);

  // The spot: 72 to the side it faces, and 32 above.
  uint16_t aside = 0x0048;
  spent(b, BOSS_RUN_8CF5);
  if (!took(b, !negative(field(b, BOSS_DP_SPIT_FACING)))) {
    aside = negated(aside);
    spent(b, BOSS_RUN_8CFC);
  }
  const uint16_t spot_x = plus(b, aside, record_word(b, player, ACTOR_X));
  set_field(b, BOSS_DP_SPOT_X, spot_x);
  const uint16_t spot_y = plus(b, record_word(b, player, ACTOR_Y), 0xffe0);
  set_field(b, BOSS_DP_SPOT_Y, spot_y);

  // Within 18 of it both ways is there.
  const uint16_t off_x =
      apart(b, spot_x, boss_x(b), BOSS_RUN_8D00, BOSS_RUN_8D17);
  spent(b, BOSS_RUN_8D1B);
  if (!took(b, at_least(b, off_x, 0x0012))) {
    const uint16_t off_y =
        apart(b, spot_y, boss_y(b), BOSS_RUN_8D20, BOSS_RUN_8D28);
    spent(b, BOSS_RUN_8D2C);
    if (!took(b, at_least(b, off_y, 0x0012))) {
      took(b, true);
      spent(b, BOSS_RUN_8D31);
      return in_place(b);
    }
  }

  jsr(b, 0x8d37);
  const uint16_t way = way_to(b, spot_x, spot_y);
  spent(b, BOSS_RUN_8D33);
  if (took(b, way == 0)) return in_place(b);
  set_field(b, BOSS_DP_WAY, twice(b, twice(b, twice(b, way))));
  const bool stuck = step(b, 0x8d44, BOSS_STEP_FAST);
  spent(b, BOSS_RUN_8D3C);
  if (took(b, stuck)) {
    PORT_COVER(boss_stuck_lining_up);
    return lose_patience(b);
  }
  const uint16_t facing = field(b, BOSS_DP_SPIT_FACING);
  set_field(b, BOSS_DP_FACING, facing);
  spent(b, BOSS_RUN_8D49);
  return stop(b, BOSS_LINED_UP_RTS_PC, facing);
}

// --- Its turn ---------------------------------------------------------------

// `$82:957E`: to the state, by an `RTS` that comes back to the turn's end.
static uint32_t state_goes(Boss* b) {
  push(b, (uint16_t)BOSS_STATE_PC);
  const uint16_t to = (uint16_t)(field(b, BOSS_DP_STATE) - 1);
  push(b, to);
  spent(b, BOSS_RUN_957E);
  return stop(b, BOSS_STATE_PC, to);
}

// `$82:892E`: picture `which` of its four, its offset mirrored if it is.
// Stops on the upload that draws it.
static uint32_t picture(Boss* b, uint16_t which) {
  const uint16_t at = twice(b, twice(b, which));
  wram_w16(b->w, BOSS_BG_DP_SRC, table(b, (uint16_t)(0x895e + at)));
  wram_w16(b->w, BOSS_BG_DP_SRC_BANK, table(b, (uint16_t)(0x8960 + at)));
  uint16_t dx = table(b, (uint16_t)(0x896e + at));
  const uint16_t facing = field(b, BOSS_DP_FACING);
  bit_test(b, facing);
  spent(b, BOSS_RUN_892E);
  if (!took(b, !negative(facing))) {
    dx = negated(dx);
    spent(b, BOSS_RUN_8944);
  }
  wram_w16(b->w, W_BOSS_DRAW_DX, dx);
  wram_w16(b->w, W_BOSS_DRAW_DY, table(b, (uint16_t)(0x8970 + at)));
  spent(b, BOSS_RUN_8948);

  const bool mirrored = took(b, facing != 0);
  if (mirrored) {
    PORT_COVER(boss_picture_mirrored);
    spent(b, BOSS_RUN_895A);
    jsr(b, 0x895a);
    spent(b, BOSS_RUN_891D);
  } else {
    spent(b, BOSS_RUN_8955);
    jsr(b, 0x8955);
    spent(b, BOSS_RUN_890C);
  }
  wram_w16(b->w, W_BOSS_PLANE_AT_X, mirrored ? 0x0032 : 0x003c);
  wram_w16(b->w, W_BOSS_PLANE_AT_Y, BOSS_THREAD_BANK);
  return stop(b, mirrored ? BOSS_PICTURE_FLIP_PC : BOSS_PICTURE_PC,
              BOSS_THREAD_BANK);
}

// `JSL $8280E0` at `at`: has the last picture not gone up yet?
static bool picture_waits(Boss* b, uint16_t at) {
  jsl(b, at);
  const uint16_t cursor = wram_r16(b->w, W_BG_DMA_CURSOR);
  rtl(b);
  spent(b, BOSS_RUN_80E0);
  return cursor != 0;
}

// `$82:9579`: its stride's next picture when that is due and the last has
// gone up, and then the state.
static uint32_t turn(Boss* b) {
  set_field(b, BOSS_DP_SCORED, 0);
  spent(b, BOSS_RUN_9579);
  jsr(b, 0x957b);

  const uint16_t left = count_down(b, BOSS_DP_STRIDE_LEFT);
  spent(b, BOSS_RUN_9220);
  if (!took(b, !negative(left))) {
    const bool waits = picture_waits(b, 0x9224);
    spent(b, BOSS_RUN_9224);
    if (!took(b, waits)) {
      PORT_COVER(boss_strides);
      set_field(b, BOSS_DP_STRIDE_LEFT, BOSS_STRIDE_FRAMES);
      const uint16_t stride = (uint16_t)(field(b, BOSS_DP_STRIDE) + 1) & 3;
      set_field(b, BOSS_DP_STRIDE, stride);
      const uint16_t which = table(b, (uint16_t)(0x9240 + twice(b, stride)));
      spent(b, BOSS_RUN_922A);
      jsr(b, 0x923c);
      return picture(b, which);
    }
    PORT_COVER(boss_stride_waits);
  }
  spent(b, BOSS_RUN_RTS);
  rts(b);
  return state_goes(b);
}

static uint32_t spits(Boss* b);

// `$80:8475`, called from `$82:95A4` with nought for the handler and its
// bank: from now on nobody is told of its hits.
static void handler_cleared(Boss* b) {
  spent(b, BOSS_RUN_95A4);
  jsl(b, 0x95a4);
  const uint16_t slot = wram_r16(b->w, W_SCHED_CUR_TASK);
  wram_w16(b->w, (uint16_t)(W_THREAD_HANDLER + slot), 0);
  wram_w16(b->w, (uint16_t)(W_THREAD_HANDLER_BANK + slot), 0);
  spent(b, BOSS_RUN_8475);
  rtl(b);
}

// `$82:95B7` on: the first of its four parts, to be freed.
static uint32_t scored(Boss* b) {
  spent(b, BOSS_RUN_95B7);
  return stop_a(b, BOSS_PART_FREE_A_PC, field(b, BOSS_DP_PARTS));
}

// `$82:95A0`, `$3A` set: it dies. While a spit of its is out it goes on
// moving them, and comes back here when it wakes; then the one who landed the
// last blow is paid, if a player did.
static uint32_t dies(Boss* b) {
  spent(b, BOSS_RUN_95A0);
  handler_cleared(b);
  spent(b, BOSS_RUN_95A8);
  if (took(b, field(b, BOSS_DP_SPITS) != 0)) {
    PORT_COVER(boss_dies_spits_out);
    return spits(b);
  }
  const uint16_t by = field(b, BOSS_DP_SCORED);
  spent(b, BOSS_RUN_95AC);
  if (took(b, by == 0)) {
    PORT_COVER(boss_dies_unpaid);
    return scored(b);
  }
  PORT_COVER(boss_dies_paid);
  b->c->x = BOSS_AWARD;
  return stop(b, BOSS_SCORE_PC, by);
}

// `$82:959C`.
static uint32_t wakes(Boss* b) {
  spent(b, BOSS_RUN_959C);
  if (!took(b, field(b, BOSS_DP_DEAD) == 0)) return dies(b);
  return turn(b);
}

// `$82:95BD`, `$82:95C3` and `$82:95C9`: the next of its parts.
static uint32_t part_freed_a(Boss* b) {
  spent(b, BOSS_RUN_95BD);
  return stop_a(b, BOSS_PART_FREE_B_PC, field(b, BOSS_DP_PARTS + 2));
}

static uint32_t part_freed_b(Boss* b) {
  spent(b, BOSS_RUN_95C3);
  return stop_a(b, BOSS_PART_FREE_C_PC, field(b, BOSS_DP_PARTS + 4));
}

static uint32_t part_freed_c(Boss* b) {
  spent(b, BOSS_RUN_95C9);
  return stop_a(b, BOSS_PART_FREE_D_PC, field(b, BOSS_DP_PARTS + 6));
}

// `$82:95CF`: two frames' sleep.
static uint32_t death_waits(Boss* b) {
  spent(b, BOSS_RUN_95CF);
  return stop_a(b, BOSS_DEATH_SLEEP_PC, BOSS_FLASH_SLEEP);
}

// `$82:95E3`: the mosaic queued for the frame's end.
static uint32_t flash(Boss* b) {
  spent(b, BOSS_RUN_95E3);
  return stop_ay(b, BOSS_FLASH_QUEUE_PC, BOSS_JOB_MOSAIC, BOSS_THREAD_BANK);
}

// `$82:95D6`: on until a tick with none of bits 1-4, and then the flashes.
static uint32_t death_woke(Boss* b) {
  spent(b, BOSS_RUN_95D6);
  if (took(b, (wram_r16(b->w, W_SCHED_TICK) & BOSS_DEATH_TICK_MASK) != 0)) {
    PORT_COVER(boss_death_waits);
    return death_waits(b);
  }
  PORT_COVER(boss_death_flashes);
  set_field(b, BOSS_DP_FLASHES_LEFT, BOSS_FLASHES);
  spent(b, BOSS_RUN_95DE);
  return flash(b);
}

// `$82:95ED`: two frames between flashes.
static uint32_t flash_queued(Boss* b) {
  spent(b, BOSS_RUN_95ED);
  return stop_a(b, BOSS_FLASH_SLEEP_PC, BOSS_FLASH_SLEEP);
}

// `$82:95F4`: the next flash, or its plane cleared after the last.
static uint32_t flash_slept(Boss* b) {
  const uint16_t left = count_down(b, BOSS_DP_FLASHES_LEFT);
  spent(b, BOSS_RUN_95F4);
  if (took(b, left != 0)) return flash(b);
  PORT_COVER(boss_flashes_over);
  return stop(b, BOSS_PLANE_CLEAR_PC, left);
}

// `$82:95FC`: a neighbour begun where it stood, which `thread_spawn` reads
// at `$00` and `$02` (where a spit starts, the rest of the time), with
// nothing at `$06`.
static uint32_t plane_cleared(Boss* b) {
  set_field(b, BOSS_DP_SPIT_FROM_X, boss_x(b));
  set_field(b, BOSS_DP_SPIT_FROM_Y, boss_y(b));
  set_field(b, BOSS_DP_SPAWN_ARG, 0xffffu);
  spent(b, BOSS_RUN_95FC);
  return stop_ay(b, BOSS_NEIGHBOUR_PC, BOSS_NEIGHBOUR_ENTRY,
                 BOSS_NEIGHBOUR_BANK);
}

// `$82:9615`: counted, and what it leaves put in the level's list two pixels
// right of where it stood and four down.
static uint32_t neighbour_begun(Boss* b) {
  wram_w16(b->w, W_BOSS_DEATH_COUNT,
           (uint16_t)(wram_r16(b->w, W_BOSS_DEATH_COUNT) + 1));
  b->c->x = (uint16_t)(boss_x(b) + 2);
  b->c->y = plus(b, boss_y(b), 4);
  spent(b, BOSS_RUN_9615);
  return stop_a(b, BOSS_PUT_DOWN_CALL_PC, BOSS_LEAVES);
}

// `$82:962D`: the mosaic off, at the frame's end.
static uint32_t put_down(Boss* b) {
  spent(b, BOSS_RUN_962D);
  return stop_ay(b, BOSS_MOSAIC_OFF_PC, BOSS_JOB_MOSAIC_OFF, BOSS_THREAD_BANK);
}

// `$82:9637`: its `$28` off the level's load, and the thread's `RTL`. Where
// the load goes negative the ROM spins on its `BMI` for good; the harness
// refuses that.
static uint32_t mosaic_off_queued(Boss* b) {
  PORT_COVER(boss_dead);
  const uint16_t load = less(b, wram_r16(b->w, W_SPAWN_LOAD), BOSS_LOAD);
  wram_w16(b->w, W_SPAWN_LOAD, load);
  spent(b, BOSS_RUN_9637);
  return stop_a(b, BOSS_ENDS_PC, load);
}

// `$82:9589`: where its plane is scrolled to, which is its place and the
// picture's offset less where on the plane the picture is.
static uint32_t flashed(Boss* b) {
  spent(b, BOSS_RUN_9589);
  jsr(b, 0x9589);
  const uint16_t x = plus(b, wram_r16(b->w, W_BOSS_DRAW_DX), boss_x(b));
  wram_w16(b->w, W_BOSS_PLANE_X,
           less(b, x, wram_r16(b->w, W_BOSS_PLANE_AT_X)));
  const uint16_t y = plus(b, wram_r16(b->w, W_BOSS_DRAW_DY), boss_y(b));
  const uint16_t plane_y = less(b, y, wram_r16(b->w, W_BOSS_PLANE_AT_Y));
  wram_w16(b->w, W_BOSS_PLANE_Y, plane_y);
  spent(b, BOSS_RUN_9248);
  rts(b);
  return stop(b, BOSS_PARTS_PC, plane_y);
}

// `$82:9586`: a hit shows as three frames of other colours.
static uint32_t turn_ends(Boss* b) {
  spent(b, BOSS_RUN_9586);
  jsr(b, 0x9586);
  spent(b, BOSS_RUN_8F6A);
  if (took(b, field(b, BOSS_DP_FLASH_LEFT) == 0)) {
    const uint16_t hit = field(b, BOSS_DP_HIT);
    bit_test(b, hit);
    spent(b, BOSS_RUN_8F7D);
    if (!took(b, !negative(hit))) {
      PORT_COVER(boss_flashes);
      set_field(b, BOSS_DP_HIT, 0);
      set_field(b, BOSS_DP_FLASH_LEFT, BOSS_FLASH_FRAMES);
      spent(b, BOSS_RUN_8F81);
      return stop_ay(b, BOSS_FLASH_PC, 0xffc3, 0x0095);
    }
  } else {
    const uint16_t left = count_down(b, BOSS_DP_FLASH_LEFT);
    spent(b, BOSS_RUN_8F6E);
    if (!took(b, left != 0)) {
      PORT_COVER(boss_flash_over);
      spent(b, BOSS_RUN_8F72);
      return stop_ay(b, BOSS_UNFLASH_PC, 0xffd1, 0x0092);
    }
  }
  spent(b, BOSS_RUN_RTS);
  rts(b);
  return flashed(b);
}

// --- Its spit ---------------------------------------------------------------
//
// Four of them, each four words of the page 8 apart: `spit` is which, as
// 0, 8, 16 or 24.

static uint16_t spit_field(const Boss* b, uint16_t spit, uint16_t at) {
  return field(b, (uint16_t)(at + spit));
}

static void set_spit_field(Boss* b, uint16_t spit, uint16_t at, uint16_t v) {
  set_field(b, (uint16_t)(at + spit), v);
}

// `LDA $48,X : CMP #$FFFF`: the record of one, and the carry the compare
// leaves. `BOSS_SPIT_NONE` when it is not out.
static uint16_t spit_record(Boss* b, uint16_t spit) {
  const uint16_t record = spit_field(b, spit, BOSS_DP_SPIT_RECORD);
  at_least(b, record, BOSS_SPIT_NONE);
  return record;
}

// What that compare leaves in N and Z.
static uint16_t compared(uint16_t record) {
  return (uint16_t)(record - BOSS_SPIT_NONE);
}

// `$82:93E1`: the frame's other one.
static uint32_t spit_second(Boss* b) {
  const uint16_t spit = pull(b);
  const uint16_t record = spit_record(b, spit);
  spent(b, BOSS_RUN_93E1);
  if (took(b, record == BOSS_SPIT_NONE))
    return stop(b, BOSS_SPITS_RTS_PC, compared(record));
  set_field(b, BOSS_DP_SPIT, spit);
  spent(b, BOSS_RUN_93E9);
  return stop(b, BOSS_SPIT_SECOND_CALL_PC, compared(record));
}

// `$82:9595`.
static uint32_t sleeps(Boss* b) {
  spent(b, BOSS_RUN_9595);
  return stop_a(b, BOSS_YIELD_PC, 1);
}

// `$82:93C6`: two of the four a frame, by turns. Stops on a call to move
// one, or on its own `RTS`.
static uint32_t spits_due(Boss* b) {
  const uint16_t pair = twice(b, wram_r16(b->w, W_FRAME_COUNT) & 0x0001u);
  push(b, table(b, (uint16_t)(0x93f3 + pair)));
  const uint16_t spit = table(b, (uint16_t)(0x93ef + pair));
  const uint16_t record = spit_record(b, spit);
  spent(b, BOSS_RUN_93C6);
  if (!took(b, record == BOSS_SPIT_NONE)) {
    set_field(b, BOSS_DP_SPIT, spit);
    spent(b, BOSS_RUN_93DC);
    return stop(b, BOSS_SPIT_FIRST_CALL_PC, compared(record));
  }
  return spit_second(b);
}

// `$82:9592`.
static uint32_t spits(Boss* b) {
  spent(b, BOSS_RUN_9592);
  jsr(b, 0x9592);
  const uint32_t pc = spits_due(b);
  if (pc != BOSS_SPITS_RTS_PC) return pc;
  spent(b, BOSS_RUN_RTS);
  rts(b);
  return sleeps(b);
}

// `$82:93F7`: the one at `$68` flies, bursts where its flight ends, shows
// the burst's four pictures and is gone.
static uint32_t spit_moves(Boss* b) {
  const uint16_t spit = field(b, BOSS_DP_SPIT);
  const uint16_t left = spit_field(b, spit, BOSS_DP_SPIT_LEFT);
  spent(b, BOSS_RUN_93F7);
  if (took(b, !negative(left))) {
    // In flight: a step, and where it is now.
    const uint16_t record = spit_field(b, spit, BOSS_DP_SPIT_RECORD);
    set_field(b, BOSS_DP_SCRATCH, record);
    const uint16_t x = plus(b, spit_field(b, spit, BOSS_DP_SPIT_DX),
                            record_word(b, record, ACTOR_X));
    set_record(b, record, ACTOR_X, x);
    set_field(b, BOSS_DP_SPOT_X, x);
    const uint16_t y = plus(b, spit_field(b, spit, BOSS_DP_SPIT_DY),
                            record_word(b, record, ACTOR_Y));
    set_record(b, record, ACTOR_Y, y);
    set_field(b, BOSS_DP_SPOT_Y, y);
    const uint16_t still =
        (uint16_t)(spit_field(b, spit, BOSS_DP_SPIT_LEFT) - 1);
    set_spit_field(b, spit, BOSS_DP_SPIT_LEFT, still);
    spent(b, BOSS_RUN_9420);
    if (took(b, !negative(still))) return stop(b, BOSS_SPIT_RTS_PC, still);

    PORT_COVER(boss_spit_bursts);
    set_spit_field(b, spit, BOSS_DP_SPIT_LEFT, 0xfff8);
    set_record(b, record, ACTOR_META, 0xa2bd);
    set_record(b, record, ACTOR_META_BANK, 0x0090);
    spent(b, BOSS_RUN_9440);
    return stop(b, BOSS_SPIT_BURST_PC, 0x0090);
  }

  const uint16_t bursting = (uint16_t)(left + 1);
  set_spit_field(b, spit, BOSS_DP_SPIT_LEFT, bursting);
  spent(b, BOSS_RUN_93FD);
  if (took(b, negative(bursting))) {
    // A picture every other frame, and it is told on those.
    const uint16_t shown = negated(bursting);
    spent(b, BOSS_RUN_9404);
    if (took(b, (shown & 1) != 0)) {
      spent(b, BOSS_RUN_941D);
      // `BIT #1` leaves N as the negation did.
      return stop_flags(b, BOSS_SPIT_RTS_PC, negative(shown), false);
    }
    const uint16_t record = spit_field(b, spit, BOSS_DP_SPIT_RECORD);
    set_field(b, BOSS_DP_SCRATCH, record);
    const uint16_t meta = table(b, (uint16_t)(0x946b + shown));
    set_record(b, record, ACTOR_META, meta);
    spent(b, BOSS_RUN_940F);
    return stop(b, BOSS_SPIT_BURSTING_PC, meta);
  }
  PORT_COVER(boss_spit_gone);
  spent(b, BOSS_RUN_9401);
  spent(b, BOSS_RUN_9459);
  return stop_a(b, BOSS_SPIT_FREE_PC,
                spit_field(b, spit, BOSS_DP_SPIT_RECORD));
}

// `$82:9461`.
static uint32_t spit_gone(Boss* b) {
  set_spit_field(b, field(b, BOSS_DP_SPIT), BOSS_DP_SPIT_RECORD,
                 BOSS_SPIT_NONE);
  const uint16_t out = count_down(b, BOSS_DP_SPITS);
  spent(b, BOSS_RUN_9461);
  return stop(b, BOSS_SPIT_GONE_RTS_PC, out);
}

// `$82:9475`: the box 32 round the record at `$08`, for `actor_notify_box`.
static uint32_t spit_hits(Boss* b) {
  const uint16_t record = field(b, BOSS_DP_SCRATCH);
  const uint16_t left = less(b, record_word(b, record, ACTOR_X), 0x0020);
  wram_w16(b->w, NOTIFY_BOX_DP_X0, left);
  wram_w16(b->w, NOTIFY_BOX_DP_X1, plus(b, left, 0x0040));
  const uint16_t top = less(b, record_word(b, record, ACTOR_Y), 0x0020);
  wram_w16(b->w, NOTIFY_BOX_DP_Y0, top);
  wram_w16(b->w, NOTIFY_BOX_DP_Y1, plus(b, top, 0x0040));
  wram_w16(b->w, NOTIFY_BOX_DP_ID, 0x0009);
  spent(b, BOSS_RUN_9475);
  return stop_a(b, BOSS_SPIT_TELL_PC, 0x0009);
}

// --- Spitting ---------------------------------------------------------------

// The two parts that are its bottle: the one at `$24`, and at `$26` its
// drip.
static uint16_t bottle(const Boss* b) {
  return field(b, BOSS_PARTS_DP_FIRST);
}

static uint16_t drip(const Boss* b) {
  return field(b, BOSS_PARTS_DP_FIRST + BOSS_PARTS_DP_STRIDE);
}

// `$82:8E21`.
static uint32_t lingers_sleeps(Boss* b) {
  spent(b, BOSS_RUN_8E21);
  return stop_a(b, BOSS_LINGER_YIELD_PC, 1);
}

// `$82:8E1A`: seven frames with only its spit moving, and then it lines up
// again.
static uint32_t lingers(Boss* b) {
  const uint16_t left = count_down(b, BOSS_DP_STRIDE);
  spent(b, BOSS_RUN_8E1A);
  if (took(b, negative(left))) {
    spent(b, BOSS_RUN_8E2A);
    return begin_lining_up(b);
  }
  spent(b, BOSS_RUN_8E1E);
  jsr(b, 0x8e1e);
  const uint32_t pc = spits_due(b);
  if (pc != BOSS_SPITS_RTS_PC) return pc;
  spent(b, BOSS_RUN_RTS);
  rts(b);
  return lingers_sleeps(b);
}

// `$82:8E0E`: its mouth shut. With no side to spit from it goes home.
static uint32_t mouth_shut(Boss* b) {
  spent(b, BOSS_RUN_8E0E);
  if (!took(b, field(b, BOSS_DP_SPIT_FACING) != 0)) {
    spent(b, BOSS_RUN_8E12);
    return begin_home(b);
  }
  set_field(b, BOSS_DP_STRIDE, 0x0007);
  spent(b, BOSS_RUN_8E15);
  return lingers(b);
}

// `$82:8DDE`: no more spit. The bottle goes, and its first picture comes
// back once the last has gone up.
static uint32_t stop_spitting(Boss* b) {
  const bool waits = picture_waits(b, 0x8dde);
  spent(b, BOSS_RUN_8DDE);
  if (!took(b, !waits)) {
    spent(b, BOSS_RUN_8DE4);
    return stop_a(b, BOSS_STOP_YIELD_PC, 1);
  }
  PORT_COVER(boss_stops_spitting);
  const uint16_t its_bottle = bottle(b), its_drip = drip(b);
  set_record(b, its_bottle, ACTOR_META, 0);
  set_record(b, its_drip, ACTOR_META, 0);
  set_record(b, its_bottle, ACTOR_META_BANK, 0);
  set_record(b, its_drip, ACTOR_META_BANK, 0);
  set_field(b, BOSS_DP_STRIDE_LEFT, BOSS_STRIDE_FRAMES);
  spent(b, BOSS_RUN_8DED);
  jsr(b, 0x8e0b);
  return picture(b, 0);
}

// A part drawn facing the way the figure does.
static void face_part(Boss* b, uint16_t part, bool mirrored) {
  const uint16_t flags = record_word(b, part, ACTOR_FLAGS);
  set_record(b, part, ACTOR_FLAGS,
             mirrored ? flags | BOSS_PART_MIRRORED
                      : flags & (uint16_t)~BOSS_PART_MIRRORED);
}

// `$82:8D98`: its mouth open, and the bottle in its hand the way it faces.
static uint32_t mouth_open(Boss* b) {
  const uint16_t its_bottle = bottle(b), its_drip = drip(b);
  set_record(b, its_bottle, ACTOR_META, 0xd840);
  set_record(b, its_drip, ACTOR_META, 0xd7ee);
  set_record(b, its_bottle, ACTOR_META_BANK, 0x008f);
  set_record(b, its_drip, ACTOR_META_BANK, 0x008f);
  spent(b, BOSS_RUN_8D98);
  const bool mirrored = field(b, BOSS_DP_FACING) != 0;
  face_part(b, its_bottle, mirrored);
  face_part(b, its_drip, mirrored);
  if (took(b, !mirrored)) {
    spent(b, BOSS_RUN_8DC9);
  } else {
    took(b, true);
    spent(b, BOSS_RUN_8DB5);
  }
  const uint16_t frames = count_up(b, BOSS_DP_STRIDE_LEFT);
  spent(b, BOSS_RUN_8DDB);
  return stop(b, BOSS_MOUTH_OPEN_RTS_PC, frames);
}

// `$82:8D83`: the picture of its mouth open, once the last has gone up.
static uint32_t opens_mouth(Boss* b) {
  const bool waits = picture_waits(b, 0x8d83);
  spent(b, BOSS_RUN_8D83);
  if (!took(b, !waits)) {
    spent(b, BOSS_RUN_8D89);
    return stop_a(b, BOSS_OPEN_YIELD_PC, 1);
  }
  spent(b, BOSS_RUN_8D92);
  jsr(b, 0x8d95);
  return picture(b, 3);
}

// `$82:8D7B`: it turns to the player.
static uint32_t turns_to_spit(Boss* b) {
  set_field(b, BOSS_DP_STATE, BOSS_STATE_SPITTING);
  spent(b, BOSS_RUN_8D7B);
  jsr(b, 0x8d80);
  face_player(b);
  return opens_mouth(b);
}

// `$82:8D6C`: in place. It is heard, if the level has its sound.
static uint32_t spit_begins(Boss* b) {
  const bool heard =
      is(b, wram_r16(b->w, W_BOSS_SOUNDS), BOSS_SOUNDS_ITS_OWN);
  spent(b, BOSS_RUN_8D6C);
  if (!took(b, !heard)) {
    PORT_COVER(boss_heard);
    spent(b, BOSS_RUN_8D74);
    return stop_a(b, BOSS_CRY_PC, BOSS_CRY_SFX);
  }
  return turns_to_spit(b);
}

// `$82:8D69`: in place.
static uint32_t in_place(Boss* b) {
  PORT_COVER(boss_in_place);
  spent(b, BOSS_RUN_8D69);
  return spit_begins(b);
}

// `$82:8EF4`.
static uint32_t spit_frame_ends(Boss* b) {
  const uint16_t frames = count_up(b, BOSS_DP_STRIDE_LEFT);
  spent(b, BOSS_RUN_8EF4);
  return stop(b, BOSS_SPAT_RTS_PC, frames);
}

// `$82:8EF7`: the pictures of one spit are done. Three times in four it
// spits again, if it still has a side to spit from.
static uint32_t spit_shown(Boss* b) {
  count_up(b, BOSS_DP_STRIDE_LEFT);
  spent(b, BOSS_RUN_8EF7);
  if (!took(b, field(b, BOSS_DP_SPIT_FACING) == 0)) {
    spent(b, BOSS_RUN_8EFD);
    return stop_spitting(b);
  }
  const uint16_t drawn = draw(b, 0x8f00);
  spent(b, BOSS_RUN_8F00);
  if (!took(b, !at_least(b, drawn, 0x00be))) {
    spent(b, BOSS_RUN_8F09);
    return stop_spitting(b);
  }
  PORT_COVER(boss_spits_again);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_SPITTING);
  spent(b, BOSS_RUN_8F0C);
  return stop(b, BOSS_SPITS_AGAIN_RTS_PC, BOSS_STATE_SPITTING);
}

// `$82:8EDC`: the bottle's next picture, every sixth frame, to the end of
// its list.
static uint32_t spit_shows(Boss* b) {
  const uint16_t left = count_down(b, BOSS_DP_PICTURE_LEFT);
  spent(b, BOSS_RUN_8EDC);
  if (!took(b, !negative(left))) {
    set_field(b, BOSS_DP_PICTURE_LEFT, 0x0005);
    const uint16_t next = (uint16_t)(field(b, BOSS_DP_PICTURE) + 2);
    set_field(b, BOSS_DP_PICTURE, next);
    const uint16_t meta =
        table(b, (uint16_t)(field(b, BOSS_DP_PICTURES) + next));
    spent(b, BOSS_RUN_8EE0);
    if (took(b, meta == 0)) return spit_shown(b);
    set_record(b, bottle(b), ACTOR_META, meta);
    spent(b, BOSS_RUN_8EEF);
  }
  return spit_frame_ends(b);
}

// `$82:9324`: the record `actor_slot_alloc` gave, in A, is the spit: where
// it was aimed from, with as many frames to fly as a sixteenth of how far
// the player is and two.
static uint32_t spit_made(Boss* b) {
  const uint16_t record = b->c->a;
  const uint16_t spit = field(b, BOSS_DP_SPIT);
  set_spit_field(b, spit, BOSS_DP_SPIT_RECORD, record);
  set_field(b, BOSS_DP_SCRATCH, record);
  set_record(b, record, ACTOR_X, field(b, BOSS_DP_SPIT_FROM_X));
  set_record(b, record, ACTOR_Z, 0);
  set_record(b, record, ACTOR_Y, field(b, BOSS_DP_SPIT_FROM_Y));
  set_record(b, record, ACTOR_THREAD, wram_r16(b->w, W_SCHED_CUR_TASK));
  set_record(b, record, ACTOR_COLLIDE_ID, 0x0009);
  set_record(b, record, ACTOR_META_BANK, 0x0090);
  set_spit_field(b, spit, BOSS_DP_SPIT_LEFT,
                 (uint16_t)((field(b, BOSS_DP_SPIT_FAR) >> 4) + 2));

  // Its picture, its flags and its step are by the way it goes.
  const uint16_t way =
      twice(b, twice(b, twice(b, field(b, BOSS_DP_SPIT_WAY))));
  set_record(b, record, ACTOR_META, table(b, (uint16_t)(0x9382 + way)));
  set_record(b, record, ACTOR_FLAGS,
             table(b, (uint16_t)(0x9384 + way)) | ACTOR_DRAW |
                 record_word(b, record, ACTOR_FLAGS));
  set_spit_field(b, spit, BOSS_DP_SPIT_DX, table(b, (uint16_t)(0x937e + way)));
  set_spit_field(b, spit, BOSS_DP_SPIT_DY, table(b, (uint16_t)(0x9380 + way)));
  spent(b, BOSS_RUN_9324);
  rts(b);
  set_c(b->c, false);  // `CLC`: one was made
  spent(b, BOSS_RUN_931C);
  rts(b);

  // ...and the bottle's pictures begin.
  spent(b, BOSS_RUN_8ECE);
  took(b, true);
  set_field(b, BOSS_DP_STATE, BOSS_STATE_SPIT_SHOWS);
  set_field(b, BOSS_DP_PICTURE_LEFT, 0);
  set_field(b, BOSS_DP_PICTURE, 0);
  spent(b, BOSS_RUN_8ED3);
  return spit_shows(b);
}

// `$82:9303`: a free one of the four, from the last; or none, with the carry
// set.
static bool spit_free(Boss* b, uint16_t* spit) {
  uint16_t at = 0x0018;
  spent(b, BOSS_RUN_9303);
  for (;;) {
    const uint16_t record = spit_record(b, at);
    spent(b, BOSS_RUN_9306);
    if (took(b, record == BOSS_SPIT_NONE)) break;
    at = less(b, at, 0x0008);
    spent(b, BOSS_RUN_930E);
    if (took(b, !negative(at))) continue;
    set_c(b->c, true);
    spent(b, BOSS_RUN_9315);
    rts(b);
    return false;
  }
  *spit = at;
  return true;
}

// `$82:8E2D`.
static uint32_t spitting(Boss* b) {
  const uint16_t player = field(b, BOSS_DP_PLAYER);
  const uint16_t gap = apart(b, record_word(b, player, ACTOR_X), boss_x(b),
                             BOSS_RUN_8E2D, BOSS_RUN_8E38);
  spent(b, BOSS_RUN_8E3C);
  if (took(b, !at_least(b, gap, 0x0020))) return stop_spitting(b);

  // Which way the player is from its mouth, 44 to the side it faces and 64
  // up, if they are within 128 of it.
  uint16_t aside = 0xffd4;
  spent(b, BOSS_RUN_8E41);
  if (!took(b, !negative(field(b, BOSS_DP_FACING)))) {
    aside = negated(aside);
    spent(b, BOSS_RUN_8E48);
  }
  const uint16_t mouth_x = plus(b, aside, boss_x(b));
  const uint16_t mouth_y = plus(b, 0xffc0, boss_y(b));
  jsl(b, 0x8e5c);
  PlayerPickRegs* r = &b->k->bearings[b->k->bearing_count++];
  player_bearing(b->w, b->rom, 0x0080, mouth_x, mouth_y, r);
  rtl(b);
  called_with_phd(b, r->c);
  const uint16_t far = r->x;
  set_field(b, BOSS_DP_SPIT_FAR, far);
  spent(b, BOSS_RUN_8E4C);
  if (!took(b, r->a != 0)) {
    PORT_COVER(boss_spit_out_of_reach);
    spent(b, BOSS_RUN_8E65);
    return stop_spitting(b);
  }
  spent(b, BOSS_RUN_8E68);
  if (!took(b, !at_least(b, field(b, BOSS_DP_SPITS), 0x0004))) {
    PORT_COVER(boss_spits_all_out);
    spent(b, BOSS_RUN_8E6F);
    return stop_spitting(b);
  }

  // The drip shows, or not, by the frame.
  spent(b, BOSS_RUN_8E72);
  if (!took(b, (far & 0x0003u) == 0)) {
    const uint16_t its_drip = drip(b);
    spent(b, BOSS_RUN_8E78);
    if (took(b, (wram_r16(b->w, W_FRAME_COUNT) & 0x0002u) != 0)) {
      set_record(b, its_drip, ACTOR_META, 0);
      set_record(b, its_drip, ACTOR_META_BANK, 0);
      spent(b, BOSS_RUN_8E90);
    } else {
      set_record(b, its_drip, ACTOR_META, 0xd7ee);
      set_record(b, its_drip, ACTOR_META_BANK, 0x008f);
      took(b, true);
      spent(b, BOSS_RUN_8E82);
    }
  }

  // One of four spits by a draw, of the four for the side it faces: where
  // from, which way, and the bottle's pictures.
  set_field(b, BOSS_DP_SCRATCH, 0x0020u & field(b, BOSS_DP_FACING));
  const uint16_t which =
      (draw(b, 0x8ea3) & 0x0018u) | field(b, BOSS_DP_SCRATCH);
  set_field(b, BOSS_DP_SCRATCH, which);
  set_field(b, BOSS_DP_SPIT_FROM_X,
            plus(b, table(b, (uint16_t)(0x8f12 + which)), boss_x(b)));
  set_field(b, BOSS_DP_SPIT_FROM_Y,
            plus(b, table(b, (uint16_t)(0x8f14 + which)), boss_y(b)));
  set_field(b, BOSS_DP_SPIT_WAY, table(b, (uint16_t)(0x8f16 + which)));
  set_field(b, BOSS_DP_PICTURES, table(b, (uint16_t)(0x8f18 + which)));
  spent(b, BOSS_RUN_8E9C);
  jsr(b, 0x8ecb);

  uint16_t spit = 0;
  if (!spit_free(b, &spit)) {
    // None: it has spat nothing this frame.
    PORT_COVER(boss_spit_no_slot);
    spent(b, BOSS_RUN_8ECE);
    spent(b, BOSS_RUN_8ED0);
    return spit_frame_ends(b);
  }
  PORT_COVER(boss_spits_one);
  set_field(b, BOSS_DP_SPIT, spit);
  spent(b, BOSS_RUN_9317);
  jsr(b, 0x9319);
  const uint16_t out = count_up(b, BOSS_DP_SPITS);
  spent(b, BOSS_RUN_931E);
  return stop(b, BOSS_SPIT_ALLOC_PC, out);
}

// --- Where it stops -----------------------------------------------------------

// The registers the routine at each stop reads, which are all a stop answers
// for, with the status byte.
static uint8_t stop_reads(uint32_t pc) {
  switch (pc) {
    // `thread_yield`, `apu_play_sfx`, `actor_slot_free`, `actor_notify_box`.
    case BOSS_YIELD_PC: case BOSS_OPEN_YIELD_PC: case BOSS_STOP_YIELD_PC:
    case BOSS_LINGER_YIELD_PC: case BOSS_DEATH_SLEEP_PC:
    case BOSS_FLASH_SLEEP_PC:
    case BOSS_CRY_PC:
    case BOSS_SPIT_FREE_PC: case BOSS_PART_FREE_A_PC:
    case BOSS_PART_FREE_B_PC: case BOSS_PART_FREE_C_PC:
    case BOSS_PART_FREE_D_PC:
    case BOSS_SPIT_TELL_PC:
      return BOSS_READS_A;
    // `figure_colours_set`, `vbl_queue_a_add`, `thread_spawn`.
    case BOSS_UNFLASH_PC: case BOSS_FLASH_PC:
    case BOSS_SHAKE_PC: case BOSS_FLASH_QUEUE_PC: case BOSS_MOSAIC_OFF_PC:
    case BOSS_NEIGHBOUR_PC:
      return BOSS_READS_A | BOSS_READS_Y;
    // `score_add`: the worth.
    case BOSS_SCORE_PC:
      return BOSS_READS_X;
    // `object_put_back`, and the thread's `RTL`, which nothing here changes
    // X or Y on the way to.
    case BOSS_PUT_DOWN_CALL_PC: case BOSS_ENDS_PC:
      return BOSS_READS_AXY;
  }
  // `boss_bg_queue` and its flip, `boss_place_parts`, `boss_bg_clear`,
  // `actor_slot_alloc`, and its own code after an `RTS` or at a `JSR`: none.
  return 0;
}

// --- The stretches ----------------------------------------------------------

static const struct {
  uint32_t pc;
  uint32_t (*run)(Boss* b);
} STRETCHES[] = {
    {BOSS_CHOOSE_PC, choose},
    {BOSS_PACING_PC, pacing},
    {BOSS_PACING_STEP_PC, pacing_step},
    {BOSS_RAMPAGING_PC, rampaging},
    {BOSS_GOING_PC, going},
    {BOSS_STAMPING_PC, stamping},
    {BOSS_HOME_PC, going_home},
    {BOSS_LINING_UP_PC, lining_up},
    {BOSS_SPIT_BEGINS_PC, spit_begins},
    {BOSS_TURNS_TO_SPIT_PC, turns_to_spit},
    {BOSS_OPENS_MOUTH_PC, opens_mouth},
    {BOSS_MOUTH_OPEN_PC, mouth_open},
    {BOSS_STOP_SPITTING_PC, stop_spitting},
    {BOSS_MOUTH_SHUT_PC, mouth_shut},
    {BOSS_LINGERS_PC, lingers},
    {BOSS_LINGERS_SLEEPS_PC, lingers_sleeps},
    {BOSS_SPITTING_PC, spitting},
    {BOSS_SPIT_SHOWS_PC, spit_shows},
    {BOSS_SPIT_MADE_PC, spit_made},
    {BOSS_SPIT_SECOND_PC, spit_second},
    {BOSS_SPIT_MOVES_PC, spit_moves},
    {BOSS_SPIT_GONE_PC, spit_gone},
    {BOSS_SPIT_HITS_PC, spit_hits},
    {BOSS_TURN_PC, turn},
    {BOSS_STATE_GOES_PC, state_goes},
    {BOSS_TURN_ENDS_PC, turn_ends},
    {BOSS_FLASHED_PC, flashed},
    {BOSS_SPITS_PC, spits},
    {BOSS_SLEEPS_PC, sleeps},
    {BOSS_WAKES_PC, wakes},
    {BOSS_SCORED_PC, scored},
    {BOSS_PART_FREED_A_PC, part_freed_a},
    {BOSS_PART_FREED_B_PC, part_freed_b},
    {BOSS_PART_FREED_C_PC, part_freed_c},
    {BOSS_DEATH_WAITS_PC, death_waits},
    {BOSS_DEATH_WOKE_PC, death_woke},
    {BOSS_FLASH_QUEUED_PC, flash_queued},
    {BOSS_FLASH_SLEPT_PC, flash_slept},
    {BOSS_PLANE_CLEARED_PC, plane_cleared},
    {BOSS_NEIGHBOUR_BEGUN_PC, neighbour_begun},
    {BOSS_PUT_DOWN_PC, put_down},
    {BOSS_MOSAIC_OFF_QUEUED_PC, mosaic_off_queued},
};

bool boss_thread_begins_at(uint32_t pc) {
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++)
    if (STRETCHES[i].pc == pc) return true;
  return false;
}

void boss_thread_run(Wram* w, const Rom* rom, PortCpu* c, BossWork* k) {
  Boss b = {w, rom, c, k};
  k->v_known = true;
  k->reads = BOSS_READS_AXY;
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++) {
    if (STRETCHES[i].pc != c->pc) continue;
    c->pc = STRETCHES[i].run(&b);
    k->reads = stop_reads(c->pc);
    return;
  }
}
