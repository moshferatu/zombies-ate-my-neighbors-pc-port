// $82:E7C7 and $82:E807  the thing that comes at a player -- see
// port/vampire.h.

#include "port/vampire.h"

#include "port/coverage.h"
#include "port/frontend.h"  // the frame count
#include "port/oam.h"  // the display record's fields
#include "port/rng.h"
#include "port/terrain.h"
#include "port/thread.h"

bool vampire_step_supported(uint16_t way) { return way < VAMPIRE_WAYS; }

void vampire_step(Wram* w, const Rom* rom, PortCpu* c) {
  PORT_COVER(vampire_stepped);
  c->x = (uint16_t)(c->a << 2);
  c->y = wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_RECORD));

  set_c(c, false);
  const uint16_t x = adc16(c, rom_word(rom, VAMPIRE_STEPS + c->x),
                           wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_X)));
  wram_w16(w, (uint16_t)(c->d + VAMPIRE_DP_X), x);
  wram_w16(w, (uint16_t)(c->y + ACTOR_X), x);

  set_c(c, false);
  c->a = adc16(c, rom_word(rom, VAMPIRE_STEPS + c->x + 2),
               wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_Y)));
  wram_w16(w, (uint16_t)(c->d + VAMPIRE_DP_Y), c->a);
  wram_w16(w, (uint16_t)(c->y + ACTOR_Y), c->a);
  c->pc = VAMPIRE_STEP_RTS_PC;
}

bool vampire_flap(Wram* w, const Rom* rom, PortCpu* c) {
  const uint16_t left =
      (uint16_t)(wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_FRAMES)) - 1);
  wram_w16(w, (uint16_t)(c->d + VAMPIRE_DP_FRAMES), left);
  set_nz16(c, left);
  c->pc = VAMPIRE_FLAP_RTS_PC;
  if ((left & 0x8000u) == 0) {
    PORT_COVER(vampire_flap_waited);
    return false;
  }

  PORT_COVER(vampire_flapped);
  wram_w16(w, (uint16_t)(c->d + VAMPIRE_DP_FRAMES), VAMPIRE_FLAP_FRAMES);
  const uint16_t picture =
      (uint16_t)(wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_PICTURE)) + 1);
  wram_w16(w, (uint16_t)(c->d + VAMPIRE_DP_PICTURE), picture);
  c->x = (uint16_t)((picture & 1) << 1);
  set_c(c, false);  // the `ASL`
  c->y = wram_r16(w, (uint16_t)(c->d + VAMPIRE_DP_RECORD));
  c->a = rom_word(rom, VAMPIRE_PICTURES + c->x);
  set_nz16(c, c->a);
  wram_w16(w, (uint16_t)(c->y + ACTOR_META), c->a);
  return true;
}

// ---------------------------------------------------------------------------
// $82:EF4F  a frame of the thread
// ---------------------------------------------------------------------------
//
// Values the ROM keeps in registers are arguments and results here. What a
// frame hands on is set where it leaves: A, and Y for a thread begun, as the
// routine called there reads them, and N and Z as the last instruction before
// left them. Carry and overflow are kept as the ROM leaves them all the way,
// since the sleep saves them on the thread's stack.

typedef struct {
  Wram* w;
  const Rom* rom;
  PortCpu* c;
  VampireWork* k;
  bool left;  // in the middle of a state, which goes on after a call
  uint16_t face_return;  // what the state's `JSR $EB13` leaves
  bool after_struck;     // the state goes on from that `JSR`
} Vampire;

static uint16_t field(const Vampire* s, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(s->c->d + at));
}

static void set_field(Vampire* s, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(s->c->d + at), v);
}

static uint16_t record_word(const Vampire* s, uint16_t record, uint16_t at) {
  return wram_r16(s->w, (uint16_t)(record + at));
}

static void set_record(Vampire* s, uint16_t record, uint16_t at, uint16_t v) {
  wram_w16(s->w, (uint16_t)(record + at), v);
}

static uint16_t its_record(const Vampire* s) {
  return field(s, VAMPIRE_DP_RECORD);
}

static void ran(Vampire* s, int block) { s->k->blocks[block]++; }

// `LDX $0E : LDY $10 : JSL actor_nearest`: who is nearest, and how far in
// `far`.
static uint16_t nearest(Vampire* s, uint16_t* far) {
  static ActorNearestWork unkept;
  ActorNearestWork* work = s->k->looks < VAMPIRE_MAX_LOOKS
                               ? &s->k->nearest[s->k->looks++]
                               : &unkept;
  *far = 0;
  const uint16_t who = actor_nearest_counted(
      s->w, field(s, VAMPIRE_DP_X), field(s, VAMPIRE_DP_Y), far, work);
  // Its last subtraction steps a record's address down, and never overflows.
  set_v(s->c, false);
  return who;
}

// `LDX $08 : JSL actor_bearing`: which way `whom` is from here.
static uint16_t way_to(Vampire* s, uint16_t whom) {
  actor_bearing(s->w, s->rom, its_record(s), whom, &s->k->bearing);
  set_c(s->c, s->k->bearing.c);
  s->k->faced = true;
  return s->k->bearing.a;
}

// `ASL : TAX : LDA $E89A,X`: the way opposite `way`.
static uint16_t turned_back(Vampire* s, uint16_t way) {
  return rom_word(s->rom, VAMPIRE_BACK_WAYS + asl16(s->c, way));
}

// `$82:E7C7`, which takes the way in A.
static void step(Vampire* s, uint16_t way) {
  s->c->a = way;
  vampire_step(s->w, s->rom, s->c);
  ran(s, SF_STEP);
}

static void flap(Vampire* s) {
  ran(s, SF_FLAP);
  ran(s, vampire_flap(s->w, s->rom, s->c) ? SF_FLAP_PICTURE : SF_TAKEN);
  ran(s, SF_RTS);
}

// `JSL rng_next`, with the carry the compare before it left.
static uint16_t draw(Vampire* s) {
  PortCpu* c = s->c;
  RngResult r;
  rng_next(s->w, flag(c, PORT_P_C), &r);
  set_c(c, r.c);
  set_v(c, r.v);
  if (s->k->draws < VAMPIRE_MAX_DRAWS) s->k->draw_overflow[s->k->draws++] = r.v;
  return r.a;
}

// `LDY $08 : LDA #$8000 : ORA $0000,Y : STA $0000,Y`: its record drawn.
static void show(Vampire* s) {
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) | ACTOR_DRAW));
}

// `JSL thread_set_handler`, which takes the handler in A and its bank in Y:
// things that touch it are told to that, or to nobody.
static void handler(Vampire* s, uint16_t at, uint16_t bank) {
  s->c->a = at;
  s->c->y = bank;
  thread_set_handler(s->w, s->c);
  s->k->handlers_set++;
}

// A call that leaves the frame at `pc`, with A as the routine there takes
// it, and N and Z.
static void leave(Vampire* s, uint32_t pc, uint16_t a) {
  s->c->a = a;
  set_nz16(s->c, a);
  s->c->pc = pc;
  s->left = true;
}

// ...in the middle of a state: the loop's return is left on the stack for
// the state's `RTS`.
static void leave_state(Vampire* s, uint32_t pc, uint16_t a) {
  push16(s->w, s->c, VAMPIRE_FRAME_RETURN);
  leave(s, pc, a);
}

// `$82:E8AC`: begin to circle, from the place opposite the way it faced,
// and the other way round from last time. The stronger it is, the longer
// it sleeps between frames.
static void circle_begin(Vampire* s) {
  PortCpu* c = s->c;
  PORT_COVER(vampire_circle_began);
  set_c(c, false);
  const uint16_t sum = adc16(c, 0x0036, field(s, VAMPIRE_DP_STRENGTH));
  set_c(c, (sum & 0x0020u) != 0);  // the last of six `LSR`s
  set_field(s, VAMPIRE_DP_SLEEP, (uint16_t)((sum >> 6) + 1));
  set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_CIRCLE_ASK);

  // The way, less one, times twenty: ten places of four bytes an eighth.
  const uint16_t twice =
      asl16(c, (uint16_t)(field(s, VAMPIRE_DP_WAY) - 1));
  set_field(s, VAMPIRE_DP_SCRATCH, twice);
  const uint16_t eight = asl16(c, asl16(c, twice));
  set_c(c, false);
  set_field(s, VAMPIRE_DP_PLACE, asl16(c, adc16(c, eight, twice)));
  set_field(s, VAMPIRE_DP_TURN, (uint16_t)(0 - field(s, VAMPIRE_DP_TURN)));
  set_field(s, VAMPIRE_DP_LAPS, 0);
  ran(s, SF_CIRCLE_BEGIN);
}

// `$82:E858`: it comes at whoever is nearest, and backs off from them when
// too near. Near enough, it begins to circle them.
static void chase(Vampire* s) {
  PortCpu* c = s->c;
  uint16_t far;
  const uint16_t who = nearest(s, &far);
  set_field(s, VAMPIRE_DP_TARGET, who);
  ran(s, SF_CHASE);
  cmp16(c, far, VAMPIRE_TOO_NEAR);
  uint16_t way;
  if (far < VAMPIRE_TOO_NEAR) {
    PORT_COVER(vampire_backed_off);
    ran(s, SF_TAKEN);
    way = turned_back(s, way_to(s, who));
    ran(s, SF_CHASE_BACK);
  } else {
    ran(s, SF_CHASE_MID);
    cmp16(c, far, VAMPIRE_NEAR);
    if (far < VAMPIRE_NEAR) {
      ran(s, SF_TAKEN);
      set_field(s, VAMPIRE_DP_WAY, turned_back(s, way_to(s, who)));
      ran(s, SF_CHASE_CIRCLE);
      circle_begin(s);
      return;
    }
    PORT_COVER(vampire_came_on);
    way = way_to(s, who);
    ran(s, SF_CHASE_FAR);
  }
  step(s, way);
  flap(s);
  ran(s, SF_CHASE_GO);
}

// `$82:EA0C`: it stops circling. Its record gets another picture, and is no
// longer drawn in front of every layer nor sorted ahead of the rest. Next
// frame it lands.
static void leave_circle(Vampire* s) {
  PORT_COVER(vampire_circle_left);
  set_field(s, VAMPIRE_DP_SLEEP, 1);
  set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_LAND);
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_META, VAMPIRE_LEAVING_PICTURE);
  set_record(s, record, ACTOR_META_BANK, VAMPIRE_PICTURE_BANK);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) &
                        VAMPIRE_LEAVING_FLAGS));
  set_field(s, VAMPIRE_DP_FRAMES, VAMPIRE_LEAVING_FRAMES);
  set_field(s, VAMPIRE_DP_PICTURE, 0);
  ran(s, SF_CIRCLE_LEAVE);
  ran(s, SF_RTS);
}

// `JSL terrain_out_of_bounds`: is a point past the level's edge?
static bool off_the_level(Vampire* s, uint16_t x, uint16_t y) {
  BoundsRegs map;
  terrain_out_of_bounds(s->w, x, y, &map);
  s->k->mapped = true;
  s->k->map_exit = map.exit;
  set_c(s->c, map.c);
  return map.c;
}

// Either of two tests of the ground at a point, `test`: will it not do?
static bool bad_ground(Vampire* s, uint16_t x, uint16_t y,
                       void (*test)(Wram*, uint16_t, uint16_t,
                                    TerrainRegs*)) {
  TerrainRegs* ground = &s->k->ground;
  test(s->w, x, y, ground);
  s->k->grounded = true;
  set_c(s->c, ground->blocked);
  set_v(s->c, ground->v);
  return ground->blocked;
}

// `$82:E8F9`: a step round whoever it circles. After a lap it may stop
// circling.
static bool circle(Vampire* s) {
  PortCpu* c = s->c;
  const uint16_t place = field(s, VAMPIRE_DP_PLACE);
  const uint16_t target = field(s, VAMPIRE_DP_TARGET);
  set_c(c, false);
  const uint16_t x = adc16(c, rom_word(s->rom, VAMPIRE_CIRCLE + place),
                           record_word(s, target, ACTOR_X));
  set_field(s, VAMPIRE_DP_X, x);
  set_c(c, false);
  const uint16_t y = adc16(c, rom_word(s->rom, VAMPIRE_CIRCLE + 2 + place),
                           record_word(s, target, ACTOR_Y));
  set_field(s, VAMPIRE_DP_Y, y);
  set_c(c, false);
  uint16_t next = adc16(c, place, field(s, VAMPIRE_DP_TURN));
  ran(s, SF_CIRCLE);
  if (next & 0x8000u) {
    PORT_COVER(vampire_lapped_back);
    ran(s, SF_TAKEN);
    next = VAMPIRE_CIRCLE_LAST;
    set_field(s, VAMPIRE_DP_LAPS, (uint16_t)(field(s, VAMPIRE_DP_LAPS) + 1));
    ran(s, SF_CIRCLE_UNDER);
  } else {
    ran(s, SF_CIRCLE_CMP);
    cmp16(c, next, VAMPIRE_CIRCLE_END);
    if (next < VAMPIRE_CIRCLE_END) {
      PORT_COVER(vampire_circled);
      ran(s, SF_TAKEN);
    } else {
      PORT_COVER(vampire_lapped);
      next = 0;
      set_field(s, VAMPIRE_DP_LAPS, (uint16_t)(field(s, VAMPIRE_DP_LAPS) + 1));
      ran(s, SF_CIRCLE_OVER);
    }
  }
  set_field(s, VAMPIRE_DP_PLACE, next);
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_X, x);
  set_record(s, record, ACTOR_Y, y);
  flap(s);
  ran(s, SF_CIRCLE_PUT);
  if ((wram_r16(s->w, W_FRAME_COUNT) & 3) != 0) {
    ran(s, SF_TAKEN);
  } else {
    PORT_COVER(vampire_circle_asks);
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_CIRCLE_ASK);
    ran(s, SF_CIRCLE_ASK);
  }

  const uint16_t laps = field(s, VAMPIRE_DP_LAPS);
  cmp16(c, laps, 1);
  ran(s, SF_CIRCLE_LAPS);
  if (laps == 0) {
    ran(s, SF_RTS);
    return true;
  }
  ran(s, SF_TAKEN);
  const uint16_t drawn = draw(s);
  cmp16(c, drawn, VAMPIRE_SWOOP_ODDS);
  ran(s, SF_CIRCLE_DRAW);
  if (drawn >= VAMPIRE_SWOOP_ODDS) {
    PORT_COVER(vampire_circle_stayed);
    ran(s, SF_TAKEN);
    ran(s, SF_RTS);
    return true;
  }

  // The draw says leave the circle. It does only from a place on the level,
  // over ground that will do; from any other it circles on.
  const bool off = off_the_level(s, x, y);
  ran(s, SF_CIRCLE_MAP);
  if (off) {
    PORT_COVER(vampire_circle_off_level);
    ran(s, SF_TAKEN);
    ran(s, SF_RTS);
    return true;
  }
  const bool bad = bad_ground(s, x, y, terrain_footprint_bit12);
  ran(s, SF_CIRCLE_GROUND);
  if (bad) {
    PORT_COVER(vampire_circle_bad_ground);
    ran(s, SF_TAKEN);
    ran(s, SF_RTS);
    return true;
  }
  leave_circle(s);
  return true;
}

// `$82:E827`: next frame it comes at whoever is nearest, and things that
// touch it are told to nobody; to its `RTS`.
static void reset(Vampire* s) {
  set_field(s, VAMPIRE_DP_SLEEP, 1);
  set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_CHASE);
  set_field(s, VAMPIRE_DP_FRAMES, VAMPIRE_FLAP_FRAMES);
  set_field(s, VAMPIRE_DP_PICTURE,
            (uint16_t)(field(s, VAMPIRE_DP_PICTURE) & 0x0001u));
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) |
                        ACTOR_PRIORITY_TOP));
  handler(s, 0, 0);
  ran(s, SF_RESET);
  ran(s, SF_RESET_ALIVE);
  if (field(s, VAMPIRE_DP_STRENGTH) & 0x8000u) {
    // `JMP $EA7E`: its strength is spent, and it flies off from the next
    // frame, a way from one to eight by a draw. Its `RTS` goes where the
    // other would have.
    PORT_COVER(vampire_spent);
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_FLEE);
    ran(s, SF_SPENT);
    set_field(s, VAMPIRE_DP_WAY,
              (uint16_t)((draw(s) & VAMPIRE_FLEE_WAY_MASK) + 1));
    ran(s, SF_SPENT_WAY);
  } else {
    ran(s, SF_TAKEN);
    ran(s, SF_RTS);
  }
}

// `$82:E8D9`: is whoever it circles still there, and still the one to
// circle? Then a frame of circling. If it is gone, or someone else has come
// near, it goes back to coming at whoever is nearest.
static bool circle_ask(Vampire* s) {
  PortCpu* c = s->c;
  const uint16_t target = field(s, VAMPIRE_DP_TARGET);
  ran(s, SF_ASK);
  if (record_word(s, target, ACTOR_FLAGS) == 0) {
    PORT_COVER(vampire_ask_gone);
    ran(s, SF_TAKEN);
    ran(s, SF_ASK_GIVE_UP);
    reset(s);
    return true;
  }
  uint16_t far;
  const uint16_t who = nearest(s, &far);
  cmp16(c, who, target);
  ran(s, SF_ASK_LOOK);
  if (who == target) {
    PORT_COVER(vampire_ask_same);
    ran(s, SF_TAKEN);
  } else {
    cmp16(c, far, VAMPIRE_CIRCLE_LOST);
    ran(s, SF_ASK_NEAR);
    if (far < VAMPIRE_CIRCLE_LOST) {
      PORT_COVER(vampire_ask_other_near);
      ran(s, SF_ASK_GIVE_UP);
      reset(s);
      return true;
    }
    PORT_COVER(vampire_ask_other_far);
    ran(s, SF_TAKEN);
  }
  set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_CIRCLE);
  ran(s, SF_ASK_SET);
  return circle(s);
}

// `$82:EF03`: nothing may touch it while its pictures play, and the frame
// stops at their `JSL`, with the loop's return and, struck in a state's
// `JSR $EB13`, the state's on the stack.
static void struck_pictures(Vampire* s, bool in_face) {
  ran(s, SF_HIDE_HANDLER);
  handler(s, 0, 0);
  ran(s, SF_STRUCK);
  push16(s->w, s->c, VAMPIRE_FRAME_RETURN);
  if (in_face) push16(s->w, s->c, s->face_return);
  leave(s, VAMPIRE_STRUCK_CALL_PC, VAMPIRE_STRUCK_PICTURES);
}

// `$82:EB50` and `$82:EB5B`: hit, it loses nine of its strength; with
// nobody near enough, it does not.
static void struck(Vampire* s, bool hurt) {
  ran(s, SF_TAKEN);
  if (hurt) {
    PORT_COVER(vampire_struck_hit);
    set_c(s->c, true);
    set_field(s, VAMPIRE_DP_STRENGTH,
              sbc16(s->c, field(s, VAMPIRE_DP_STRENGTH), VAMPIRE_HIT_LOSS));
    ran(s, SF_HIT);
  } else {
    PORT_COVER(vampire_struck_alone);
    ran(s, SF_LOST);
  }
  struck_pictures(s, true);
}

// `$82:ED43`: a dart that cannot go on, drawn.
static void dart_struck(Vampire* s) {
  ran(s, SF_TAKEN);
  show(s);
  ran(s, SF_DART_LOST);
  struck_pictures(s, false);
}

// Its picture for `way`, a word's offset into the table, mirrored for the
// ways to the right.
static void faces(Vampire* s, uint16_t way, int left, int right) {
  const uint16_t record = its_record(s);
  const uint16_t flags = record_word(s, record, ACTOR_FLAGS);
  if (way < VAMPIRE_FACES_RIGHT) {
    set_record(s, record, ACTOR_FLAGS, (uint16_t)(flags & ~VAMPIRE_FLIPPED));
    ran(s, left);
  } else {
    ran(s, SF_TAKEN);
    set_record(s, record, ACTOR_FLAGS, (uint16_t)(flags | VAMPIRE_FLIPPED));
    ran(s, right);
  }
}

// `$82:EB13`: turn to face whoever is nearest. Hit, or with nobody near
// enough, it is struck instead, and false: the frame has left.
static bool face_nearest(Vampire* s) {
  PortCpu* c = s->c;
  if (s->after_struck) return true;
  ran(s, SF_FACE_CALL);
  ran(s, SF_FACE);
  if (field(s, VAMPIRE_DP_HURT) & 0x8000u) {
    struck(s, true);
    return false;
  }
  uint16_t far;
  const uint16_t who = nearest(s, &far);
  cmp16(c, far, VAMPIRE_TOO_FAR);
  ran(s, SF_FACE_LOOK);
  if (far >= VAMPIRE_TOO_FAR) {
    struck(s, false);
    return false;
  }
  set_field(s, VAMPIRE_DP_TARGET, who);
  const uint16_t way = way_to(s, who);
  set_field(s, VAMPIRE_DP_WAY, way);
  const uint16_t at = asl16(c, way);
  set_record(s, its_record(s), ACTOR_META,
             rom_word(s->rom, VAMPIRE_FACINGS + at));
  cmp16(c, at, VAMPIRE_FACES_RIGHT);
  ran(s, SF_FACE_TURN);
  if (at < VAMPIRE_FACES_RIGHT)
    PORT_COVER(vampire_faced_left);
  else
    PORT_COVER(vampire_faced_right);
  faces(s, at, SF_FACE_LEFT, SF_FACE_RIGHT);
  ran(s, SF_FACE_END);
  return true;
}

// `$82:EB86`: nothing can touch it while it hides, and it plays its
// going.
static void hide(Vampire* s) {
  PORT_COVER(vampire_hid);
  ran(s, SF_HIDE_HANDLER);
  handler(s, 0, 0);
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_META_BANK, VAMPIRE_PICTURE_BANK);
  set_record(s, record, ACTOR_COLLIDE_ID, 0);
  ran(s, SF_HIDE);
  leave_state(s, VAMPIRE_HIDE_CALL_PC, VAMPIRE_HIDE_PICTURES);
}

// `$82:EB64` and `$82:EB7A`: face them, and most frames nothing else. The
// first goes on to fire, with its record drawn. The second hides.
static bool watch(Vampire* s, uint16_t odds, bool hides) {
  s->face_return = hides ? VAMPIRE_WATCH_B_RETURN : VAMPIRE_WATCH_RETURN;
  if (!face_nearest(s)) return true;
  const uint16_t drawn = draw(s);
  cmp16(s->c, drawn, odds);
  ran(s, SF_WATCH_ON);
  if (drawn < odds) {
    if (hides) {
      hide(s);
      return true;
    }
    PORT_COVER(vampire_went_on);
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_FIRE);
    show(s);
    ran(s, SF_GO_FIRE);
    return true;
  }
  ran(s, SF_TAKEN);
  ran(s, SF_RTS);
  return true;
}

static bool blink(Vampire* s);

// `$82:ED5C`: neither part of a hop is more than four pixels.
static uint16_t clamped(Vampire* s, uint16_t far) {
  ran(s, SF_CLAMP);
  ran(s, far < VAMPIRE_HOP ? SF_TAKEN : SF_CLAMP_SET);
  return far < VAMPIRE_HOP ? far : VAMPIRE_HOP;
}

// `$82:ED75`: where a hop at whoever it chose lands, at `$0A` and `$0C`, and
// the picture for the way it goes. It goes along the axis they are further
// off on, and down when they are as far both ways.
static void aim(Vampire* s) {
  const uint16_t target = field(s, VAMPIRE_DP_TARGET);
  const uint16_t record = its_record(s);
  const uint16_t dx =
      (uint16_t)(record_word(s, target, ACTOR_X) - field(s, VAMPIRE_DP_X));
  const uint16_t dy =
      (uint16_t)(record_word(s, target, ACTOR_Y) - field(s, VAMPIRE_DP_Y));
  const bool left = (dx & 0x8000u) != 0, up = (dy & 0x8000u) != 0;
  uint16_t across = left ? (uint16_t)(0 - dx) : dx;
  uint16_t down = up ? (uint16_t)(0 - dy) : dy;
  ran(s, SF_AIM_X);
  ran(s, left ? SF_NEGATE : SF_TAKEN);
  ran(s, SF_AIM_Y);
  ran(s, up ? SF_NEGATE : SF_TAKEN);
  ran(s, SF_AIM_CMP);

  uint16_t way;
  if (down < across) {
    PORT_COVER(vampire_hop_across);
    across = clamped(s, across);
    clamped(s, down);
    ran(s, SF_RTS);
    down = 0;
    way = VAMPIRE_WAY_ACROSS;
    ran(s, SF_AIM_ACROSS);
    if (left) {
      across = (uint16_t)(0 - across);
      way = VAMPIRE_WAY_BACK;
      ran(s, SF_AIM_BACK);
    } else {
      ran(s, SF_TAKEN);
    }
  } else {
    PORT_COVER(vampire_hop_down);
    ran(s, SF_TAKEN);
    clamped(s, across);
    down = clamped(s, down);
    ran(s, SF_RTS);
    across = 0;
    way = VAMPIRE_WAY_DOWN;
    ran(s, SF_AIM_DOWN);
    if (up) {
      down = (uint16_t)(0 - down);
      way = VAMPIRE_WAY_UP;
      ran(s, SF_AIM_UP);
    } else {
      ran(s, SF_TAKEN);
    }
  }
  set_field(s, VAMPIRE_DP_STEP_X, across);
  set_field(s, VAMPIRE_DP_STEP_Y, down);
  set_field(s, VAMPIRE_DP_AHEAD_X,
            (uint16_t)(record_word(s, record, ACTOR_X) + across));
  set_field(s, VAMPIRE_DP_AHEAD_Y,
            (uint16_t)(record_word(s, record, ACTOR_Y) + down));
  set_record(s, record, ACTOR_META, rom_word(s->rom, VAMPIRE_FACINGS + way));
  ran(s, SF_AIM_PUT);
  faces(s, way, SF_FACE_LEFT, SF_FACE_RIGHT);
  ran(s, SF_FACE_END);
}

// `$82:ECC1`: the dart. Each frame of it that begins a hop asks who is
// nearest. Near enough, or out of hops, it goes back to watching. With
// nobody in reach, or solid ground where the hop lands, it is struck.
static bool dart(Vampire* s) {
  PortCpu* c = s->c;
  uint16_t far;
  const uint16_t who = nearest(s, &far);
  cmp16(c, far, VAMPIRE_DART_NEAR);
  ran(s, SF_DART);
  if (far < VAMPIRE_DART_NEAR) {
    PORT_COVER(vampire_dart_arrived);
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_WATCH);
    ran(s, SF_DART_NEAR);
    return true;
  }
  ran(s, SF_TAKEN);
  const uint16_t hops = (uint16_t)(field(s, VAMPIRE_DP_HOPS) - 1);
  set_field(s, VAMPIRE_DP_HOPS, hops);
  set_field(s, VAMPIRE_DP_DIST, far);
  set_field(s, VAMPIRE_DP_TARGET, who);
  ran(s, SF_DART_COUNT);
  if (hops & 0x8000u) {
    // Things that touch it are told to its handler again.
    PORT_COVER(vampire_dart_spent);
    ran(s, SF_TAKEN);
    handler(s, VAMPIRE_HANDLER, VAMPIRE_HANDLER_BANK);
    show(s);
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_WATCH);
    ran(s, SF_DART_OVER);
    return true;
  }
  cmp16(c, far, VAMPIRE_TOO_FAR);
  ran(s, SF_DART_FAR);
  if (far >= VAMPIRE_TOO_FAR) {
    PORT_COVER(vampire_dart_lost);
    dart_struck(s);
    return true;
  }

  aim(s);
  const bool bad = bad_ground(s, field(s, VAMPIRE_DP_AHEAD_X),
                              field(s, VAMPIRE_DP_AHEAD_Y),
                              terrain_blocked_enemy);
  ran(s, SF_DART_AIM);
  if (bad) {
    PORT_COVER(vampire_dart_blocked);
    dart_struck(s);
    return true;
  }
  PORT_COVER(vampire_hop_began);
  set_field(s, VAMPIRE_DP_FRAMES, VAMPIRE_BLINK_START);
  set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_BLINK);
  ran(s, SF_DART_SET);
  return blink(s);
}

// `$82:ECA3`: face them, and most frames nothing else but its record set
// to be drawn. On the rest it begins to dart, for eight hops or up to
// fifteen more.
static bool hold(Vampire* s) {
  PortCpu* c = s->c;
  s->face_return = VAMPIRE_HOLD_RETURN;
  if (!face_nearest(s)) return true;
  const uint16_t drawn = draw(s);
  cmp16(c, drawn, VAMPIRE_HOLD_ODDS);
  ran(s, SF_WATCH_ON);
  if (drawn < VAMPIRE_HOLD_ODDS) {
    PORT_COVER(vampire_dart_began);
    const uint16_t more = draw(s) & 0x000fu;
    set_c(c, false);
    set_field(s, VAMPIRE_DP_HOPS, adc16(c, more, VAMPIRE_HOPS_LEAST));
    set_field(s, VAMPIRE_DP_STATE, VAMPIRE_STATE_DART);
    ran(s, SF_HOLD_GO);
    return dart(s);
  }
  PORT_COVER(vampire_held);
  ran(s, SF_TAKEN);
  show(s);
  ran(s, SF_SHOW);
  return true;
}

// A step each way of 24 to 39 pixels, one way or the other by the draw's
// low bit. `ROR` halves the sum and keeps that bit.
static uint16_t place_step(Vampire* s) {
  PortCpu* c = s->c;
  const uint16_t drawn = draw(s);
  set_c(c, false);
  const uint16_t sum = adc16(c, (uint16_t)(drawn & 0x001fu), VAMPIRE_PLACE_LEAST);
  const bool back = (sum & 1u) != 0;
  set_c(c, back);
  ran(s, SF_PLACE_DRAW);
  ran(s, back ? SF_NEGATE : SF_TAKEN);
  return back ? (uint16_t)(0 - (sum >> 1)) : (uint16_t)(sum >> 1);
}

// `$82:EC2C`: the place will do. It is drawn there with its own picture,
// and a puff begins a pixel below it, by `thread_spawn`, which takes the
// thread in A and its bank in Y.
static void come_back(Vampire* s) {
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_META, VAMPIRE_BACK_PICTURE);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) | ACTOR_DRAW));
  const uint16_t x = field(s, VAMPIRE_DP_STEP_X);
  set_field(s, VAMPIRE_DP_X, x);
  set_record(s, record, ACTOR_X, x);
  set_field(s, VAMPIRE_DP_SPAWN_X, x);
  const uint16_t y = field(s, VAMPIRE_DP_STEP_Y);
  set_field(s, VAMPIRE_DP_Y, y);
  set_record(s, record, ACTOR_Y, y);
  set_field(s, VAMPIRE_DP_SPAWN_Y, (uint16_t)(y + 1));
  ran(s, SF_BACK);
  leave_state(s, VAMPIRE_BACK_CALL_PC, VAMPIRE_PUFF_THREAD);
  // `LDY` is last.
  s->c->y = VAMPIRE_BANK;
  set_nz16(s->c, VAMPIRE_BANK);
}

// `$82:EBCF`: hidden, it tries a place near whoever is nearest. Ground that
// will not do, or a place off the level, and it tries again next frame.
// With nobody in reach it comes back where it already is.
static bool place(Vampire* s) {
  PortCpu* c = s->c;
  uint16_t far;
  const uint16_t who = nearest(s, &far);
  cmp16(c, far, VAMPIRE_TOO_FAR);
  set_field(s, VAMPIRE_DP_TARGET, who);
  ran(s, SF_PLACE);
  if (far >= VAMPIRE_TOO_FAR) {
    // `$82:EBDE`: the place is the one it is at, with no ground or edge to
    // test, and `BRA $EC2C`.
    PORT_COVER(vampire_place_nobody);
    set_field(s, VAMPIRE_DP_STEP_X, field(s, VAMPIRE_DP_X));
    set_field(s, VAMPIRE_DP_STEP_Y, field(s, VAMPIRE_DP_Y));
    ran(s, SF_PLACE_FAR);
    come_back(s);
    return true;
  }
  ran(s, SF_TAKEN);

  uint16_t step = place_step(s);
  set_c(c, false);
  const uint16_t x = adc16(c, step, record_word(s, who, ACTOR_X));
  set_field(s, VAMPIRE_DP_STEP_X, x);
  step = place_step(s);
  ran(s, SF_PLACE_X);
  set_c(c, false);
  const uint16_t y = adc16(c, step, record_word(s, who, ACTOR_Y));
  set_field(s, VAMPIRE_DP_STEP_Y, y);

  const bool bad = bad_ground(s, x, y, terrain_footprint_bit12);
  ran(s, SF_PLACE_Y);
  if (bad) {
    PORT_COVER(vampire_place_bad_ground);
    ran(s, SF_TAKEN);
    ran(s, SF_RTS);
    return true;
  }
  const bool off = off_the_level(s, x, y);
  ran(s, SF_PLACE_MAP);
  if (!off) {
    PORT_COVER(vampire_came_back);
    come_back(s);
    return true;
  }
  PORT_COVER(vampire_place_off_level);
  ran(s, SF_TAKEN);
  ran(s, SF_RTS);
  return true;
}

// `$82:ECF7`: its record at one of two places, and drawn or not by the
// game's frame. After the third its place is the further one, and it darts
// on from there.
static bool blink(Vampire* s) {
  PortCpu* c = s->c;
  set_c(c, true);
  const uint16_t left =
      sbc16(c, field(s, VAMPIRE_DP_FRAMES), VAMPIRE_BLINK_FRAMES);
  ran(s, SF_BLINK);
  if (left & 0x8000u) {
    PORT_COVER(vampire_hopped);
    ran(s, SF_TAKEN);
    set_field(s, VAMPIRE_DP_X, field(s, VAMPIRE_DP_AHEAD_X));
    set_field(s, VAMPIRE_DP_Y, field(s, VAMPIRE_DP_AHEAD_Y));
    ran(s, SF_DART_ON);
    return dart(s);
  }
  set_field(s, VAMPIRE_DP_FRAMES, left);
  // Where it is, or where it will be.
  const uint16_t at = left & 4u;
  const uint16_t record = its_record(s);
  const uint16_t flags = record_word(s, record, ACTOR_FLAGS);
  ran(s, SF_BLINK_WHERE);
  if ((wram_r16(s->w, W_SCHED_TICK) & 1) == 0) {
    PORT_COVER(vampire_blinked_on);
    set_record(s, record, ACTOR_FLAGS, (uint16_t)(flags | ACTOR_DRAW));
    ran(s, SF_BLINK_ON);
  } else {
    PORT_COVER(vampire_blinked_off);
    ran(s, SF_TAKEN);
    set_record(s, record, ACTOR_FLAGS, (uint16_t)(flags & ~ACTOR_DRAW));
    ran(s, SF_BLINK_OFF);
  }
  set_record(s, record, ACTOR_X, field(s, (uint16_t)(VAMPIRE_DP_AHEAD_X + at)));
  set_record(s, record, ACTOR_Y, field(s, (uint16_t)(VAMPIRE_DP_AHEAD_Y + at)));
  ran(s, SF_BLINK_PUT);
  return true;
}

// `$82:EE0E`: the pictures of firing the way it faces, which sleep.
static bool fire(Vampire* s) {
  const uint16_t way = field(s, VAMPIRE_DP_WAY);
  if (way >= VAMPIRE_WAYS) return false;
  PORT_COVER(vampire_fired);
  const uint16_t at = asl16(s->c, way);
  set_field(s, VAMPIRE_DP_TRACKER_WAY, at);
  ran(s, SF_FIRE);
  leave_state(s, VAMPIRE_FIRE_CALL_PC,
              rom_word(s->rom, VAMPIRE_FIRE_PICTURES + at));
  return true;
}

// `$82:EAC5`: is a place on the screen, or no more than four pixels left of
// it? Carry clear if so, as each `CMP` leaves it.
static bool on_screen(Vampire* s, uint16_t x, uint16_t y) {
  PortCpu* c = s->c;
  const uint16_t left = wram_r16(s->w, W_VAMPIRE_CAMERA_X);
  const uint16_t top = wram_r16(s->w, W_VAMPIRE_CAMERA_Y);
  set_c(c, false);
  const uint16_t from = adc16(c, x, rom_word(s->rom, VAMPIRE_SCREEN_LEFT_AT));
  cmp16(c, from, left);
  ran(s, SF_EDGE_LEFT);
  bool in = from >= left;
  if (in) {
    set_c(c, false);
    const uint16_t right =
        adc16(c, left, rom_word(s->rom, VAMPIRE_SCREEN_WIDE_AT));
    cmp16(c, right, x);
    ran(s, SF_EDGE_RIGHT);
    in = right >= x;
  }
  if (in) {
    cmp16(c, y, top);
    ran(s, SF_EDGE_TOP);
    in = y >= top;
  }
  if (in) {
    set_c(c, false);
    const uint16_t bottom = adc16(c, top, VAMPIRE_SCREEN_HIGH);
    cmp16(c, bottom, y);
    ran(s, SF_EDGE_BOTTOM);
    in = bottom >= y;
  }
  if (in) {
    set_c(c, false);
    ran(s, SF_EDGE_IN);
  } else {
    ran(s, SF_TAKEN);
    set_c(c, true);
    ran(s, SF_EDGE_OUT);
  }
  return in;
}

// `$82:EA8E`: its strength spent, it flies off: its picture, four pixels
// the way it drew, and its loop ends once it is off the level or off the
// screen. False for a way past the table's.
static bool flee(Vampire* s) {
  PortCpu* c = s->c;
  const uint16_t way = field(s, VAMPIRE_DP_WAY);
  if (way >= VAMPIRE_FLEE_WAYS) return false;
  PORT_COVER(vampire_fled);
  ran(s, SF_FLEE_CALL);
  flap(s);
  const uint16_t at = (uint16_t)(way << 2);
  const uint16_t record = its_record(s);
  set_c(c, false);
  const uint16_t x = adc16(c, rom_word(s->rom, VAMPIRE_FLEE_STEPS + at),
                           field(s, VAMPIRE_DP_X));
  set_field(s, VAMPIRE_DP_X, x);
  set_record(s, record, ACTOR_X, x);
  set_c(c, false);
  const uint16_t y = adc16(c, rom_word(s->rom, VAMPIRE_FLEE_STEPS + 2 + at),
                           field(s, VAMPIRE_DP_Y));
  set_field(s, VAMPIRE_DP_Y, y);
  set_record(s, record, ACTOR_Y, y);
  ran(s, SF_FLEE_MOVE);

  const bool off = off_the_level(s, x, y);
  ran(s, SF_FLEE_TEST);
  if (!off) {
    ran(s, SF_FLEE_ON);
    if (on_screen(s, x, y)) {
      ran(s, SF_FLEE_STAYS);
      return true;
    }
    ran(s, SF_FLEE_TEST);
  }
  PORT_COVER(vampire_gone);
  ran(s, SF_TAKEN);
  set_field(s, VAMPIRE_DP_ENDED, (uint16_t)(field(s, VAMPIRE_DP_ENDED) - 1));
  ran(s, SF_FLEE_GONE);
  // The place is in X and Y still, and the code after the loop has them.
  c->x = x;
  c->y = y;
  return true;
}

// The loop after a state's `RTS`: its end, or the sleep, `JSL thread_yield`
// with the frames in A.
static bool frame_end(Vampire* s) {
  if (s->left) return true;
  const uint16_t ended = field(s, VAMPIRE_DP_ENDED);
  ran(s, SF_TAIL);
  if (ended != 0) {
    PORT_COVER(vampire_frame_ended);
    leave(s, VAMPIRE_FRAME_ENDED_PC, ended);
    return true;
  }
  ran(s, SF_TAKEN);
  ran(s, SF_AGAIN);
  leave(s, VAMPIRE_FRAME_SLEEP_PC, field(s, VAMPIRE_DP_SLEEP));
  return true;
}

// What the routine at each place a frame leaves reads, which is all it
// answers for besides the status byte.
static uint8_t stop_reads(uint32_t pc) {
  switch (pc) {
    // `thread_yield`, and `pictures_play`.
    case VAMPIRE_FRAME_SLEEP_PC:
    case VAMPIRE_FIRE_CALL_PC:
    case VAMPIRE_HIDE_CALL_PC:
    case VAMPIRE_STRUCK_CALL_PC:
      return VAMPIRE_READS_A;
    // `thread_spawn`.
    case VAMPIRE_BACK_CALL_PC:
      return VAMPIRE_READS_A | VAMPIRE_READS_Y;
  }
  // The landing and the code after the loop, which are the ROM's: all three.
  return VAMPIRE_READS_AXY;
}

static bool frame(Vampire* s) {
  ran(s, SF_HEAD);
  switch (field(s, VAMPIRE_DP_STATE)) {
    case VAMPIRE_STATE_CHASE:
      chase(s);
      break;
    case VAMPIRE_STATE_CIRCLE_ASK:
      if (!circle_ask(s)) return false;
      break;
    case VAMPIRE_STATE_CIRCLE:
      if (!circle(s)) return false;
      break;
    case VAMPIRE_STATE_WATCH:
      PORT_COVER(vampire_watched);
      if (!watch(s, VAMPIRE_WATCH_ODDS, false)) return false;
      break;
    case VAMPIRE_STATE_WATCH_B:
      PORT_COVER(vampire_watched_b);
      if (!watch(s, VAMPIRE_WATCH_B_ODDS, true)) return false;
      break;
    case VAMPIRE_STATE_HOLD:
      if (!hold(s)) return false;
      break;
    case VAMPIRE_STATE_BLINK:
      if (!blink(s)) return false;
      break;
    case VAMPIRE_STATE_DART:
      if (!dart(s)) return false;
      break;
    case VAMPIRE_STATE_PLACE:
      if (!place(s)) return false;
      break;
    case VAMPIRE_STATE_FIRE:
      if (!fire(s)) return false;
      break;
    case VAMPIRE_STATE_FLEE:
      if (!flee(s)) return false;
      break;
    case VAMPIRE_STATE_LAND:
      // A is what the dispatch's `DEC` left.
      PORT_COVER(vampire_landing);
      leave_state(s, VAMPIRE_LAND_PC, VAMPIRE_STATE_LAND - 1);
      break;
    default:
      return false;
  }
  return frame_end(s);
}

bool vampire_frame(Wram* w, const Rom* rom, PortCpu* c, VampireWork* k) {
  Vampire s = {w, rom, c, k, false, 0, false};
  const bool ported = frame(&s);
  k->reads = stop_reads(c->pc);
  return ported;
}

static bool struck_shown(Vampire* s) {
  PortCpu* c = s->c;
  // `LDY $08 : LDA #$0008 : ORA $0000,Y : STA $0000,Y : JMP $E827`.
  const uint16_t record = its_record(s);
  set_record(s, record, ACTOR_FLAGS,
             (uint16_t)(record_word(s, record, ACTOR_FLAGS) |
                        ACTOR_PRIORITY_TOP));
  ran(s, SF_SHOWN);
  reset(s);
  if (field(s, VAMPIRE_DP_STATE) == VAMPIRE_STATE_CHASE)
    PORT_COVER(vampire_struck_shown);
  // Back in the state, after its `JSR $EB13`, with the loop's return under;
  // or, struck darting, in the loop.
  const uint16_t back = pull16(s->w, c);
  if (back == VAMPIRE_FRAME_RETURN) return frame_end(s);
  if (pull16(s->w, c) != VAMPIRE_FRAME_RETURN) return false;
  switch (back) {
    case VAMPIRE_WATCH_RETURN:
      if (!watch(s, VAMPIRE_WATCH_ODDS, false)) return false;
      break;
    case VAMPIRE_WATCH_B_RETURN:
      if (!watch(s, VAMPIRE_WATCH_B_ODDS, true)) return false;
      break;
    case VAMPIRE_HOLD_RETURN:
      if (!hold(s)) return false;
      break;
    default:
      return false;
  }
  return frame_end(s);
}

bool vampire_struck_shown(Wram* w, const Rom* rom, PortCpu* c, VampireWork* k) {
  Vampire s = {w, rom, c, k, false, 0, true};
  const bool ported = struck_shown(&s);
  k->reads = stop_reads(c->pc);
  return ported;
}
