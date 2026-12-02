#include "port/bodies.h"

#include "port/coverage.h"

// ---------------------------------------------------------------------------
// What the bodies share
// ---------------------------------------------------------------------------

// A thread's direct page is its own 128-byte page in bank 0, so `$0C` is
// `D + $0C` in WRAM.
static uint16_t dp_r16(const Wram* w, const PortCpu* c, uint8_t off) {
  return wram_r16(w, (uint16_t)(c->d + off));
}

static void dp_w16(Wram* w, const PortCpu* c, uint8_t off, uint16_t v) {
  wram_w16(w, (uint16_t)(c->d + off), v);
}

// `$38,X` and the like: a slot's word on the thread's page, still in bank 0.
static uint16_t on_page(const PortCpu* c, uint8_t off, uint16_t slot) {
  return (uint16_t)(c->d + off + slot);
}

// A word of data from outside the thread's page, counted for the price. The
// runs are priced as if every such byte were fast ROM, which the level data
// is; `BodyWork` says how many were and were not.
static uint16_t data_r16(const Wram* w, const Rom* rom, uint32_t at,
                         BodyWork* k) {
  for (uint32_t i = 0; i < 2; i++) {
    if (bus_fast((at + i) & 0xffffffu))
      k->fast_data++;
    else
      k->slow_data++;
  }
  return bus_r16(w, rom, at);
}

// `LDA ($0C),Y`: the level list the page's `$0C` points at, in the data
// bank, `at` bytes along. A carry out of the offset goes into the bank.
static uint16_t list_word(const Wram* w, const Rom* rom, const PortCpu* c,
                          uint16_t at, BodyWork* k) {
  return data_r16(
      w, rom, (((uint32_t)c->db << 16) + dp_r16(w, c, 0x0c) + at) & 0xffffffu,
      k);
}

// `LDA [$00],Y`: the same with the bank on the page too, beside the pointer.
static uint16_t far_word(const Wram* w, const Rom* rom, const PortCpu* c,
                         uint8_t off, uint16_t at, BodyWork* k) {
  const uint32_t ptr =
      dp_r16(w, c, off) |
      (uint32_t)wram_r8(w, (uint16_t)(c->d + off + 2)) << 16;
  return data_r16(w, rom, (ptr + at) & 0xffffffu, k);
}

// The arithmetic, which leaves C and V as the ROM's do: whatever a body does
// next, the thread's next yield pushes the status byte.
static uint16_t add(PortCpu* c, uint16_t a, uint16_t b) {  // CLC : ADC
  set_c(c, false);
  return adc16(c, a, b);
}

static uint16_t sub(PortCpu* c, uint16_t a, uint16_t b) {  // SEC : SBC
  set_c(c, true);
  return sbc16(c, a, b);
}

// `ASL`, `times` times over: C is the last bit out.
static uint16_t shifted(PortCpu* c, uint16_t v, int times) {
  for (int i = 0; i < times; i++) v = asl16(c, v);
  return v;
}

// `SEC : SBC b : BPL : EOR #$FFFF : INC`: how far `a` is from `b`, with C and
// V the subtraction's. `*negated` says whether the `BPL` fell through.
static uint16_t distance(PortCpu* c, uint16_t a, uint16_t b, bool* negated) {
  const uint16_t d = sub(c, a, b);
  *negated = (d & 0x8000u) != 0;
  return *negated ? (uint16_t)((d ^ 0xffffu) + 1) : d;
}

// Where a stretch leaves: at `pc`, with N and Z as the last instruction to
// set them left them, by `nz`. `reads` is the registers the code there reads
// before it loads them, which the caller has put in place.
static void stop(PortCpu* c, BodyWork* k, uint32_t pc, uint16_t nz,
                 uint8_t reads) {
  set_nz16(c, nz);
  k->reads = reads;
  c->pc = pc;
}

// ...most of them with A, last loaded.
static void stop_a(PortCpu* c, BodyWork* k, uint32_t pc, uint16_t a,
                   uint8_t reads) {
  c->a = a;
  stop(c, k, pc, a, reads);
}

// `LDA #ticks : JSL thread_yield`, which reads only A.
static void yield(PortCpu* c, BodyWork* k, uint32_t pc, uint16_t ticks) {
  stop_a(c, k, pc, ticks, BODY_READS_A);
}

// ---------------------------------------------------------------------------
// $81:81F6  victims_body
// ---------------------------------------------------------------------------

// `$81:81FF  LDA #$0003`, and the `JSL thread_yield` after it.
static void victims_yield(PortCpu* c, BodyWork* k) {
  k->blocks[VICTIMS_TICKS]++;
  yield(c, k, VICTIMS_YIELD_PC, 0x0003);
}

// --- $80:C97F  object_put_back ------------------------------------------------

// The end is gone too, so the list's 35 and the end are where to look.
static int first_gone(const Wram* w) {
  for (int at = 0; at <= 2 * OBJECT_SLOT_COUNT; at += 2)
    if (wram_r16(w, (uint16_t)(W_OBJECT_STATE + at)) & OBJECT_GONE) return at;
  return -1;
}

bool object_put_back_supported(const Wram* w) { return first_gone(w) >= 0; }

void object_put_back(Wram* w, PortCpu* c, ObjectPutBack* k) {
  const uint16_t at = (uint16_t)first_gone(w);
  k->looked = at / 2 + 1;
  // `BIT`: overflow is bit 14, the end's.
  const uint16_t state = wram_r16(w, (uint16_t)(W_OBJECT_STATE + at));
  k->at_end = (state & OBJECT_LIST_END) == OBJECT_LIST_END;
  set_v(c, k->at_end);
  if (k->at_end) {
    PORT_COVER(object_put_back_at_end);
    wram_w16(w, (uint16_t)(W_OBJECT_STATE + at + 2), OBJECT_LIST_END);
  } else {
    PORT_COVER(object_put_back_in_gone);
  }
  wram_w16(w, (uint16_t)(W_OBJECT_STATE + at), 0);
  wram_w16(w, (uint16_t)(W_OBJECT_TYPE + at), c->a);
  wram_w16(w, (uint16_t)(W_OBJECT_X + at), c->x);
  wram_w16(w, (uint16_t)(W_OBJECT_Y + at), c->y);
  c->x = at;
  c->a = c->y;
  set_nz16(c, c->a);
}

void victims_start(Wram* w, PortCpu* c, BodyWork* k) {
  // LDA $00 : STA $0C -- the list
  dp_w16(w, c, 0x0c, dp_r16(w, c, 0x00));
  // PEI $02 : PLB -- the list's bank. The high byte of `$02` stays on the
  // stack for good: nothing pulls it, and the body never returns.
  push16(w, c, dp_r16(w, c, 0x02));
  c->db = pull8(w, c);
  k->blocks[VICTIMS_START]++;
  // STZ $10 -- from the top
  dp_w16(w, c, 0x10, 0);
  k->blocks[VICTIMS_STZ]++;
  victims_yield(c, k);
}

// `$81:8263` and `$81:828F`: `INC $10`, and back to the yield.
static void victims_next_frame(Wram* w, PortCpu* c, BodyWork* k, int block) {
  dp_w16(w, c, 0x10, (uint16_t)(dp_r16(w, c, 0x10) + 1));
  k->blocks[block]++;
  victims_yield(c, k);
}

void victims_started(Wram* w, PortCpu* c, BodyWork* k) {
  victims_next_frame(w, c, k, VICTIMS_NEXT);
}

void victims_stopped(Wram* w, PortCpu* c, BodyWork* k) {
  victims_next_frame(w, c, k, VICTIMS_NEXT_JMP);
}

// The window's four immediates, read from the cartridge rather than written
// here. Widescreen rewrites the X pair in the ROM every frame so that the
// window follows the picture (`ws_widen_window` in `widescreen.h`), and a port
// that kept the stock `$0080` and `$00A0` would start neighbours only once they
// were inside the margin, where they can be seen appearing.
#define VICTIMS_MIDDLE_X_AT 0x81820bu  // `ADC #$0080` at `$81:820A`
#define VICTIMS_MIDDLE_Y_AT 0x818214u  // `ADC #$0070` at `$81:8213`
#define VICTIMS_REACH_X_AT 0x81823du   // `CMP #$00A0` at `$81:823C`
#define VICTIMS_REACH_Y_AT 0x818251u   // `CMP #$00A0` at `$81:8250`

// `$81:8231`/`$81:8241`: one axis of the distance test, from `SBC` to `BCS`.
// True when the entry is out of reach on it.
static bool victims_far(PortCpu* c, uint16_t at, uint16_t middle,
                        uint16_t reach, BodyWork* k) {
  bool negated;
  const uint16_t d = distance(c, at, middle, &negated);
  k->blocks[negated ? VICTIMS_NEG : VICTIMS_TAKEN]++;
  cmp16(c, d, reach);
  k->blocks[VICTIMS_CMP]++;
  const bool far = flag(c, PORT_P_C);
  if (far) k->blocks[VICTIMS_TAKEN]++;
  return far;
}

void victims_resume(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  // $8206: the screen's middle. `LDA $1B6A` is through the data bank, `$9F`,
  // which shows low WRAM.
  const uint16_t reach_x = rom_word(rom, VICTIMS_REACH_X_AT);
  const uint16_t reach_y = rom_word(rom, VICTIMS_REACH_Y_AT);
  const uint16_t middle_x =
      add(c, wram_r16(w, W_CAMERA_X), rom_word(rom, VICTIMS_MIDDLE_X_AT));
  dp_w16(w, c, 0x1a, middle_x);
  const uint16_t middle_y =
      add(c, wram_r16(w, W_CAMERA_Y), rom_word(rom, VICTIMS_MIDDLE_Y_AT));
  dp_w16(w, c, 0x1c, middle_y);
  k->blocks[VICTIMS_HEAD]++;

  for (;; k->blocks[VICTIMS_NEXT]++) {  // $8267  INC $10 : BRA $8218
    const uint16_t entry = dp_r16(w, c, 0x10);
    const uint16_t state = wram_r16(w, W_VICTIM_STATE + entry);
    // $8218: an entry retired for good is stepped over.
    k->blocks[VICTIMS_FLAG]++;
    if (state & 0x0080) {
      PORT_COVER(victims_retired);
      k->blocks[VICTIMS_TAKEN]++;
      goto next;
    }
    // $8223: twelve bytes an entry, `ASL : ASL : STA $0A : ASL : CLC : ADC $0A`
    const uint16_t four = shifted(c, entry, 2);
    dp_w16(w, c, 0x0a, four);
    const uint16_t at = add(c, shifted(c, four, 1), four);
    const uint16_t x = list_word(w, rom, c, at, k);
    k->blocks[VICTIMS_INDEX]++;
    if (x == 0) {
      // $81FD: the end of the list, and the next walk starts at the top.
      PORT_COVER(victims_list_end);
      k->blocks[VICTIMS_TAKEN]++;
      dp_w16(w, c, 0x10, 0);
      k->blocks[VICTIMS_STZ]++;
      victims_yield(c, k);
      return;
    }
    // $8231
    dp_w16(w, c, 0x16, x);
    k->blocks[VICTIMS_DX]++;
    bool far = victims_far(c, x, middle_x, reach_x, k);
    if (!far) {
      // $8241
      const uint16_t y = list_word(w, rom, c, (uint16_t)(at + 2), k);
      dp_w16(w, c, 0x18, y);
      k->blocks[VICTIMS_DY]++;
      far = victims_far(c, y, middle_y, reach_y, k);
    }
    // $8255 / $826B: started already?
    const bool live = (state & 0x00ff) != 0;
    k->blocks[VICTIMS_FLAG]++;
    if (!far && !live) {
      // $8260  JSR $81A2, which loads all it uses.
      PORT_COVER(victims_start_one);
      stop(c, k, VICTIMS_START_CALL_PC, 0, 0);
      return;
    }
    if (far && live) {
      // $8276: forget it, and hand its thread the stop. `thread_call_handler`
      // reads the slot in X and what to say in Y.
      PORT_COVER(victims_stop_one);
      wram_w8(w, W_VICTIM_STATE + entry, 0);
      c->x = wram_r16(w, W_VICTIM_SLOT + entry) & 0x00ffu;
      c->y = 0x00ff;
      k->blocks[VICTIMS_STOP]++;
      stop(c, k, VICTIMS_STOP_CALL_PC, c->y, BODY_READS_X | BODY_READS_Y);
      return;
    }
    k->blocks[VICTIMS_TAKEN]++;
  next:
    dp_w16(w, c, 0x10, (uint16_t)(entry + 1));
  }
}

// ---------------------------------------------------------------------------
// $80:C8F6  object_spawner_body
// ---------------------------------------------------------------------------

// `$80:C90A  LDA #$0001`, and the `JSL thread_yield` after it.
static void object_yield(PortCpu* c, BodyWork* k) {
  k->blocks[OBJECT_TICKS]++;
  yield(c, k, OBJECT_YIELD_PC, 0x0001);
}

// `INC $0C : INC $0C`: the next entry.
static void object_step(Wram* w, PortCpu* c, BodyWork* k) {
  dp_w16(w, c, 0x0c, (uint16_t)(dp_r16(w, c, 0x0c) + 2));
  k->blocks[OBJECT_STEP]++;
}

// One axis, from `LDA $7E6Dxx,X` to `BCS`. True when out of reach on it.
static bool object_far(PortCpu* c, uint16_t at, uint16_t middle,
                       BodyWork* k) {
  bool negated;
  const uint16_t d = distance(c, at, middle, &negated);
  k->blocks[OBJECT_D]++;
  k->blocks[negated ? OBJECT_NEG : OBJECT_TAKEN]++;
  cmp16(c, d, 0x0090);
  k->blocks[OBJECT_CMP]++;
  const bool far = flag(c, PORT_P_C);
  if (far) k->blocks[OBJECT_TAKEN]++;
  return far;
}

// Everything below reads `$0020`, `$1B6A` and `$1EC4,X` through the data bank,
// which the harness has checked shows low WRAM.
void object_polled(Wram* w, PortCpu* c, BodyWork* k) {
  // $C918: every fourth frame
  k->blocks[OBJECT_TICK]++;
  if (wram_r16(w, 0x0020) & 0x0003) {
    k->blocks[OBJECT_TAKEN]++;
    object_yield(c, k);
    return;
  }
  // $C920: the screen's middle
  const uint16_t middle_x = add(c, wram_r16(w, W_CAMERA_X), 0x0080);
  dp_w16(w, c, 0x0e, middle_x);
  const uint16_t middle_y = add(c, wram_r16(w, W_CAMERA_Y), 0x0070);
  dp_w16(w, c, 0x10, middle_y);
  k->blocks[OBJECT_HEAD]++;

  for (;;) {
    // $C932  LDX $0C : BIT $1EC4,X -- V the end, N retired
    const uint16_t entry = dp_r16(w, c, 0x0c);
    const uint16_t state = wram_r16(w, W_OBJECT_STATE + entry);
    set_v(c, (state & 0x4000u) != 0);
    k->blocks[OBJECT_SCAN]++;
    if (state & 0x4000u) {
      // $C908: the end, and the next walk starts at the top.
      PORT_COVER(object_list_end);
      k->blocks[OBJECT_TAKEN]++;
      dp_w16(w, c, 0x0c, 0);
      k->blocks[OBJECT_STZ]++;
      object_yield(c, k);
      return;
    }
    k->blocks[OBJECT_LIVE]++;
    if (state & 0x8000u) {
      k->blocks[OBJECT_TAKEN]++;
      object_step(w, c, k);
      continue;
    }
    const bool far =
        object_far(c, wram_r16(w, W_OBJECT_X + entry), middle_x, k) ||
        object_far(c, wram_r16(w, W_OBJECT_Y + entry), middle_y, k);
    // $C95F / $C969  LDA $1EC4,X: has it an actor?
    k->blocks[OBJECT_STATE]++;
    if (!far && state == 0) {
      // `JSR $C9E3`, which loads all it uses.
      PORT_COVER(object_give);
      stop(c, k, OBJECT_GIVE_CALL_PC, state, 0);
      return;
    }
    if (far && state != 0) {
      // `JSR $CAA8`, which frees the actor of the entry in X.
      PORT_COVER(object_free);
      c->x = entry;
      stop(c, k, OBJECT_FREE_CALL_PC, state, BODY_READS_X);
      return;
    }
    k->blocks[OBJECT_TAKEN]++;
    object_step(w, c, k);
  }
}

void object_resume(Wram* w, PortCpu* c, BodyWork* k) {
  // $C911  LDA $12 : BEQ $C918 -- requests to serve, by `JSR $CABF`, which
  // loads all it uses
  const uint16_t requests = dp_r16(w, c, 0x12);
  k->blocks[OBJECT_POLL]++;
  if (requests != 0) {
    PORT_COVER(object_requests);
    stop(c, k, OBJECT_POLL_CALL_PC, requests, 0);
    return;
  }
  k->blocks[OBJECT_TAKEN]++;
  object_polled(w, c, k);
}

// `$80:C967` and `$80:C971`: `BRA $C979`, the step, and the yield.
void object_acted(Wram* w, PortCpu* c, BodyWork* k) {
  k->blocks[OBJECT_BRA]++;
  object_step(w, c, k);
  object_yield(c, k);
}

// ---------------------------------------------------------------------------
// $81:80EC  actor_list_spawn
// ---------------------------------------------------------------------------

// `$81:8108  LDA #$0001`, and the `JSL thread_yield` after it.
static void actors_yield(PortCpu* c, BodyWork* k) {
  k->blocks[ACTORS_TICKS]++;
  yield(c, k, ACTORS_YIELD_PC, 0x0001);
}

// `$81:8155  INC $10 : BRA $8108`
static void actors_next(Wram* w, PortCpu* c, BodyWork* k) {
  dp_w16(w, c, 0x10, (uint16_t)(dp_r16(w, c, 0x10) + 1));
  k->blocks[ACTORS_NEXT]++;
  actors_yield(c, k);
}

// `$81:8101  LDA #$FFFF : STA $14 : STZ $10`: a new pass.
static void actors_reset(Wram* w, PortCpu* c, BodyWork* k) {
  dp_w16(w, c, 0x14, 0xffff);
  dp_w16(w, c, 0x10, 0);
  k->blocks[ACTORS_RESET]++;
  actors_yield(c, k);
}

// `ASL : STA $0A : ASL : ASL : CLC : ADC $0A`: ten bytes an entry.
static uint16_t actors_entry_at(Wram* w, PortCpu* c, uint16_t entry) {
  const uint16_t two = shifted(c, entry, 1);
  dp_w16(w, c, 0x0a, two);
  return add(c, shifted(c, two, 2), two);
}

void actors_checked(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  // $8113  BCS $8108: `$80:9D5B` says wait.
  k->blocks[ACTORS_CHECK]++;
  if (flag(c, PORT_P_C)) {
    PORT_COVER(actors_held);
    k->blocks[ACTORS_TAKEN]++;
    actors_yield(c, k);
    return;
  }
  // $8115: resting?
  const uint16_t entry = dp_r16(w, c, 0x10);
  const uint16_t resting = wram_r16(w, W_ACTORS_COUNT + entry) & 0x00ffu;
  k->blocks[ACTORS_COUNT]++;
  if (resting != 0) {
    // $8120  DEC : SEP : STA : REP #$30 : BRA $8155
    wram_w8(w, W_ACTORS_COUNT + entry, (uint8_t)(resting - 1));
    k->blocks[ACTORS_TICK]++;
    actors_next(w, c, k);
    return;
  }
  k->blocks[ACTORS_TAKEN]++;
  // $812B
  const uint16_t at = actors_entry_at(w, c, entry);
  k->blocks[ACTORS_INDEX]++;
  const uint16_t rest = list_word(w, rom, c, at, k) & 0x00ffu;
  k->blocks[ACTORS_TYPE]++;
  if (rest != 0) {
    // $813D: its position, for `JSR $8024`, which loads all it uses.
    dp_w16(w, c, 0x16, list_word(w, rom, c, (uint16_t)(at + 1), k));
    const uint16_t y = list_word(w, rom, c, (uint16_t)(at + 3), k);
    dp_w16(w, c, 0x18, y);
    k->blocks[ACTORS_XY]++;
    stop(c, k, ACTORS_MEASURE_CALL_PC, y, 0);
    return;
  }
  // $8159: the end of the list. Anyone near enough?
  k->blocks[ACTORS_TAKEN]++;
  cmp16(c, dp_r16(w, c, 0x14), 0x0100);
  k->blocks[ACTORS_END]++;
  if (flag(c, PORT_P_C)) {
    PORT_COVER(actors_none_near);
    k->blocks[ACTORS_TAKEN]++;
    actors_reset(w, c, k);
    return;
  }
  // $8160: set it resting, and start it by `JSR $807E`, which loads all it
  // uses.
  PORT_COVER(actors_pick);
  const uint16_t nearest = dp_r16(w, c, 0x12);
  const uint16_t nearest_at = actors_entry_at(w, c, nearest);
  k->blocks[ACTORS_PICK]++;
  const uint16_t its_rest = list_word(w, rom, c, nearest_at, k) & 0x00ffu;
  wram_w8(w, W_ACTORS_COUNT + nearest, (uint8_t)its_rest);
  k->blocks[ACTORS_ARM]++;
  stop(c, k, ACTORS_START_CALL_PC, its_rest, 0);
}

void actors_measured(Wram* w, PortCpu* c, BodyWork* k) {
  // $814B  CMP $14 : BCS $8155 -- A is how near the nearer player is
  const uint16_t how_near = c->a;
  cmp16(c, how_near, dp_r16(w, c, 0x14));
  k->blocks[ACTORS_BEST]++;
  if (flag(c, PORT_P_C)) {
    k->blocks[ACTORS_TAKEN]++;
  } else {
    PORT_COVER(actors_nearer);
    dp_w16(w, c, 0x14, how_near);
    dp_w16(w, c, 0x12, dp_r16(w, c, 0x10));
    k->blocks[ACTORS_NEW_BEST]++;
  }
  actors_next(w, c, k);
}

void actors_started(Wram* w, PortCpu* c, BodyWork* k) {
  k->blocks[ACTORS_BACK]++;  // BRA $8101
  actors_reset(w, c, k);
}

// ---------------------------------------------------------------------------
// $82:D7CF  level_tile_anim
// ---------------------------------------------------------------------------

// `$82:D87A  LDA #$0001`, and the `JSL thread_yield` after it.
void tile_anim_queued(Wram* w, PortCpu* c, BodyWork* k) {
  (void)w;
  k->blocks[TANIM_TICKS]++;
  yield(c, k, TILE_ANIM_YIELD_PC, 0x0001);
}

// A word of the list or of a sequence, which have to be in the cartridge
// through a bank that is priced as a program byte is.
static bool tile_anim_word_known(uint32_t at) {
  return (at >> 16) >= 0x80 && (at & 0xffffu) >= 0x8000 &&
         (at & 0xffffu) <= 0xfffc;
}

bool tile_anim_list_known(const Wram* w, const Rom* rom, uint16_t d) {
  const uint32_t bank = (uint32_t)wram_r8(w, (uint16_t)(d + 0x02)) << 16;
  uint32_t entry = bank | wram_r16(w, d);
  for (int slot = 0; slot <= TILE_ANIM_SLOTS; slot++, entry += 2) {
    if (!tile_anim_word_known(entry)) return false;
    const uint16_t sequence = bus_r16(w, rom, entry);
    if (sequence == 0) return true;
    if (!tile_anim_word_known(bank | sequence)) return false;
  }
  return false;
}

static void tile_anim_walk(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k);

// `$1E80`, `$1F56` and the bit table are all through the data bank, which the
// harness has checked shows low WRAM, and the bank above it too. A slot is a
// doubled index, as X is in the ROM.
void tile_anim_begin(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  // $D7CF: no slot is live
  k->blocks[TANIM_CLEAR_HEAD]++;
  for (int slot = 2 * (TILE_ANIM_SLOTS - 1); slot >= 0; slot -= 2) {
    wram_w16(w, on_page(c, 0x38, (uint16_t)slot), 0);
    k->blocks[TANIM_CLEAR]++;
    if (slot > 0) k->blocks[TANIM_TAKEN]++;
  }
  // $D7DB  STA $1F56,X, with X left at $FFFE: the word before it
  wram_w16(w, (uint16_t)(W_TILE_ANIM_DIRTY - 2), 0);
  // The sequences' bank, beside `$04`.
  dp_w16(w, c, 0x06, dp_r16(w, c, 0x02));
  k->blocks[TANIM_LIST]++;

  uint16_t slot = 0;
  for (;; slot += 2) {
    // $D7E8  LDA [$00] : BEQ $D818
    const uint16_t sequence = far_word(w, rom, c, 0x00, 0, k);
    k->blocks[TANIM_ENTRY]++;
    if (sequence == 0) {
      k->blocks[TANIM_TAKEN]++;
      break;
    }
    // $D7EC: the sequence's first word is the tile, and its first pair
    // follows
    PORT_COVER(tile_anim_listed);
    dp_w16(w, c, 0x00, (uint16_t)(dp_r16(w, c, 0x00) + 2));
    dp_w16(w, c, 0x04, sequence);
    wram_w16(w, on_page(c, 0x08, slot), (uint16_t)(sequence + 2));
    const uint16_t tile = shifted(c, far_word(w, rom, c, 0x04, 0, k), 1);
    wram_w16(w, W_TILE_ANIM_NUMBER + slot, tile);
    wram_w16(w, W_TILE_ANIM_PLACE + slot,
             add(c, shifted(c, tile, 3), TILE_ANIM_VRAM_BASE));
    wram_w16(w, on_page(c, 0x28, slot), far_word(w, rom, c, 0x04, 2, k));
    wram_w16(w, on_page(c, 0x18, slot), 2);
    wram_w16(w, on_page(c, 0x38, slot), 0xffff);
    k->blocks[TANIM_ADD]++;
  }

  // $D818  TXA : LSR : STA $48 -- the slots live, and the LSR's carry is the
  // even count's low bit
  set_c(c, false);
  dp_w16(w, c, 0x48, (uint16_t)(slot / 2));
  k->blocks[TANIM_LIVE]++;
  tile_anim_walk(w, rom, c, k);
}

void tile_anim_resume(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  // $D881  LDA $48 : BNE $D81C
  k->blocks[TANIM_HEAD]++;
  if (dp_r16(w, c, 0x48) == 0) {
    // `RTL`: every slot stopped, and the thread is done.
    PORT_COVER(tile_anim_ended);
    stop_a(c, k, TILE_ANIM_END_PC, 0, BODY_READS_AXY);
    return;
  }
  k->blocks[TANIM_TAKEN]++;
  tile_anim_walk(w, rom, c, k);
}

// `$82:D81C`: every slot's frame, and the job if any tile changed.
static void tile_anim_walk(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  k->blocks[TANIM_START]++;

  for (uint16_t slot = 0;; slot += 2) {
    // $D81F  INX : INX : LDA $38,X : BMI
    k->blocks[TANIM_SLOT]++;
    if (!(wram_r16(w, on_page(c, 0x38, slot)) & 0x8000u)) {
      cmp16(c, slot, 0x0010);
      k->blocks[TANIM_IDLE]++;
      if (slot == 0x0010) {
        k->blocks[TANIM_TAKEN]++;
        break;
      }
      k->blocks[TANIM_BRA]++;
      continue;
    }
    k->blocks[TANIM_TAKEN]++;
    // $D82C  DEC $28,X : BNE $D81F
    const uint16_t left = (uint16_t)(wram_r16(w, on_page(c, 0x28, slot)) - 1);
    wram_w16(w, on_page(c, 0x28, slot), left);
    k->blocks[TANIM_COUNT]++;
    if (left != 0) {
      k->blocks[TANIM_TAKEN]++;
      continue;
    }
    // $D830: the next frame
    PORT_COVER(tile_anim_stepped);
    uint16_t at = wram_r16(w, on_page(c, 0x18, slot));
    dp_w16(w, c, 0x00, wram_r16(w, on_page(c, 0x08, slot)));
    const uint16_t frame = shifted(c, far_word(w, rom, c, 0x00, at, k), 1);
    wram_w16(w, W_TILE_ANIM_FRAME + slot, frame);
    wram_w16(w, W_TILE_ANIM_TILE + slot,
             add(c, shifted(c, frame, 4), wram_r16(w, W_TILE_ANIM_BASE)));
    const uint16_t bit = data_r16(
        w, rom, ((uint32_t)c->db << 16) + (TILE_ANIM_BITS & 0xffffu) + slot,
        k);
    wram_w16(w, W_TILE_ANIM_DIRTY,
             (uint16_t)(bit | wram_r16(w, W_TILE_ANIM_DIRTY)));
    at = (uint16_t)(at + 2);
    uint16_t frames = far_word(w, rom, c, 0x00, at, k);
    k->blocks[TANIM_FRAME]++;
    if (frames & 0x8000u) {
      cmp16(c, frames, 0xfffe);
      k->blocks[TANIM_WRAP]++;
      if (frames == 0xfffe) {
        // $D886  STZ $38,X : DEC $48
        PORT_COVER(tile_anim_stopped);
        k->blocks[TANIM_TAKEN]++;
        wram_w16(w, on_page(c, 0x38, slot), 0);
        dp_w16(w, c, 0x48, (uint16_t)(dp_r16(w, c, 0x48) - 1));
        k->blocks[TANIM_END]++;
        continue;
      }
      // $D85E: from the top
      PORT_COVER(tile_anim_looped);
      at = 0;
      frames = far_word(w, rom, c, 0x00, at, k);
      k->blocks[TANIM_RESTART]++;
    } else {
      k->blocks[TANIM_TAKEN]++;
    }
    // $D863
    wram_w16(w, on_page(c, 0x28, slot), frames);
    wram_w16(w, on_page(c, 0x18, slot), (uint16_t)(at + 2));
    k->blocks[TANIM_NEXT]++;
  }

  // $D86B: anything to upload?
  k->blocks[TANIM_DONE]++;
  if (wram_r16(w, W_TILE_ANIM_DIRTY) == 0) {
    k->blocks[TANIM_TAKEN]++;
    tile_anim_queued(w, c, k);
    return;
  }
  // `JSL vbl_queue_a_add`, which reads the job's address in A and its bank
  // in Y.
  PORT_COVER(tile_anim_upload);
  c->a = 0xd88c;
  c->y = 0x0082;
  k->blocks[TANIM_QUEUE]++;
  stop(c, k, TILE_ANIM_QUEUE_CALL_PC, c->y, BODY_READS_A | BODY_READS_Y);
}

// ---------------------------------------------------------------------------
// $80:CDF4  player_body
// ---------------------------------------------------------------------------
//
// These hand over all three registers wherever they go: what they reach is a
// handler of many, or a return. Only A and X are ever set, and Y is the one
// the stretch came in with.

// `$80:CDF7  LDA #$0001`, and the `JSL thread_yield` after it.
void player_ticks(PortCpu* c, BodyWork* k) {
  k->blocks[PBODY_TICKS]++;
  yield(c, k, PLAYER_YIELD_PC, 0x0001);
}

// `$80:CE23  BRA $CDF7`: the frame is done.
void player_loop(PortCpu* c, BodyWork* k) {
  k->blocks[PBODY_BRA]++;
  player_ticks(c, k);
}

// `PEA back : LDA handler : DEC : PHA`, and the `RTS` at `pc` into it.
static void player_call(Wram* w, PortCpu* c, BodyWork* k, uint16_t back,
                        uint16_t handler, uint32_t pc) {
  const uint16_t into = (uint16_t)(handler - 1);
  push16(w, c, back);
  push16(w, c, into);
  stop_a(c, k, pc, into, BODY_READS_AXY);
}

// `$80:CE04`: the state handler at `$28`, which comes back to `$CE0C`.
void player_state(Wram* w, PortCpu* c, BodyWork* k) {
  k->blocks[PBODY_STATE]++;
  player_call(w, c, k, 0xce0b, dp_r16(w, c, 0x28), PLAYER_STATE_CALL_PC);
}

// `$80:CE0C  LDA $2A : BEQ $CE16`, and the movement handler the same way. It
// comes back to `$CE16`, the `JSR $F327` a zero goes straight to.
void player_move(Wram* w, PortCpu* c, BodyWork* k) {
  const uint16_t handler = dp_r16(w, c, 0x2a);
  k->blocks[PBODY_MOVE]++;
  if (handler == 0) {
    PORT_COVER(player_still);
    k->blocks[PBODY_TAKEN]++;
    stop_a(c, k, PLAYER_PUBLISH_PC, 0, BODY_READS_AXY);
    return;
  }
  k->blocks[PBODY_MOVE_CALL]++;
  player_call(w, c, k, 0xce15, handler, PLAYER_MOVE_CALL_PC);
}

// `$80:CE19  LDA $1A : STA $1C`: this frame's buttons are next frame's last.
void player_buttons(Wram* w, PortCpu* c, BodyWork* k) {
  const uint16_t buttons = dp_r16(w, c, 0x1a);
  dp_w16(w, c, 0x1c, buttons);
  k->blocks[PBODY_BUTTONS]++;
  stop_a(c, k, PLAYER_WON_CALL_PC, buttons, BODY_READS_AXY);
}

// `$80:D1EA  LDX $70 : JMP ($D1EF,X)`: the state's handler.
bool player_branch(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  const uint16_t state = dp_r16(w, c, 0x70);
  k->blocks[PBODY_BRANCH]++;
  if (state >= PLAYER_STATE_LIMIT || (state & 1u)) return false;
  k->blocks[PBODY_JUMP]++;
  c->x = state;
  stop(c, k, (PLAYER_STATES & 0xff0000u) | rom_word(rom, PLAYER_STATES + state),
       state, BODY_READS_AXY);
  return true;
}

// `$80:D01B`. Bit 15 of `$50` is an event request, and what it does is the
// ROM's. Otherwise, unless `$6A` is set, the hit recovery count at `$52` steps
// down, and once it is negative it is held at `$FFFF`.
void player_hurt(Wram* w, PortCpu* c, BodyWork* k) {
  // BIT $50 : BMI -- N and V its top bits, and Z against A
  bit16(c, dp_r16(w, c, 0x50));
  k->blocks[PBODY_EVENT]++;
  if (flag(c, PORT_P_N)) {
    PORT_COVER(player_event);
    k->blocks[PBODY_TAKEN]++;
    k->reads = BODY_READS_AXY;
    c->pc = PLAYER_HURT_EVENT_PC;
    return;
  }
  const uint16_t held = dp_r16(w, c, 0x6a);
  k->blocks[PBODY_SKIP]++;
  if (held != 0) {
    PORT_COVER(player_no_recovery);
    k->blocks[PBODY_TAKEN]++;
    stop_a(c, k, PLAYER_HURT_RTS_PC, held, BODY_READS_AXY);
    return;
  }
  const uint16_t left = (uint16_t)(dp_r16(w, c, 0x52) - 1);
  dp_w16(w, c, 0x52, left);
  k->blocks[PBODY_RECOVER]++;
  c->a = held;
  if (!(left & 0x8000u)) {
    k->blocks[PBODY_TAKEN]++;
    stop(c, k, PLAYER_HURT_RTS_PC, left, BODY_READS_AXY);
    return;
  }
  PORT_COVER(player_recovered);
  dp_w16(w, c, 0x52, 0xffff);
  k->blocks[PBODY_RECOVERED]++;
  stop_a(c, k, PLAYER_HURT_RESET_RTS_PC, 0xffff, BODY_READS_AXY);
}

// `$80:CDFE  JSR $D1EA`, which the thread's sleep comes back to.
bool player_branch_call(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  push16(w, c, (uint16_t)(PLAYER_BRANCH_CALL_PC + 2));
  k->blocks[PBODY_JSR]++;
  return player_branch(w, rom, c, k);
}

// `$80:CE01  JSR $D01B`, which the state's handler comes back to.
void player_hurt_call(Wram* w, PortCpu* c, BodyWork* k) {
  push16(w, c, (uint16_t)(PLAYER_HURT_CALL_PC + 2));
  k->blocks[PBODY_JSR]++;
  player_hurt(w, c, k);
}

// `$80:CE25  LDA $1D52 : BNE $CE6D`. With no neighbours left, what follows
// is `ts_lost_check` (`port/thread_stretches.h`): unless somebody saved one,
// the player stands for good.
void player_won(Wram* w, PortCpu* c, BodyWork* k) {
  const uint16_t left = wram_r16(w, W_NEIGHBOURS_LEFT);
  k->blocks[PBODY_WON]++;
  if (left != 0) {
    k->blocks[PBODY_TAKEN]++;
    stop_a(c, k, PLAYER_WON_RTS_PC, left, BODY_READS_AXY);
    return;
  }
  PORT_COVER(player_level_won);
  stop_a(c, k, PLAYER_WON_END_PC, 0, BODY_READS_AXY);
}

// `$80:CE72  LDX $0E : LDA $1CB8,X : BEQ $CE7A`. With no health left the
// player dies: a sound, and the rest is the ROM's.
void player_dead(Wram* w, PortCpu* c, BodyWork* k) {
  c->x = dp_r16(w, c, 0x0e);
  const uint16_t health = wram_r16(w, (uint16_t)(W_PLAYER_HEALTH + c->x));
  k->blocks[PBODY_DEAD]++;
  if (health != 0) {
    stop_a(c, k, PLAYER_DEAD_RTS_PC, health, BODY_READS_AXY);
    return;
  }
  PORT_COVER(player_died);
  k->blocks[PBODY_TAKEN]++;
  k->blocks[PBODY_DEAD_SOUND]++;
  stop_a(c, k, PLAYER_DEAD_END_PC, PLAYER_DEAD_SOUND, BODY_READS_AXY);
}

// `$80:CE20  JSR $CE72`, which `$CE25` comes back to.
void player_dead_call(Wram* w, PortCpu* c, BodyWork* k) {
  push16(w, c, (uint16_t)(PLAYER_DEAD_CALL_PC + 2));
  k->blocks[PBODY_JSR]++;
  player_dead(w, c, k);
}

// `$80:CF0B  LDX $0C : LDA $CF5F,X`, and the `JSL pictures_play` after it,
// which reads only the list in A.
bool player_out_show(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  const uint16_t number = dp_r16(w, c, PLAYER_DP_NUMBER);
  if (number != 0 && number != 2) return false;
  PORT_COVER(player_out_show);
  k->blocks[PBODY_OUT]++;
  stop_a(c, k, PLAYER_OUT_PLAY_PC, rom_word(rom, PLAYER_OUT_LISTS + number),
         BODY_READS_A);
  return true;
}

// `$80:CF14  BRA $CF0B`: the list is done, and is shown again.
bool player_out_again(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  k->blocks[PBODY_BRA]++;
  return player_out_show(w, rom, c, k);
}

// ---------------------------------------------------------------------------
// $81:832C  pictures_play
// ---------------------------------------------------------------------------

// `$81:8330`: the pair `at` bytes along the list, whose address is the word
// the routine pushed.
static void pictures_next(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k,
                          uint16_t at) {
  const uint32_t list =
      ((uint32_t)c->db << 16) | wram_r16(w, (uint16_t)(c->s + 1));
  const uint16_t picture = data_r16(w, rom, list + at, k);
  k->blocks[PICTURES_READ]++;
  c->y = at;
  if (picture == 0) {
    // `PLA : RTL`, back to whoever called with all three.
    PORT_COVER(pictures_ended);
    k->blocks[PICTURES_END]++;
    stop_a(c, k, PICTURES_RTL_PC, pull16(w, c), BODY_READS_AXY);
    return;
  }
  // `LDX $08 : STA $0008,X`: into the sprite's record. The ticks go to the
  // yield, and the place in the list onto the stack.
  PORT_COVER(pictures_shown);
  const uint16_t sprite = dp_r16(w, c, PICTURES_DP_SPRITE);
  wram_w16(w, (uint16_t)(sprite + SPRITE_RECORD_PICTURE), picture);
  c->a = data_r16(w, rom, list + (uint16_t)(at + 2), k);
  c->y = (uint16_t)(at + 4);
  push16(w, c, c->y);
  k->blocks[PICTURES_SHOW]++;
  stop(c, k, PICTURES_YIELD_PC, c->y, BODY_READS_A);
}

void pictures_play(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  push16(w, c, c->a);
  k->blocks[PICTURES_ENTER]++;
  pictures_next(w, rom, c, k, 0);
}

void pictures_resume(Wram* w, const Rom* rom, PortCpu* c, BodyWork* k) {
  const uint16_t at = pull16(w, c);
  k->blocks[PICTURES_WOKEN]++;
  pictures_next(w, rom, c, k, at);
}
