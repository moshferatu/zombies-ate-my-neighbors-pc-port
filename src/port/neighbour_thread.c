// The neighbours' threads, between their calls -- see port/neighbour_thread.h.

#include "port/neighbour_thread.h"

#include <stddef.h>

#include "port/bcd.h"
#include "port/begin.h"       // NEIGHBOUR_HANDLER
#include "port/bodies.h"      // W_NEIGHBOURS_LEFT
#include "port/coverage.h"
#include "port/jumper.h"
#include "port/neighbours.h"
#include "port/oam.h"         // the display record's fields
#include "port/stepper.h"

const NeighbourStart NEIGHBOUR_STARTS[NEIGHBOUR_START_COUNT] = {
    {0x839699u, 0x000e, 0x0002, 0xe04d, 0x008f},
    {0x839776u, 0x0006, 0x0004, 0xe653, 0x008f},
    {0x83993du, 0x000e, 0x0008, 0xdd74, 0x008f},
    {0x839a89u, 0x000e, 0x0014, 0xf78a, 0x008f},
    {0x839c6du, 0x000a, 0x000a, 0xdfea, 0x008f},
    {0x839d00u, 0x000e, 0x000c, 0xe3c7, 0x008f},
    {0x839e15u, 0x000a, 0x000e, 0xe789, 0x008f},
    {0x839ebeu, 0x000a, 0x0010, 0xdf8f, 0x008f},
    {0x839fe2u, 0x000e, 0x0012, 0xe5c5, 0x0090},
    {0x839badu, 0x000a, 0x0016, 0xf6ef, 0x008f},
};

const NeighbourLoopStart NEIGHBOUR_LOOP_STARTS[NEIGHBOUR_LOOP_START_COUNT] = {
    {0x8396b1u, 0x8396bcu, false, false},
    {0x83978eu, 0x839799u, false, false},
    {0x839955u, 0x839965u, true, false},
    {0x839aa1u, 0x839ab3u, true, true},
    {0x839c85u, 0x839c90u, false, false},
    {0x839e2du, 0x839e38u, false, false},
    {0x839ffau, 0x83a005u, false, false},
    {0x839bc5u, PATIENT_SLEEP_PC, true, false},
};

const NeighbourTold NEIGHBOUR_TOLDS[NEIGHBOUR_TOLD_COUNT] = {
    {0x8396e1u, 0x8396bcu, 0xe3ae, 0x0105, 0xe04d},
    {0x8397beu, 0x839799u, 0xe778, 0x0700, 0xe653},
    {0x839cafu, 0x839c90u, 0xe044, 0x0010, 0x0000},
    {0x839e5du, 0x839e38u, 0xe81c, 0x0500, 0xe789},
    {0x83a035u, 0x83a005u, 0xe7c6, 0x0200, 0xe5c5},
};

const WatcherTold WATCHER_TOLDS[WATCHER_TOLD_COUNT] = {
    {0x8399cau, 0x839965u, 0x8399a2u, 0xdf75, 0x0100, 0xde1f},
    {0x839b1eu, 0x839ab3u, 0x839af7u, 0xf80e, 0x0500, 0xf78a},
};

const NeighbourArgument NEIGHBOUR_ARGUMENTS[NEIGHBOUR_ARGUMENT_COUNT] = {
    {0x83a1acu, 0x0000},              // lost: `$81:8294` is told so
    {0x83a1c6u, NEIGHBOUR_SFX_LOST},
    {0x83a1cdu, 0x0001},
    {0x83a0cbu, 0x0001},              // a frame for the werewolves
    {0x839d9eu, NEIGHBOUR_SFX_LOST},
    {0x839da5u, 0x9de3},              // the stepper's last pictures
    {0x8398eau, BOUNCER_SFX},
};

static uint16_t page(const Wram* w, const PortCpu* c, uint8_t at) {
  return wram_r16(w, (uint16_t)(c->d + at));
}

static void set_page(Wram* w, const PortCpu* c, uint8_t at, uint16_t v) {
  wram_w16(w, (uint16_t)(c->d + at), v);
}

static uint16_t record_word(const Wram* w, uint16_t record, uint16_t at) {
  return wram_r16(w, (uint16_t)(record + at));
}

static void set_record(Wram* w, uint16_t record, uint16_t at, uint16_t v) {
  wram_w16(w, (uint16_t)(record + at), v);
}

// Its entry's byte in the level's list. An entry of `$FFFF` reads the byte
// before the list in the next bank, as the ROM does.
static uint8_t listed(const Wram* w, uint16_t entry) {
  return wram_r8(w, (uint32_t)W_VICTIM_SPAWNED + entry);
}

static void spent(NeighbourThreadWork* k, int block) { k->blocks[block]++; }

// A branch: counted if it is taken.
static bool took(NeighbourThreadWork* k, bool taken) {
  if (taken) k->blocks[NT_TAKEN]++;
  return taken;
}

// `CMP #`, for its flags.
static bool same(PortCpu* c, uint16_t a, uint16_t v) {
  cmp16(c, a, v);
  return a == v;
}

// `CMP # : BEQ`.
static bool is(PortCpu* c, NeighbourThreadWork* k, uint16_t told,
               uint16_t value) {
  spent(k, NT_CMP_BRANCH);
  return took(k, same(c, told, value));
}

// `LDA $1E`, and a branch after it that the caller counts if it is taken.
// The load's N and Z are what an end leaves with.
static uint16_t told(const Wram* w, PortCpu* c, NeighbourThreadWork* k) {
  const uint16_t told = page(w, c, NEIGHBOUR_DP_TOLD);
  set_nz16(c, told);
  spent(k, NT_TOLD_TEST);
  return told;
}

// --- Where a stretch stops ---------------------------------------------------
//
// Each answers only for the registers the routine there reads, with the
// status byte whole.

// ...nothing: its own code after an `RTS`, `$A18F`, `$A21D`, `$A2B4`,
// `actor_slot_alloc`, the jumper's `$9FCA` and `$9FD6`, and `$81:8377`.
static void stop(PortCpu* c, NeighbourThreadWork* k, uint32_t pc) {
  c->pc = pc;
  k->reads = 0;
}

// ...the same, N and Z from a value loaded last.
static void stop_nz(PortCpu* c, NeighbourThreadWork* k, uint32_t pc,
                    uint16_t loaded) {
  set_nz16(c,loaded);
  stop(c, k, pc);
}

// ...A, loaded last: a sleep, a sound, `$81:8191`, `$81:8294`, `$81:832C`,
// a record freed.
static void stop_a(PortCpu* c, NeighbourThreadWork* k, uint32_t pc,
                   uint16_t a) {
  c->a = a;
  set_nz16(c,a);
  c->pc = pc;
  k->reads = NT_READS_A;
}

// ...A and then X: `neighbour_begin` and `$A1D5`.
static void stop_ax(PortCpu* c, NeighbourThreadWork* k, uint32_t pc,
                    uint16_t a, uint16_t x) {
  c->a = a;
  c->x = x;
  set_nz16(c,x);
  c->pc = pc;
  k->reads = NT_READS_A | NT_READS_X;
}

// ...A and then Y: a handler set, a thread begun.
static void stop_ay(PortCpu* c, NeighbourThreadWork* k, uint32_t pc,
                    uint16_t a, uint16_t y) {
  c->a = a;
  c->y = y;
  set_nz16(c,y);
  c->pc = pc;
  k->reads = NT_READS_A | NT_READS_Y;
}

// ...and a return to whoever called, which answers for all three.
static void stop_return(PortCpu* c, NeighbourThreadWork* k, uint32_t pc) {
  c->pc = pc;
  k->reads = NT_READS_AXY;
}

// --- What several share ------------------------------------------------------

// `LDA #` and the call after it.
static void argument(PortCpu* c, NeighbourThreadWork* k, uint16_t value,
                     uint32_t call_pc) {
  spent(k, NT_LDA_IMM);
  stop_a(c, k, call_pc, value);
}

// `LDA #picture : LDX #award : JSR $A1D5`.
static void save(PortCpu* c, NeighbourThreadWork* k, uint16_t picture,
                 uint16_t award, uint32_t call_pc) {
  spent(k, NT_SAVED);
  stop_ax(c, k, call_pc, picture, award);
}

// `LDY $08 : LDA #picture : STA $0008,Y : JSR $A2B4`.
static void sign_up(Wram* w, PortCpu* c, NeighbourThreadWork* k,
                    uint16_t picture, uint32_t call_pc) {
  set_record(w, page(w, c, NEIGHBOUR_DP_RECORD), ACTOR_META, picture);
  spent(k, NT_SIGN);
  stop_nz(c, k, call_pc, picture);
}

// `STZ $10 : LDA #$0001 : STA $1A`: the first picture again, for a frame.
// What it is told is loaded after, every time.
static void first_picture(Wram* w, const PortCpu* c, NeighbourThreadWork* k) {
  set_page(w, c, NEIGHBOUR_DP_WHICH, 0);
  set_page(w, c, NEIGHBOUR_DP_FRAMES, 0x0001);
  spent(k, NT_RESET);
}

// `LDA $1A` and the loop's sleep.
static void sleep_again(const Wram* w, PortCpu* c, NeighbourThreadWork* k,
                        uint32_t sleep_pc) {
  spent(k, NT_LDA_DP);
  stop_a(c, k, sleep_pc, page(w, c, NEIGHBOUR_DP_FRAMES));
}

// The level's load up by what a neighbour weighs, its kind, and
// `neighbour_begin` called with its first picture and its pictures' bank.
static void enter(Wram* w, PortCpu* c, NeighbourThreadWork* k, uint16_t load,
                  uint16_t kind, uint16_t picture, uint16_t bank,
                  uint32_t call_pc) {
  set_c(c, false);
  wram_w16(w, W_SPAWN_LOAD, adc16(c, wram_r16(w, W_SPAWN_LOAD), load));
  set_page(w, c, NEIGHBOUR_DP_KIND, kind);
  stop_ax(c, k, call_pc, picture, bank);
}

bool neighbour_thread_needs_met(const Wram* w, const Rom* rom,
                                NeighbourThreadNeeds needs, const PortCpu* c) {
  const bool record = page(w, c, NEIGHBOUR_DP_RECORD) < 0x1f00;
  switch (needs) {
    case NT_NEEDS_NOTHING:
      return true;
    case NT_NEEDS_RECORD:
      return record;
    case NT_NEEDS_A:
      return c->a < 0x1f00;
    case NT_NEEDS_Y:
      return c->y < 0x1f00;
    case NT_NEEDS_KIND: {
      const uint16_t kind = page(w, c, NEIGHBOUR_DP_KIND);
      return c->y < 0x1f00 && kind >= 0x0002 && kind <= NEIGHBOUR_KIND_LAST &&
             (kind & 1) == 0;
    }
    case NT_NEEDS_MAT:
      return page(w, c, JUMPER_DP_MAT) < 0x1f00;
    case NT_NEEDS_LOAD:
      return wram_r16(w, W_SPAWN_LOAD) >= JUMPER_LOAD &&
             wram_r16(w, W_SPAWN_LOAD) < 0x8000u + JUMPER_LOAD;
    case NT_NEEDS_PICTURE:
      return record &&
             page(w, c, NEIGHBOUR_DP_WHICH) < 0x3000;
    case NT_NEEDS_SLOT: {
      const uint16_t side = flag(c, PORT_P_N) ? 0x0002 : 0x0000;
      uint16_t slot;
      if (side == wram_r16(w, W_SCORE_SLOT_SIDE)) {
        slot = 0;
      } else if (side == wram_r16(w, W_SCORE_SLOT_SIDE + 2)) {
        slot = 2;
      } else {
        return false;  // the table has no third word
      }
      const uint16_t to = bus_r16(w, rom, SAVED_SLOT_JUMPS + slot);
      return to == SAVED_SLOT_A_PC || to == SAVED_SLOT_B_PC;
    }
  }
  return false;
}

// --- how a thread starts -----------------------------------------------------

void neighbour_enter(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  for (int i = 0; i < NEIGHBOUR_START_COUNT; i++) {
    const NeighbourStart* start = &NEIGHBOUR_STARTS[i];
    if (start->pc != c->pc) continue;
    spent(k, NT_ENTER);
    enter(w, c, k, start->load, start->kind, start->picture, start->bank,
          start->pc + NEIGHBOUR_START_CALL);
    return;
  }
}

void neighbour_started(Wram* w, const Rom* rom, PortCpu* c,
                       NeighbourThreadWork* k) {
  (void)rom;
  for (int i = 0; i < NEIGHBOUR_LOOP_START_COUNT; i++) {
    const NeighbourLoopStart* start = &NEIGHBOUR_LOOP_STARTS[i];
    if (start->pc != c->pc) continue;
    if (start->patient) {
      PORT_COVER(neighbour_started_patient);
      set_page(w, c, NEIGHBOUR_DP_PATIENCE, NEIGHBOUR_PATIENCE);
      spent(k, NT_PATIENCE);
    }
    set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
    set_page(w, c, NEIGHBOUR_DP_WHICH, 0);
    if (start->clears_34) {
      set_page(w, c, 0x34, 0);
      spent(k, NT_STZ_DP);
    }
    set_page(w, c, NEIGHBOUR_DP_FRAMES, 0x0001);
    spent(k, NT_STARTED);
    stop_a(c, k, start->sleep_pc, 0x0001);
    return;
  }
}

// --- told --------------------------------------------------------------------
//
// Each comes here with what it was told in A, and N its sign, from its
// loop's `LDA $1E : BEQ`; or back from a turn or a sign, to look again.

static uint32_t told_sign_call(const NeighbourTold* t) {
  return t->told_pc + NEIGHBOUR_TOLD_SIGN + (t->sign_picture ? 8u : 0u);
}

void neighbour_told(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  const NeighbourTold* t = NULL;
  for (int i = 0; i < NEIGHBOUR_TOLD_COUNT && !t; i++) {
    const NeighbourTold* each = &NEIGHBOUR_TOLDS[i];
    if (c->pc == each->told_pc ||
        c->pc == each->told_pc + NEIGHBOUR_TOLD_TURNED ||
        c->pc == told_sign_call(each) + 3) {
      t = each;
    }
  }
  if (!t) return;

  uint16_t what = c->a;
  if (c->pc != t->told_pc) {
    // Back from the turn or the sign: has it been told anything since?
    PORT_COVER(neighbour_told_back);
    first_picture(w, c, k);
    spent(k, NT_BRA);
    what = told(w, c, k);
    if (took(k, what == 0)) {
      PORT_COVER(neighbour_told_nothing_more);
      sleep_again(w, c, k, t->sleep_pc);
      return;
    }
  }

  spent(k, NT_BRANCH);
  if (took(k, flag(c, PORT_P_N))) {
    PORT_COVER(neighbour_told_end);
    stop(c, k, t->told_pc + NEIGHBOUR_TOLD_END);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_TURN)) {
    PORT_COVER(neighbour_told_turn);
    stop(c, k, t->told_pc + NEIGHBOUR_TOLD_TURN_CALL);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_LOST)) {
    PORT_COVER(neighbour_told_lost);
    stop(c, k, t->told_pc + NEIGHBOUR_TOLD_LOST_CALL);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_SIGN_UP)) {
    PORT_COVER(neighbour_told_sign);
    if (t->sign_picture) {
      sign_up(w, c, k, t->sign_picture, told_sign_call(t));
    } else {
      stop(c, k, told_sign_call(t));
    }
  } else {
    PORT_COVER(neighbour_told_saved);
    save(c, k, t->saved_picture, t->award,
         t->told_pc + NEIGHBOUR_TOLD_SAVED_CALL);
  }
}

// `LDX $06 : LDA $7E605A,X : AND #$00FF : BEQ`: its entry's byte, which is
// zero once it is not to be saved or lost.
static uint16_t watcher_entry(const Wram* w, const PortCpu* c,
                              NeighbourThreadWork* k) {
  spent(k, NT_THERE);
  return listed(w, page(w, c, NEIGHBOUR_DP_ENTRY));
}

// `DEC $26`: told it is lost once more, with less patience for it.
static uint16_t patience_less(Wram* w, const PortCpu* c,
                              NeighbourThreadWork* k) {
  const uint16_t patience = (uint16_t)(page(w, c, NEIGHBOUR_DP_PATIENCE) - 1);
  set_page(w, c, NEIGHBOUR_DP_PATIENCE, patience);
  spent(k, NT_PATIENCE_DOWN);
  return patience;
}

// `STZ $1E`, and the loop it looks about it in.
static void bore_it(Wram* w, PortCpu* c, NeighbourThreadWork* k,
                    uint32_t sleep_pc) {
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  spent(k, NT_STZ_DP);
  spent(k, NT_BRA);
  sleep_again(w, c, k, sleep_pc);
}

void watcher_told(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  const WatcherTold* t = NULL;
  for (int i = 0; i < WATCHER_TOLD_COUNT && !t; i++) {
    const WatcherTold* each = &WATCHER_TOLDS[i];
    if (c->pc == each->told_pc ||
        c->pc == each->told_pc + WATCHER_TOLD_SIGNED ||
        c->pc == each->told_pc + WATCHER_TOLD_TURNED) {
      t = each;
    }
  }
  if (!t) return;

  bool lost = false;
  if (c->pc != t->told_pc) {
    // Back from the turn or the sign. Only being lost is looked for.
    PORT_COVER(watcher_told_back);
    first_picture(w, c, k);
    spent(k, NT_TOLD_CMP);
    if (!took(k, same(c, page(w, c, NEIGHBOUR_DP_TOLD), NEIGHBOUR_TOLD_LOST))) {
      spent(k, NT_JMP);
      sleep_again(w, c, k, t->sleep_pc);
      return;
    }
    PORT_COVER(watcher_told_lost_since);
    lost = true;
  } else {
    const uint16_t what = c->a;
    spent(k, NT_BRANCH);
    if (took(k, flag(c, PORT_P_N))) {
      PORT_COVER(watcher_told_end);
      stop(c, k, t->told_pc + WATCHER_TOLD_END);
      return;
    }
    if (is(c, k, what, NEIGHBOUR_TOLD_TURN)) {
      PORT_COVER(watcher_told_turn);
      stop(c, k, t->told_pc + WATCHER_TOLD_TURN_CALL);
      return;
    }
    if (is(c, k, what, NEIGHBOUR_TOLD_SIGN_UP)) {
      PORT_COVER(watcher_told_sign);
      sign_up(w, c, k, t->sign_picture, t->told_pc + WATCHER_TOLD_SIGN_CALL);
      return;
    }
    spent(k, NT_CMP_BRANCH);
    lost = !took(k, !same(c, what, NEIGHBOUR_TOLD_LOST));
    if (lost) {
      if (!took(k, patience_less(w, c, k) & 0x8000u)) {
        PORT_COVER(watcher_told_bore_it);
        bore_it(w, c, k, t->alarm_sleep_pc);
        return;
      }
      PORT_COVER(watcher_told_lost);
    }
  }

  // Saved or lost only while its entry says so.
  const uint16_t entry = watcher_entry(w, c, k);
  if (took(k, entry == 0)) {
    PORT_COVER(watcher_told_not_listed);
    stop_nz(c, k, t->told_pc + WATCHER_TOLD_END, entry);
  } else if (lost) {
    stop_nz(c, k, t->told_pc + WATCHER_TOLD_LOST_CALL, entry);
  } else {
    PORT_COVER(watcher_told_saved);
    save(c, k, t->saved_picture, t->award,
         t->told_pc + WATCHER_TOLD_SAVED_CALL);
  }
}

// The watcher's, without its two looks at the list: what it is told is all
// that decides.
void patient_told(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  if (c->pc != PATIENT_TOLD_PC) {
    // Back from the turn or the sign. Only being lost is looked for.
    first_picture(w, c, k);
    spent(k, NT_TOLD_CMP);
    if (!took(k, same(c, page(w, c, NEIGHBOUR_DP_TOLD), NEIGHBOUR_TOLD_LOST))) {
      PORT_COVER(patient_told_back);
      spent(k, NT_JMP);
      sleep_again(w, c, k, PATIENT_SLEEP_PC);
      return;
    }
    PORT_COVER(patient_told_lost_since);
    stop(c, k, PATIENT_LOST_CALL_PC);
    return;
  }

  const uint16_t what = c->a;
  spent(k, NT_BRANCH);
  if (took(k, flag(c, PORT_P_N))) {
    PORT_COVER(patient_told_end);
    stop(c, k, PATIENT_END_PC);
    return;
  }
  if (is(c, k, what, NEIGHBOUR_TOLD_TURN)) {
    PORT_COVER(patient_told_turn);
    stop(c, k, PATIENT_TURN_CALL_PC);
    return;
  }
  if (is(c, k, what, NEIGHBOUR_TOLD_SIGN_UP)) {
    PORT_COVER(patient_told_sign);
    sign_up(w, c, k, PATIENT_SIGN_PICTURE, PATIENT_SIGN_CALL_PC);
    return;
  }
  spent(k, NT_CMP_BRANCH);
  if (took(k, !same(c, what, NEIGHBOUR_TOLD_LOST))) {
    PORT_COVER(patient_told_saved);
    save(c, k, PATIENT_SAVED_PICTURE, PATIENT_AWARD, PATIENT_SAVED_CALL_PC);
    return;
  }
  const uint16_t patience = patience_less(w, c, k);
  if (took(k, patience & 0x8000u)) {
    PORT_COVER(patient_told_lost);
    stop_nz(c, k, PATIENT_LOST_CALL_PC, patience);
    return;
  }
  PORT_COVER(patient_told_bore_it);
  bore_it(w, c, k, PATIENT_SLEEP_PC);
}

// --- $83:A18F and $83:A1B4: lost --------------------------------------------

// Nothing touches it now, and its entry is marked gone.
static void lost_head(Wram* w, PortCpu* c, NeighbourThreadWork* k, int block,
                      uint32_t call_pc) {
  set_record(w, page(w, c, NEIGHBOUR_DP_RECORD), ACTOR_COLLIDE_ID, 0);
  spent(k, block);
  stop_a(c, k, call_pc, page(w, c, NEIGHBOUR_DP_ENTRY));
}

void neighbour_lost(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  lost_head(w, c, k, NT_LOST, 0x83a196u);
}

// The stepper has cried out already.
void neighbour_lost_counted(Wram* w, const Rom* rom, PortCpu* c,
                            NeighbourThreadWork* k) {
  (void)rom;
  spent(k, NT_LOST_KIND);
  if (took(k, same(c, page(w, c, NEIGHBOUR_DP_KIND), NEIGHBOUR_KIND_STEPPER))) {
    PORT_COVER(neighbour_lost_quiet);
    argument(c, k, 0x0000, 0x83a1afu);
  } else {
    PORT_COVER(neighbour_lost_cry);
    argument(c, k, NEIGHBOUR_SFX_LOST, 0x83a1a8u);
  }
}

void tourists_lost(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  lost_head(w, c, k, NT_LOST_B, 0x83a1beu);
}

void neighbour_argument(Wram* w, const Rom* rom, PortCpu* c,
                        NeighbourThreadWork* k) {
  (void)w;
  (void)rom;
  for (int i = 0; i < NEIGHBOUR_ARGUMENT_COUNT; i++) {
    if (NEIGHBOUR_ARGUMENTS[i].pc != c->pc) continue;
    argument(c, k, NEIGHBOUR_ARGUMENTS[i].value, c->pc + 3);
    return;
  }
}

// --- $83:A1D5: saved ---------------------------------------------------------

// A is the picture it rises with and X the award, kept on the stack while
// its entry is marked.
void neighbour_saved(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  push16(w, c, c->a);
  push16(w, c, c->x);
  spent(k, NT_SAVE_HEAD);
  stop_a(c, k, 0x83a1d9u, page(w, c, NEIGHBOUR_DP_ENTRY));
}

// `$80:C81F` is given its kind in Y, and who saved it as N.
void neighbour_saved_counted(Wram* w, const Rom* rom, PortCpu* c,
                             NeighbourThreadWork* k) {
  (void)rom;
  c->y = page(w, c, NEIGHBOUR_DP_KIND);
  spent(k, NT_SAVE_KIND);
  stop_nz(c, k, 0x83a1e5u, page(w, c, NEIGHBOUR_DP_SAVED_BY));
  k->reads = NT_READS_Y;
}

// `score_add` is given the award in X, and who saved it as N.
void neighbour_saved_listed(Wram* w, const Rom* rom, PortCpu* c,
                            NeighbourThreadWork* k) {
  (void)rom;
  c->x = pull16(w, c);
  spent(k, NT_SAVE_AWARD);
  stop_nz(c, k, 0x83a1ecu, page(w, c, NEIGHBOUR_DP_SAVED_BY));
  k->reads = NT_READS_X;
}

// No handler: nothing touches it as it rises.
void neighbour_saved_paid(Wram* w, const Rom* rom, PortCpu* c,
                          NeighbourThreadWork* k) {
  (void)w;
  (void)rom;
  spent(k, NT_SAVE_HANDLER);
  stop_ay(c, k, 0x83a1f4u, 0x0000, 0x0000);
}

void neighbour_saved_rise(Wram* w, const Rom* rom, PortCpu* c,
                          NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, NEIGHBOUR_DP_RECORD);
  set_record(w, record, ACTOR_META, pull16(w, c));
  set_record(w, record, ACTOR_COLLIDE_ID, 0);
  set_page(w, c, NEIGHBOUR_RISE_DP_LEFT, NEIGHBOUR_RISE_PIXELS);
  spent(k, NT_SAVE_RISE);
  stop_a(c, k, NEIGHBOUR_RISE_SLEEP_PC, NEIGHBOUR_RISE_FRAMES);
}

// --- $83:A21D: told 2 --------------------------------------------------------

// Its pictures' bank is kept on the stack, and its handler is another while
// it turns.
void neighbour_turn(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, NEIGHBOUR_DP_RECORD);
  push16(w, c, record_word(w, record, ACTOR_META_BANK));
  set_record(w, record, ACTOR_META_BANK, NEIGHBOUR_TURN_BANK);
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  spent(k, NT_TURN_HEAD);
  stop_ay(c, k, 0x83a231u, NEIGHBOUR_TURN_HANDLER, NEIGHBOUR_BANK);
}

// The first pictures are played. Told nothing while they were, it waits
// to be, and is lost if it is not.
void neighbour_turn_shown(Wram* w, const Rom* rom, PortCpu* c,
                          NeighbourThreadWork* k) {
  (void)rom;
  if (took(k, told(w, c, k) != 0)) {
    PORT_COVER(neighbour_turn_told);
    stop(c, k, 0x83a249u);
    return;
  }
  PORT_COVER(neighbour_turn_waits);
  set_page(w, c, NEIGHBOUR_DP_TOLD, NEIGHBOUR_TOLD_LOST);
  spent(k, NT_TURN_WAIT);
  stop_a(c, k, 0x83a245u, NEIGHBOUR_TURN_FRAMES);
}

void neighbour_turn_over(Wram* w, const Rom* rom, PortCpu* c,
                         NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t bank = pull16(w, c);
  const uint16_t record = page(w, c, NEIGHBOUR_DP_RECORD);
  set_record(w, record, ACTOR_META_BANK, bank);
  set_record(w, record, ACTOR_META, 0);
  spent(k, NT_TURN_TAIL);
  stop_ay(c, k, 0x83a25fu, NEIGHBOUR_HANDLER, NEIGHBOUR_BANK);
}

// --- $83:A2B4: told 4 --------------------------------------------------------

void neighbour_sign(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  spent(k, NT_STZ_DP);
  stop(c, k, 0x83a2b6u);
}

// `actor_slot_alloc` gives the sign's record in A and Y both: A is kept and
// Y written through. Its place is the neighbour's and what its kind has in a
// table, two pixels nearer.
void neighbour_sign_made(Wram* w, const Rom* rom, PortCpu* c,
                         NeighbourThreadWork* k) {
  const uint16_t sign = c->y;
  set_page(w, c, NEIGHBOUR_DP_SIGN, c->a);
  const uint32_t place =
      NEIGHBOUR_SIGN_PLACES + (uint16_t)((page(w, c, NEIGHBOUR_DP_KIND) - 2) * 2);
  set_c(c, false);
  set_record(w, sign, ACTOR_X,
             adc16(c, bus_r16(w, rom, place), page(w, c, NEIGHBOUR_DP_X)));
  set_c(c, false);
  set_record(w, sign, ACTOR_Z,
             adc16(c, bus_r16(w, rom, place + 2), page(w, c, 0x22)));
  set_record(w, sign, ACTOR_Y, (uint16_t)(page(w, c, NEIGHBOUR_DP_Y) + 2));
  set_record(w, sign, ACTOR_META, NEIGHBOUR_SIGN_PICTURE);
  set_record(w, sign, ACTOR_META_BANK, NEIGHBOUR_SIGN_BANK);
  set_record(w, sign, ACTOR_THREAD, wram_r16(w, W_SCHED_CUR_TASK));
  set_record(w, sign, ACTOR_COLLIDE_ID, 0);
  set_record(w, sign, ACTOR_FLAGS,
             record_word(w, sign, ACTOR_FLAGS) | ACTOR_DRAW);
  set_page(w, c, NEIGHBOUR_SIGN_DP_LEFT, NEIGHBOUR_SIGN_TURNS);
  set_page(w, c, NEIGHBOUR_SIGN_DP_WHICH, 0);
  spent(k, NT_SIGN_MAKE);
  stop_a(c, k, NEIGHBOUR_SIGN_SLEEP_PC, NEIGHBOUR_SIGN_TICKS);
}

// The sign comes down: its turns are up, or the neighbour was told
// something. Told nothing, or ended, it is lost.
void neighbour_sign_end(Wram* w, const Rom* rom, PortCpu* c,
                        NeighbourThreadWork* k) {
  (void)rom;
  bool over = c->pc == NEIGHBOUR_SIGN_OVER_PC;
  if (!over) {
    spent(k, NT_BRANCH);
    if (took(k, flag(c, PORT_P_N))) {
      PORT_COVER(neighbour_sign_ended);
      over = true;
    } else {
      PORT_COVER(neighbour_sign_came_down);
      spent(k, NT_BRA);
    }
  }
  if (over) {
    set_page(w, c, NEIGHBOUR_DP_TOLD, NEIGHBOUR_TOLD_LOST);
    spent(k, NT_SIGN_OVER);
  }
  spent(k, NT_LDA_DP);
  stop_a(c, k, 0x83a32fu, page(w, c, NEIGHBOUR_DP_SIGN));
}

// --- $81:8349 and $81:8377 ---------------------------------------------------

// `PHB : PHK : PLB`, and the pictures to play. The second has twelve `NOP`s
// between.
void neighbour_play(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  const bool first = c->pc == 0x818349u;
  push8(w, c, c->db);
  push8(w, c, 0x81);
  c->db = pull8(w, c);
  spent(k, first ? NT_PLAY_A : NT_PLAY_B);
  stop_a(c, k, first ? 0x81834fu : 0x818389u, first ? 0x8357 : 0x838f);
}

// `PLB` and the `RTL`.
void neighbour_play_end(Wram* w, const Rom* rom, PortCpu* c,
                        NeighbourThreadWork* k) {
  (void)rom;
  const bool first = c->pc == 0x818353u;
  c->db = pull8(w, c);
  set_nz8(c, c->db);
  spent(k, first ? NT_PLAY_A_TAIL : NT_PLAY_B_TAIL);
  stop_return(c, k, first ? 0x818356u : 0x81838eu);
}

// --- the tourists become werewolves -----------------------------------------

void tourists_turn(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  spent(k, NT_LDA_DP);
  stop_a(c, k, 0x83a088u, page(w, c, NEIGHBOUR_DP_ENTRY));
}

void tourists_gone(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  set_record(w, page(w, c, NEIGHBOUR_DP_RECORD), ACTOR_COLLIDE_ID,
             TOURISTS_GONE_COLLIDE);
  spent(k, NT_WOLVES_SHOW);
  stop_a(c, k, 0x83a097u, TOURISTS_GONE_PICTURES);
}

// Thirteen pixels to the left of where they stood.
void tourists_werewolf_left(Wram* w, const Rom* rom, PortCpu* c,
                            NeighbourThreadWork* k) {
  (void)rom;
  set_c(c, true);
  set_page(w, c, 0x00, sbc16(c, page(w, c, NEIGHBOUR_DP_X), 0x000d));
  set_page(w, c, 0x02, page(w, c, NEIGHBOUR_DP_Y));
  spent(k, NT_WOLF_LEFT);
  stop_ay(c, k, 0x83a0adu, WEREWOLF_THREAD, WEREWOLF_THREAD_BANK);
}

// ...and thirteen to the right, six further up.
void tourists_werewolf_right(Wram* w, const Rom* rom, PortCpu* c,
                             NeighbourThreadWork* k) {
  (void)rom;
  set_c(c, false);
  set_page(w, c, 0x00, adc16(c, page(w, c, NEIGHBOUR_DP_X), 0x000d));
  set_c(c, true);
  set_page(w, c, 0x02, sbc16(c, page(w, c, NEIGHBOUR_DP_Y), 0x0006));
  spent(k, NT_WOLF_RIGHT);
  stop_ay(c, k, 0x83a0c7u, WEREWOLF_THREAD, WEREWOLF_THREAD_BANK);
}

// --- three they call ---------------------------------------------------------
//
// Each returns to whoever called, so leaves the registers as the ROM does.

// A is the neighbour's place in the level's list, or `$FFFF` for none.
void victim_mark_gone(Wram* w, const Rom* rom, PortCpu* c,
                      NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t entry = c->a;
  spent(k, NT_GONE_TEST);
  if (took(k, same(c, entry, 0xffff))) {
    PORT_COVER(victim_mark_gone_none);
  } else {
    // `TAX : SEP #$20 : LDA #$80 : STA $7E605A,X : REP #$30`.
    PORT_COVER(victim_mark_gone_marked);
    wram_w8(w, (uint32_t)W_VICTIM_SPAWNED + entry, NEIGHBOUR_GONE);
    c->x = entry;
    c->a = (uint16_t)((entry & 0xff00u) | NEIGHBOUR_GONE);
    set_nz8(c, NEIGHBOUR_GONE);
    spent(k, NT_GONE_SET);
  }
  stop_return(c, k, VICTIM_MARK_GONE_RTL_PC);
}

// One fewer neighbour, in decimal.
void neighbours_left_down(Wram* w, const Rom* rom, PortCpu* c,
                          NeighbourThreadWork* k) {
  (void)rom;
  bool carry = true, overflow = false;
  const uint16_t left =
      bcd_sub16(wram_r16(w, W_NEIGHBOURS_LEFT), 0x0001, &carry, &overflow);
  wram_w16(w, W_NEIGHBOURS_LEFT, left);
  set_c(c, carry);
  set_v(c, overflow);
  spent(k, NT_LEFT_DOWN);
  took(k, left != 0);  // a branch to the next instruction
  c->a = left;
  set_nz16(c, left);
  stop_return(c, k, NEIGHBOURS_LEFT_DOWN_RTL_PC);
}

// Y is the kind, and the sign of what A was loaded with is the player's
// side, as it is for `score_add`. While the two lists have room, the kind
// goes on the end of that side's.
void saved_kind_add(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  const uint16_t kind = c->y;
  push16(w, c, kind);
  spent(k, NT_KIND_HEAD);
  uint16_t side;
  if (took(k, flag(c, PORT_P_N))) {
    PORT_COVER(saved_kind_second_side);
    side = 0x0002;
    spent(k, NT_LDA_IMM);
  } else {
    side = 0x0000;
    spent(k, NT_KIND_FIRST);
  }

  // `JSR $C7C2`: which of the two slots has that side.
  // `neighbour_thread_needs_met` saw that one of them does.
  push16(w, c, 0xc82c);
  spent(k, NT_JSR);
  spent(k, NT_SLOT_TEST);
  uint16_t slot;
  if (side == wram_r16(w, W_SCORE_SLOT_SIDE)) {
    slot = 0x0000;
    spent(k, NT_SLOT_FIRST);
  } else {
    PORT_COVER(saved_kind_second_slot);
    took(k, true);
    spent(k, NT_SLOT_TEST);
    slot = 0x0002;
    spent(k, NT_LDA_IMM);
  }
  spent(k, NT_RTS);
  c->s = (uint16_t)(c->s + 2);

  set_c(c, false);
  const uint16_t saved =
      adc16(c, wram_r16(w, W_SAVED_COUNT_A), wram_r16(w, W_SAVED_COUNT_B));
  const bool full = saved >= SAVED_KINDS_MOST;
  set_c(c, full);  // `CMP #`
  spent(k, NT_KIND_ROOM);
  if (took(k, full)) {
    PORT_COVER(saved_kind_full);
    c->a = pull16(w, c);
    c->x = slot;
    set_nz16(c, c->a);
    spent(k, NT_PLA);
    stop_return(c, k, 0x80c83eu);
    return;
  }

  // `JMP ($C85F,X)`, and a byte on the end of that list.
  spent(k, NT_KIND_JUMP);
  const bool second = bus_r16(w, rom, SAVED_SLOT_JUMPS + slot) == SAVED_SLOT_B_PC;
  const uint32_t count_at = second ? W_SAVED_COUNT_B : W_SAVED_COUNT_A;
  const uint32_t kinds_at = second ? W_SAVED_KINDS_B : W_SAVED_KINDS_A;
  c->a = pull16(w, c);
  const uint16_t count = wram_r16(w, count_at);
  wram_w8(w, kinds_at + count, (uint8_t)c->a);
  c->x = (uint16_t)(count + 1);
  wram_w16(w, count_at, c->x);
  set_nz16(c, c->x);
  spent(k, NT_KIND_ADD);
  stop_return(c, k, second ? 0x80c85eu : 0x80c84eu);
}

// --- the stepper -------------------------------------------------------------

void stepper_started(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  set_page(w, c, 0x10, 0);
  set_page(w, c, 0x12, 0);
  set_page(w, c, 0x0c, 0x0001);
  set_page(w, c, 0x0e, 0x0001);
  spent(k, NT_STEPPER_STARTED);
  stop_a(c, k, STEPPER_SLEEP_PC, 0x0001);
}

// What it was told, with N its sign.
static void stepper_is_told(Wram* w, PortCpu* c, NeighbourThreadWork* k,
                            uint16_t what) {
  spent(k, NT_BRANCH);
  if (took(k, flag(c, PORT_P_N))) {
    PORT_COVER(stepper_told_end);
    stop(c, k, STEPPER_END_PC);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_LOST)) {
    PORT_COVER(stepper_told_lost);
    lost_head(w, c, k, NT_LOST, STEPPER_LOST_CALL_PC);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_SIGN_UP)) {
    PORT_COVER(stepper_told_sign);
    sign_up(w, c, k, STEPPER_SIGN_PICTURE, STEPPER_SIGN_CALL_PC);
  } else {
    PORT_COVER(stepper_told_saved);
    save(c, k, STEPPER_SAVED_PICTURE, STEPPER_AWARD, STEPPER_SAVED_CALL_PC);
  }
}

void stepper_told(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  stepper_is_told(w, c, k, c->a);
}

void stepper_signed(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  set_page(w, c, 0x10, 0);
  spent(k, NT_STZ_DP);
  spent(k, NT_TOLD_CMP);
  if (!took(k, !same(c, page(w, c, NEIGHBOUR_DP_TOLD), NEIGHBOUR_TOLD_LOST))) {
    PORT_COVER(stepper_signed_lost);
    stop(c, k, STEPPER_SIGNED_LOST_PC);
    return;
  }
  const uint16_t what = told(w, c, k);
  if (took(k, what == 0)) {
    PORT_COVER(stepper_signed_goes_on);
    argument(c, k, 0x0001, STEPPER_SLEEP_PC);
    return;
  }
  stepper_is_told(w, c, k, what);
}

// --- the jumper --------------------------------------------------------------

// Its second record, which A is: where the neighbour starts, on the ground,
// and not yet drawn. The `RTS` leaves Y that record and A its bank.
void jumper_mat_made(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t mat = c->a;
  set_page(w, c, JUMPER_DP_MAT, mat);
  set_record(w, mat, ACTOR_X, page(w, c, 0x00));
  set_record(w, mat, ACTOR_Z, 0);
  set_record(w, mat, ACTOR_Y, page(w, c, 0x02));
  set_record(w, mat, ACTOR_THREAD, wram_r16(w, W_SCHED_CUR_TASK));
  set_record(w, mat, ACTOR_COLLIDE_ID, 0);
  set_record(w, mat, ACTOR_META, JUMPER_MAT_PICTURE);
  set_record(w, mat, ACTOR_META_BANK, JUMPER_MAT_BANK);
  spent(k, NT_MAT_MAKE);
  c->a = JUMPER_MAT_BANK;
  c->y = mat;
  set_nz16(c, JUMPER_MAT_BANK);
  stop_return(c, k, 0x839fc9u);
}

void jumper_started(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  spent(k, NT_STZ_DP);
  stop(c, k, JUMPER_LANDED_PC);
}

void jumper_told(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t what = told(w, c, k);
  if (took(k, flag(c, PORT_P_N))) {
    PORT_COVER(jumper_told_end);
    stop(c, k, JUMPER_END_PC);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_TURN)) {
    PORT_COVER(jumper_told_turn);
    stop(c, k, JUMPER_TURN_HIDE_PC);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_LOST)) {
    PORT_COVER(jumper_told_lost);
    stop(c, k, JUMPER_LOST_HIDE_PC);
  } else if (is(c, k, what, NEIGHBOUR_TOLD_SIGN_UP)) {
    PORT_COVER(jumper_told_sign);
    stop(c, k, JUMPER_SIGN_CALL_PC);
  } else {
    PORT_COVER(jumper_told_saved);
    stop(c, k, JUMPER_SAVED_HIDE_PC);
  }
}

// Its second record is no longer drawn. The `RTS` leaves Y that record and
// A its flags.
void jumper_mat_hide(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t mat = page(w, c, JUMPER_DP_MAT);
  const uint16_t flags =
      record_word(w, mat, ACTOR_FLAGS) & (uint16_t)~ACTOR_DRAW;
  set_record(w, mat, ACTOR_FLAGS, flags);
  spent(k, NT_MAT_HIDE);
  c->a = flags;
  c->y = mat;
  set_nz16(c, flags);
  stop_return(c, k, 0x839fe1u);
}

void jumper_saved(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)w;
  (void)rom;
  save(c, k, JUMPER_SAVED_PICTURE, JUMPER_AWARD, JUMPER_SAVED_CALL_PC);
}

// Its load given back, and its own record freed by a call: the second's
// is after.
void jumper_end(Wram* w, const Rom* rom, PortCpu* c, NeighbourThreadWork* k) {
  (void)rom;
  set_c(c, true);
  wram_w16(w, W_SPAWN_LOAD, sbc16(c, wram_r16(w, W_SPAWN_LOAD), JUMPER_LOAD));
  spent(k, NT_END_CALL);
  stop_a(c, k, JUMPER_END_FREE_PC, page(w, c, NEIGHBOUR_DP_RECORD));
}

void jumper_mat_free(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  spent(k, NT_MAT_FREE);
  stop_a(c, k, ACTOR_SLOT_FREE_ENTRY, page(w, c, JUMPER_DP_MAT));
}

void jumper_turned(Wram* w, const Rom* rom, PortCpu* c,
                   NeighbourThreadWork* k) {
  if (took(k, told(w, c, k) != 0)) {
    PORT_COVER(jumper_turned_told);
    jumper_told(w, rom, c, k);
    return;
  }
  PORT_COVER(jumper_turned_stands);
  spent(k, NT_JMP);
  stop(c, k, JUMPER_LANDED_PC);
}

void jumper_signed(Wram* w, const Rom* rom, PortCpu* c,
                   NeighbourThreadWork* k) {
  first_picture(w, c, k);
  spent(k, NT_BRA);
  jumper_told(w, rom, c, k);
}

// --- the bouncer -------------------------------------------------------------

static void bouncer_begin(Wram* w, PortCpu* c, NeighbourThreadWork* k) {
  wram_w16(w, W_BOUNCER_UP, (uint16_t)(wram_r16(w, W_BOUNCER_UP) + 1));
  spent(k, NT_BOUNCER_ENTER);
  enter(w, c, k, BOUNCER_LOAD, BOUNCER_KIND, BOUNCER_PICTURE, BOUNCER_BANK,
        BOUNCER_BEGIN_PC);
}

// `STZ $1FF6`, and its end.
static void bouncer_off(Wram* w, PortCpu* c, NeighbourThreadWork* k) {
  wram_w16(w, W_BOUNCER_UP, 0);
  spent(k, NT_BOUNCER_OFF);
  stop(c, k, BOUNCER_END_PC);
}

void bouncer_enter(Wram* w, const Rom* rom, PortCpu* c,
                   NeighbourThreadWork* k) {
  (void)rom;
  spent(k, NT_ABS_TEST);
  if (took(k, wram_r16(w, W_BOUNCER_UP) == 0)) {
    PORT_COVER(bouncer_enter_first);
    bouncer_begin(w, c, k);
    return;
  }
  PORT_COVER(bouncer_enter_waits);
  argument(c, k, 0x0001, BOUNCER_WAIT_PC);
}

// A frame of waiting for the other. One that is gone from the level's list
// by now ends, its thread returning with A the byte and X its entry.
void bouncer_waited(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t entry = page(w, c, NEIGHBOUR_DP_ENTRY);
  const uint16_t byte = listed(w, entry);
  spent(k, NT_BOUNCER_GONE);
  if (took(k, same(c, byte, NEIGHBOUR_GONE))) {
    PORT_COVER(bouncer_waited_gone);
    c->a = byte;
    c->x = entry;
    stop_return(c, k, BOUNCER_GONE_PC);
    return;
  }
  spent(k, NT_ABS_TEST);
  if (took(k, wram_r16(w, W_BOUNCER_UP) != 0)) {
    PORT_COVER(bouncer_waited_again);
    argument(c, k, 0x0001, BOUNCER_WAIT_PC);
    return;
  }
  PORT_COVER(bouncer_waited_free);
  spent(k, NT_BRA);
  bouncer_begin(w, c, k);
}

void bouncer_started(Wram* w, const Rom* rom, PortCpu* c,
                     NeighbourThreadWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, NEIGHBOUR_DP_RECORD);
  set_record(w, record, ACTOR_FLAGS,
             record_word(w, record, ACTOR_FLAGS) | 0x0008u);
  set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
  set_page(w, c, BOUNCER_DP_SPEED, BOUNCER_SPEED);
  set_page(w, c, BOUNCER_DP_FRAMES, 0);
  spent(k, NT_BOUNCER_STARTED);
  argument(c, k, 0x0001, BOUNCER_SLEEP_PC);
}

// A frame in the air: higher by its speed, which is a pixel a frame less
// every eighth frame, when it shows the next picture. Back on the ground it
// begins again.
void bouncer_frame(Wram* w, const Rom* rom, PortCpu* c,
                   NeighbourThreadWork* k) {
  told(w, c, k);
  if (flag(c, PORT_P_N)) {
    const uint16_t leave =
        wram_r16(w, W_BOUNCER_LEAVE_A) | wram_r16(w, W_BOUNCER_LEAVE_B);
    spent(k, NT_BOUNCER_LEAVE);
    if (leave != 0) {
      PORT_COVER(bouncer_frame_leaves);
      spent(k, NT_JMP);
      set_nz16(c, leave);
      bouncer_off(w, c, k);
      return;
    }
    PORT_COVER(bouncer_frame_stays);
  }
  took(k, true);

  const uint16_t record = page(w, c, NEIGHBOUR_DP_RECORD);
  set_c(c, false);
  const uint16_t z =
      adc16(c, record_word(w, record, ACTOR_Z), page(w, c, BOUNCER_DP_SPEED));
  set_record(w, record, ACTOR_Z, z);
  spent(k, NT_BOUNCER_MOVE);
  if (took(k, z == 0)) {
    PORT_COVER(bouncer_frame_lands);
    set_page(w, c, BOUNCER_DP_SPEED, BOUNCER_SPEED);
    set_page(w, c, BOUNCER_DP_FRAMES, 0);
    set_page(w, c, NEIGHBOUR_DP_WHICH, 0);
    set_record(w, record, ACTOR_META, BOUNCER_PICTURE);
    spent(k, NT_BOUNCER_LAND);
    stop_a(c, k, BOUNCER_LAND_PC, 0x0004);
    return;
  }

  const uint16_t frames = (uint16_t)(page(w, c, BOUNCER_DP_FRAMES) - 1);
  set_page(w, c, BOUNCER_DP_FRAMES, frames);
  spent(k, NT_BOUNCER_COUNT);
  if (!took(k, (frames & 0x0007u) != 0)) {
    PORT_COVER(bouncer_frame_slows);
    set_page(w, c, BOUNCER_DP_SPEED,
             (uint16_t)(page(w, c, BOUNCER_DP_SPEED) - 1));
    const uint16_t which = (uint16_t)(page(w, c, NEIGHBOUR_DP_WHICH) + 1);
    set_page(w, c, NEIGHBOUR_DP_WHICH, which);
    set_c(c, (which & 0x8000u) != 0);  // `ASL`
    set_record(w, record, ACTOR_META,
               bus_r16(w, rom, BOUNCER_PICTURES + (uint16_t)(which << 1)));
    spent(k, NT_BOUNCER_PICTURE);
  }
  argument(c, k, 0x0001, BOUNCER_SLEEP_PC);
}

// On the ground four frames and the sound played. Told `1` it is saved;
// anything else that is not an end is forgotten.
void bouncer_landed(Wram* w, const Rom* rom, PortCpu* c,
                    NeighbourThreadWork* k) {
  (void)rom;
  set_record(w, page(w, c, NEIGHBOUR_DP_RECORD), ACTOR_META,
             BOUNCER_LANDED_PICTURE);
  const uint16_t what = page(w, c, NEIGHBOUR_DP_TOLD);
  spent(k, NT_BOUNCER_LANDED);
  if (took(k, what == 0)) {
    PORT_COVER(bouncer_landed_untold);
  } else {
    spent(k, NT_BRANCH);
    if (took(k, what & 0x8000u)) {
      PORT_COVER(bouncer_landed_ends);
      set_nz16(c, what);
      bouncer_off(w, c, k);
      return;
    }
    if (is(c, k, what, 0x0001)) {
      PORT_COVER(bouncer_landed_saved);
      save(c, k, BOUNCER_SAVED_PICTURE, BOUNCER_AWARD, BOUNCER_SAVED_CALL_PC);
      return;
    }
    PORT_COVER(bouncer_landed_forgets);
    set_page(w, c, NEIGHBOUR_DP_TOLD, 0);
    spent(k, NT_STZ_DP);
    spent(k, NT_BRA);
  }
  argument(c, k, 0x0001, BOUNCER_SLEEP_PC);
}

void bouncer_saved(Wram* w, const Rom* rom, PortCpu* c,
                   NeighbourThreadWork* k) {
  (void)rom;
  spent(k, NT_BRA);
  bouncer_off(w, c, k);
}
