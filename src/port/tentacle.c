// The purple tentacle's thread -- see port/tentacle.h.

#include "port/tentacle.h"

#include "port/coverage.h"
#include "port/rng.h"

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  TentacleWork* k;
} Tentacle;

// --- Its page, its record and its tables ------------------------------------

static uint16_t field(const Tentacle* t, uint16_t at) {
  return wram_r16(t->w, (uint16_t)(t->c->d + at));
}

static void set_field(Tentacle* t, uint16_t at, uint16_t v) {
  wram_w16(t->w, (uint16_t)(t->c->d + at), v);
}

// A word of its record.
static uint16_t word_at(const Tentacle* t, uint16_t record, uint16_t at) {
  return wram_r16(t->w, (uint16_t)(record + at));
}

static void set_word_at(Tentacle* t, uint16_t record, uint16_t at,
                        uint16_t v) {
  wram_w16(t->w, (uint16_t)(record + at), v);
}

// A word of one of its tables, which are in its own bank.
static uint16_t table(const Tentacle* t, uint16_t at) {
  return rom_word(t->rom, (uint32_t)TENTACLE_BANK << 16 | at);
}

// --- What it costs, and the flags it leaves ---------------------------------

static void ran(Tentacle* t, TentacleRun run) { t->k->runs[run]++; }

// A branch: counted if it is taken.
static bool took(Tentacle* t, bool taken) {
  if (taken) t->k->taken++;
  return taken;
}

static bool negative(uint16_t v) { return (v & 0x8000u) != 0; }

// `ASL`: twice the value, with its carry.
static uint16_t doubled(Tentacle* t, uint16_t v) { return asl16(t->c, v); }

// `CLC : ADC`, and `SEC : SBC`, with their carry and overflow.
static uint16_t add(Tentacle* t, uint16_t to, uint16_t v) {
  set_c(t->c, false);
  t->k->v_known = true;
  return adc16(t->c, to, v);
}

static uint16_t sub(Tentacle* t, uint16_t from, uint16_t v) {
  set_c(t->c, true);
  t->k->v_known = true;
  return sbc16(t->c, from, v);
}

// A `JSR` or a `JSL` at `at`, and coming back from one.
static void jsr(Tentacle* t, uint16_t at) {
  push16(t->w, t->c, (uint16_t)(at + 2));
}

static void rts(Tentacle* t) {
  (void)pull16(t->w, t->c);
  ran(t, TENTACLE_RUN_RTS);
}

static void jsl(Tentacle* t, uint16_t at) {
  push8(t->w, t->c, TENTACLE_BANK);
  push16(t->w, t->c, (uint16_t)(at + 3));
}

static void rtl(Tentacle* t) {
  (void)pull16(t->w, t->c);
  (void)pull8(t->w, t->c);
}

static void set_flags(Tentacle* t, bool n, bool z, bool carry) {
  PortCpu* c = t->c;
  c->p = (uint8_t)(c->p & ~(PORT_P_N | PORT_P_Z));
  if (n) c->p |= PORT_P_N;
  if (z) c->p |= PORT_P_Z;
  set_c(c, carry);
}

// What a routine called with `PHD` leaves in N and Z when it pulls it.
static void set_flags_pld(Tentacle* t, bool carry) {
  set_flags(t, negative(t->c->d), t->c->d == 0, carry);
}

// --- Where a stretch stops --------------------------------------------------
//
// Each answers only for the registers the routine there reads, with the
// status byte whole.

// ...`actor_slot_alloc`, which reads none, with N and Z as they are.
static uint32_t stop(Tentacle* t, uint32_t pc) {
  t->k->reads = 0;
  return pc;
}

// ...where its end begins, which loads what it uses: N and Z from `$0A`.
static uint32_t stop_nz(Tentacle* t, uint32_t pc, uint16_t loaded) {
  set_nz16(t->c, loaded);
  return stop(t, pc);
}

// ...A, loaded last: a sleep, a cry or pictures.
static uint32_t stop_a(Tentacle* t, uint32_t pc, uint16_t a) {
  t->c->a = a;
  set_nz16(t->c, a);
  t->k->reads = TENTACLE_READS_A;
  return pc;
}

// ...A and then Y: `thread_set_handler`.
static uint32_t stop_ay(Tentacle* t, uint32_t pc, uint16_t a, uint16_t y) {
  t->c->a = a;
  t->c->y = y;
  set_nz16(t->c, y);
  t->k->reads = TENTACLE_READS_A | TENTACLE_READS_Y;
  return pc;
}

// ...its `RTL`, with all three as the last call left them, and its flags.
static uint32_t stop_rtl(Tentacle* t, uint16_t a, uint16_t x, uint16_t y) {
  t->c->a = a;
  t->c->x = x;
  t->c->y = y;
  t->k->reads = TENTACLE_READS_AXY;
  return TENTACLE_GONE_PC;
}

// --- What it calls ----------------------------------------------------------
//
// Each leaves the flags as the routine does. What they leave in the
// registers only its `RTL` reads, and only after the two questions of
// `ground_is_shut` and `off_the_level`.

// `JSL rng_next` at `at`.
static uint16_t draw(Tentacle* t, uint16_t at) {
  RngResult r;
  jsl(t, at);
  rng_next(t->w, flag(t->c, PORT_P_C), &r);
  rtl(t);
  t->k->drew = true;
  t->k->draw_twice = r.v;
  set_flags(t, r.n, r.z, r.c);
  set_v(t->c, r.v);
  t->k->v_known = true;
  return r.a;
}

// `JSL terrain_blocked_enemy` at `at`: is the ground solid at the point?
static bool ground_is_solid(Tentacle* t, uint16_t at, uint16_t x,
                            uint16_t y) {
  TerrainRegs r;
  jsl(t, at);
  terrain_blocked_enemy(t->w, x, y, &r);
  rtl(t);
  t->k->grounds[r.blocked][r.probes]++;
  set_flags_pld(t, r.blocked);
  set_v(t->c, r.v);
  t->k->v_known = true;
  return r.blocked;
}

// `JSL actor_at_point` at `at`: is anybody but `record` standing there?
static bool someone_is_at(Tentacle* t, uint16_t at, uint16_t record,
                          uint16_t x, uint16_t y) {
  AtPointRegs r;
  jsl(t, at);
  actor_at_point_counted(t->w, record, x, y, &r,
                         &t->k->at_points[t->k->at_point_count++]);
  rtl(t);
  set_flags_pld(t, r.found);
  if (r.v_set) set_v(t->c, r.v);
  return r.found;
}

// `JSL terrain_blocked` at `at`: the same question of the ground, as a
// player's step would ask it. What it leaves is in `k->room`.
static bool ground_is_shut(Tentacle* t, uint16_t at, uint16_t x, uint16_t y) {
  TerrainRegs* r = &t->k->room;
  jsl(t, at);
  terrain_blocked(t->w, x, y, r);
  rtl(t);
  t->k->asked_room = true;
  set_flags_pld(t, r->blocked);
  set_v(t->c, r->v);
  t->k->v_known = true;
  return r->blocked;
}

// `JSL terrain_out_of_bounds` at `at`: is the point past the level's edge?
// It leaves X and Y as they were, and its answer's A in `a`.
static bool off_the_level(Tentacle* t, uint16_t at, uint16_t x, uint16_t y,
                          uint16_t* a) {
  BoundsRegs r;
  jsl(t, at);
  terrain_out_of_bounds(t->w, x, y, &r);
  rtl(t);
  t->k->asked_edge = true;
  t->k->edge = r.exit;
  *a = r.a;
  set_flags(t, r.n, r.z, r.c);
  return r.c;
}

// `LDX $0E : LDY $10 : JSL actor_nearest`, the `JSL` at `at`: how far the
// nearest thing is from where it stands, and who that is.
static uint16_t nearest_gap(Tentacle* t, uint16_t at, uint16_t* who) {
  jsl(t, at);
  uint16_t gap = 0;
  *who = actor_nearest_counted(t->w, field(t, TENTACLE_DP_X),
                               field(t, TENTACLE_DP_Y), &gap, &t->k->nearest);
  rtl(t);
  t->k->sought = true;
  t->k->v_known = false;
  set_flags_pld(t, false);
  return gap;
}

// --- What the states share --------------------------------------------------

// The point a step from where it is, into `$12` and `$14`. `row` is the step
// table's: a way times two.
static void aim_a_step(Tentacle* t, uint16_t row) {
  set_field(t, TENTACLE_DP_NEXT_X,
            add(t, table(t, (uint16_t)(TENTACLE_STEPS + row)),
                field(t, TENTACLE_DP_X)));
  set_field(t, TENTACLE_DP_NEXT_Y,
            add(t, table(t, (uint16_t)(TENTACLE_STEPS + 2 + row)),
                field(t, TENTACLE_DP_Y)));
}

// `LDA $16 : ASL : TAX`, and the point a step that way.
static void aim_ahead(Tentacle* t) {
  aim_a_step(t, doubled(t, field(t, TENTACLE_DP_WAY)));
}

// It goes to the point. Its record is moved when its picture is seen to.
static void step_there(Tentacle* t) {
  set_field(t, TENTACLE_DP_X, field(t, TENTACLE_DP_NEXT_X));
  set_field(t, TENTACLE_DP_Y, field(t, TENTACLE_DP_NEXT_Y));
}

// `$82:97E0`.
static void begin_walking(Tentacle* t) {
  set_field(t, TENTACLE_DP_STATE, TENTACLE_STATE_WALKING);
  ran(t, TENTACLE_RUN_97E0);
  (void)pull16(t->w, t->c);  // its `RTS` is the run's last instruction
}

// `$82:97D0`: one of the four straight ways by a draw, and it walks.
static void wanders_off(Tentacle* t) {
  const uint16_t way = doubled(t, doubled(t, draw(t, 0x97d0) & 0x0003u));
  set_field(t, TENTACLE_DP_WAY, (uint16_t)(way + 2));
  ran(t, TENTACLE_RUN_97D0);
  begin_walking(t);
}

// `$82:97BE`: a quarter turn to its right, and it follows from there.
static void turns_right(Tentacle* t) {
  PORT_COVER(tentacle_turns_right);
  const uint16_t way = (uint16_t)(field(t, TENTACLE_DP_WAY) - 2);
  set_field(t, TENTACLE_DP_WAY,
            (uint16_t)((add(t, way, TENTACLE_QUARTER_TURN) & 0x000fu) + 2));
  ran(t, TENTACLE_RUN_97BE);

  set_field(t, TENTACLE_DP_STATE, TENTACLE_STATE_FOLLOWING);
  ran(t, TENTACLE_RUN_980E);
  (void)pull16(t->w, t->c);
}

// `$82:9786`: who is about? Somebody near and it will chase. Nobody for a
// long way, and it asks whether either player is in reach of where its
// record is, which is where it then stands. If not, it is to leave.
static void looks_for_someone(Tentacle* t) {
  PortCpu* c = t->c;
  uint16_t who;
  const uint16_t gap = nearest_gap(t, 0x978a, &who);
  cmp16(c, gap, TENTACLE_SEES);
  ran(t, TENTACLE_RUN_9786);
  if (took(t, gap < TENTACLE_SEES)) {
    PORT_COVER(tentacle_sees_someone);
    ran(t, TENTACLE_RUN_97BA);
    set_field(t, TENTACLE_DP_STATE, TENTACLE_STATE_CHASING);
    ran(t, TENTACLE_RUN_983F);
    (void)pull16(t->w, c);
    return;
  }
  cmp16(c, gap, TENTACLE_FAR);
  ran(t, TENTACLE_RUN_9793);
  if (took(t, gap < TENTACLE_FAR)) {
    rts(t);
    return;
  }

  const uint16_t record = field(t, TENTACLE_DP_RECORD);
  jsl(t, 0x979b);
  actor_snap_to(t->w, record, who, &t->k->snap);
  rtl(t);
  set_field(t, TENTACLE_DP_X, word_at(t, record, ACTOR_X));
  set_field(t, TENTACLE_DP_Y, word_at(t, record, ACTOR_Y));
  jsl(t, 0x97b0);
  PlayerPickRegs* r = &t->k->players;
  player_bearing(t->w, t->rom, rom_word(t->rom, TENTACLE_REACH_AT),
                 field(t, TENTACLE_DP_X), field(t, TENTACLE_DP_Y), r);
  rtl(t);
  t->k->asked_players = true;
  t->k->v_known = false;
  set_c(c, r->c);
  ran(t, TENTACLE_RUN_9798);
  if (!took(t, r->a != 0)) {
    PORT_COVER(tentacle_nobody_about);
    set_field(t, TENTACLE_DP_LEAVE,
              (uint16_t)(field(t, TENTACLE_DP_LEAVE) - 1));
    ran(t, TENTACLE_RUN_97B7);
  }
  rts(t);
}

// `$82:96FD`: is the step refused? By the ground, or by somebody standing
// there.
static bool step_is_refused(Tentacle* t) {
  const uint16_t x = field(t, TENTACLE_DP_NEXT_X);
  const uint16_t y = field(t, TENTACLE_DP_NEXT_Y);
  bool refused = ground_is_solid(t, 0x9701, x, y);
  ran(t, TENTACLE_RUN_96FD);
  if (!took(t, refused)) {
    refused = someone_is_at(t, 0x970d, field(t, TENTACLE_DP_RECORD), x, y);
    ran(t, TENTACLE_RUN_9707);
    took(t, refused);  // a `BCS` over one `RTS` to another
  }
  rts(t);
  return refused;
}

// `$82:9715`: could it step to its left? Then it turns that way.
static void tries_left(Tentacle* t) {
  const uint16_t way = (uint16_t)(field(t, TENTACLE_DP_WAY) - 2);
  const uint16_t left =
      (uint16_t)((sub(t, way, TENTACLE_QUARTER_TURN) & 0x000fu) + 2);
  set_field(t, TENTACLE_DP_LEFT_WAY, left);
  aim_a_step(t, doubled(t, left));
  const uint16_t x = field(t, TENTACLE_DP_NEXT_X);
  const uint16_t y = field(t, TENTACLE_DP_NEXT_Y);
  const bool solid = ground_is_solid(t, 0x973a, x, y);
  ran(t, TENTACLE_RUN_9715);
  if (!took(t, solid)) {
    const bool someone =
        someone_is_at(t, 0x9746, field(t, TENTACLE_DP_RECORD), x, y);
    ran(t, TENTACLE_RUN_9740);
    if (!took(t, someone)) {
      PORT_COVER(tentacle_turns_left);
      set_field(t, TENTACLE_DP_WAY, left);
      ran(t, TENTACLE_RUN_974C);
    }
  }
  rts(t);
}

// One axis of `$82:9751`: may it stand at the point? `ground` and `someone`
// are the two runs, and their calls are 4 and 16 bytes in.
static bool may_stand(Tentacle* t, uint16_t x, uint16_t y, uint16_t at,
                      TentacleRun ground, TentacleRun someone) {
  const bool solid = ground_is_solid(t, (uint16_t)(at + 4), x, y);
  ran(t, ground);
  if (took(t, solid)) return false;
  const bool taken = someone_is_at(t, (uint16_t)(at + 0x10),
                                   field(t, TENTACLE_DP_RECORD), x, y);
  ran(t, someone);
  return !took(t, taken);
}

// `$82:9751`: the step an axis at a time. Across if it may, and then down
// from wherever that left it.
static void slides(Tentacle* t) {
  if (may_stand(t, field(t, TENTACLE_DP_NEXT_X), field(t, TENTACLE_DP_Y),
                0x9751, TENTACLE_RUN_9751, TENTACLE_RUN_975B)) {
    set_field(t, TENTACLE_DP_X, field(t, TENTACLE_DP_NEXT_X));
    ran(t, TENTACLE_RUN_9767);
  }
  if (may_stand(t, field(t, TENTACLE_DP_X), field(t, TENTACLE_DP_NEXT_Y),
                0x976b, TENTACLE_RUN_976B, TENTACLE_RUN_9775)) {
    set_field(t, TENTACLE_DP_Y, field(t, TENTACLE_DP_NEXT_Y));
    ran(t, TENTACLE_RUN_9781);
  }
  rts(t);
}

// `$82:9863`: a step towards who it chases. Which way they are is asked of
// its record.
static void steps_towards(Tentacle* t) {
  jsl(t, 0x9867);
  ActorBearingRegs* r = &t->k->bearings[t->k->bearing_count++];
  actor_bearing(t->w, t->rom, field(t, TENTACLE_DP_RECORD),
                field(t, TENTACLE_DP_TARGET), r);
  rtl(t);
  t->k->v_known = false;
  set_flags_pld(t, r->c);

  const uint16_t way = doubled(t, r->a);
  set_field(t, TENTACLE_DP_WAY, way);
  aim_a_step(t, doubled(t, way));
  jsr(t, 0x9880);
  ran(t, TENTACLE_RUN_9863);
  slides(t);
  rts(t);
}

// --- The states -------------------------------------------------------------

// `$82:97E6`.
static void walking(Tentacle* t) {
  jsr(t, 0x97e6);
  ran(t, TENTACLE_RUN_97E6);
  looks_for_someone(t);
  aim_ahead(t);
  jsr(t, 0x97fd);
  ran(t, TENTACLE_RUN_97E9);
  const bool refused = step_is_refused(t);
  ran(t, TENTACLE_RUN_9800);
  if (took(t, refused)) {
    PORT_COVER(tentacle_walk_refused);
    ran(t, TENTACLE_RUN_980B);
    turns_right(t);
    return;
  }
  PORT_COVER(tentacle_walks);
  step_there(t);
  ran(t, TENTACLE_RUN_9802);
  (void)pull16(t->w, t->c);
}

// `$82:9814`.
static void following(Tentacle* t) {
  jsr(t, 0x9814);
  ran(t, TENTACLE_RUN_9814);
  looks_for_someone(t);
  jsr(t, 0x9817);
  ran(t, TENTACLE_RUN_9817);
  tries_left(t);
  aim_ahead(t);
  jsr(t, 0x982e);
  ran(t, TENTACLE_RUN_981A);
  const bool refused = step_is_refused(t);
  ran(t, TENTACLE_RUN_9831);
  if (took(t, refused)) {
    ran(t, TENTACLE_RUN_983C);
    turns_right(t);
    return;
  }
  PORT_COVER(tentacle_follows);
  step_there(t);
  ran(t, TENTACLE_RUN_9833);
  (void)pull16(t->w, t->c);
}

// `$82:9845`.
static void chasing(Tentacle* t) {
  uint16_t who;
  const uint16_t gap = nearest_gap(t, 0x9849, &who);
  set_field(t, TENTACLE_DP_TARGET, who);
  cmp16(t->c, gap, TENTACLE_LOSES);
  ran(t, TENTACLE_RUN_9845);
  if (!took(t, gap < TENTACLE_LOSES)) {
    PORT_COVER(tentacle_loses_them);
    ran(t, TENTACLE_RUN_9854);
    begin_walking(t);
    return;
  }
  const bool once = (draw(t, 0x9857) & 0x0002u) != 0;
  ran(t, TENTACLE_RUN_9857);
  if (!took(t, once)) {
    // A `JSR` to the step, which comes back to the step.
    PORT_COVER(tentacle_chases_twice);
    jsr(t, 0x9860);
    ran(t, TENTACLE_RUN_9860);
    steps_towards(t);
  }
  PORT_COVER(tentacle_chases);
  steps_towards(t);
}

// --- Its thread -------------------------------------------------------------

// `$82:9927`: nothing has hit it this frame, and it sleeps two ticks.
static uint32_t sleeps(Tentacle* t) {
  set_field(t, TENTACLE_DP_HIT_ID, 0);
  ran(t, TENTACLE_RUN_9927);
  return stop_a(t, TENTACLE_SLEEP_PC, 0x0002);
}

// `$82:993B`: is it to end?
static uint32_t turn_ends(Tentacle* t) {
  const uint16_t leave = field(t, TENTACLE_DP_LEAVE);
  ran(t, TENTACLE_RUN_993B);
  if (took(t, leave == 0)) return sleeps(t);
  PORT_COVER(tentacle_ends);
  return stop_nz(t, TENTACLE_DIES_PC, leave);
}

// `$82:99CB`: its record goes to where it is.
static uint32_t shown(Tentacle* t) {
  const uint16_t record = field(t, TENTACLE_DP_RECORD);
  set_word_at(t, record, ACTOR_X, field(t, TENTACLE_DP_X));
  set_word_at(t, record, ACTOR_Y, field(t, TENTACLE_DP_Y));
  ran(t, TENTACLE_RUN_99CB);
  (void)pull16(t->w, t->c);
  return turn_ends(t);
}

// `$82:9994`: every third frame, the next of four pictures for the way it
// faces, mirrored for the ways to its left. After the fourth it rests.
static uint32_t pictured(Tentacle* t) {
  jsr(t, 0x9938);
  ran(t, TENTACLE_RUN_9938);
  const uint16_t left = (uint16_t)(field(t, TENTACLE_DP_TIMER) - 1);
  set_field(t, TENTACLE_DP_TIMER, left);
  ran(t, TENTACLE_RUN_9994);
  if (took(t, !negative(left))) return shown(t);

  set_field(t, TENTACLE_DP_TIMER, TENTACLE_PICTURE_FRAMES);
  const uint16_t row = doubled(
      t, doubled(t, field(t, TENTACLE_DP_WAY)) | field(t, TENTACLE_DP_PHASE));
  const uint16_t record = field(t, TENTACLE_DP_RECORD);
  set_word_at(t, record, ACTOR_META,
              table(t, (uint16_t)(TENTACLE_PICTURES + row)));
  uint16_t flags = word_at(t, record, ACTOR_FLAGS);
  cmp16(t->c, row, TENTACLE_FIRST_MIRRORED);
  ran(t, TENTACLE_RUN_9998);
  if (took(t, row >= TENTACLE_FIRST_MIRRORED)) {
    flags |= 0x0002u;
    ran(t, TENTACLE_RUN_99B9);
  } else {
    flags &= 0xfffdu;
    took(t, true);
    ran(t, TENTACLE_RUN_99B4);
  }
  set_word_at(t, record, ACTOR_FLAGS, flags);
  const uint16_t phase = (field(t, TENTACLE_DP_PHASE) + 1) & 0x0003u;
  set_field(t, TENTACLE_DP_PHASE, phase);
  ran(t, TENTACLE_RUN_99BC);
  if (!took(t, phase == 0)) return shown(t);

  PORT_COVER(tentacle_rests);
  ran(t, TENTACLE_RUN_99D8);
  return stop_a(t, TENTACLE_REST_PC, TENTACLE_REST_TICKS);
}

// `$82:9913`: was there room for one more? Then where it comes in: off one
// side of the screen or the other, on the row it was spawned at, unless the
// ground is solid there or that is past the level's edge.
static uint32_t comes_in(Tentacle* t) {
  PortCpu* c = t->c;
  ran(t, TENTACLE_RUN_9913);
  if (took(t, flag(c, PORT_P_C))) {
    PORT_COVER(tentacle_no_room);
    return stop_rtl(t, c->a, c->x, c->y);
  }
  jsr(t, 0x9915);
  ran(t, TENTACLE_RUN_9915);
  jsr(t, 0x9884);
  ran(t, TENTACLE_RUN_9884);

  const uint16_t side = draw(t, 0x98e6) & 0x0002u;
  const uint16_t x = add(t, table(t, (uint16_t)(TENTACLE_WINGS + side)),
                         wram_r16(t->w, W_CAMERA_X));
  const uint16_t y = field(t, TENTACLE_DP_SPAWN_Y);
  set_field(t, TENTACLE_DP_SPAWN_X, x);
  // What the question that refused it left in the registers.
  uint16_t left_a = 0, left_x = x, left_y = y;
  bool refused = ground_is_shut(t, 0x98fa, x, y);
  ran(t, TENTACLE_RUN_98E6);
  if (took(t, refused)) {
    PORT_COVER(tentacle_no_ground);
    left_a = t->k->room.a;
    left_x = t->k->room.x;
    left_y = t->k->room.y;
  } else {
    refused = off_the_level(t, 0x9904, x, y, &left_a);
    ran(t, TENTACLE_RUN_9900);
    if (took(t, refused)) PORT_COVER(tentacle_past_edge);
  }
  rts(t);

  ran(t, TENTACLE_RUN_9887);
  if (took(t, refused)) {
    rts(t);
    ran(t, TENTACLE_RUN_9918);
    took(t, true);
    return stop_rtl(t, left_a, left_x, left_y);
  }
  PORT_COVER(tentacle_comes_in);
  return stop(t, TENTACLE_RECORD_PC);
}

// `$82:988D`: the record in A is its own. It stands where it comes in, in
// its first picture, with one hit of health. Then it wants its handler.
static uint32_t set_up(Tentacle* t) {
  const uint16_t record = t->c->a;
  set_field(t, TENTACLE_DP_RECORD, record);
  const uint16_t x = field(t, TENTACLE_DP_SPAWN_X);
  set_field(t, TENTACLE_DP_X, x);
  set_word_at(t, record, ACTOR_X, x);
  set_word_at(t, record, ACTOR_Z, 0);
  const uint16_t y = field(t, TENTACLE_DP_SPAWN_Y);
  set_field(t, TENTACLE_DP_Y, y);
  set_word_at(t, record, ACTOR_Y, y);
  set_word_at(t, record, ACTOR_META, TENTACLE_FIRST_PICTURE);
  set_word_at(t, record, ACTOR_META_BANK, TENTACLE_META_BANK);
  set_word_at(t, record, ACTOR_THREAD, wram_r16(t->w, W_SCHED_CUR_TASK));
  set_word_at(t, record, ACTOR_COLLIDE_ID, TENTACLE_COLLIDE_ID);
  set_word_at(t, record, ACTOR_FLAGS,
              ACTOR_DRAW | word_at(t, record, ACTOR_FLAGS));
  set_word_at(t, record, ACTOR_ATTR, TENTACLE_ATTR);
  set_field(t, TENTACLE_DP_HEALTH, TENTACLE_HEALTH);
  set_field(t, TENTACLE_DP_PHASE, 0);
  set_field(t, TENTACLE_DP_TIMER, 0);
  set_field(t, TENTACLE_DP_LEAVE, 0);
  set_field(t, TENTACLE_DP_HIT_ID, 0);
  set_field(t, TENTACLE_DP_HITS, 0);
  ran(t, TENTACLE_RUN_988D);
  return stop_ay(t, TENTACLE_HANDLER_PC, TENTACLE_HANDLER, TENTACLE_BANK);
}

// `$82:98E4`: it is one more for the level to carry, it walks off a random
// way, and it sleeps.
static uint32_t settles(Tentacle* t) {
  set_c(t->c, false);
  ran(t, TENTACLE_RUN_98E4);
  (void)pull16(t->w, t->c);
  ran(t, TENTACLE_RUN_9918);
  wram_w16(t->w, W_SPAWN_LOAD,
           add(t, wram_r16(t->w, W_SPAWN_LOAD), TENTACLE_WEIGHT));
  jsr(t, 0x9924);
  ran(t, TENTACLE_RUN_991A);
  wanders_off(t);
  return sleeps(t);
}

// `$82:9930`: a frame. Its state's own routine, by a computed `RTS`, and
// then its picture.
static uint32_t wakes(Tentacle* t) {
  PortCpu* c = t->c;
  push16(t->w, c, 0x9937);
  push16(t->w, c, (uint16_t)(field(t, TENTACLE_DP_STATE) - 1));
  ran(t, TENTACLE_RUN_9930);
  switch ((uint16_t)(pull16(t->w, c) + 1)) {
    case TENTACLE_STATE_WALKING: walking(t); break;
    case TENTACLE_STATE_FOLLOWING: following(t); break;
    default: chasing(t); break;
  }
  return pictured(t);
}

// `$82:994A`: one more killed. Nothing can touch it now, and it cries out.
static uint32_t scored(Tentacle* t) {
  wram_w16(t->w, W_TENTACLES_KILLED,
           (uint16_t)(wram_r16(t->w, W_TENTACLES_KILLED) + 1));
  const uint16_t record = field(t, TENTACLE_DP_RECORD);
  set_word_at(t, record, ACTOR_COLLIDE_ID, 0);
  set_word_at(t, record, ACTOR_META_BANK, TENTACLE_META_BANK);
  ran(t, TENTACLE_RUN_994A);
  return stop_a(t, TENTACLE_CRY_PC, TENTACLE_CRY);
}

// `$82:9962`: ...and its death is played.
static uint32_t cried(Tentacle* t) {
  ran(t, TENTACLE_RUN_9962);
  return stop_a(t, TENTACLE_DEATH_PC, TENTACLE_DEATH_PICTURES);
}

// `$82:99DF`: a rest is over. By a draw, it looks round first.
static uint32_t rested(Tentacle* t) {
  set_field(t, TENTACLE_DP_TIMER, 0);
  const uint16_t drawn = draw(t, 0x99e1);
  cmp16(t->c, drawn, TENTACLE_LOOKS_UNDER);
  ran(t, TENTACLE_RUN_99DF);
  if (took(t, drawn >= TENTACLE_LOOKS_UNDER)) return shown(t);
  PORT_COVER(tentacle_looks_round);
  ran(t, TENTACLE_RUN_99EA);
  return stop_a(t, TENTACLE_LOOK_PC, TENTACLE_LOOK_PICTURES);
}

// `$82:99F1`.
static uint32_t looked(Tentacle* t) {
  took(t, true);
  ran(t, TENTACLE_RUN_99F1);
  return shown(t);
}

// --- The stretches ----------------------------------------------------------

static const struct {
  uint32_t pc;
  uint32_t (*run)(Tentacle* t);
} STRETCHES[] = {
    {TENTACLE_COMES_IN_PC, comes_in}, {TENTACLE_SET_UP_PC, set_up},
    {TENTACLE_SETTLES_PC, settles},   {TENTACLE_WAKES_PC, wakes},
    {TENTACLE_SCORED_PC, scored},     {TENTACLE_CRIED_PC, cried},
    {TENTACLE_RESTED_PC, rested},     {TENTACLE_LOOKED_PC, looked},
};

bool tentacle_begins_at(uint32_t pc) {
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++)
    if (STRETCHES[i].pc == pc) return true;
  return false;
}

bool tentacle_state_known(uint16_t state) {
  return state == TENTACLE_STATE_WALKING ||
         state == TENTACLE_STATE_FOLLOWING || state == TENTACLE_STATE_CHASING;
}

void tentacle_run(Wram* w, const Rom* rom, PortCpu* c, TentacleWork* k) {
  Tentacle t = {w, rom, c, k};
  k->v_known = true;
  k->reads = TENTACLE_READS_AXY;
  for (unsigned i = 0; i < sizeof STRETCHES / sizeof STRETCHES[0]; i++) {
    if (STRETCHES[i].pc != c->pc) continue;
    c->pc = STRETCHES[i].run(&t);
    return;
  }
}
