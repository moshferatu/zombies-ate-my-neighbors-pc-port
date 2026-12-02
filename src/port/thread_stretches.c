// Stretches of four threads, between their calls -- see
// port/thread_stretches.h.

#include "port/thread_stretches.h"

#include "port/bcd.h"
#include "port/bodies.h"            // W_NEIGHBOURS_LEFT
#include "port/bolt.h"
#include "port/fishman.h"
#include "port/walk.h"              // W_WALK_SQUARES
#include "port/mainloop.h"         // W_PLAYERS_OUT
#include "port/boss_thread.h"       // the figure's page
#include "port/bossbg.h"            // W_BOSS_BG_ONE_SRC
#include "port/bystander.h"
#include "port/chainsaw.h"
#include "port/apu.h"               // W_APU_SOUNDS
#include "port/cheat.h"
#include "port/coverage.h"
#include "port/decoy.h"
#include "port/waits.h"
#include "port/follower.h"
#include "port/football.h"         // FOOTBALLER_STATE_SENT_OFF
#include "port/frontend.h"            // the frame count
#include "port/level_scene.h"       // W_LEVEL_NUMBER
#include "port/martian.h"
#include "port/neighbour_thread.h"  // W_SAVED_COUNT_A
#include "port/oam.h"               // the display record's fields
#include "port/thread.h"            // thread_set_handler
#include "port/player_frame.h"
#include "port/player.h"            // W_PLAYER_FLAG
#include "port/player_small.h"      // player_hands_swap
#include "port/rng.h"
#include "port/spider.h"
#include "port/walker.h"
#include "port/apu.h"               // W_APU_SOUNDS
#include "port/vampire.h"
#include "port/tracker.h"
#include "port/neighbours.h"        // W_TOURISTS_TURN
#include "port/werewolf.h"
#include "port/objects.h"           // W_VICTIM_GATE
#include "port/palcycle.h"
#include "port/saucer.h"
#include "port/weeds.h"

const ThreadArgument THREAD_ARGUMENTS[THREAD_ARGUMENT_COUNT] = {
    {0x81d183u, WEED_SEED_TICKS_APART},
    {0x81d1adu, WEED_SEED_TICKS_APART},
    {0x81d1d7u, WEED_SEED_TICKS_APART},
    {0x82f4b1u, 0x0001},  // the follower's first sleep
    {0x808516u, 0x000a},  // ten ticks before a level fades in
    {0x8199c2u, 0x000c},  // what a martian's shot waits
    {0x80d069u, 0xd0e0},  // the pictures of a player hurt
    {0x81ec72u, 0xee6b},  // two lists of pictures I have not read the use of
    {0x81f30eu, 0xf368},
    {0x82e0b4u, 0x0001},  // a bonus object's first sleep
    {0x81e8c1u, 0x0001},  // the swipe's first sleep, after its sound
    {0x82df0au, 0x000a},  // a locked door's two buzzes, and a sleep after each
    {0x82df11u, DOOR_BUZZ_SFX},
    {0x82df18u, 0x0014},
    {0x82ec5au, 0x0020},  // the vampire's sleep after its puff begins
    {0x82950au, 0x0001},  // the figure's sleeps while its tiles go up
    {0x82a871u, 0x0001},  // the same after `$82:A86D`'s upload
    {0x8085bbu, 0x0007},  // sound 7, as both players reach the way out
    {0x8085c2u, 0x0090},  // ...and 144 ticks
    {FADE_OUT_PC, 0x0001},  // the fade to black, a tick a step
    {0x80dad5u, 0x0005},  // the potion of slot 3 drunk: its sound
    {0x80ee10u, 0x0005},  // the random potion's: health back
    {0x80db57u, 0x0008},  // ...the wanderer's
    {0x80ebf4u, BOX_SFX},  // the box opened: its sound
    {0x80ee26u, 0x0008},  // ...health halved
    {0x80ee54u, 0x0005},  // ...the running shoes
    {0x83b5c1u, 0xb65a},  // a sparkle found: its pictures
    {0x83b5ddu, 0xb5eb},  // ...and its last
    {0x80ea16u, 0x000a},  // ten ticks
    {0x80ef7bu, 0x0023},  // a sound
    {0x80ef88u, 0x0004},  // four ticks
    {0x80efa3u, 0x0004},  // four ticks
    {0x80efb2u, 0x0004},  // four ticks
    {0x81843bu, 0x012c},  // five seconds
    {0x81a471u, 0x0002},  // two ticks
    {0x81c6d2u, 0xc6dc},  // a footballer sent off: its pictures
    {0x81e500u, 0xe5b8},  // a fishman's pictures
    {0x81e593u, 0xe5b8},  // ...the same
    {0x81e8bau, 0x0014},  // the swipe's sound
    {0x81f1e6u, 0xf296},  // a decoy's pictures
    {0x81f9abu, 0xfab1},  // the lob's pictures as it bursts
    {0x82ef0bu, 0xef20},  // a vampire's pictures
    {0x82f279u, 0x0002},  // two ticks
    {0x82f606u, 0xf623},  // a square let go: its pictures
    {0x82f760u, 0xf77a},  // the exit door's last pictures
    {0x82f918u, 0xf934},  // ...and its first
    {0x81cd05u, 0xcd1f},  // a slime killed: its last pictures
    {0x80857eu, 0x0002},  // the level's ending: the second loop's first sleep
    {0x808a00u, 0x001e},  // the game over's first sleep, half a second
    {0x80d9acu, 0x0005},  // the monster potion's sound
    {0x82de4fu, 0x000a},  // the bystander's ten frames, a `WAI` each
};

const uint16_t FIGURE_PART_RETURNS[FIGURE_PARTS] = {0x9533, 0x9538, 0x953d,
                                                    0x9542};

const uint16_t DEATH_ENDS[DEATH_ENDS_COUNT] = {
    0xd97f,  // the flashing's, `$80:D96C`
    0xda54, 0xdb08, 0xdbda, 0xdc70, 0xf3a5,
};

const ThreadSetter THREAD_SETTERS[THREAD_SETTER_COUNT] = {
    {0x819215u, 0x921b, 0x12},  // two states of the thread at `$81:92C2`
    {0x819250u, 0x9256, 0x12},
};

const ThreadPair THREAD_PAIRS[THREAD_PAIR_COUNT] = {
    {0x8085d3u, 0x8000, 0x0084},  // what the layers are reset with
    {0x819b30u, 0x9b6b, 0x0081},  // the martian's handler
    {0x80c2deu, 0xc2ab, 0x0080},  // the thread of the display's top
    {0x80815fu, 0x84b1, 0x0080},  // the main thread, begun at the reset
    {0x81f252u, 0xf25d, 0x0081},  // a decoy's handler
    {0x82f91fu, 0xf958, 0x0082},  // the exit door's handler
    {0x80ec23u, BOX_SPIRIT, BOX_SPIRIT_BANK},  // the box's second spirit
    {0x80ec37u, BOX_SPIRIT, BOX_SPIRIT_BANK},  // ...and its third
};

const WeedThrow WEED_THROWS[WEED_THROW_COUNT] = {
    {0x81d168u, 0x0000, -8, 0x81d17fu, TS_WEED_THROW_A},
    {0x81d18au, 0xa1de, 8, 0x81d1a9u, TS_WEED_THROW_B},
    {0x81d1b4u, 0xa19d, -2, 0x81d1d3u, TS_WEED_THROW_C},
};

const WeedKind WEED_KINDS[WEED_KIND_COUNT] = {
    {0x81d2f1u, 0x1400},
    {0x81d2f9u, 0x0800},
};

static uint16_t page(const Wram* w, const PortCpu* c, uint8_t at) {
  return wram_r16(w, (uint16_t)(c->d + at));
}

static void set_page(Wram* w, const PortCpu* c, uint8_t at, uint16_t v) {
  wram_w16(w, (uint16_t)(c->d + at), v);
}

static void ran(ThreadStretchWork* k, int block) { k->blocks[block]++; }

// Where a stretch stops, and which registers the code there reads: its shim
// hands over only those. N and Z are set here, as the ROM leaves them.
//
// ...none: the code there loads what it uses.
static void stop(PortCpu* c, ThreadStretchWork* k, uint32_t pc) {
  c->pc = pc;
  k->reads = 0;
}

// ...the same, N and Z from a value loaded last.
static void stop_nz(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                    uint16_t loaded) {
  set_nz16(c, loaded);
  stop(c, k, pc);
}

// ...A, loaded last: a sleep, a sound, pictures.
static void stop_a(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                   uint16_t a) {
  c->a = a;
  set_nz16(c, a);
  c->pc = pc;
  k->reads = TS_READS_A;
}

// ...A and then Y: a thread begun, a handler set.
static void stop_ay(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                    uint16_t a, uint16_t y) {
  c->a = a;
  c->y = y;
  set_nz16(c, y);
  c->pc = pc;
  k->reads = TS_READS_A | TS_READS_Y;
}

// ...A and then X.
static void stop_ax(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                    uint16_t a, uint16_t x) {
  c->a = a;
  c->x = x;
  set_nz16(c, x);
  c->pc = pc;
  k->reads = TS_READS_A | TS_READS_X;
}

// ...X and then Y: a place on the level.
static void stop_xy(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                    uint16_t x, uint16_t y) {
  c->x = x;
  c->y = y;
  set_nz16(c, y);
  c->pc = pc;
  k->reads = TS_READS_X | TS_READS_Y;
}

// ...A, X and then Y.
static void stop_axy(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                     uint16_t a, uint16_t x, uint16_t y) {
  c->a = a;
  c->x = x;
  c->y = y;
  set_nz16(c, y);
  c->pc = pc;
  k->reads = TS_READS_AXY;
}

// ...those named, as the stretch has left them.
static void stop_with(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                      uint8_t reads) {
  c->pc = pc;
  k->reads = reads;
}

// ...all three as they are: an `RTS` or `RTL`, to code that is not known
// here.
static void stop_return(PortCpu* c, ThreadStretchWork* k, uint32_t pc) {
  c->pc = pc;
  k->reads = TS_READS_AXY;
}

// The level's load up by what a thing weighs: `CLC : LDA : ADC : STA`, which
// leaves C and V.
static uint16_t load_up(Wram* w, PortCpu* c, uint16_t load) {
  set_c(c, false);
  const uint16_t to = adc16(c, wram_r16(w, W_SPAWN_LOAD), load);
  wram_w16(w, W_SPAWN_LOAD, to);
  return to;
}
// A branch on a flag, the first thing in a stretch.
static bool branches(const PortCpu* c, uint8_t bit, ThreadStretchWork* k) {
  ran(k, TS_BRANCH);
  if (!flag(c, bit)) return false;
  ran(k, TS_TAKEN);
  return true;
}

// `JSR` to a routine that is done here: its return is left on the stack as
// the ROM leaves it.
static void jsr_and_back(Wram* w, PortCpu* c, uint16_t jsr_at,
                         ThreadStretchWork* k) {
  push16(w, c, (uint16_t)(jsr_at + 2));
  pull16(w, c);
  ran(k, TS_JSR);
}

// A vampire's state with the loop's return under it, and its record in low
// WRAM.
static bool vampire_returns(const Wram* w, const PortCpu* c) {
  return wram_r16(w, (uint16_t)(c->s + 1)) == VAMPIRE_FRAME_RETURN &&
         page(w, c, VAMPIRE_DP_RECORD) < 0x1f00;
}

// `$80:CEE6`: does a player out end, rather than stay for good? With
// neighbours still to save, or some saved, and the two players' words not
// the same.
static bool player_out_unloads(const Wram* w) {
  const bool saving =
      wram_r16(w, W_NEIGHBOURS_LEFT) != 0 ||
      (wram_r16(w, W_RESCUED) | wram_r16(w, W_RESCUED + 2)) != 0;
  return saving && wram_r16(w, W_FRONTEND_PLAYERS) !=
                       wram_r16(w, W_FRONTEND_PLAYERS + 2);
}

bool thread_stretch_needs_met(const Wram* w, ThreadStretchNeeds needs,
                              const PortCpu* c) {
  switch (needs) {
    case TS_NEEDS_NOTHING:
      return true;
    case TS_NEEDS_RECORD:
      return page(w, c, WEED_DP_RECORD) < 0x1f00;
    case TS_NEEDS_A:
      return c->a < 0x1f00;
    case TS_NEEDS_LEVEL: {
      // The two words are read from the cartridge.
      const uint32_t at = (LEVEL_RECORD_WORDS & 0xffffu) + page(w, c, MAIN_DP_LEVEL);
      return at >= 0x8000u && at + 3 <= 0xffffu;
    }
    case TS_NEEDS_COUNTS:
      // Small enough that the decimal sum cannot overflow.
      return wram_r16(w, W_SAVED_COUNT_A) < 0x4000 &&
             wram_r16(w, W_SAVED_COUNT_B) < 0x4000;
    case TS_NEEDS_PLACE:
      return wram_r16(w, (uint16_t)(c->s + 1)) == MARTIAN_PLACE_RETURN;
    case TS_NEEDS_SQUARE:
      // A pass told to end gives its place back, as the end does.
      return page(w, c, SQUARE_DP_HANDLER) == SQUARE_HANDLER &&
             wram_r16(w, W_SQUARE_PLAYERS) < 0x1f00 &&
             wram_r16(w, W_SQUARE_PLAYERS + 2) < 0x1f00 &&
             (page(w, c, SQUARE_DP_DONE) == 0 ||
              page(w, c, SQUARE_DP_SLOT_KEPT) <= WALK_SQUARES_LAST);
    case TS_NEEDS_FLYOFF_RECORD:
      return c->y < 0x1f00 && page(w, c, FLYOFF_DP_KIND) < 0x0100;
    case TS_NEEDS_FLYOFF:
      return page(w, c, FLYOFF_DP_RECORD) < 0x1f00 &&
             page(w, c, FLYOFF_DP_STEP_AT) < 4 * FLYOFF_DIAGONALS;
    case TS_NEEDS_BYSTANDER_RECORD:
      return c->y < 0x1f00 && page(w, c, BYSTANDER_DP_KIND) < 0x0100;
    case TS_NEEDS_BYSTANDER_SET:
      return wram_r16(w, (uint16_t)(c->s + 1)) == BYSTANDER_SETUP_RETURN;
    case TS_NEEDS_BYSTANDER_KIND:
      return page(w, c, BYSTANDER_DP_KIND) < 0x0100;
    case TS_NEEDS_CUT: {
      const uint16_t side = page(w, c, CHAINSAW_DP_CUT_SIDE);
      return side >= 1 && side <= 8 &&
             page(w, c, CHAINSAW_DP_RECORD) < 0x1f00;
    }
    case TS_NEEDS_CUT_PLACED:
      return thread_stretch_needs_met(w, TS_NEEDS_CUT, c) &&
             wram_r16(w, (uint16_t)(c->s + 1)) == CUT_AIM_RETURN;
    case TS_NEEDS_CUT_MADE:
      return thread_stretch_needs_met(w, TS_NEEDS_CUT, c) &&
             c->a < 0x1f00 && page(w, c, CUT_DP_LIST) >= 0x8000u &&
             wram_r16(w, (uint16_t)(c->s + 1)) == CUT_MAKE_RETURN;
    case TS_NEEDS_CUT_LIST:
      return page(w, c, CHAINSAW_DP_SAW) < 0x1f00 &&
             page(w, c, CHAINSAW_DP_RECORD) < 0x1f00 &&
             page(w, c, CUT_DP_LIST) >= 0x8000u;
    case TS_NEEDS_CUT_TILED: {
      PortCpu under = *c;
      under.d = wram_r16(w, (uint16_t)(c->s + 1));
      const uint16_t side = page(w, &under, CHAINSAW_DP_CUT_SIDE);
      return under.d >= 0x0100 && under.d < 0x1f00 && side >= 1 && side <= 8;
    }
    case TS_NEEDS_CUT_FREED:
      return wram_r16(w, (uint16_t)(c->s + 1)) == CUT_SECOND_RETURN;
    case TS_NEEDS_DEATH_ENDS: {
      const uint16_t ends_by = page(w, c, DEATH_DP_ENDS_BY);
      if (ends_by == 0) return true;
      for (int i = 0; i < DEATH_ENDS_COUNT; i++)
        if (DEATH_ENDS[i] == ends_by) return true;
      return false;
    }
    case TS_NEEDS_DEATH: {
      const uint16_t who = page(w, c, DEATH_DP_WHO);
      const uint16_t player = page(w, c, DEATH_DP_PLAYER);
      return c->db == 0x80 && who < 4 && (who & 1) == 0 && player < 4 &&
             (player & 1) == 0 && page(w, c, DEATH_DP_RECORD) < 0x1f00;
    }
    case TS_NEEDS_SLIMED:
      return page(w, c, SLIMED_DP_RECORD) < 0x1f00 &&
             page(w, c, SLIMED_DP_COVER) < 0x1f00 &&
             page(w, c, SLIMED_DP_PLAYER) < 4;
    case TS_NEEDS_SLIMED_RESTED:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SLIMED_REST_RETURN &&
             page(w, c, SLIMED_DP_PLAYER) < 4;
    case TS_NEEDS_SPIDER_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == SPIDER_MADE_RETURN;
    case TS_NEEDS_WALKER_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == WALKER_MADE_RETURN;
    case TS_NEEDS_WALKER_SHOWN:
      return wram_r16(w, (uint16_t)(c->s + 1)) == WALKER_MADE_RETURN;
    case TS_NEEDS_SQUARE_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == SQUARE_MADE_RETURN;
    case TS_NEEDS_SQUARE_CELL: {
      // The block map is in the cartridge, which is what its price is.
      const uint8_t bank = (uint8_t)wram_r16(w, W_SQUARE_CELL + 2);
      return c->d == 0 && bank >= 0x80 && bank < 0xc0 &&
             wram_r16(w, W_SQUARE_CELL) >= 0x8000u &&
             wram_r16(w, (uint16_t)(c->s + 3)) == SQUARE_CELL_RETURN &&
             wram_r16(w, (uint16_t)(c->s + 1)) >= 0x0100;
    }
    case TS_NEEDS_SQUARE_TILED: {
      const uint16_t page_at = wram_r16(w, (uint16_t)(c->s + 1));
      return page_at >= 0x0100 &&
             wram_r16(w, (uint16_t)(c->s + 3)) == SQUARE_CELL_RETURN &&
             wram_r16(w, (uint16_t)(page_at + SQUARE_DP_RECORD)) < 0x1f00;
    }
    case TS_NEEDS_SQUARE_FREED:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SQUARE_PASS_RETURN &&
             page(w, c, SQUARE_DP_DONE) != 0xffffu &&
             page(w, c, SQUARE_DP_SLOT_KEPT) <= WALK_SQUARES_LAST;
    case TS_NEEDS_FISHMAN_ENDED:
      return page(w, c, FISHMAN_DP_RECORD) < 0x1f00 &&
             (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= FISHMAN_LOAD;
    case TS_NEEDS_Y_RECORD:
      return c->y < 0x1f00;
    case TS_NEEDS_HOVER_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == HOVER_MADE_RETURN;
    case TS_NEEDS_HOVER_WOKE:
      return page(w, c, HOVER_DP_RECORD) < 0x1f00 &&
             page(w, c, HOVER_DP_STATE) == HOVER_STATE;
    case TS_NEEDS_HOVER_RANGED: {
      // Whoever it found is read at once, and whoever it last found is read
      // by its aim when it finds nobody.
      const uint16_t whom = c->a != 0 ? c->a : page(w, c, HOVER_DP_TARGET);
      return page(w, c, HOVER_DP_RECORD) < 0x1f00 && whom < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == HOVER_LOOK_RETURN &&
             wram_r16(w, (uint16_t)(c->s + 3)) == HOVER_LOOP_RETURN;
    }
    case TS_NEEDS_HOVER_AIMED:
      return page(w, c, HOVER_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == HOVER_AIM_RETURN &&
             wram_r16(w, (uint16_t)(c->s + 3)) == HOVER_LOOP_RETURN;
    case TS_NEEDS_HOVER_MOVED:
      // The pass may end in its death, which gives its weight back with a
      // `BMI` to itself should the load go below nothing: the ROM's.
      return page(w, c, HOVER_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == HOVER_MOVE_RETURN &&
             wram_r16(w, (uint16_t)(c->s + 3)) == HOVER_LOOP_RETURN &&
             (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= HOVER_LOAD;
    case TS_NEEDS_HOVER_ENDED:
      return (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= HOVER_LOAD;
    case TS_NEEDS_BREAKABLE_ENDED:
      // Below nothing, its `BMI` spins on itself, which is the ROM's.
      return page(w, c, HITS_WAIT_DP_RECORD) < 0x1f00 &&
             (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= BREAKABLE_LOAD;
    case TS_NEEDS_PRIZE_BLAST_ENDED:
      // Below nothing, its `BMI` spins on itself, which is the ROM's.
      return (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= PRIZE_BLAST_LOAD;
    case TS_NEEDS_CHAINSAW_ENDED:
      return page(w, c, CHAINSAW_DP_RECORD) < 0x1f00 &&
             (wram_r16(w, W_SPAWN_LOAD) & 0x8000u) == 0 &&
             wram_r16(w, W_SPAWN_LOAD) >= CHAINSAW_LOAD;
    case TS_NEEDS_EXIT_DOOR_FIND:
      return wram_r16(w, (uint16_t)(c->s + 1)) == EXIT_DOOR_FIND_RETURN &&
             page(w, c, EXIT_DOOR_DP_PLAYER_RECORD) < 0x1f00 &&
             (page(w, c, EXIT_DOOR_DP_PLAYER) & ~2u) == 0;
    case TS_NEEDS_EXIT_DOOR_MADE:
      return c->a == c->y && c->y < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == EXIT_DOOR_MAKE_RETURN;
    case TS_NEEDS_EXIT_DOOR_HANDLED:
      return page(w, c, EXIT_DOOR_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == EXIT_DOOR_MAKE_RETURN;
    case TS_NEEDS_EXIT_DOOR:
      return page(w, c, EXIT_DOOR_DP_RECORD) < 0x1f00;
    case TS_NEEDS_PLAYER:
      return page(w, c, PLAYER_OUT_DP_PLAYER) < 4;
    case TS_NEEDS_REST_ENDED:
      return page(w, c, PLAYER_OUT_DP_PLAYER) < 4 &&
             wram_r16(w, (uint16_t)(c->s + 1)) != SLIMED_REST_RETURN;
    case TS_NEEDS_PLAYER_OUT:
      return page(w, c, PLAYER_OUT_DP_PLAYER) < 4 &&
             (!player_out_unloads(w) ||
              ((uint16_t)(wram_r16(w, W_SPAWN_LOAD) - PLAYER_OUT_LOAD) &
               0x8000u) == 0);
    case TS_NEEDS_PLAYER_DROPS: {
      const uint16_t at = page(w, c, PLAYER_OUT_DP_INVENTORY);
      return at < 0x1f00 && (c->db < 0x40 || (c->db >= 0x80 && c->db < 0xc0));
    }
    case TS_NEEDS_WEREWOLF_COUNTED:
      return page(w, c, WEREWOLF_DP_RECORD) < 0x1f00;
    case TS_NEEDS_ZOMBIE_FREED:
      // Less than its weight, and the ROM goes round a `BMI` for good.
      return ((uint16_t)(wram_r16(w, W_SPAWN_LOAD) - ZOMBIE_8ED5_LOAD) & 0x8000u) == 0;
    case TS_NEEDS_VAMPIRE_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == VAMPIRE_MADE_RETURN;
    case TS_NEEDS_VAMPIRE_SOUNDED:
      return wram_r16(w, (uint16_t)(c->s + 1)) == VAMPIRE_MADE_RETURN &&
             page(w, c, VAMPIRE_DP_RECORD) < 0x1f00;
    case TS_NEEDS_BREAKABLE_MADE:
      return c->a < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == BREAKABLE_MADE_RETURN;
    case TS_NEEDS_FRANKENSTEIN_BEGUN:
      return page(w, c, FRANKENSTEIN_WAIT_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == FRANKENSTEIN_BEGUN_RETURN;
    case TS_NEEDS_DECOY_MADE:
      return c->a < 0x1f00 && c->y == c->a &&
             wram_r16(w, (uint16_t)(c->s + 1)) == DECOY_MADE_RETURN;
    case TS_NEEDS_BOLT_MADE:
      return c->a < 0x1f00 && c->y == c->a &&
             wram_r16(w, (uint16_t)(c->s + 1)) == BOLT_MADE_RETURN &&
             page(w, c, BOLT_DP_WAY) <= BOLT_WAY_MAX &&
             page(w, c, BOLT_DP_PLAYER) < 8;
    case TS_NEEDS_STUNG:
      return page(w, c, STUNG_DP_PLAYER) < 4 &&
             page(w, c, STUNG_DP_RECORD) < 0x1f00;
    case TS_NEEDS_STUNG_SHOWN:
      return page(w, c, STUNG_DP_RECORD) < 0x1f00 && c->db == 0x80 &&
             page(w, c, STUNG_DP_WAY) <= 2;
    case TS_NEEDS_CHAINSAW_MADE:
      return page(w, c, CHAINSAW_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == CHAINSAW_MADE_RETURN;
    case TS_NEEDS_CHAINSAW_SHOWN:
      return page(w, c, CHAINSAW_DP_RECORD) < 0x1f00 &&
             wram_r16(w, (uint16_t)(c->s + 1)) == CHAINSAW_SHOWN_RETURN;
    case TS_NEEDS_VAMPIRE:
      return vampire_returns(w, c);
    case TS_NEEDS_VAMPIRE_HIDDEN:
      return vampire_returns(w, c) && page(w, c, VAMPIRE_DP_TARGET) < 0x1f00;
    case TS_NEEDS_VAMPIRE_NEXT: {
      const uint16_t after = page(w, c, VAMPIRE_DP_AFTER);
      return vampire_returns(w, c) && after <= VAMPIRE_AFTER_DART &&
             (after & 1) == 0;
    }
    case TS_NEEDS_FIGURE_PART: {
      const uint16_t back = wram_r16(w, (uint16_t)(c->s + 1));
      for (int i = 0; i < FIGURE_PARTS - 1; i++)
        if (back == FIGURE_PART_RETURNS[i]) return c->a < 0x1f00;
      return back == FIGURE_PART_RETURNS[FIGURE_PARTS - 1] &&
             wram_r16(w, (uint16_t)(c->s + 3)) == FIGURE_START_RETURN &&
             c->a < 0x1f00;
    }
    case TS_NEEDS_PLAYER_LOAD:
      // `SBC #$1C : BMI` to itself, below nought.
      return ((uint16_t)(wram_r16(w, W_SPAWN_LOAD) - PLAYER_LOAD) & 0x8000u) ==
             0;
    case TS_NEEDS_SAUCER_AIMED:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SAUCER_START_RETURN &&
             c->x < 0x1f00;
    case TS_NEEDS_SAUCER_GONE:
      // `SBC #$0018 : BMI` to itself, below nought.
      return wram_r16(w, (uint16_t)(c->s + 1)) == SAUCER_DEATH_RETURN &&
             ((uint16_t)(wram_r16(w, W_SPAWN_LOAD) - SAUCER_LOAD) & 0x8000u) ==
                 0;
    case TS_NEEDS_ONE_FEWER: {
      const uint16_t player = page(w, c, RANDOM_DP_PLAYER);
      if (player >= 4 || c->db != 0x80) return false;
      const uint16_t held = wram_r16(w, (uint16_t)(W_RANDOM_HELD + player));
      const uint32_t at = (uint32_t)page(w, c, RANDOM_DP_ITEMS) +
                          (uint16_t)(held << 1);
      return at < 0x1ffe;
    }
    case TS_NEEDS_WANDER:
      return c->db == 0x80 && page(w, c, RANDOM_DP_PLAYER) < 4;
    case TS_NEEDS_PLAYER_TABLE:
      return c->db == 0x80 && page(w, c, POSE_DP_PICTURES_ROW) < 0x40;
    case TS_NEEDS_SPIRIT_SET:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SPIRIT_SET_RETURN &&
             page(w, c, SPIRIT_DP_OWNER) < 0x1f00;
    case TS_NEEDS_SPIRIT:
    case TS_NEEDS_SPIRIT_WOKE: {
      const uint16_t way = page(w, c, SPIRIT_DP_WAY);
      const uint32_t list = page(w, c, SPIRIT_DP_LIST);
      if (page(w, c, SPIRIT_DP_OWNER) >= 0x1f00 ||
          page(w, c, SPIRIT_DP_RECORD) >= 0x1f00 ||
          page(w, c, SPIRIT_DP_TARGET) >= 0x1f00 || way < 1 || way > 8 ||
          page(w, c, SPIRIT_DP_PICTURE) > 5 || list < 0x8000u ||
          list + 4 * 5 + 3 > 0xffffu)
        return false;
      if (needs == TS_NEEDS_SPIRIT) return true;
      const uint16_t back = wram_r16(w, (uint16_t)(c->s + 1));
      return back == SPIRIT_CHASE_RETURN || back == SPIRIT_STEP_RETURN ||
             back == SPIRIT_FLY_RETURN;
    }
    case TS_NEEDS_ARTIFACT_SET:
      return wram_r16(w, (uint16_t)(c->s + 1)) == ARTIFACT_SET_RETURN;
    case TS_NEEDS_ARTIFACT: {
      // The step's two words of the list are read through the data bank.
      const uint32_t list = page(w, c, ARTIFACT_DP_PICTURES);
      const uint32_t step = (uint16_t)(page(w, c, ARTIFACT_DP_STEP) + 2);
      return page(w, c, ARTIFACT_DP_OWNER) < 0x1f00 &&
             page(w, c, ARTIFACT_DP_RECORD) < 0x1f00 && step <= 0x0010 &&
             list >= 0x8000u && list + 2 * step + 3 <= 0xffffu;
    }
    case TS_NEEDS_SPARKLE_SET:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SPARKLE_SET_RETURN;
    case TS_NEEDS_SPARKLE:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SPARKLE_ASK_RETURN &&
             page(w, c, SPARKLE_DP_RECORD) < 0x1f00;
    case TS_NEEDS_SPARKLE_HEARD:
      return wram_r16(w, (uint16_t)(c->s + 3)) == SPARKLE_ASK_RETURN &&
             page(w, c, SPARKLE_DP_RECORD) < 0x1f00;
    case TS_NEEDS_SLIME_BEGUN:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SLIME_BEGIN_RETURN;
    case TS_NEEDS_SLIME_WAY:
      return wram_r16(w, (uint16_t)(c->s + 1)) == SLIME_WAY_RETURN;
    case TS_NEEDS_WOLF: {
      const uint16_t to = wram_r16(w, (uint16_t)(c->s + 1));
      return page(w, c, WEREWOLF_DP_RECORD) < 0x1f00 &&
             (to == WEREWOLF_LOOP_RETURN || to == WEREWOLF_MAKE_RETURN);
    }
  }
  return false;
}

// --- an argument or two, and a call ------------------------------------------

// `LDA #` before a sleep, a sound or pictures, which read only A.
void thread_argument(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  for (int i = 0; i < THREAD_ARGUMENT_COUNT; i++) {
    if (THREAD_ARGUMENTS[i].pc != c->pc) continue;
    ran(k, TS_LDA_IMM);
    stop_a(c, k, c->pc + 3, THREAD_ARGUMENTS[i].value);
    return;
  }
}

// `LDA # : LDY #` before a thread begun or a handler set, which read both.
void thread_pair(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  for (int i = 0; i < THREAD_PAIR_COUNT; i++) {
    if (THREAD_PAIRS[i].pc != c->pc) continue;
    ran(k, TS_LDA_LDY_IMM);
    stop_ay(c, k, c->pc + 6, THREAD_PAIRS[i].a, THREAD_PAIRS[i].y);
    return;
  }
}

// --- the weed ----------------------------------------------------------------

// Who is nearest, however far, from the root.
void weed_snap_aim(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_WEED_AIM);
  stop_axy(c, k, WEED_SNAP_ASK_PC, WEED_ANYBODY, page(w, c, WEED_DP_ROOT_X),
           page(w, c, WEED_DP_ROOT_Y));
}

// ...kept, and four pictures shown.
void weed_snap_show(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, WEED_DP_TARGET, c->a);
  ran(k, TS_WEED_SHOW);
  stop_a(c, k, WEED_SNAP_SHOW_PC, WEED_SNAP_PICTURES);
}

// A seed is handed where it begins, a pixel above the root and so far
// across, and who it is thrown at. C and V are left by the sum across.
void weed_throw(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  for (int i = 0; i < WEED_THROW_COUNT; i++) {
    const WeedThrow* t = &WEED_THROWS[i];
    if (t->pc != c->pc) continue;
    if (t->picture) {
      PORT_COVER(weed_throw_shows);
      wram_w16(w, (uint16_t)(page(w, c, WEED_DP_RECORD) + ACTOR_META),
               t->picture);
    } else {
      PORT_COVER(weed_throw_first);
    }
    const uint16_t root_x = page(w, c, WEED_DP_ROOT_X);
    set_c(c, t->across < 0);
    const uint16_t x = t->across < 0
                           ? sbc16(c, root_x, (uint16_t)-t->across)
                           : adc16(c, root_x, (uint16_t)t->across);
    set_page(w, c, WEED_DP_MARK_X, x);
    set_page(w, c, WEED_DP_MARK_Y, (uint16_t)(page(w, c, WEED_DP_ROOT_Y) - 1));
    set_page(w, c, WEED_SEED_DP_PLACED_AT, page(w, c, WEED_DP_TARGET));
    ran(k, t->block);
    stop_ay(c, k, t->spawn_pc, WEED_SEED_THREAD, WEED_SEED_THREAD_BANK);
    return;
  }
}

// Its first picture again, and forty-five passes of rest. The `RTS` goes
// back to whatever ran the state, with Y the record and A the state.
void weed_snap_rest(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, WEED_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META), WEED_PICTURE);
  // The state's first pass is its last instructions here: one counted off.
  set_page(w, c, WEED_DP_REST_LEFT, WEED_REST_PASSES - 1);
  set_page(w, c, WEED_DP_STATE, WEED_STATE_REST);
  ran(k, TS_WEED_REST);
  c->a = WEED_STATE_REST;
  c->y = record;
  set_nz16(c, WEED_REST_PASSES - 1);
  stop_return(c, k, WEED_SNAP_RTS_PC);
}

// `STZ $36 : LDA #$0002` and the loop's sleep.
static void weed_sleeps(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, WEED_DP_CLEARED, 0);
  ran(k, TS_WEED_AGAIN);
  stop_a(c, k, WEED_YIELD_PC, WEED_YIELD_TICKS);
}

// The end of a pass: with no fate it sleeps, and with one the `BPL` after
// reads its sign.
void weed_pass_end(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t fate = page(w, c, WEED_DP_FATE);
  ran(k, TS_WEED_FATE);
  if (fate != 0) {
    PORT_COVER(weed_pass_fated);
    stop_nz(c, k, WEED_FATE_PC, fate);
    return;
  }
  PORT_COVER(weed_pass_sleeps);
  ran(k, TS_TAKEN);
  weed_sleeps(w, c, k);
}

// Negative, it was killed; positive, it only ends. Both load what they use.
void weed_fate(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_N)) {
    PORT_COVER(weed_fate_killed);
    stop(c, k, WEED_KILLED_PC);
    return;
  }
  PORT_COVER(weed_fate_ends);
  ran(k, TS_TAKEN);
  stop(c, k, WEED_END_PC);
}

// Its entry in the level's list, to be marked.
void weed_died(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, WEED_MARK_PC, page(w, c, WEED_DP_ENTRY));
}

// Its tiles' bits and its weight, and to the `JSR` that asks for a record.
void weed_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  for (int i = 0; i < WEED_KIND_COUNT; i++) {
    if (WEED_KINDS[i].pc != c->pc) continue;
    set_page(w, c, WEED_DP_TILE_BITS, WEED_KINDS[i].tile_bits);
    ran(k, TS_WEED_KIND);
    const uint16_t load = load_up(w, c, WEED_LOAD);
    ran(k, TS_WEED_ENTER);
    stop_nz(c, k, WEED_ALLOC_CALL_PC, load);
    return;
  }
}

// The record it was given, and its page: all four tips at the root, which is
// where the thread that began it said.
void weed_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  set_page(w, c, WEED_DP_RECORD, record);
  const uint16_t x = page(w, c, WEED_DP_MARK_X);
  const uint16_t y = page(w, c, WEED_DP_MARK_Y);
  set_page(w, c, WEED_DP_ROOT_X, x);
  set_page(w, c, WEED_DP_ROOT_Y, y);
  for (uint8_t tip = 0; tip < 4; tip++) {
    set_page(w, c, (uint8_t)(WEED_DP_TIPS + 4 * tip), x);
    set_page(w, c, (uint8_t)(WEED_DP_TIPS + 4 * tip + 2), y);
  }
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), WEED_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), WEED_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), WEED_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), WEED_ATTR);
  wram_w16(w, record, (uint16_t)(wram_r16(w, record) | ACTOR_DRAW));
  set_page(w, c, WEED_DP_HEALTH, WEED_HEALTH);
  set_page(w, c, WEED_DP_REST_LEFT, 0);
  set_page(w, c, WEED_DP_FATE, 0);
  set_page(w, c, WEED_DP_CLEARED, 0);
  set_page(w, c, WEED_DP_FREEZE_HITS, 0);
  set_page(w, c, WEED_DP_ARM, 0);
  ran(k, TS_WEED_MADE);
  stop_ay(c, k, WEED_HANDLER_PC, WEED_HANDLER, WEED_BANK);
}

void weed_begun(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  jsr_and_back(w, c, (uint16_t)(WEED_BEGUN_PC & 0xffffu), k);
  set_page(w, c, WEED_DP_STATE, WEED_STATE_GROW);
  ran(k, TS_WEED_GROWS);
  weed_sleeps(w, c, k);
}

// --- the follower ------------------------------------------------------------

// Where it is, to a call that reads X and Y.
static void follower_ask(const Wram* w, PortCpu* c, ThreadStretchWork* k,
                         uint32_t pc) {
  ran(k, TS_LDX_LDY_DP);
  stop_xy(c, k, pc, page(w, c, FOLLOWER_DP_X), page(w, c, FOLLOWER_DP_Y));
}

// Is it on the level?
void follower_look(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  follower_ask(w, c, k, FOLLOWER_EDGE_PC);
}

// ...if so, what is the tile it is over?
void follower_on_level(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  if (branches(c, PORT_P_C, k)) {
    PORT_COVER(follower_look_off_level);
    stop_return(c, k, FOLLOWER_RTS_PC);
    return;
  }
  PORT_COVER(follower_look_on_level);
  follower_ask(w, c, k, FOLLOWER_TILE_ASK_PC);
}

// ...and is it ground a weed can take? Then a frame's sleep before the tile
// is put there.
void follower_tile(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  const uint16_t ground = c->a & FOLLOWER_GROUND;
  ran(k, TS_FOLLOWER_TILE);
  if (ground == 0) {
    PORT_COVER(follower_tile_plain);
    ran(k, TS_TAKEN);
    c->a = ground;
    set_nz16(c, ground);
    stop_return(c, k, FOLLOWER_RTS_PC);
    return;
  }
  PORT_COVER(follower_tile_ground);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, FOLLOWER_MARK_SLEEP_PC, 0x0001);
}

// The tile, at the place it kept.
void follower_mark(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_FOLLOWER_MARK);
  stop_axy(c, k, FOLLOWER_PUT_PC, FOLLOWER_TILE,
           page(w, c, FOLLOWER_DP_TILE_X), page(w, c, FOLLOWER_DP_TILE_Y));
}

// No room on the level, and it ends; room, and its weight, and to the `JSR`
// that asks for a record.
void follower_room(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  if (branches(c, PORT_P_C, k)) {
    PORT_COVER(follower_no_room);
    stop_return(c, k, FOLLOWER_NO_ROOM_PC);
    return;
  }
  PORT_COVER(follower_has_room);
  const uint16_t load = load_up(w, c, FOLLOWER_LOAD);
  ran(k, TS_FOLLOWER_LOAD);
  stop_nz(c, k, FOLLOWER_MAKE_PC, load);
}

// The record it was given, and its page. The word at `$00` says which side
// of what it follows it is put, and it is drawn facing that way.
void follower_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  set_page(w, c, FOLLOWER_DP_RECORD, record);
  uint16_t flags = wram_r16(w, record);
  uint16_t side;
  ran(k, TS_FOLLOWER_SIDE);
  if (page(w, c, FOLLOWER_DP_SIDE_GIVEN) & 0x8000u) {
    PORT_COVER(follower_made_left);
    flags &= (uint16_t)~FOLLOWER_FLIP;
    side = 0xffff;
    ran(k, TS_FOLLOWER_LEFT);
  } else {
    PORT_COVER(follower_made_right);
    ran(k, TS_TAKEN);
    flags |= FOLLOWER_FLIP;
    side = 0x0000;
    ran(k, TS_FOLLOWER_RIGHT);
  }
  set_page(w, c, FOLLOWER_DP_SIDE, side);
  set_page(w, c, FOLLOWER_DP_PLACE, 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  set_page(w, c, FOLLOWER_DP_PLACE_LEFT, FOLLOWER_PLACE_FRAMES);
  wram_w16(w, (uint16_t)(record + ACTOR_META), FOLLOWER_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), FOLLOWER_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), FOLLOWER_COLLIDE_ID);
  set_page(w, c, FOLLOWER_DP_PICTURE_LEFT, 0);
  set_page(w, c, FOLLOWER_DP_PICTURE, 0);
  set_page(w, c, FOLLOWER_DP_LEFT, 0);
  wram_w16(w, record, (uint16_t)(flags | ACTOR_DRAW | ACTOR_PRIORITY_TOP));
  set_page(w, c, FOLLOWER_DP_HIT, 0);
  ran(k, TS_FOLLOWER_MADE);
  stop_ay(c, k, FOLLOWER_HANDLER_PC, FOLLOWER_HANDLER, FOLLOWER_BANK);
}

// Something touched it: drawn, with its last picture, for two frames.
void follower_hit(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, FOLLOWER_DP_RECORD);
  wram_w16(w, record, (uint16_t)(wram_r16(w, record) | ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_META), FOLLOWER_HIT_PICTURE);
  ran(k, TS_FOLLOWER_HIT);
  stop_a(c, k, FOLLOWER_HIT_SLEEP_PC, FOLLOWER_HIT_FRAMES);
}

// --- the main thread ---------------------------------------------------------

// `LDA $18 : BNE`: has the sound's bank been sent? If not, `$1E7E` set and
// the bank sent, which reads A.
static void main_sound(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t set = page(w, c, MAIN_DP_SOUND_SET);
  ran(k, TS_MAIN_SOUND_TEST);
  if (set != 0) {
    PORT_COVER(main_sound_was_set);
    ran(k, TS_TAKEN);
    c->a = set;
    set_nz16(c, set);
    stop_return(c, k, MAIN_FIRST_RTL_PC);
    return;
  }
  PORT_COVER(main_sound_unset);
  wram_w16(w, W_MAIN_1E7E, 0x0001);
  ran(k, TS_MAIN_SOUND);
  stop_a(c, k, MAIN_SOUND_ASK_PC, 0x0001);
}

// A game's first words: ten neighbours and its first level. Have the top
// scores been set to what they begin as?
void main_reset(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  wram_w16(w, W_MAIN_1B80, 0x2000);
  wram_w16(w, W_NEIGHBOURS_LEFT, MAIN_NEIGHBOURS);
  wram_w16(w, W_VICTIM_GATE, MAIN_NEIGHBOURS);
  wram_w16(w, W_LEVEL_NUMBER, rom_word(rom, MAIN_FIRST_LEVEL_OPERAND));
  const uint16_t scores_set = wram_r16(w, W_SCORES_SET);
  ran(k, TS_MAIN_RESET);
  if (scores_set == 0) {
    PORT_COVER(main_scores_unset);
    stop_nz(c, k, MAIN_SCORES_ASK_PC, scores_set);
    return;
  }
  PORT_COVER(main_scores_were_set);
  ran(k, TS_TAKEN);
  main_sound(w, c, k);
}

// ...which they now have.
void main_scores_set(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_SCORES_SET, 0x0001);
  ran(k, TS_MAIN_SCORES_SET);
  main_sound(w, c, k);
}

// The bank sent: `INC $18`, and the `RTL`.
void main_sound_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t set = (uint16_t)(page(w, c, MAIN_DP_SOUND_SET) + 1);
  set_page(w, c, MAIN_DP_SOUND_SET, set);
  set_nz16(c, set);
  ran(k, TS_MAIN_SOUND_SET);
  stop_return(c, k, MAIN_FIRST_RTL_PC);
}

// The level's record asked for, from the two words at `$9F:0036` by the
// level's offset: Y the first, X the second and A the offset.
void level_record_ask(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  const uint16_t level = page(w, c, MAIN_DP_LEVEL);
  c->y = bus_r16(w, rom, LEVEL_RECORD_WORDS + level);
  c->x = bus_r16(w, rom, LEVEL_RECORD_WORDS + 2 + level);
  c->a = level;
  set_nz16(c, level);
  ran(k, TS_LEVEL_RECORD);
  stop_with(c, k, LEVEL_RECORD_PC, TS_READS_AXY);
}

// A level faded in: a count goes up, and two ticks' sleep.
void level_faded(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_LEVELS_FADED, (uint16_t)(wram_r16(w, W_LEVELS_FADED) + 1));
  ran(k, TS_LEVEL_FADED);
  stop_a(c, k, MAIN_FRAME_SLEEP_PC, 0x0002);
}

// A level begins with as many neighbours as the two players have saved, a
// decimal sum whose carry is left. Then the first player's word, `$80:A8A4`,
// which reads A and X.
void level_count(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_SPAWN_LOAD, 0);
  bool carry = false, adjusted = false;
  const uint16_t saved = bcd_add16(wram_r16(w, W_SAVED_COUNT_A),
                                   wram_r16(w, W_SAVED_COUNT_B), &carry,
                                   &adjusted);
  set_c(c, carry);
  set_v(c, false);
  wram_w16(w, W_VICTIM_GATE, saved);
  wram_w16(w, W_NEIGHBOURS_LEFT, saved);
  ran(k, TS_LEVEL_COUNT);
  stop_ax(c, k, LEVEL_COUNT_ASK_PC, 0x0000, 0x0000);
}

// ...and the second's.
void level_count_asked(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_LDX_IMM);
  stop_ax(c, k, LEVEL_COUNT_ASK_B_PC, 0x0000, 0x0002);
}

// The sprite cache's thread asked for.
void cache_start(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_VISIBLE_ACTOR_COUNT, 0);
  ran(k, TS_CACHE_START);
  stop_ay(c, k, THREAD_START_PC, CACHE_THREAD, CACHE_THREAD_BANK);
}

// --- three that are not the main thread's -----------------------------------

// `REP #$30`, which the thread that comes here has done already. The
// frontend's first call goes on with an 8-bit `LDA`, which keeps A's high
// byte, so all three are handed on.
void frontend_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  c->p &= (uint8_t)~(PORT_P_M | PORT_P_X);
  ran(k, TS_REP);
  stop_with(c, k, FRONTEND_LAYERS_PC, TS_READS_AXY);
}

// A word a player's thread keeps before it asks for its record.
void player_keep(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, PLAYER_DP_KEPT, c->a);
  ran(k, TS_STA_DP);
  stop(c, k, PLAYER_ALLOC_PC);
}

static void spawner_sleeps(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, SPAWNER_DP_CLEARED, 0);
  ran(k, TS_SPAWNER_WAIT);
  stop_a(c, k, SPAWNER_SLEEP_PC, 0x0001);
}

// It starts on an odd frame: on an even one it sleeps a frame first.
void spawner_tick(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const bool odd = (wram_r16(w, W_FRAME_COUNT) & 0x0001) != 0;
  ran(k, TS_SPAWNER_TICK);
  if (!odd) {
    PORT_COVER(spawner_tick_even);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SPAWNER_TICK_SLEEP_PC, 0x0001);
    return;
  }
  PORT_COVER(spawner_tick_odd);
  ran(k, TS_TAKEN);
  spawner_sleeps(w, c, k);
}

void spawner_wait(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  spawner_sleeps(w, c, k);
}

// --- the martian -------------------------------------------------------------

// Its weight, and to the `JSR` that asks for a record.
void martian_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, MARTIAN_LOAD);
  ran(k, TS_MARTIAN_ENTER);
  stop_nz(c, k, MARTIAN_BEGIN_CALL_PC, load);
}

// It walks, after a sleep.
void martian_begun(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  jsr_and_back(w, c, (uint16_t)(MARTIAN_BEGUN_PC & 0xffffu), k);
  set_page(w, c, MARTIAN_DP_STATE, MARTIAN_STATE_WALK);
  ran(k, TS_MARTIAN_WALKS);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, MARTIAN_FIRST_SLEEP_PC, MARTIAN_YIELD_TICKS);
}

// --- the werewolf ------------------------------------------------------------

// Its record is asked for, by a `JSR` whose return stays on the stack.
static void werewolf_make(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  push16(w, c, WEREWOLF_MAKE_RETURN);
  ran(k, TS_JSR);
  stop(c, k, WEREWOLF_MAKE_PC);
}

// Not due, and it ends; due, and its weight.
void werewolf_enter(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  const uint16_t due = wram_r16(w, W_TOURISTS_TURN);
  ran(k, TS_WOLF_ASK);
  if (due == 0) {
    PORT_COVER(werewolf_not_due);
    c->a = due;
    set_nz16(c, due);
    stop_return(c, k, WEREWOLF_NONE_PC);
    return;
  }
  PORT_COVER(werewolf_entered);
  ran(k, TS_TAKEN);
  const uint16_t load = load_up(w, c, WEREWOLF_LOAD);
  ran(k, TS_MARTIAN_ENTER);  // the same four instructions
  stop_nz(c, k, WEREWOLF_HOWL_CHECK_PC, load);
}

// `$81:AC05`: see the header for why this begins where it does. With its
// howl in the level's samples, it howls; the compare's flags are left.
void werewolf_howl_check(Wram* w, const Rom* rom, PortCpu* c,
                         ThreadStretchWork* k) {
  (void)rom;
  const uint16_t samples = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, samples, WEREWOLF_SAMPLE_SET);
  ran(k, TS_WOLF_HEARD);
  if (samples == WEREWOLF_SAMPLE_SET) {
    PORT_COVER(werewolf_howled);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, WEREWOLF_HOWL_CALL_PC, WEREWOLF_HOWL);
    return;
  }
  PORT_COVER(werewolf_unheard);
  ran(k, TS_TAKEN);
  werewolf_make(w, c, k);
}

void werewolf_howled(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  werewolf_make(w, c, k);
}

// Its record dressed, and its first sleep.
void werewolf_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(werewolf_dressed);
  set_page(w, c, WEREWOLF_DP_X, page(w, c, WEREWOLF_DP_PLACED_X));
  set_page(w, c, WEREWOLF_DP_Y, page(w, c, WEREWOLF_DP_PLACED_Y));
  const uint16_t record = page(w, c, WEREWOLF_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META), WEREWOLF_FIRST_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), 0x0090);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), WEREWOLF_START_ATTR);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), WEREWOLF_COLLIDE_ID);
  set_page(w, c, WEREWOLF_DP_PICTURE, 0);
  set_page(w, c, WEREWOLF_DP_PICTURE_WAIT, 0);
  set_page(w, c, WEREWOLF_DP_BLOW, 0xffff);
  set_page(w, c, WEREWOLF_DP_QUARRY, 0xffff);
  set_page(w, c, WEREWOLF_DP_7E, 0);
  set_page(w, c, WEREWOLF_DP_KILLED, 0);
  set_page(w, c, WEREWOLF_DP_FATE, 0);
  ran(k, TS_WOLF_MADE);
  stop_a(c, k, WEREWOLF_FIRST_SLEEP_PC, WEREWOLF_FIRST_SLEEP);
}

// `$81:ABB6`: what is told of it comes to its handler.
static void werewolf_handler(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_LDY_IMM);
  stop_ay(c, k, WEREWOLF_HANDLER_CALL_PC, WEREWOLF_HANDLER, WEREWOLF_BANK);
}

// Ten for what it can be hit by.
void werewolf_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, WEREWOLF_DP_HURT, WEREWOLF_HEALTH);
  set_page(w, c, WEREWOLF_DP_HURT_SEEN, WEREWOLF_HEALTH);
  ran(k, TS_WOLF_HEALTH);
  werewolf_handler(c, k);
}

// `$81:AB02`: a strike is over, and the blow's record has gone back.
void werewolf_struck(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, WEREWOLF_DP_BLOW, 0xffff);
  ran(k, TS_WOLF_UNBLOW);
  werewolf_handler(c, k);
}

// `$81:AA9B`: it has rested where it landed.
void werewolf_rested(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_JMP);
  werewolf_handler(c, k);
}

// A body's `RTS`, back in the loop: a tick's sleep, unless its fate says it
// is over. The thread's start comes back past that test.
static void werewolf_body_returns(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  if (pull16(w, c) == WEREWOLF_LOOP_RETURN) {
    const uint16_t fate = page(w, c, WEREWOLF_DP_FATE);
    ran(k, TS_WEED_FATE);
    if (fate != 0) {
      stop_nz(c, k, WEREWOLF_FATE_PC, fate);
      return;
    }
    ran(k, TS_TAKEN);
  }
  ran(k, TS_LDA_IMM);
  stop_a(c, k, WEREWOLF_YIELD_PC, WEREWOLF_YIELD_TICKS);
}

// `$81:ABC0`: it runs from now.
void werewolf_runs(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, WEREWOLF_DP_STATE, WEREWOLF_STATE_RUN);
  ran(k, TS_MARTIAN_WALKS);
  werewolf_body_returns(w, c, k);
}

// `$81:A9AF`: the crouch's pictures have been shown, and it is in the air.
void werewolf_crouched(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(werewolf_leapt);
  ran(k, TS_JMP);
  set_page(w, c, WEREWOLF_DP_STATE, WEREWOLF_STATE_FLIGHT);
  const uint16_t record = page(w, c, WEREWOLF_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META), WEREWOLF_LEAP_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      WEREWOLF_LEAP_FLAGS));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  ran(k, TS_WOLF_LEAP);
  werewolf_body_returns(w, c, k);
}

// --- one instruction or two --------------------------------------------------

// `LDA # : STA dp : RTS`, a thread's next state.
void thread_setter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  for (int i = 0; i < THREAD_SETTER_COUNT; i++) {
    if (THREAD_SETTERS[i].pc != c->pc) continue;
    const uint16_t state = THREAD_SETTERS[i].value;
    set_page(w, c, THREAD_SETTERS[i].at, state);
    ran(k, TS_LDA_IMM);
    ran(k, TS_STA_DP);
    c->a = state;
    set_nz16(c, state);
    stop_return(c, k, c->pc + 5);
    return;
  }
}

void page_clear(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, PAGE_CLEARED, 0);
  ran(k, TS_STZ_DP);
  stop_return(c, k, PAGE_CLEAR_RTS_PC);
}

void page_pull(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  c->d = pull16(w, c);
  set_nz16(c, c->d);
  ran(k, TS_PLD);
  stop_return(c, k, PAGE_PULL_RTL_PC);
}

void carry_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  set_c(c, true);
  ran(k, TS_SEC);
  stop_return(c, k, CARRY_SET_RTS_PC);
}

// A victim's entry in the level's list, to be marked.
void victim_gone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, VICTIM_GONE_CALL_PC, page(w, c, VICTIM_DP_GONE));
}

// `LDA $00D2 : STA $04 : LDA #player : STA $06 : LDA #$F70B : LDY #$0082`,
// or `$00D4` for the second player, to the `JSL thread_spawn`.
static void way_out_begun(Wram* w, PortCpu* c, ThreadStretchWork* k,
                          uint16_t player, uint32_t pc) {
  set_page(w, c, LEVEL_ENDING_DP_RECORD,
           wram_r16(w, (uint16_t)(W_PLAYER_RECORDS + player)));
  set_page(w, c, LEVEL_ENDING_DP_PLAYER, player);
  ran(k, TS_LEVEL_ENDING_SPAWN);
  stop_ay(c, k, pc, LEVEL_ENDING_THREAD, LEVEL_ENDING_THREAD_BANK);
}

// With nobody saved the game is lost: `SEC : RTL`, with A the nought it
// read. Otherwise each player still in the level gets a way out.
void level_ending(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t rescued = wram_r16(w, W_PLAYERS_RESCUED) |
                           wram_r16(w, W_PLAYERS_RESCUED + 2);
  ran(k, TS_MAIN_PLAYERS);  // `LDA : ORA : BEQ` too
  if (rescued == 0) {
    PORT_COVER(level_ending_none_rescued);
    ran(k, TS_TAKEN);
    c->a = rescued;
    set_nz16(c, rescued);
    stop_return(c, k, GAME_LOST_PC);
    return;
  }
  const uint16_t first_in = wram_r16(w, W_HUD_PANEL_ON);
  ran(k, TS_MAIN_NEIGHBOURS);  // `LDA abs` and a branch
  if (first_in == 0) {
    PORT_COVER(level_ending_first_out);
    ran(k, TS_TAKEN);
    level_ending_second(w, rom, c, k);
    return;
  }
  PORT_COVER(level_ending_first_leaves);
  way_out_begun(w, c, k, 0, LEVEL_ENDING_FIRST_CALL_PC);
}

void level_ending_second(Wram* w, const Rom* rom, PortCpu* c,
                         ThreadStretchWork* k) {
  const uint16_t second_in = wram_r16(w, W_HUD_PANEL_ON + 2);
  ran(k, TS_MAIN_NEIGHBOURS);
  if (second_in == 0) {
    PORT_COVER(level_ending_second_out);
    ran(k, TS_TAKEN);
    c->pc = LEVEL_ENDING_SLEEP_PC;
    thread_argument(w, rom, c, k);
    return;
  }
  PORT_COVER(level_ending_second_leaves);
  way_out_begun(w, c, k, 2, LEVEL_ENDING_SECOND_CALL_PC);
}

// Carry set, the game is over; clear, the next level.
void main_back(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    PORT_COVER(main_back_over);
    ran(k, TS_TAKEN);
    stop(c, k, MAIN_BACK_OVER_PC);
    return;
  }
  PORT_COVER(main_back_next);
  stop(c, k, MAIN_BACK_NEXT_PC);
}

// `$80:85CD`, the level done and the screen black: carry clear.
void level_done(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(level_done);
  set_c(c, false);
  ran(k, TS_CLC);
  stop_return(c, k, LEVEL_DONE_RTL_PC);
}

// `$80:84DB`, the main thread after a level: the credits after 49, the last
// level's ending after 48, and otherwise the screen after a level. The
// compare's flags are left.
void level_next(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t level = wram_r16(w, W_LEVEL_NUMBER);
  cmp16(c, level, LEVEL_NEXT_CREDITS);
  ran(k, TS_LEVEL_NEXT);
  if (level == LEVEL_NEXT_CREDITS) {
    PORT_COVER(level_next_credits);
    ran(k, TS_TAKEN);
    stop(c, k, LEVEL_NEXT_CREDITS_PC);
    return;
  }
  cmp16(c, level, LEVEL_NEXT_LAST);
  ran(k, TS_LEVEL_NEXT_LAST);
  if (level == LEVEL_NEXT_LAST) {
    PORT_COVER(level_next_last);
    stop(c, k, LEVEL_NEXT_LAST_PC);
    return;
  }
  PORT_COVER(level_next_screen);
  ran(k, TS_TAKEN);
  stop(c, k, LEVEL_NEXT_SCREEN_PC);
}

// `$80:8909`, the level number a step on, and back to nought past the count
// of records.
void level_step(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  uint16_t level = (uint16_t)(wram_r16(w, W_LEVEL_NUMBER) + 1);
  cmp16(c, level, rom_word(rom, LEVEL_STEP_COUNT));
  ran(k, TS_LEVEL_STEP);
  if (level == rom_word(rom, LEVEL_STEP_COUNT)) {
    PORT_COVER(level_step_wraps);
    level = 0;
    set_nz16(c, level);
    ran(k, TS_LEVEL_STEP_WRAP);
  } else {
    PORT_COVER(level_step_on);
    ran(k, TS_TAKEN);
  }
  wram_w16(w, W_LEVEL_NUMBER, level);
  ran(k, TS_LEVEL_STEP_STORE);
  c->a = level;
  stop_return(c, k, LEVEL_STEP_RTL_PC);
}

// `$80:893A`, a tick on: the screen a step darker, and another tick, until
// the step goes under nought. Then it is blanked, and a `WAI`.
void fade_out_step(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t level = (uint16_t)(wram_r16(w, W_BRIGHTNESS_SHADOW) - 1);
  wram_w16(w, W_BRIGHTNESS_SHADOW, level);
  ran(k, TS_FADE_OUT_STEP);
  if (!(level & 0x8000u)) {
    PORT_COVER(fade_out_darker);
    ran(k, TS_TAKEN);
    c->pc = FADE_OUT_PC;
    thread_argument(w, rom, c, k);
    return;
  }
  PORT_COVER(fade_out_black);
  wram_w16(w, W_BRIGHTNESS_SHADOW, FADE_OUT_BLANK);
  ran(k, TS_FADE_OUT_BLANK);
  // The `WAI` and then the `RTL`.
  c->a = FADE_OUT_BLANK;
  set_nz16(c, FADE_OUT_BLANK);
  stop_return(c, k, FADE_OUT_WAI_PC);
}

void game_lost(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(game_lost);
  set_c(c, true);
  ran(k, TS_SEC);
  stop_return(c, k, GAME_LOST_RTL_PC);
}

void stuck_freed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(stuck_state_ended);
  set_page(w, c, PLAYER_DP_STATE, PLAYER_STATE_NORMAL);
  ran(k, TS_STZ_DP);
  stop_return(c, k, STUCK_FREED_RTS_PC);
}

// The `BNE` reads the zero the caller's `LDX` left: the first player is X
// zero. Each side's routine loads what it uses.
void panel_side(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_Z)) {
    PORT_COVER(panel_side_first);
    stop(c, k, PANEL_SIDE_1_CALL_PC);
    return;
  }
  PORT_COVER(panel_side_second);
  ran(k, TS_TAKEN);
  stop(c, k, PANEL_SIDE_2_CALL_PC);
}

// --- a player's flashing ended -----------------------------------------------

// Drawn again, and back to the ordinary state, or to the second half of a
// turn if that is what the flashing was over. The compare's carry is left.
void flashing_end(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(player_flashing_ended);
  set_page(w, c, FLASHING_DP_FRAMES_LEFT, 0);
  set_page(w, c, FLASHING_DP_ENDS_BY, 0);
  const uint16_t record = page(w, c, PLAYER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) | ACTOR_DRAW));
  const uint16_t under = page(w, c, FLASHING_DP_UNDER);
  cmp16(c, under, FLASHING_UNDER_TURNING);
  ran(k, TS_FLASHING_END);
  uint16_t state = PLAYER_STATE_NORMAL;
  if (under == FLASHING_UNDER_TURNING) {
    state = PLAYER_STATE_TURNING_B;
    set_nz16(c, state);
    ran(k, TS_LDA_IMM);
  } else {
    ran(k, TS_TAKEN);
  }
  set_page(w, c, PLAYER_DP_STATE, state);
  ran(k, TS_STA_DP);
  stop(c, k, FLASHING_END_CALL_PC);
}

// --- a player shown hurt -----------------------------------------------------

// `$80:D056`: the picture they had goes on the stack, bank first.
void player_hit_show(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(player_hit_shown);
  const uint16_t record = page(w, c, PLAYER_DP_RECORD);
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_META_BANK)));
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_META)));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), PLAYER_HURT_PICTURE_BANK);
  ran(k, TS_PLAYER_HIT_KEEP);
  stop_nz(c, k, PLAYER_HIT_SHOW_CALL_PC, PLAYER_HURT_PICTURE_BANK);
}

// `$80:D070`: the list has played, and it comes off again.
void player_hit_shown(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(player_hit_back);
  const uint16_t record = page(w, c, PLAYER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META), pull16(w, c));
  const uint16_t bank = pull16(w, c);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), bank);
  set_page(w, c, PLAYER_DP_16, 0);
  set_page(w, c, PLAYER_DP_50, 0);
  ran(k, TS_PLAYER_HIT_BACK);
  stop_nz(c, k, PLAYER_HIT_SHOWN_CALL_PC, bank);
}

// `$81:9A3E`: one that comes in over the top. Its place is just below the
// top of the screen, and the ground and the level's edges are asked about it
// before anything is made: `$80:AE14` reads X and Y.
void martian_arrival_enter(Wram* w, const Rom* rom, PortCpu* c,
                           ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(martian_arrival_entered);
  push16(w, c, MARTIAN_PLACE_RETURN);
  ran(k, TS_JSR);
  set_c(c, false);
  const uint16_t y =
      adc16(c, wram_r16(w, W_CAMERA_Y), MARTIAN_ARRIVAL_BELOW_TOP);
  set_page(w, c, MARTIAN_DP_SHOT_Y, y);
  const uint16_t x = page(w, c, MARTIAN_DP_SHOT_X);
  ran(k, TS_ARRIVAL_PLACE);
  c->x = x;
  c->y = y;
  set_nz16(c, x);
  stop_with(c, k, MARTIAN_PLACE_GROUND_PC, TS_READS_X | TS_READS_Y);
}

// The place is no good, and the thread ends with nothing made.
static void arrival_refused(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  PORT_COVER(martian_arrival_blocked);
  pull16(w, c);
  ran(k, TS_RTS);
  ran(k, TS_BRANCH);
  ran(k, TS_TAKEN);
  stop_return(c, k, MARTIAN_ARRIVAL_NONE_PC);
}

// In the ground, refused; otherwise the level's edges.
void martian_arrival_grounded(Wram* w, const Rom* rom, PortCpu* c,
                              ThreadStretchWork* k) {
  (void)rom;
  if (branches(c, PORT_P_C, k)) {
    arrival_refused(w, c, k);
    return;
  }
  ran(k, TS_LDX_LDY_DP);
  stop_xy(c, k, MARTIAN_PLACE_EDGE_PC, page(w, c, MARTIAN_DP_SHOT_X),
          page(w, c, MARTIAN_DP_SHOT_Y));
}

// Off the level, refused; otherwise its weight, and to the `JSR` that asks
// for a record.
void martian_arrival_placed(Wram* w, const Rom* rom, PortCpu* c,
                            ThreadStretchWork* k) {
  (void)rom;
  if (branches(c, PORT_P_C, k)) {
    arrival_refused(w, c, k);
    return;
  }
  PORT_COVER(martian_arrival_free);
  pull16(w, c);
  ran(k, TS_ARRIVAL_FREE);
  ran(k, TS_BRANCH);
  const uint16_t load = load_up(w, c, MARTIAN_LOAD);
  ran(k, TS_MARTIAN_ENTER);
  stop_nz(c, k, MARTIAN_ARRIVAL_BEGIN_CALL_PC, load);
}

// It arrives, after a sleep.
void martian_arrival_begun(Wram* w, const Rom* rom, PortCpu* c,
                           ThreadStretchWork* k) {
  (void)rom;
  jsr_and_back(w, c, (uint16_t)(MARTIAN_ARRIVAL_BEGUN_PC & 0xffffu), k);
  set_page(w, c, MARTIAN_DP_STATE, MARTIAN_STATE_ARRIVE);
  set_page(w, c, MARTIAN_DP_SIDE_TIMER, 0);
  set_page(w, c, MARTIAN_DP_SIDE, 0);
  ran(k, TS_ARRIVAL_STATE);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, MARTIAN_ARRIVAL_YIELD_PC, MARTIAN_YIELD_TICKS);
}

// --- the walk's square -------------------------------------------------------

// `$82:F6EB`: the band is set from the square, the handler named, and the
// first sleep is six ticks.
void square_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, (uint16_t)(SQUARE_BAND_CALL_PC + 2));
  const uint16_t left = (uint16_t)(page(w, c, SQUARE_DP_X) & ~(SQUARE_SIZE - 1));
  set_page(w, c, SQUARE_DP_LEFT, left);
  set_c(c, false);
  const uint16_t middle_x = adc16(c, left, SQUARE_SIZE / 2);
  set_page(w, c, SQUARE_DP_MIDDLE_X, middle_x);
  set_c(c, false);
  set_page(w, c, SQUARE_DP_RIGHT, adc16(c, middle_x, SQUARE_SIZE / 2));
  set_c(c, true);
  const uint16_t top =
      sbc16(c, (uint16_t)(page(w, c, SQUARE_DP_Y) & ~(SQUARE_SIZE - 1)),
            SQUARE_ABOVE);
  set_page(w, c, SQUARE_DP_TOP, top);
  set_c(c, false);
  const uint16_t middle_y = adc16(c, top, SQUARE_TO_MIDDLE);
  set_page(w, c, SQUARE_DP_MIDDLE_Y, middle_y);
  set_c(c, false);
  set_page(w, c, SQUARE_DP_BOTTOM, adc16(c, middle_y, SQUARE_BELOW_MIDDLE));
  set_page(w, c, SQUARE_DP_SLOT_KEPT, page(w, c, SQUARE_DP_SLOT));
  set_page(w, c, SQUARE_DP_DONE, 0);
  pull16(w, c);
  ran(k, TS_JSR);
  ran(k, TS_SQUARE_BAND);

  push16(w, c, (uint16_t)(SQUARE_HANDLER_CALL_PC + 2));
  set_page(w, c, SQUARE_DP_HANDLER, SQUARE_HANDLER);
  pull16(w, c);
  ran(k, TS_JSR);
  ran(k, TS_SQUARE_HANDLER);

  ran(k, TS_LDA_IMM);
  stop_a(c, k, SQUARE_YIELD_PC, SQUARE_TICKS);
}

// Is either player on this side of an edge of the band? Below the top is
// carry set, and above the bottom carry clear. Each is asked in turn, and
// a player not in the game is passed over. N, Z and C are the last test's,
// and Y the last player asked about, which the square's `RTL` keeps.
static bool either_player(const Wram* w, PortCpu* c, ThreadStretchWork* k,
                          uint16_t edge, bool carry_wanted) {
  for (int i = 0; i < 2; i++) {
    const uint16_t who = wram_r16(w, (uint16_t)(W_SQUARE_PLAYERS + 2 * i));
    c->y = who;
    set_nz16(c, who);
    ran(k, TS_SQUARE_WHO);
    if (who == 0) {
      ran(k, TS_TAKEN);
      continue;
    }
    cmp16(c, wram_r16(w, (uint16_t)(who + ACTOR_Y)), edge);
    ran(k, TS_SQUARE_ROW);
    if (flag(c, PORT_P_C) == carry_wanted) {
      ran(k, TS_TAKEN);
      return true;
    }
    if (i == 1) {
      ran(k, TS_SQUARE_BRA);
      ran(k, TS_TAKEN);
    }
  }
  return false;
}

static void square_ends(Wram* w, PortCpu* c, ThreadStretchWork* k);

// `$82:F6F8`: the handler is called by `PEA : LDA $10 : DEC : PHA : RTS`,
// and asks `$82:F593` whether the band is still held. Held, but told to end
// (`$0A`), it ends as `square_freed` does.
void square_pass(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, SQUARE_PASS_RETURN);
  push16(w, c, (uint16_t)(page(w, c, SQUARE_DP_HANDLER) - 1));
  pull16(w, c);
  ran(k, TS_SQUARE_CALL);

  push16(w, c, (uint16_t)(SQUARE_ASK_CALL_PC + 2));
  ran(k, TS_JSR);
  const bool held =
      either_player(w, c, k, page(w, c, SQUARE_DP_TOP), true) &&
      either_player(w, c, k, page(w, c, SQUARE_DP_BOTTOM), false);
  set_c(c, !held);
  pull16(w, c);
  ran(k, held ? TS_SQUARE_HELD : TS_SQUARE_LEFT);
  ran(k, TS_BRANCH);  // BCC
  if (!held) {
    PORT_COVER(square_left);
    ran(k, TS_JMP);
    stop(c, k, SQUARE_LEFT_PC);
    return;
  }
  ran(k, TS_TAKEN);
  pull16(w, c);
  ran(k, TS_RTS);

  const uint16_t done = page(w, c, SQUARE_DP_DONE);
  ran(k, TS_SQUARE_DONE);
  if (done != 0) {
    PORT_COVER(square_done);
    square_ends(w, c, k);
    return;
  }
  PORT_COVER(square_held);
  ran(k, TS_TAKEN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SQUARE_YIELD_PC, SQUARE_TICKS);
}

// --- a bonus object flying off -----------------------------------------------

// `$82:E0BF`, with the record in A and in Y. The table is read through the
// data bank, which is the thread's. The `ASL` of the kind leaves C.
void flyoff_dress(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, FLYOFF_DP_RECORD, c->a);
  const uint16_t record = c->y;
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, FLYOFF_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, FLYOFF_DP_Y));
  const uint16_t at = asl16(c, page(w, c, FLYOFF_DP_KIND));
  wram_w16(w, (uint16_t)(record + ACTOR_META),
           rom_word(rom, FLYOFF_PICTURES + at));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), FLYOFF_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      FLYOFF_FLAGS));
  // No handler: `LDA #$0000 : TAY`.
  ran(k, TS_FLYOFF_DRESS);
  stop_ay(c, k, FLYOFF_HANDLER_PC, 0, 0);
}

// `$82:E102`, with the draw in A: one of four diagonals, and a tick's sleep.
void flyoff_way(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t way = (uint16_t)(c->a & (FLYOFF_DIAGONALS - 1));
  set_page(w, c, FLYOFF_DP_STEP_AT, asl16(c, asl16(c, way)));
  set_page(w, c, FLYOFF_DP_TICKS_LEFT, FLYOFF_TICKS);
  ran(k, TS_FLYOFF_WAY);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, FLYOFF_YIELD_PC, 0x0001);
}

// `$82:E115`: a step along the diagonal, and the count. At its end the
// record is let go, which reads A: `LDA $08` again, after the stores.
void flyoff_pass(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t record = page(w, c, FLYOFF_DP_RECORD);
  const uint16_t at = page(w, c, FLYOFF_DP_STEP_AT);
  set_c(c, false);
  wram_w16(w, (uint16_t)(record + ACTOR_X),
           adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_X)),
                 rom_word(rom, FLYOFF_STEPS + at)));
  set_c(c, false);
  wram_w16(w, (uint16_t)(record + ACTOR_Y),
           adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_Y)),
                 rom_word(rom, FLYOFF_STEPS + at + 2)));
  const uint16_t left = (uint16_t)(page(w, c, FLYOFF_DP_TICKS_LEFT) - 1);
  set_page(w, c, FLYOFF_DP_TICKS_LEFT, left);
  ran(k, TS_FLYOFF_STEP);
  if (left & 0x8000u) {
    PORT_COVER(flyoff_gone);
    ran(k, TS_FLYOFF_END);
    stop_a(c, k, FLYOFF_FREE_PC, page(w, c, FLYOFF_DP_RECORD));
    return;
  }
  PORT_COVER(flyoff_on);
  ran(k, TS_TAKEN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, FLYOFF_YIELD_PC, 0x0001);
}

// --- a frozen creature -------------------------------------------------------

// `$81:84D6`: its attributes set, what touches it kept on the stack and
// replaced by the frozen id, and a sleep.
void freeze_begin(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, FREEZE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_ATTR_SET));
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_COLLIDE_ID)));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), FREEZE_COLLIDE_ID);
  ran(k, TS_FREEZE_BEGIN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, FREEZE_YIELD_PC, FREEZE_TICKS);
}

// `$81:84F2`: a hit counted off, and another sleep; with none left, its
// attributes and what touches it back, and the `RTL` with Y the record and
// A that id.
void freeze_pass(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t left = (uint16_t)(page(w, c, FREEZE_DP_HITS) - 1);
  set_page(w, c, FREEZE_DP_HITS, left);
  ran(k, TS_FREEZE_COUNT);
  if ((left & 0x8000u) == 0) {
    PORT_COVER(freeze_held);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, FREEZE_YIELD_PC, FREEZE_TICKS);
    return;
  }
  PORT_COVER(freeze_over);
  const uint16_t record = page(w, c, FREEZE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) &
                      ~ACTOR_ATTR_SET));
  const uint16_t id = pull16(w, c);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), id);
  ran(k, TS_FREEZE_END);
  c->a = id;
  c->y = record;
  set_nz16(c, id);
  stop_return(c, k, FREEZE_OVER_PC);
}

// --- the hoverer -------------------------------------------------------------

static uint16_t draw(Wram* w, PortCpu* c, ThreadStretchWork* k);

// `$83:B7F6`: its weight, and its mark asked to be cleared.
void hover_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(hover_begun);
  load_up(w, c, HOVER_LOAD);
  ran(k, TS_HOVER_ENTER);
  stop_a(c, k, HOVER_MARK_CALL_PC, page(w, c, HOVER_DP_MARK));
}

// `$83:B806`: `JSR $B797`, which asks for its record first thing.
void hover_marked(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, HOVER_MADE_RETURN);
  ran(k, TS_JSR);
  stop(c, k, HOVER_ALLOC_PC);
}

// `$83:B765`: its one state again, a count of ticks drawn, and the other
// way across. Returns to whatever `JSR` or branch came here, by `RTS`. The
// sum leaves C and V.
static void hover_wander(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, HOVER_DP_STATE, HOVER_STATE);
  ran(k, TS_HOVER_WANDER_A);
  const uint16_t drawn = draw(w, c, k);
  set_c(c, false);
  set_page(w, c, HOVER_DP_TICKS_LEFT,
           adc16(c, (uint16_t)(drawn & HOVER_WANDER_MASK), HOVER_WANDER_LEAST));
  set_page(w, c, HOVER_DP_SPEED, (uint16_t)(0 - page(w, c, HOVER_DP_SPEED)));
  pull16(w, c);
  ran(k, TS_HOVER_WANDER_B);
}

// `$83:B80C`: nobody has hit it yet this tick, and it sleeps two.
static void hover_sleep(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, HOVER_DP_HIT_BY, 0);
  ran(k, TS_HOVER_LOOP);
  stop_a(c, k, HOVER_YIELD_PC, HOVER_TICKS);
}

// `$83:B7EF`'s part of `$83:B79B`: the record, where it was begun, drawn,
// the thread's own, id 3 and the palette word; fifty of health, alive, still,
// three across; and its handler.
void hover_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(hover_made);
  const uint16_t record = c->a;
  set_page(w, c, HOVER_DP_RECORD, record);
  const uint16_t x = page(w, c, HOVER_DP_SPAWN_X);
  set_page(w, c, HOVER_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, HOVER_DP_SPAWN_Y);
  set_page(w, c, HOVER_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), HOVER_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), HOVER_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), HOVER_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), HOVER_ATTR);
  set_page(w, c, HOVER_DP_HEALTH, HOVER_HEALTH);
  set_page(w, c, HOVER_DP_HIT_BY, 0);
  set_page(w, c, HOVER_DP_FREEZE_HITS, 0);
  set_page(w, c, HOVER_DP_FATE, 0);
  set_page(w, c, HOVER_DP_TICKS_LEFT, 0);
  set_page(w, c, HOVER_DP_SPEED, HOVER_SPEED);
  ran(k, TS_HOVER_MADE);
  c->a = HOVER_HANDLER;
  c->y = HOVER_BANK;
  set_nz16(c, HOVER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  pull16(w, c);  // its `RTS`, to `$B809`
  ran(k, TS_RTS);
  push16(w, c, (uint16_t)(HOVER_MADE_RETURN + 3));  // `JSR $B765`
  ran(k, TS_JSR);
  hover_wander(w, c, k);
  hover_sleep(w, c, k);
}

// `$83:B876`, its record where it is, and `$83:B820`: alive, it sleeps; if
// not, its points if somebody's shot killed it, or straight to its end.
static void hover_tail(Wram* w, PortCpu* c, ThreadStretchWork* k);

// `$83:B699`'s `RTS` and `$83:B790`: stopped, it turns about; or a tick of
// its count, which turns it about when that runs out; and back to the loop.
static void hover_moved(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  pull16(w, c);  // `$B6CD  RTS`
  ran(k, TS_RTS);
  ran(k, TS_BRANCH);  // `BCS $B765`
  if (flag(c, PORT_P_C)) {
    PORT_COVER(hover_stopped);
    ran(k, TS_TAKEN);
    hover_wander(w, c, k);
    hover_tail(w, c, k);
    return;
  }
  const uint16_t left = (uint16_t)(page(w, c, HOVER_DP_TICKS_LEFT) - 1);
  set_page(w, c, HOVER_DP_TICKS_LEFT, left);
  ran(k, TS_HOVER_COUNT);
  if (left & 0x8000u) {
    PORT_COVER(hover_turned);
    ran(k, TS_TAKEN);
    hover_wander(w, c, k);
    hover_tail(w, c, k);
    return;
  }
  pull16(w, c);
  ran(k, TS_RTS);
  hover_tail(w, c, k);
}

// Its weight given back, and its record to be freed, which reads A. The
// difference leaves C and V.
static void hover_freed(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_c(c, true);
  wram_w16(w, W_SPAWN_LOAD, sbc16(c, wram_r16(w, W_SPAWN_LOAD), HOVER_LOAD));
  ran(k, TS_HOVER_ENDED);
  stop_a(c, k, HOVER_FREE_PC, page(w, c, HOVER_DP_RECORD));
}

static void hover_tail(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  // `$B81D  JSR $B876`.
  push16(w, c, 0xb81fu);
  ran(k, TS_JSR);
  const uint16_t record = page(w, c, HOVER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, HOVER_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, HOVER_DP_Y));
  pull16(w, c);
  ran(k, TS_HOVER_PLACE);
  const uint16_t fate = page(w, c, HOVER_DP_FATE);
  ran(k, TS_HOVER_FATE);
  if (fate == 0) {
    ran(k, TS_TAKEN);
    hover_sleep(w, c, k);
    return;
  }
  PORT_COVER(hover_died);
  const uint16_t hit_by = page(w, c, HOVER_DP_HIT_BY);
  ran(k, TS_HOVER_DEAD);
  if (hit_by != 0) {
    // `$80:C7D9` reads X and the sign A was loaded with.
    c->x = HOVER_WORTH;
    c->a = hit_by;
    set_nz16(c, hit_by);
    stop_with(c, k, HOVER_SCORE_CALL_PC, TS_READS_A | TS_READS_X);
    return;
  }
  ran(k, TS_TAKEN);
  // `$83:B84B`, reached by the branch rather than from the pictures. Its
  // `BMI` cannot be taken: the stretch was not taken on without the weight.
  hover_freed(w, c, k);
}

// `$83:B815`: its state called with the loop's return under it, which is
// `$B780`: `JSR $B6CE`, and `player_in_range` asked who is within `$D0`.
void hover_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, HOVER_LOOP_RETURN);
  push16(w, c, (uint16_t)(page(w, c, HOVER_DP_STATE) - 1));
  pull16(w, c);
  ran(k, TS_HOVER_WOKE);
  push16(w, c, HOVER_LOOK_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_HOVER_LOOK);
  stop_axy(c, k, HOVER_RANGE_CALL_PC, HOVER_RANGE, page(w, c, HOVER_DP_X),
           page(w, c, HOVER_DP_Y));
}

// `$83:B786`: the place across it means to go, and `JSR $B699`, which asks
// the ground at the height it means to go first.
static void hover_step(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_c(c, false);
  set_page(w, c, HOVER_DP_NEXT_X,
           adc16(c, page(w, c, HOVER_DP_X), page(w, c, HOVER_DP_SPEED)));
  ran(k, TS_HOVER_STEP);
  push16(w, c, HOVER_MOVE_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_HOVER_GROUND_Y);
  stop_xy(c, k, HOVER_GROUND_Y_CALL_PC, page(w, c, HOVER_DP_X),
          page(w, c, HOVER_DP_NEXT_Y));
}

// `$83:B6D9`: whoever is in range, in A, and X how far across they are. Its
// way across toward them when they are `$50` or further, and its height to
// keep 50 to 70 above them. Then `JSR $B71B`: a draw, and with them close
// across under it, the drop. The draw reads the carry the tests left.
void hover_ranged(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t whom = c->a;
  ran(k, TS_HOVER_FOUND);
  if (whom == 0) {
    ran(k, TS_TAKEN);
  } else {
    PORT_COVER(hover_found);
    set_page(w, c, HOVER_DP_TARGET, whom);
    const uint16_t across = c->x;
    cmp16(c, across, HOVER_FAR);
    ran(k, TS_HOVER_NEAR_X);
    if (across < HOVER_FAR) {
      ran(k, TS_TAKEN);
    } else {
      cmp16(c, wram_r16(w, (uint16_t)(whom + ACTOR_X)),
            page(w, c, HOVER_DP_X));
      ran(k, TS_HOVER_AIM);
      uint16_t speed = HOVER_SPEED;
      if (flag(c, PORT_P_C)) {
        ran(k, TS_TAKEN);
      } else {
        speed = (uint16_t)(0 - HOVER_SPEED);
        ran(k, TS_HOVER_AIM_LEFT);
      }
      set_page(w, c, HOVER_DP_SPEED, speed);
      ran(k, TS_HOVER_SPEED);
    }
    set_c(c, true);
    const uint16_t below = sbc16(c, wram_r16(w, (uint16_t)(whom + ACTOR_Y)),
                                 page(w, c, HOVER_DP_Y));
    ran(k, TS_HOVER_HEIGHT);
    int way = 0;  // -1 up, +1 down
    if (below & 0x8000u) {
      ran(k, TS_HOVER_ABOVE);
      way = -1;
    } else {
      ran(k, TS_TAKEN);
      cmp16(c, below, HOVER_LOW);
      ran(k, TS_HOVER_LOW);
      if (!flag(c, PORT_P_C)) {
        ran(k, TS_TAKEN);
        way = -1;
      } else {
        cmp16(c, below, HOVER_HIGH);
        ran(k, TS_HOVER_HIGH);
        if (flag(c, PORT_P_C)) {
          ran(k, TS_TAKEN);
          way = 1;
        }
      }
    }
    if (way != 0) {
      const uint16_t y = page(w, c, HOVER_DP_Y);
      set_c(c, way < 0);
      set_page(w, c, HOVER_DP_NEXT_Y,
               way > 0 ? adc16(c, y, HOVER_RISE) : sbc16(c, y, HOVER_RISE));
      ran(k, way > 0 ? TS_HOVER_DOWN : TS_HOVER_UP);
    }
  }
  pull16(w, c);  // `$B706  RTS`
  ran(k, TS_RTS);

  // `$B783  JSR $B71B`.
  push16(w, c, HOVER_AIM_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_HOVER_DRAW_CALL);
  cmp16(c, draw(w, c, k), HOVER_DROP_ODDS);
  ran(k, TS_HOVER_DRAWN);
  bool drops = false;
  if (!flag(c, PORT_P_C)) {
    const uint16_t target = page(w, c, HOVER_DP_TARGET);
    set_c(c, true);
    uint16_t under = sbc16(c,
                           bus_r16(w, rom, (uint32_t)HOVER_BANK << 16 |
                                               (uint16_t)(target + ACTOR_X)),
                           page(w, c, HOVER_DP_X));
    ran(k, TS_HOVER_UNDER);
    if (under & 0x8000u) {
      under = (uint16_t)(0 - under);
      ran(k, TS_HOVER_NEGATE);
    } else {
      ran(k, TS_TAKEN);
    }
    cmp16(c, under, HOVER_DROP_ACROSS);
    ran(k, TS_HOVER_CLOSE);
    drops = !flag(c, PORT_P_C);
  }
  if (!drops) {
    ran(k, TS_TAKEN);
    pull16(w, c);  // `$B764  RTS`
    ran(k, TS_RTS);
    hover_step(w, c, k);
    return;
  }
  PORT_COVER(hover_drops);
  const uint16_t record = page(w, c, HOVER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META), HOVER_DROP_PICTURE);
  set_page(w, c, HOVER_DP_SPAWN_X, page(w, c, HOVER_DP_X));
  set_c(c, false);
  set_page(w, c, HOVER_DP_SPAWN_Y,
           adc16(c, page(w, c, HOVER_DP_Y), HOVER_DROP_BELOW));
  ran(k, TS_HOVER_DROP);
  stop_ay(c, k, HOVER_DROP_CALL_PC, (uint16_t)DROP_PC, HOVER_BANK);
}

// `$83:B755`: six ticks with its other picture.
void hover_dropped(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, HOVER_DROP_YIELD_PC, HOVER_DROP_TICKS);
}

// `$83:B75C`: its own picture back, the aim's `RTS`, and on to its move.
void hover_drop_woke(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, HOVER_DP_RECORD) + ACTOR_META),
           HOVER_PICTURE);
  pull16(w, c);
  ran(k, TS_HOVER_DROP_WOKE);
  hover_step(w, c, k);
}

// `$83:B6B3`: the ground at the place across, at the height it now has.
static void hover_ask_across(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_HOVER_GROUND_X);
  stop_xy(c, k, HOVER_GROUND_X_CALL_PC, page(w, c, HOVER_DP_NEXT_X),
          page(w, c, HOVER_DP_Y));
}

// `$83:B6A1`: the ground up or down. Clear, then is anything there?
void hover_ground_y(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
    hover_ask_across(w, c, k);
    return;
  }
  ran(k, TS_HOVER_THING_Y_ASK);
  stop_axy(c, k, HOVER_THING_Y_CALL_PC, page(w, c, HOVER_DP_RECORD),
           page(w, c, HOVER_DP_X), page(w, c, HOVER_DP_NEXT_Y));
}

// `$83:B6AD`: nothing there either, and it rises or sinks.
void hover_thing_y(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
  } else {
    set_page(w, c, HOVER_DP_Y, page(w, c, HOVER_DP_NEXT_Y));
    ran(k, TS_HOVER_RISE);
  }
  hover_ask_across(w, c, k);
}

// `$83:B6BB`: the ground across. Clear, then is anything there?
void hover_ground_x(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
    hover_moved(w, c, k);
    return;
  }
  ran(k, TS_HOVER_THING_X_ASK);
  stop_axy(c, k, HOVER_THING_X_CALL_PC, page(w, c, HOVER_DP_RECORD),
           page(w, c, HOVER_DP_NEXT_X), page(w, c, HOVER_DP_Y));
}

// `$83:B6C7`: nothing there either, and it goes across.
void hover_thing_x(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
  } else {
    set_page(w, c, HOVER_DP_X, page(w, c, HOVER_DP_NEXT_X));
    ran(k, TS_HOVER_STEP_X);
  }
  hover_moved(w, c, k);
}

// `$83:B82F`: its points given, nothing to hit any more, its other bank of
// pictures, and the sound.
void hover_scored(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, HOVER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), HOVER_PICTURE_BANK);
  ran(k, TS_HOVER_SCORED);
  stop_a(c, k, HOVER_SOUND_CALL_PC, HOVER_DEATH_SFX);
}

// `$83:B844`: its last pictures.
void hover_sounded(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, HOVER_PICTURES_CALL_PC, HOVER_LAST_PICTURES);
}

// `$83:B84B`: its weight given back, and its record to be freed.
void hover_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(hover_ended);
  hover_freed(w, c, k);
}

// --- what the hoverer drops ---------------------------------------------------

// The next tick's sleep, from `$83:B93B`.
static void drop_sleep(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, DROP_YIELD_PC, 0x0001);
}

// `$83:B8FC`: its record where it was begun, drawn, id 3, and 45 ticks.
void drop_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(drop_made);
  const uint16_t record = c->a;
  set_page(w, c, DROP_DP_RECORD, record);
  const uint16_t x = page(w, c, HOVER_DP_SPAWN_X);
  set_page(w, c, DROP_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, HOVER_DP_SPAWN_Y);
  set_page(w, c, DROP_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), DROP_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), DROP_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), DROP_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      DROP_FLAGS));
  set_page(w, c, DROP_DP_TICKS_LEFT, DROP_TICKS_MOST);
  set_page(w, c, DROP_DP_STOP, 0);
  ran(k, TS_DROP_MADE);
  stop_a(c, k, DROP_YIELD_PC, 0x0001);
}

// `$83:B972`: freed.
static void drop_free(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_DP);
  stop_a(c, k, DROP_FREE_PC, page(w, c, DROP_DP_RECORD));
}

// `$83:B942`: told to stop, it is freed; otherwise four pixels further down,
// and is the ground there?
void drop_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t stopped = page(w, c, DROP_DP_STOP);
  ran(k, TS_DROP_WOKE);
  if (stopped != 0) {
    PORT_COVER(drop_stopped);
    ran(k, TS_TAKEN);
    drop_free(w, c, k);
    return;
  }
  set_c(c, false);
  const uint16_t y = adc16(c, page(w, c, DROP_DP_Y), DROP_FALL);
  set_page(w, c, DROP_DP_Y, y);
  ran(k, TS_DROP_FALL);
  stop_xy(c, k, DROP_GROUND_CALL_PC, page(w, c, DROP_DP_X), y);
}

// `$83:B956`: not the ground yet, it is drawn lower, and with ticks left it
// sleeps again; on the ground, or out of ticks, its pictures.
void drop_ground(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    PORT_COVER(drop_landed);
    ran(k, TS_TAKEN);
  } else {
    wram_w16(w, (uint16_t)(page(w, c, DROP_DP_RECORD) + ACTOR_Y),
             page(w, c, DROP_DP_Y));
    const uint16_t left = (uint16_t)(page(w, c, DROP_DP_TICKS_LEFT) - 1);
    set_page(w, c, DROP_DP_TICKS_LEFT, left);
    ran(k, TS_DROP_PUT);
    if (left != 0) {
      ran(k, TS_TAKEN);
      drop_sleep(c, k);
      return;
    }
    PORT_COVER(drop_spent);
  }
  wram_w16(w, (uint16_t)(page(w, c, DROP_DP_RECORD) + ACTOR_META_BANK),
           DROP_PICTURE_BANK);
  ran(k, TS_DROP_LAND);
  stop_a(c, k, DROP_PICTURES_CALL_PC, DROP_PICTURES);
}

// `$83:B972`: its pictures over.
void drop_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  drop_free(w, c, k);
}

// --- the fourth's blast ------------------------------------------------------

// `$82:DCA0`: its weight, and a record asked for.
void prize_blast(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(prize_blast_begun);
  const uint16_t load = load_up(w, c, PRIZE_BLAST_LOAD);
  ran(k, TS_PRIZE_BLAST_ENTER);
  stop_nz(c, k, PRIZE_BLAST_ALLOC_PC, load);
}

// `$82:DCAE`: the record where it was begun, drawn, with no handler; and
// the box round it, for `actor_notify_box`, on page zero.
void prize_blast_made(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, PRIZE_BLAST_DP_RECORD, c->a);
  const uint16_t record = c->y;
  const uint16_t x = page(w, c, PRIZE_BLAST_DP_X);
  const uint16_t y = page(w, c, PRIZE_BLAST_DP_Y);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), PRIZE_BLAST_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), PRIZE_BLAST_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), PRIZE_BLAST_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      PRIZE_BLAST_FLAGS));
  ran(k, TS_PRIZE_BLAST_MADE);
  // No handler: `LDA #$0000 : TAY`.
  c->a = 0;
  c->y = 0;
  set_nz16(c, 0);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);

  // `$82:DCE9`: the box, as absolute stores through its own bank.
  set_c(c, true);
  const uint16_t left = sbc16(c, x, PRIZE_BLAST_BOX_LEFT);
  wram_w16(w, NOTIFY_BOX_DP_X0, left);
  set_c(c, false);
  wram_w16(w, NOTIFY_BOX_DP_X1, adc16(c, left, PRIZE_BLAST_BOX_WIDE));
  set_c(c, false);
  const uint16_t top = adc16(c, y, PRIZE_BLAST_BOX_DOWN);
  wram_w16(w, NOTIFY_BOX_DP_Y0, top);
  set_c(c, false);
  wram_w16(w, NOTIFY_BOX_DP_Y1, adc16(c, top, PRIZE_BLAST_BOX_TALL));
  wram_w16(w, NOTIFY_BOX_DP_ID, PRIZE_BLAST_ID);
  ran(k, TS_PRIZE_BLAST_BOX);
  stop_nz(c, k, PRIZE_BLAST_TELL_PC, PRIZE_BLAST_ID);
}

// `$82:DD13`: everything in the box told, and its pictures.
void prize_blast_told(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, PRIZE_BLAST_PICTURES_CALL_PC, PRIZE_BLAST_PICTURES);
}

// `$82:DD1A`: its weight given back, and its record to be freed.
void prize_blast_shown(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(prize_blast_ended);
  set_c(c, true);
  wram_w16(w, W_SPAWN_LOAD,
           sbc16(c, wram_r16(w, W_SPAWN_LOAD), PRIZE_BLAST_LOAD));
  ran(k, TS_PRIZE_BLAST_ENDED);
  stop_a(c, k, PRIZE_BLAST_FREE_PC, page(w, c, PRIZE_BLAST_DP_RECORD));
}

// --- a frozen ant ------------------------------------------------------------

// `$81:BB4B`: its frozen look, what touches it kept and replaced, a sleep.
void ant_freeze_begin(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, FREEZE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), ANT_FROZEN_ATTR);
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_COLLIDE_ID)));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), FREEZE_COLLIDE_ID);
  ran(k, TS_ANT_FREEZE_BEGIN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, ANT_FREEZE_YIELD_PC, FREEZE_TICKS);
}

// `$81:BB64`: a hit counted off, and another sleep; with none left, its
// look and what touches it back, and the `RTL` with Y the record and A
// that id.
void ant_freeze_pass(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  const uint16_t left = (uint16_t)(page(w, c, FREEZE_DP_HITS) - 1);
  set_page(w, c, FREEZE_DP_HITS, left);
  ran(k, TS_FREEZE_COUNT);  // `DEC $7E : BPL`, the same two instructions
  if ((left & 0x8000u) == 0) {
    PORT_COVER(ant_freeze_held);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, ANT_FREEZE_YIELD_PC, FREEZE_TICKS);
    return;
  }
  PORT_COVER(ant_freeze_over);
  const uint16_t record = page(w, c, FREEZE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), 0);
  const uint16_t id = pull16(w, c);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), id);
  ran(k, TS_ANT_FREEZE_END);
  c->a = id;
  c->y = record;
  set_nz16(c, id);
  stop_return(c, k, ANT_FREEZE_OVER_PC);
}

// --- the chainsaw maniac's cut -----------------------------------------------

// `$81:92D6`: the cut is called, and its first instruction is watched.
void cut_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, CUT_RETURN);
  ran(k, TS_JSR);
  stop(c, k, CUT_HEARD_PC);
}

// `$81:93E2`: `JSR ($945D,X)` by the side, to the draw that begins either
// way of aiming, which reads only the carry.
void cut_aim(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t at = asl16(c, page(w, c, CHAINSAW_DP_CUT_SIDE));
  push16(w, c, CUT_AIM_RETURN);
  ran(k, TS_CUT_AIM);
  stop(c, k, (CUT_AIMS & 0xff0000u) | rom_word(rom, CUT_AIMS + at));
}

// `$81:93D3`: its sound if the level has no samples of its own.
void cut_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t samples = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, samples, 0);
  ran(k, TS_CUT_HEARD);
  if (samples == 0) {
    PORT_COVER(cut_heard);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, CUT_SOUND_PC, CUT_SOUND);
    return;
  }
  PORT_COVER(cut_unheard);
  ran(k, TS_TAKEN);
  cut_aim(w, rom, c, k);
}

static bool cut_across(const PortCpu* c) { return c->pc < CUT_DOWN_PC; }

// `$81:9326` or `$81:9362`, with the draw in A: a place one to four squares
// on, tried, after a tick.
void cut_drawn(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const bool across = cut_across(c);
  const uint16_t spread =
      asl16(c, asl16(c, (uint16_t)((c->a & 3u) + 1)));
  set_page(w, c, CUT_DP_SPREAD, spread);
  const uint16_t from =
      page(w, c, across ? CHAINSAW_DP_X : CHAINSAW_DP_Y) & ~(CUT_SQUARE - 1);
  set_c(c, false);
  uint16_t at = adc16(c, from, across ? CUT_ACROSS_INTO : CUT_DOWN_INTO);
  at = adc16(c, at, spread);
  set_page(w, c, across ? CHAINSAW_DP_TRY_X : CHAINSAW_DP_TRY_Y, at);
  const uint16_t record = page(w, c, CHAINSAW_DP_RECORD);
  wram_w16(w, (uint16_t)(record + (across ? ACTOR_X : ACTOR_Y)), at);
  ran(k, TS_CUT_DRAWN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, across ? CUT_ACROSS_SLEEP_PC : CUT_DOWN_SLEEP_PC, 0x0001);
}

// `$81:9347` or `$81:9383`: who is at the place tried?
void cut_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const bool across = cut_across(c);
  ran(k, TS_CUT_WOKE);
  stop_axy(c, k, across ? CUT_ACROSS_ASK_PC : CUT_DOWN_ASK_PC,
           page(w, c, CHAINSAW_DP_RECORD),
           page(w, c, across ? CHAINSAW_DP_TRY_X : CHAINSAW_DP_X),
           page(w, c, across ? CHAINSAW_DP_Y : CHAINSAW_DP_TRY_Y));
}

// `$81:9351` or `$81:938D`, with carry set if somebody is there: then
// another draw. Otherwise the place is kept, in pixels and in quarters.
void cut_placed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const bool across = cut_across(c);
  ran(k, TS_BRANCH);  // BCC
  if (flag(c, PORT_P_C)) {
    PORT_COVER(cut_in_the_way);
    ran(k, TS_BRANCH);  // BRA
    ran(k, TS_TAKEN);
    stop(c, k, across ? CUT_ACROSS_PC : CUT_DOWN_PC);
    return;
  }
  PORT_COVER(cut_placed);
  ran(k, TS_TAKEN);
  const uint16_t tried =
      page(w, c, across ? CHAINSAW_DP_TRY_X : CHAINSAW_DP_TRY_Y);
  set_page(w, c, across ? CHAINSAW_DP_X : CHAINSAW_DP_Y, tried);
  set_page(w, c, across ? CHAINSAW_DP_FINE_X : CHAINSAW_DP_FINE_Y,
           asl16(c, asl16(c, tried)));
  pull16(w, c);
  ran(k, TS_CUT_KEEP);

  // `$81:93E9`: the maniac put there, and the chips asked for beside it.
  const uint16_t record = page(w, c, CHAINSAW_DP_RECORD);
  const uint16_t x = page(w, c, CHAINSAW_DP_X);
  const uint16_t y = page(w, c, CHAINSAW_DP_Y);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  const uint16_t at = asl16(c, asl16(c, page(w, c, CHAINSAW_DP_CUT_SIDE)));
  set_page(w, c, CUT_DP_LIST, rom_word(rom, CUT_FIRST_LISTS + at));
  set_page(w, c, CUT_DP_CHIPS_X, x);
  set_c(c, false);
  set_page(w, c, CUT_DP_CHIPS_Y,
           adc16(c, y, rom_word(rom, CUT_FIRST_LISTS + at + 2)));
  set_page(w, c, CUT_DP_CHIPS_Z, 0);
  push16(w, c, CUT_MAKE_RETURN);
  ran(k, TS_CUT_PUT);
  ran(k, TS_JSR);
  stop_nz(c, k, CUT_MAKE_PC, 0);
}

// The next picture of a list of the chips', through the pointer at `$48`
// and the place in it, which goes on the stack across the sleep: shown, and
// a sleep, or at the list's end what follows either list. The first list's
// end is an `RTS`, with Y the maniac's record and A its flags.
static void cut_list_next(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k, bool first, uint16_t at) {
  const uint16_t picture = bus_r16(
      w, rom, (((uint32_t)c->db << 16) + page(w, c, CUT_DP_LIST) + at) &
                  0xffffffu);
  ran(k, TS_CUT_NEXT);
  if (picture != 0) {
    wram_w16(w, (uint16_t)(page(w, c, CHAINSAW_DP_SAW) + ACTOR_META), picture);
    push16(w, c, (uint16_t)(at + 2));
    ran(k, TS_CUT_PICTURE);
    stop_a(c, k, first ? CUT_SLEEP_PC : CUT_SECOND_SLEEP_PC,
           first ? CUT_FIRST_TICKS : CUT_SECOND_TICKS);
    return;
  }
  ran(k, TS_TAKEN);
  if (first) {
    PORT_COVER(cut_first_list_over);
    const uint16_t record = page(w, c, CHAINSAW_DP_RECORD);
    const uint16_t flags = (uint16_t)(ACTOR_DRAW |
        wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)));
    wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), flags);
    ran(k, TS_CUT_LISTED);
    c->a = flags;
    c->y = record;
    set_nz16(c, flags);
    stop_return(c, k, CUT_LISTED_PC);
  } else {
    PORT_COVER(cut_second_list_over);
    const uint16_t saw = page(w, c, CHAINSAW_DP_SAW);
    wram_w16(w, (uint16_t)(saw + ACTOR_FLAGS),
             (uint16_t)(wram_r16(w, (uint16_t)(saw + ACTOR_FLAGS)) &
                        ~ACTOR_PRIORITY_TOP));
    ran(k, TS_CUT_UNMARK);
    stop_a(c, k, CUT_FREE_PC, page(w, c, CHAINSAW_DP_SAW));
  }
}

// `$81:939E`, with the chips' record in A: dressed where they were asked
// for, and kept at `$40`; drawn on top, and turned for the seventh side; the
// maniac hidden, and the first list.
void cut_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t chips = c->a;
  push16(w, c, chips);
  wram_w16(w, (uint16_t)(chips + ACTOR_X), page(w, c, CUT_DP_CHIPS_X));
  wram_w16(w, (uint16_t)(chips + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(chips + ACTOR_Y), page(w, c, CUT_DP_CHIPS_Y));
  wram_w16(w, (uint16_t)(chips + ACTOR_META), CUT_CHIPS);
  wram_w16(w, (uint16_t)(chips + ACTOR_META_BANK), CUT_CHIPS_BANK);
  wram_w16(w, (uint16_t)(chips + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(chips + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(chips + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(chips + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  const uint16_t saw = pull16(w, c);  // the chips, off the stack
  pull16(w, c);
  ran(k, TS_CUT_MADE);

  set_page(w, c, CHAINSAW_DP_SAW, saw);
  uint16_t flags = (uint16_t)(wram_r16(w, (uint16_t)(saw + ACTOR_FLAGS)) |
                              ACTOR_PRIORITY_TOP);
  wram_w16(w, (uint16_t)(saw + ACTOR_FLAGS), flags);
  const uint16_t side = page(w, c, CHAINSAW_DP_CUT_SIDE);
  cmp16(c, side, CUT_SIDE_TURNED);
  ran(k, TS_CUT_MARKED);
  if (side == CUT_SIDE_TURNED) {
    PORT_COVER(cut_chips_turned);
    flags |= CUT_TURNED;
    wram_w16(w, (uint16_t)(saw + ACTOR_FLAGS), flags);
    ran(k, TS_CUT_SEVEN);
  } else {
    ran(k, TS_TAKEN);
  }
  // X stays the maniac's record, for the first list's `RTS`.
  c->x = page(w, c, CHAINSAW_DP_RECORD);
  wram_w16(w, (uint16_t)(c->x + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(c->x + ACTOR_FLAGS)) &
                      ~ACTOR_DRAW));
  ran(k, TS_CUT_SHOWN);
  cut_list_next(w, rom, c, k, true, 0);
}

// `$81:944E` or `$81:94DA`, where a picture's sleep comes back: the place in
// the list off the stack.
void cut_list_again(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  const bool first = c->pc == CUT_SHOWN_PC;
  const uint16_t at = pull16(w, c);
  ran(k, TS_CUT_AGAIN);
  ran(k, TS_TAKEN);
  cut_list_next(w, rom, c, k, first, at);
}

// `$81:92D9`: back from the first list, the hedge's block for its pair.
bool cut_swap_supported(const Wram* w, const Rom* rom, uint16_t page_at) {
  return tile_block_swap_supported(
      w, rom, wram_r16(w, (uint16_t)(page_at + CHAINSAW_DP_CUT_X)),
      wram_r16(w, (uint16_t)(page_at + CHAINSAW_DP_CUT_Y)));
}

void cut_swap(Wram* w, const Rom* rom, PortCpu* c, BlockSwapWork* k) {
  PORT_COVER(cut_swapped);
  tile_block_swap_ask(w, rom, c, page(w, c, CHAINSAW_DP_CUT_X),
                      page(w, c, CHAINSAW_DP_CUT_Y), k);
  c->pc = CUT_SWAP_PUT_PC;
}

// `$81:930C`: counted, the maniac's page back, and the second list.
void cut_tiled(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  wram_w16(w, W_HEDGES_CUT, (uint16_t)(wram_r16(w, W_HEDGES_CUT) + 1));
  c->d = pull16(w, c);
  k->page_pulled = true;  // every direct-page run below is on it
  k->page = c->d;
  push16(w, c, CUT_SECOND_RETURN);
  ran(k, TS_CUT_TILED);
  const uint16_t at = asl16(c, page(w, c, CHAINSAW_DP_CUT_SIDE));
  set_page(w, c, CUT_DP_LIST, rom_word(rom, CUT_SECOND_LISTS + at));
  ran(k, TS_CUT_SECOND);
  cut_list_next(w, rom, c, k, false, 0);
}

// `$81:94EE`: the chips gone, and the maniac's own handler named.
void cut_freed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, CHAINSAW_DP_SAW, 0xffff);
  pull16(w, c);
  ran(k, TS_CUT_FREED);
  ran(k, TS_CUT_HANDLER);
  stop_ay(c, k, CUT_HANDLER_CALL_PC, CUT_HANDLER, CUT_HANDLER_BANK);
}

// `$81:931D`: its count cleared, and to the state it goes back to.
void cut_done(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, CHAINSAW_DP_COUNT, 0);
  ran(k, TS_CUT_DONE);
  stop(c, k, CUT_SETTER_PC);
}

// --- a player's death --------------------------------------------------------

// `$80:CE81`: a state with an end due is ended, by `PEA : DEC : PHA : RTS`
// to the routine at `$72`. There are six, so all three registers go on,
// with A the address less one.
void death_sounded(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t ends_by = page(w, c, DEATH_DP_ENDS_BY);
  ran(k, TS_DEATH_FLASHING);
  if (ends_by == 0) {
    PORT_COVER(death_no_end_due);
    ran(k, TS_TAKEN);
    stop_nz(c, k, DEATH_HANDS_PC, ends_by);
    return;
  }
  PORT_COVER(death_state_ended);
  push16(w, c, DEATH_ENDS_RETURN);
  const uint16_t to = (uint16_t)(ends_by - 1);
  push16(w, c, to);
  pull16(w, c);
  ran(k, TS_DEATH_ENDS);
  c->a = to;
  set_nz16(c, to);
  stop_with(c, k, (DEATH_SOUNDED_PC & 0xff0000u) | ends_by, TS_READS_AXY);
}

// `$80:CE94`: the monster has one picture for thirty ticks; anyone else
// the pictures of their death, by who they are, and the picture they had
// kept for after.
void death_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t pictures = page(w, c, DEATH_DP_PICTURES);
  cmp16(c, pictures, DEATH_MONSTER_PICTURES);
  ran(k, TS_DEATH_WHICH);
  const uint16_t record = page(w, c, DEATH_DP_RECORD);
  if (pictures == DEATH_MONSTER_PICTURES) {
    PORT_COVER(death_of_the_monster);
    wram_w16(w, (uint16_t)(record + ACTOR_META), DEATH_MONSTER_PICTURE);
    ran(k, TS_DEATH_MONSTER);
    stop_a(c, k, DEATH_SLEEP_PC, DEATH_MONSTER_TICKS);
    return;
  }
  PORT_COVER(death_shown_a_list);
  ran(k, TS_TAKEN);
  set_page(w, c, DEATH_DP_PICTURE_KEPT,
           wram_r16(w, (uint16_t)(record + ACTOR_META)));
  const uint16_t who = page(w, c, DEATH_DP_WHO);
  ran(k, TS_DEATH_LIST);
  stop_a(c, k, DEATH_PLAY_PC, rom_word(rom, DEATH_LISTS + who));
}

// `$80:CEC3`: a life gone, unless the cheat says not, and with one left
// `$80:D95F`. With none left, the player's end, which loads what it uses;
// otherwise the kept picture back, full health, flashing, and the `RTS`
// with A the id, X the player and Y the record.
static void death_count(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t player = page(w, c, DEATH_DP_PLAYER);
  set_nz16(c, player);  // `LDX $0E`
  if (port_cheats.lives) {
    ran(k, TS_DEATH_LIFE_KEPT);
  } else {
    const uint16_t lives =
        (uint16_t)(wram_r16(w, (uint16_t)(W_PLAYER_LIVES + player)) - 1);
    wram_w16(w, (uint16_t)(W_PLAYER_LIVES + player), lives);
    set_nz16(c, lives);
    ran(k, TS_DEATH_LIFE);
  }
  if (flag(c, PORT_P_N)) {
    PORT_COVER(death_none_left);
    ran(k, TS_TAKEN);
    stop(c, k, DEATH_NONE_LEFT_PC);
    return;
  }
  PORT_COVER(death_lives_left);
  wram_w16(w, (uint16_t)(page(w, c, DEATH_DP_RECORD) + ACTOR_META),
           page(w, c, DEATH_DP_PICTURE_KEPT));
  ran(k, TS_DEATH_SHOW);

  push16(w, c, DEATH_AGAIN_RETURN);
  ran(k, TS_JSR);
  const uint16_t again = page(w, c, DEATH_DP_PLAYER);
  wram_w16(w, (uint16_t)(W_PLAYER_HEALTH + again), DEATH_HEALTH);
  set_page(w, c, DEATH_DP_STATE, PLAYER_STATE_FLASHING);
  set_page(w, c, DEATH_DP_ENDS_BY, FLASHING_END_PC & 0xffffu);
  set_page(w, c, DEATH_DP_FRAMES_LEFT, DEATH_FLASHING_FRAMES);
  const uint16_t record = page(w, c, DEATH_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), DEATH_COLLIDE_ID);
  pull16(w, c);
  ran(k, TS_DEATH_AGAIN);
  c->a = DEATH_COLLIDE_ID;
  c->x = again;
  c->y = record;
  set_nz16(c, DEATH_COLLIDE_ID);
  stop_return(c, k, DEATH_BACK_PC);
}

// `$80:CEAA`: the monster's picture after its thirty ticks.
void death_still(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, DEATH_DP_PICTURE_KEPT,
           rom_word(rom, DEATH_PICTURES_AFTER + page(w, c, DEATH_DP_WHO)));
  ran(k, TS_DEATH_STILL);
  ran(k, TS_TAKEN);
  death_count(w, c, k);
}

void death_counted(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  death_count(w, c, k);
}

// --- the bystander -----------------------------------------------------------

// `$82:DD52`: its setup is called, and asks for a record at once.
void bystander_enter(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, BYSTANDER_SETUP_RETURN);
  ran(k, TS_JSR);
  stop(c, k, BYSTANDER_ALLOC_PC);
}

// `$82:DE87`, with the record in A and in Y. Its picture is read through a
// pointer on the page, from the data bank, which is the thread's.
void bystander_dress(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  set_page(w, c, BYSTANDER_DP_SLOT, c->a);
  const uint16_t record = c->y;
  const uint16_t x = page(w, c, BYSTANDER_DP_X);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  const uint16_t left = (uint16_t)(x - BYSTANDER_BOX_LEFT);
  set_page(w, c, BYSTANDER_DP_LEFT, left);
  set_page(w, c, BYSTANDER_DP_RIGHT,
           (uint16_t)(left + BYSTANDER_BOX_WIDTH));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, BYSTANDER_DP_Y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  const uint16_t top = (uint16_t)(y - BYSTANDER_BOX_ABOVE);
  set_page(w, c, BYSTANDER_DP_TOP, top);
  set_page(w, c, BYSTANDER_DP_BOTTOM,
           (uint16_t)(top + BYSTANDER_BOX_HEIGHT));
  set_c(c, false);
  const uint16_t pointer =
      adc16(c, (uint16_t)(page(w, c, BYSTANDER_DP_KIND) << 2),
            BYSTANDER_PICTURES);
  set_page(w, c, BYSTANDER_DP_PICTURE, pointer);
  wram_w16(w, (uint16_t)(record + ACTOR_META),
           bus_r16(w, rom, ((uint32_t)c->db << 16) | pointer));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), BYSTANDER_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      BYSTANDER_FLAGS));
  ran(k, TS_BYSTANDER_DRESS);
  stop_ay(c, k, BYSTANDER_HANDLER_CALL_PC, BYSTANDER_HANDLER,
          BYSTANDER_HANDLER_BANK);
}

// `$82:DEE8`, and back in the thread for its first sleep.
void bystander_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, BYSTANDER_DP_END, 0);
  pull16(w, c);
  ran(k, TS_BYSTANDER_SET);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, BYSTANDER_YIELD_PC, BYSTANDER_YIELD_TICKS);
}

// `JSL rng_next`, made here: the byte, with its carry and overflow. It reads
// the carry it is called with.
static uint16_t draw(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  RngResult r;
  rng_next(w, flag(c, PORT_P_C), &r);
  c->a = r.a;
  set_nz16(c, r.a);
  set_c(c, r.c);
  set_v(c, r.v);
  ran(k, r.v ? TS_RNG_TWICE : TS_RNG_ONCE);
  return r.a;
}

// The record in A, as the spider and the walker each put theirs: where the
// thread was begun (`$00` and `$02`, kept at `x_at` and `y_at`), on the
// ground, drawn, and the thread's own.
static void creeper_record(Wram* w, PortCpu* c, uint8_t x_at, uint8_t y_at,
                           uint16_t picture, uint16_t bank) {
  const uint16_t record = c->a;
  set_page(w, c, SPIDER_DP_RECORD, record);
  c->y = record;
  set_page(w, c, x_at, page(w, c, 0x00));
  set_page(w, c, y_at, page(w, c, 0x02));
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, 0x00));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, 0x02));
  wram_w16(w, (uint16_t)(record + ACTOR_META), picture);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), bank);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), CREEPER_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), CREEPER_ATTR);
}

// `$83:B27B`: with no room it ends; with room, its weight and a record
// asked for.
void spider_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    PORT_COVER(spider_no_room);
    ran(k, TS_JMP);
    stop_return(c, k, SPIDER_NO_ROOM_PC);
    return;
  }
  PORT_COVER(spider_entered);
  ran(k, TS_TAKEN);
  const uint16_t load = load_up(w, c, SPIDER_LOAD);
  push16(w, c, SPIDER_MADE_RETURN);
  ran(k, TS_SPIDER_ENTER);
  stop_nz(c, k, SPIDER_ALLOC_PC, load);
}

// `$83:B34A`: its record, its handler, the way it first wanders, and the
// first sleep.
void spider_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(spider_made);
  creeper_record(w, c, SPIDER_DP_X, SPIDER_DP_Y, SPIDER_PICTURE,
                 SPIDER_PICTURE_BANK);
  set_page(w, c, SPIDER_DP_22, 0);
  set_page(w, c, SPIDER_DP_CYCLE, 0);
  set_page(w, c, SPIDER_DP_PICTURE_TIMER, 0);
  set_page(w, c, SPIDER_DP_FATE, 0);
  set_page(w, c, SPIDER_DP_HIT_BY, 0);
  set_page(w, c, 0x7e, 0);
  ran(k, TS_SPIDER_MADE);
  c->a = SPIDER_HANDLER;
  c->y = SPIDER_HANDLER_BANK;
  set_nz16(c, SPIDER_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  pull16(w, c);
  ran(k, TS_RTS);
  push16(w, c, SPIDER_DRAW_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_SPIDER_DRAW);
  // One of the eight ways, doubled: the `ASL` leaves C.
  const uint16_t way = (uint16_t)((draw(w, c, k) & 0x0007u) + 1);
  set_page(w, c, SPIDER_DP_DIRECTION, asl16(c, way));
  set_page(w, c, SPIDER_DP_STATE, SPIDER_STATE_WANDER);
  pull16(w, c);
  ran(k, TS_SPIDER_WAY);
  set_page(w, c, SPIDER_DP_HIT_BY, 0);
  ran(k, TS_SPIDER_FIRST);
  stop_a(c, k, SPIDER_YIELD_PC, SPIDER_YIELD_TICKS);
}

// --- the square ----------------------------------------------------------------
//
// From where nobody is level with it: a record at the middle of its square,
// heard, its pictures, the tile under it one less, everything round it told,
// its last pictures, and its record freed. Then its place among the five is
// free again, and it ends.

// `$82:F643`: its record, and back to keep it; then its sound.
void square_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(square_made);
  const uint16_t record = c->a;
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, SQUARE_DP_MIDDLE_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, SQUARE_DP_MIDDLE_Y));
  wram_w16(w, (uint16_t)(record + ACTOR_META), SQUARE_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), SQUARE_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), SQUARE_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  pull16(w, c);  // the `PLA` of the record is the one it pushed: its `RTS`
  ran(k, TS_SQUARE_MADE);
  set_page(w, c, SQUARE_DP_RECORD, record);
  ran(k, TS_SQUARE_KEPT);
  stop_a(c, k, SQUARE_SOUND_CALL_PC, SQUARE_SOUND);
}

// `LSR` six times: a pixel to a tile of the block map, and the carry the
// last shift left.
static uint16_t to_tile(PortCpu* c, uint16_t pixel) {
  set_c(c, (pixel & 0x0020u) != 0);
  return (uint16_t)(pixel >> 6);
}

// `$82:F60D`: `JSR $F678`, which asks where the cell under it is, with the
// direct page at zero.
void square_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, SQUARE_CELL_RETURN);
  ran(k, TS_JSR);
  push16(w, c, c->d);
  const uint16_t column = to_tile(c, page(w, c, SQUARE_DP_MIDDLE_X));
  wram_w16(w, W_SQUARE_COLUMN, column);
  const uint16_t row = to_tile(c, page(w, c, SQUARE_DP_MIDDLE_Y));
  wram_w16(w, W_SQUARE_ROW, row);
  c->d = 0;
  ran(k, TS_SQUARE_CELL_AT);
  k->dp_on_page_zero += 2;  // `LDX $38 : LDY $3A`, after the `TCD`
  stop_xy(c, k, SQUARE_CELL_CALL_PC, wram_r16(w, W_SQUARE_COLUMN),
          wram_r16(w, W_SQUARE_ROW));
}

// `$82:F69B`: the tile there, less one.
void square_cell(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint32_t cell = (uint32_t)(wram_r16(w, W_SQUARE_CELL + 2) & 0xffu) << 16 |
                        wram_r16(w, W_SQUARE_CELL);
  ran(k, TS_SQUARE_TILE);
  stop_axy(c, k, SQUARE_TILE_CALL_PC, (uint16_t)(bus_r16(w, rom, cell) - 1),
           wram_r16(w, W_SQUARE_COLUMN), wram_r16(w, W_SQUARE_ROW));
}

// `$82:F6A9`: back on its own page, and `JSR $F5CB`: everything in a box
// round it is told `$6F`. The last sum leaves C and V.
void square_tiled(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  c->d = pull16(w, c);
  k->page_pulled = true;  // the box's `LDY $08` is on the square's page
  k->page = c->d;
  pull16(w, c);
  ran(k, TS_SQUARE_BACK);
  push16(w, c, 0xf612u);
  ran(k, TS_JSR);
  const uint16_t record = page(w, c, SQUARE_DP_RECORD);
  set_c(c, true);
  const uint16_t left = sbc16(c, wram_r16(w, (uint16_t)(record + ACTOR_X)), 0x0020);
  wram_w16(w, W_SQUARE_COLUMN, left);
  set_c(c, false);
  wram_w16(w, W_SQUARE_ROW, adc16(c, left, 0x0040));
  set_c(c, true);
  const uint16_t top = sbc16(c, wram_r16(w, (uint16_t)(record + ACTOR_Y)), 0x0038);
  wram_w16(w, W_SQUARE_BOX_TOP, top);
  set_c(c, false);
  wram_w16(w, W_SQUARE_BOX_BOTTOM, adc16(c, top, 0x0040));
  wram_w16(w, W_SQUARE_BOX_ID, SQUARE_BOX_ID);
  ran(k, TS_SQUARE_BOX);
  stop_nz(c, k, SQUARE_BOX_CALL_PC, SQUARE_BOX_ID);
}

// `$82:F613`: its last pictures.
void square_told(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(square_told);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SQUARE_PICTURES_CALL_PC, SQUARE_LAST_PICTURES);
}

// `$82:F61A`: its record freed.
void square_hidden(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, SQUARE_FREE_CALL_PC, page(w, c, SQUARE_DP_RECORD));
}

// `$82:F620`: done, and back to the pass, which gives its place among the
// five back (`$82:F561`) and ends.
void square_freed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(square_freed);
  set_page(w, c, SQUARE_DP_DONE, (uint16_t)(page(w, c, SQUARE_DP_DONE) + 1));
  pull16(w, c);
  ran(k, TS_SQUARE_FREED);
  ran(k, TS_SQUARE_DONE);
  square_ends(w, c, k);
}

// `$82:F704`: its place among the five given back (`$82:F561`), and its
// `RTL`. Shared by the pass that finds it told to end and by the end above.
// The `RTL` leaves A `$FFFF` and X the place.
static void square_ends(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_SQUARE_SLOT_GIVEN);
  const uint16_t slot = page(w, c, SQUARE_DP_SLOT_KEPT);
  wram_w16(w, (uint32_t)(W_WALK_SQUARES + slot), 0xffffu);
  ran(k, TS_SQUARE_SLOT_FREE);
  c->a = 0xffff;
  c->x = slot;
  // `PLB`, last: the bank is the thread's own.
  set_nz16(c, (uint16_t)(c->db << 8));
  stop_return(c, k, SQUARE_END_PC);
}

// --- the exit door ---------------------------------------------------------

// `$82:F79E`: a tick's sleep, and the search again.
static void exit_door_sleep(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, EXIT_DOOR_SLEEP_PC, 0x0001);
}

// The ground at a place, `$80:AE14`, reads X and Y; the `LDX` is last.
static void exit_door_ask(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                          uint16_t x, uint16_t y) {
  c->x = x;
  c->y = y;
  set_nz16(c, x);
  stop_with(c, k, pc, TS_READS_X | TS_READS_Y);
}

// `$82:F7DD`: the place one way from the player, and is it solid? The sums
// leave C and V.
static void exit_door_try(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  const uint16_t record = page(w, c, EXIT_DOOR_DP_PLAYER_RECORD);
  const uint16_t way = page(w, c, EXIT_DOOR_DP_WAY);
  set_c(c, false);
  const uint16_t x = adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_X)),
                           rom_word(rom, EXIT_DOOR_WAYS + way));
  set_page(w, c, EXIT_DOOR_DP_X, x);
  set_c(c, false);
  const uint16_t y = adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_Y)),
                           rom_word(rom, EXIT_DOOR_WAYS + 2 + way));
  set_page(w, c, EXIT_DOOR_DP_Y, y);
  ran(k, TS_EXIT_DOOR_TRY);
  exit_door_ask(c, k, EXIT_DOOR_TRY_CALL_PC, page(w, c, EXIT_DOOR_DP_X), y);
}

// `$82:F895`: the next way round, and after eight a tick's sleep. The
// compare's carry is left.
static void exit_door_next_way(Wram* w, const Rom* rom, PortCpu* c,
                               ThreadStretchWork* k) {
  uint16_t way = (uint16_t)(page(w, c, EXIT_DOOR_DP_WAY) + 4);  // `INC A` x4
  cmp16(c, way, EXIT_DOOR_WAYS_END);
  ran(k, TS_EXIT_DOOR_NEXT);
  if (way != EXIT_DOOR_WAYS_END) {
    ran(k, TS_TAKEN);
  } else {
    way = EXIT_DOOR_FIRST_WAY;
    ran(k, TS_LDA_IMM);
  }
  set_page(w, c, EXIT_DOOR_DP_WAY, way);
  const uint16_t tries = (uint16_t)(page(w, c, EXIT_DOOR_DP_TRIES) - 1);
  set_page(w, c, EXIT_DOOR_DP_TRIES, tries);
  ran(k, TS_EXIT_DOOR_COUNT);
  ran(k, TS_JMP);
  if (tries & 0x8000u) {
    PORT_COVER(exit_door_ways_out);
    ran(k, TS_TAKEN);
    exit_door_sleep(c, k);
    return;
  }
  PORT_COVER(exit_door_way_next);
  exit_door_try(w, rom, c, k);
}

// The `BCS` each answer about a way begins with: true when the way is no
// good, and the next has been tried.
static bool exit_door_way_refused(Wram* w, const Rom* rom, PortCpu* c,
                                  ThreadStretchWork* k, bool by_bra) {
  if (!branches(c, PORT_P_C, k)) return false;
  if (by_bra) ran(k, TS_EXIT_DOOR_BRA);  // `BRA $F895`
  exit_door_next_way(w, rom, c, k);
  return true;
}

// The ground some way above or below the place; the difference or sum
// leaves C and V.
static void exit_door_ground(Wram* w, PortCpu* c, ThreadStretchWork* k,
                             int16_t down, uint32_t call) {
  const uint16_t y = page(w, c, EXIT_DOOR_DP_Y);
  set_c(c, down < 0);
  const uint16_t to = down > 0 ? adc16(c, y, (uint16_t)down)
                               : sbc16(c, y, (uint16_t)-down);
  ran(k, TS_EXIT_DOOR_ABOVE);
  exit_door_ask(c, k, call, page(w, c, EXIT_DOOR_DP_X), to);
}

// `$82:F70B`: the search, a tick from now.
void exit_door_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(exit_door_begun);
  push16(w, c, EXIT_DOOR_FIND_RETURN);
  ran(k, TS_JSR);
  exit_door_sleep(c, k);
}

// `$82:F7A5`: where the player is, and is it solid?
void exit_door_look(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, EXIT_DOOR_DP_PLAYER_RECORD);
  const uint16_t x = wram_r16(w, (uint16_t)(record + ACTOR_X));
  set_page(w, c, EXIT_DOOR_DP_X, x);
  const uint16_t y = wram_r16(w, (uint16_t)(record + ACTOR_Y));
  set_page(w, c, EXIT_DOOR_DP_Y, y);
  ran(k, TS_EXIT_DOOR_LOOK);
  stop_xy(c, k, EXIT_DOOR_LOOK_CALL_PC, x, y);
}

// `$82:F7B7`: a player on solid ground, and the first way to try: the way
// they are going. With nobody in the game the search fails, `SEC : RTS`,
// and the thread ends; with the player already out, the other one is
// searched round.
void exit_door_looked(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (branches(c, PORT_P_C, k)) {
    PORT_COVER(exit_door_player_unsteady);
    exit_door_sleep(c, k);
    return;
  }
  uint16_t player = page(w, c, EXIT_DOOR_DP_PLAYER);
  const uint16_t in_game = wram_r16(w, (uint16_t)(W_FRONTEND_PLAYERS + player));
  ran(k, TS_EXIT_DOOR_ALIVE);
  if (in_game == 0) {
    // `SEC : RTS`, and the `BCS` after the search to the thread's `RTL`.
    PORT_COVER(exit_door_nobody);
    set_c(c, true);
    pull16(w, c);
    ran(k, TS_EXIT_DOOR_NOBODY);
    ran(k, TS_BRANCH);
    ran(k, TS_TAKEN);
    c->a = in_game;
    c->x = player;
    set_nz16(c, in_game);
    stop_return(c, k, EXIT_DOOR_END_PC);
    return;
  }
  ran(k, TS_TAKEN);
  const uint16_t out = wram_r16(w, (uint16_t)(W_PLAYERS_OUT + player));
  ran(k, TS_EXIT_DOOR_OUT);
  if (out != 0) {
    PORT_COVER(exit_door_other_player);
    player = rom_word(rom, EXIT_DOOR_OTHER_PLAYER + player);
    set_page(w, c, EXIT_DOOR_DP_PLAYER, player);
    set_page(w, c, EXIT_DOOR_DP_PLAYER_RECORD,
             wram_r16(w, (uint16_t)(W_PLAYER_A_RECORD + player)));
    ran(k, TS_EXIT_DOOR_OTHER);
  } else {
    ran(k, TS_TAKEN);
  }
  set_page(w, c, EXIT_DOOR_DP_WAY,
           asl16(c, wram_r16(w, (uint16_t)(W_JOY_DIR + player))));
  set_page(w, c, EXIT_DOOR_DP_TRIES, EXIT_DOOR_TRIES);
  ran(k, TS_EXIT_DOOR_WAYS);
  exit_door_try(w, rom, c, k);
}

// `$82:F7FA`, `$82:F809` and `$82:F818`: the place itself, 16 above it and
// 32 above it, each solid or not.
void exit_door_tried(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, true)) return;
  exit_door_ground(w, c, k, -0x10, EXIT_DOOR_ABOVE_CALL_PC);
}

void exit_door_above(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, true)) return;
  exit_door_ground(w, c, k, -0x20, EXIT_DOOR_HIGHER_CALL_PC);
}

void exit_door_higher(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, false)) return;
  exit_door_ground(w, c, k, 0x10, EXIT_DOOR_BELOW_CALL_PC);
}

// `$82:F827`: 16 below, and then the map's edge, which reads X and Y.
void exit_door_below(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, false)) return;
  ran(k, TS_EXIT_DOOR_XY);
  stop_xy(c, k, EXIT_DOOR_EDGE_CALL_PC, page(w, c, EXIT_DOOR_DP_X),
          page(w, c, EXIT_DOOR_DP_Y));
}

// `$82:F831`: anyone at the place, with nought in A.
void exit_door_edge(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, false)) return;
  ran(k, TS_EXIT_DOOR_ZERO_XY);
  stop_axy(c, k, EXIT_DOOR_SOMEONE_CALL_PC, 0, page(w, c, EXIT_DOOR_DP_X),
           page(w, c, EXIT_DOOR_DP_Y));
}

// `$82:F83E`: how far the other player would be.
void exit_door_someone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, false)) return;
  ran(k, TS_EXIT_DOOR_XY);
  stop_xy(c, k, EXIT_DOOR_TETHER_CALL_PC, page(w, c, EXIT_DOOR_DP_X),
          page(w, c, EXIT_DOOR_DP_Y));
}

// `LSR` three times: a pixel to a tile, and the carry the last shift left.
static uint16_t exit_door_to_tile(PortCpu* c, uint16_t pixel) {
  set_c(c, (pixel & 0x0004u) != 0);
  return (uint16_t)(pixel >> 3);
}

// `$82:F848`: the tile at the place.
void exit_door_tether(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  if (exit_door_way_refused(w, rom, c, k, false)) return;
  ran(k, TS_EXIT_DOOR_BRA);
  const uint16_t column = exit_door_to_tile(c, page(w, c, EXIT_DOOR_DP_X));
  set_page(w, c, EXIT_DOOR_DP_COLUMN, column);
  const uint16_t row = exit_door_to_tile(c, page(w, c, EXIT_DOOR_DP_Y));
  set_page(w, c, EXIT_DOOR_DP_ROW, row);
  ran(k, TS_EXIT_DOOR_TILES);
  stop_xy(c, k, EXIT_DOOR_TILE_CALL_PC, column, row);
}

// `AND #$01FF : CMP $00DC`, the tile in A: is it one drawn over sprites?
// Carry set if so.
static void exit_door_tile_test(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  cmp16(c, (uint16_t)(c->a & 0x01ffu), wram_r16(w, W_TILE_PRIORITY_BELOW));
  ran(k, TS_EXIT_DOOR_TILE_TEST);
}

// `$82:F862` and `$82:F875`: and the tile three up, and six up.
static void exit_door_tile_above(Wram* w, const Rom* rom, PortCpu* c,
                                 ThreadStretchWork* k, uint16_t up, int block,
                                 uint32_t call) {
  exit_door_tile_test(w, c, k);
  if (!flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
    exit_door_next_way(w, rom, c, k);
    return;
  }
  ran(k, block);
  stop_xy(c, k, call, page(w, c, EXIT_DOOR_DP_COLUMN),
          (uint16_t)(page(w, c, EXIT_DOOR_DP_ROW) - up));  // `DEY`, that many
}

void exit_door_tile(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  exit_door_tile_above(w, rom, c, k, 3, TS_EXIT_DOOR_UP_3, EXIT_DOOR_TILE_UP_CALL_PC);
}

void exit_door_tile_up(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  exit_door_tile_above(w, rom, c, k, 6, TS_EXIT_DOOR_UP_6, EXIT_DOOR_TILE_TOP_CALL_PC);
}

// `$82:F88B`: the last tile has to be past the line, not on it. Then the
// place is found: its weight, and `JSR $F8D9` for its record.
void exit_door_tile_top(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  exit_door_tile_test(w, c, k);
  if (flag(c, PORT_P_Z)) {
    ran(k, TS_TAKEN);
    exit_door_next_way(w, rom, c, k);
    return;
  }
  if (!branches(c, PORT_P_C, k)) {
    exit_door_next_way(w, rom, c, k);
    return;
  }
  PORT_COVER(exit_door_found);
  pull16(w, c);  // `CLC : RTS`, and the search's `BCS` not taken
  ran(k, TS_EXIT_DOOR_FOUND);
  ran(k, TS_BRANCH);
  const uint16_t load = load_up(w, c, EXIT_DOOR_LOAD);
  ran(k, TS_EXIT_DOOR_LOAD);
  push16(w, c, EXIT_DOOR_MAKE_RETURN);
  ran(k, TS_JSR);
  stop_nz(c, k, EXIT_DOOR_ALLOC_PC, load);
}

// `$82:F8DD`: its record, at the place, with its picture and nothing to
// touch it yet. Then its handler cleared.
void exit_door_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(exit_door_made);
  const uint16_t record = c->y;
  set_page(w, c, EXIT_DOOR_DP_RECORD, c->a);
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, EXIT_DOOR_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, EXIT_DOOR_DP_Y));
  wram_w16(w, (uint16_t)(record + ACTOR_META), EXIT_DOOR_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), EXIT_DOOR_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  ran(k, TS_EXIT_DOOR_MADE);
  stop_ay(c, k, EXIT_DOOR_UNHANDLED_CALL_PC, 0, 0);
}

static void exit_door_waits_on(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, EXIT_DOOR_WAIT_CALL_PC, 0x0002);
}

// `$82:F929`: it can be touched, and the first two ticks' sleep.
void exit_door_handled(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, EXIT_DOOR_DP_RECORD) + ACTOR_COLLIDE_ID),
           EXIT_DOOR_ID);
  set_page(w, c, EXIT_DOOR_DP_COUNT, 0);
  pull16(w, c);
  ran(k, TS_EXIT_DOOR_TOUCHABLE);
  exit_door_waits_on(c, k);
}

// `$82:F758`: no handler, on the way out.
static void exit_door_goes(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_EXIT_DOOR_UNHANDLED);
  stop_ay(c, k, EXIT_DOOR_GONE_CALL_PC, 0, 0);
}

static void exit_door_pauses(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, EXIT_DOOR_PAUSE_CALL_PC, 0x000a);
}

// `$82:F724`: every other tick. Touched, ten ticks; with nobody in the
// game it goes; with somebody saved it waits on; and with nobody saved it
// can no longer be touched, and ten ticks.
void exit_door_wait(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t count = page(w, c, EXIT_DOOR_DP_COUNT);
  ran(k, TS_EXIT_DOOR_TOUCHED);
  if (count & 0x8000u) {
    PORT_COVER(exit_door_touched);
    ran(k, TS_TAKEN);
    exit_door_pauses(c, k);
    return;
  }
  const uint16_t players = wram_r16(w, W_FRONTEND_PLAYERS) |
                           wram_r16(w, W_FRONTEND_PLAYERS + 2);
  ran(k, TS_EXIT_DOOR_PLAYERS);
  if (players == 0) {
    PORT_COVER(exit_door_no_players);
    ran(k, TS_TAKEN);
    exit_door_goes(c, k);
    return;
  }
  const uint16_t rescued = wram_r16(w, W_RESCUED) | wram_r16(w, W_RESCUED + 2);
  ran(k, TS_EXIT_DOOR_PLAYERS);
  if (rescued != 0) {
    PORT_COVER(exit_door_waiting);
    ran(k, TS_TAKEN);
    exit_door_waits_on(c, k);
    return;
  }
  PORT_COVER(exit_door_untouchable);
  wram_w16(w, (uint16_t)(page(w, c, EXIT_DOOR_DP_RECORD) + ACTOR_COLLIDE_ID),
           0);
  ran(k, TS_EXIT_DOOR_UNTOUCHABLE);
  exit_door_pauses(c, k);
}

// `$82:F744`: after the ten ticks. The player who touched it, by
// `$80:9D6A`'s side; out, and the door goes. The difference leaves V and
// the compare C.
void exit_door_paused(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, EXIT_DOOR_DP_COUNT, 0);
  set_c(c, true);
  const uint16_t side = sbc16(
      c, (uint16_t)(page(w, c, EXIT_DOOR_DP_TOUCHED) & 0xfffeu), 0x0004);
  ran(k, TS_EXIT_DOOR_SIDE);
  uint16_t player = 0;
  cmp16(c, side, wram_r16(w, W_SCORE_SLOT_SIDE));
  ran(k, TS_KILLER_SIDE);
  if (side == wram_r16(w, W_SCORE_SLOT_SIDE)) {
    ran(k, TS_TAKEN);
  } else {
    player = 2;
    ran(k, TS_KILLER_OTHER);
  }
  ran(k, TS_RTL);
  const uint16_t out = wram_r16(w, (uint16_t)(W_PLAYERS_OUT + player));
  ran(k, TS_EXIT_DOOR_LEFT);
  if (out == 0) {
    PORT_COVER(exit_door_toucher_in);
    ran(k, TS_TAKEN);
    exit_door_waits_on(c, k);
    return;
  }
  PORT_COVER(exit_door_toucher_out);
  exit_door_goes(c, k);
}

// --- a player with no neighbours left to save -----------------------------

// `$80:CE2A`: back to the loop if somebody saved one or the state is one of
// the two that keep going; otherwise the state's end, if one is due, which
// comes back to `$CE48` as `$80:CE8B` is reached in a death. The way back is
// an `RTS`, and the state's end one of six, so both keep all three.
void lost_check(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t rescued = wram_r16(w, W_PLAYERS_RESCUED) |
                           wram_r16(w, (uint16_t)(W_PLAYERS_RESCUED + 2));
  ran(k, TS_LOST_SAVED);
  if (rescued != 0) {
    PORT_COVER(lost_someone_saved);
    ran(k, TS_TAKEN);
    c->a = rescued;
    set_nz16(c, rescued);
    stop_return(c, k, LOST_BACK_PC);
    return;
  }
  const uint16_t state = page(w, c, LOST_DP_STATE);
  c->a = state;
  cmp16(c, state, LOST_STATE_KEPT_A);
  ran(k, TS_LOST_STATE_A);
  if (state == LOST_STATE_KEPT_A) {
    PORT_COVER(lost_state_kept);
    ran(k, TS_TAKEN);
    stop_return(c, k, LOST_BACK_PC);
    return;
  }
  cmp16(c, state, LOST_STATE_KEPT_B);
  ran(k, TS_LOST_STATE_B);
  if (state == LOST_STATE_KEPT_B) {
    PORT_COVER(lost_state_kept);
    ran(k, TS_TAKEN);
    stop_return(c, k, LOST_BACK_PC);
    return;
  }
  const uint16_t ends_by = page(w, c, DEATH_DP_ENDS_BY);
  ran(k, TS_LOST_ENDS_DUE);
  if (ends_by == 0) {
    PORT_COVER(lost_no_end_due);
    ran(k, TS_TAKEN);
    stop_nz(c, k, LOST_HANDS_PC, ends_by);
    return;
  }
  PORT_COVER(lost_state_ended);
  push16(w, c, LOST_ENDS_RETURN);
  const uint16_t to = (uint16_t)(ends_by - 1);
  push16(w, c, to);
  pull16(w, c);
  ran(k, TS_LOST_ENDS);
  c->a = to;
  set_nz16(c, to);
  stop_with(c, k, (LOST_CHECK_PC & 0xff0000u) | ends_by, TS_READS_AXY);
}

// `$80:CE54  LDA $0E`, and the `JSL` that blanks that player's side: its
// `BNE` reads only Z, the first player being nought.
void lost_panel(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(lost_panel);
  ran(k, TS_LOST_PANEL);
  stop_nz(c, k, LOST_PANEL_CALL_PC, page(w, c, DEATH_DP_PLAYER));
}

// `$80:CE5A`: the player's one picture, and the first sleep of many.
void lost_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  PORT_COVER(lost_shown);
  const uint16_t who = page(w, c, DEATH_DP_WHO);
  wram_w16(w, (uint16_t)(page(w, c, DEATH_DP_RECORD) + ACTOR_META),
           rom_word(rom, LOST_PICTURES + who));
  ran(k, TS_LOST_SHOWN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, LOST_SLEEP_PC, LOST_TICKS);
}

// `$80:CE6B  BRA $CE64`: and sleep again.
void lost_again(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(lost_again);
  ran(k, TS_LOST_AGAIN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, LOST_SLEEP_PC, LOST_TICKS);
}

// --- a player out ---------------------------------------------------------

// `$80:F354`: the player's flag cleared, and a tick's sleep.
void rest_begun(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(rest_begun);
  wram_w16(w, (uint16_t)(W_PLAYER_FLAG + page(w, c, PLAYER_OUT_DP_PLAYER)), 0);
  ran(k, TS_SLIMED_REST);
  stop_a(c, k, REST_SLEEP_PC, 0x0001);
}

// `$80:F360`, for a caller other than the slime: cleared again, to its
// `RTS`, with X the player.
void rest_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(rest_ended);
  const uint16_t player = page(w, c, PLAYER_OUT_DP_PLAYER);
  wram_w16(w, (uint16_t)(W_PLAYER_FLAG + player), 0);
  ran(k, TS_REST_DONE);
  c->x = player;
  set_nz16(c, player);
  stop_return(c, k, REST_RTS_PC);
}

// `$80:CED8`: out of the game, and none of its rescues count. Then its side
// of the panel, whose `BNE` reads only Z.
void player_out_noted(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  const uint16_t player = page(w, c, PLAYER_OUT_DP_PLAYER);
  wram_w16(w, (uint16_t)(W_FRONTEND_PLAYERS + player), 0);
  wram_w16(w, (uint16_t)(W_RESCUED + player), 0);
  ran(k, TS_OUT_NOTED);
  stop_nz(c, k, PLAYER_OUT_LINK_PC, page(w, c, PLAYER_OUT_DP_PLAYER));
}

// `LDA #$7FFF`, to the sleep for good.
static void player_out_sleeps(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, PLAYER_OUT_SLEEP_PC, PLAYER_OUT_FOREVER);
}

// `$80:CEE6`: does it end, or stay for good? With neighbours left or some
// saved, and the two players' words not the same, it ends: its weight given
// back and its record filed as none, `$80:A8A4`, which reads A and X.
// Otherwise its pictures, or, past the sentinel, the sleep for good.
void player_out(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t left = wram_r16(w, W_NEIGHBOURS_LEFT);
  ran(k, TS_OUT_LEFT);
  bool compare = left != 0;
  if (compare) {
    ran(k, TS_TAKEN);
  } else {
    const uint16_t rescued = wram_r16(w, W_RESCUED) | wram_r16(w, W_RESCUED + 2);
    ran(k, TS_OUT_TWO);
    if (rescued == 0)
      ran(k, TS_TAKEN);
    else
      compare = true;
  }
  if (compare) {
    const uint16_t first = wram_r16(w, W_FRONTEND_PLAYERS);
    const uint16_t second = wram_r16(w, W_FRONTEND_PLAYERS + 2);
    cmp16(c, first, second);
    ran(k, TS_OUT_TWO);
    if (first != second) {
      // `$80:CF16`: its weight given back, and its record filed as none.
      PORT_COVER(player_out_unloads);
      ran(k, TS_TAKEN);
      set_c(c, true);
      wram_w16(w, W_SPAWN_LOAD,
               sbc16(c, wram_r16(w, W_SPAWN_LOAD), PLAYER_OUT_LOAD));
      const uint16_t player = page(w, c, PLAYER_OUT_DP_PLAYER);
      ran(k, TS_OUT_UNLOAD);
      c->a = 0;
      c->x = player;
      set_nz16(c, player);
      stop_with(c, k, PLAYER_OUT_FILE_CALL_PC, TS_READS_A | TS_READS_X);
      return;
    }
  }
  const uint16_t sentinel = page(w, c, PLAYER_OUT_DP_SENTINEL);
  cmp16(c, sentinel, PLAYER_OUT_SENTINEL);
  ran(k, TS_OUT_SENTINEL);
  if (sentinel != PLAYER_OUT_SENTINEL) {
    ran(k, TS_TAKEN);
    stop(c, k, PLAYER_OUT_SHOW_PC);
    return;
  }
  PORT_COVER(player_out_forever);
  player_out_sleeps(c, k);
}

// `$80:CF09`: `BRA`, and the sleep for good again.
void player_out_slept(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BRANCH);
  ran(k, TS_TAKEN);
  player_out_sleeps(c, k);
}

// `$80:CF2B` and `$80:CF31`: its two records freed.
void player_out_filed(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, PLAYER_OUT_FREE_CALL_PC, page(w, c, PLAYER_OUT_DP_RECORD));
}

void player_out_freed(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, PLAYER_OUT_FREE_2_CALL_PC, page(w, c, PLAYER_OUT_DP_SECOND));
}

// `PLA`, and the thread's `RTL`.
static void player_out_ends(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  c->a = pull16(w, c);
  set_nz16(c, c->a);
  ran(k, TS_PLA);
  stop_return(c, k, PLAYER_OUT_RTL_PC);
}

// `$80:CF37`: its first weapon and its tenth item, read through the
// inventory's pointer. Any of either is dropped where it was, by
// `$80:C97F`, which reads all three. The sum leaves C and V.
void player_out_freed_2(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  const uint32_t at = ((uint32_t)c->db << 16) | page(w, c, PLAYER_OUT_DP_INVENTORY);
  const uint16_t weapon = bus_r16(w, rom, at);
  const uint16_t item = bus_r16(w, rom, at + PLAYER_OUT_ITEM);
  set_c(c, false);
  const uint16_t any = adc16(c, weapon, item);
  ran(k, TS_OUT_DROPS);
  if (any == 0) {
    ran(k, TS_TAKEN);
    // The `RTL` keeps the `LDX #0 : LDY #$12` of the read.
    c->x = 0;
    c->y = PLAYER_OUT_ITEM;
    player_out_ends(w, c, k);
    return;
  }
  PORT_COVER(player_out_drops);
  wram_w16(w, W_DROPPED_WEAPON, weapon);
  wram_w16(w, W_DROPPED_ITEM, item);
  ran(k, TS_OUT_DROPPED);
  stop_axy(c, k, PLAYER_OUT_DROP_CALL_PC, PLAYER_OUT_DROP_RANGE,
           page(w, c, PLAYER_OUT_DP_X), page(w, c, PLAYER_OUT_DP_Y));
}

// `$80:CF59`: back from the drop, and the end.
void player_out_dropped(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  player_out_ends(w, c, k);
}

// --- five ends ---------------------------------------------------------------

// A word of WRAM one more, or one less, and N and Z its.
static void count(Wram* w, PortCpu* c, uint16_t at, int by) {
  const uint16_t n = (uint16_t)(wram_r16(w, at) + by);
  wram_w16(w, at, n);
  set_nz16(c, n);
}

// `$80:C7D9`, the killer paid: it reads X, the worth, and the sign of A,
// who killed it.
static void pay(PortCpu* c, ThreadStretchWork* k, uint32_t pc,
                uint16_t worth, uint16_t killer) {
  c->x = worth;
  c->a = killer;
  set_nz16(c, killer);
  stop_with(c, k, pc, TS_READS_A | TS_READS_X);
}

// `LDA dp : CMP #$FFFF`: a second record, or none. A keeps it, for the
// `JSL` that frees it or the `RTL` after.
static uint16_t second_of(Wram* w, PortCpu* c, uint8_t at) {
  const uint16_t second = page(w, c, at);
  c->a = second;
  cmp16(c, second, 0xffffu);
  return second;
}

// `$81:CCF7`: a fate that is not zero, in A. Negative is nothing to pay.
void slime_fate(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  if (branches(c, PORT_P_N, k)) {
    PORT_COVER(slime_died_unpaid);
    stop(c, k, SLIME_RECORD_END_PC);
    return;
  }
  PORT_COVER(slime_died_paid);
  count(w, c, W_SLIMES_KILLED, 1);
  ran(k, TS_SLIME_SCORED);
  pay(c, k, SLIME_SCORED_CALL_PC, SLIME_WORTH, page(w, c, SLIME_DP_KILLER));
}

// `LDA #$0000 : TAY`, to `JSL thread_set_handler`: no handler.
static void unhandled(PortCpu* c, ThreadStretchWork* k, uint32_t call) {
  ran(k, TS_UNHANDLED);
  stop_ay(c, k, call, 0, 0);
}

// `$81:F1DB`: one fewer decoy out, and no handler.
void decoy_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(decoy_ended);
  count(w, c, W_DECOYS_OUT, -1);
  ran(k, TS_DECOY_ENDED);
  unhandled(c, k, DECOY_UNHANDLED_CALL_PC);
}

// `$81:AC2A` and `$81:9887`: dead, and no handler.
void creature_unhandled(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(creature_unhandled);
  unhandled(c, k,
            c->pc == WEREWOLF_DEAD_PC ? WEREWOLF_UNHANDLED_CALL_PC
                                      : CHAINSAW_UNHANDLED_CALL_PC);
}

// `$81:AC32`: the werewolf's second record freed, if it has one, and on to
// being paid, which loads what it uses.
void werewolf_unhandled(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  const uint16_t second = second_of(w, c, WEREWOLF_DP_SECOND);
  ran(k, TS_WOLF_SECOND);
  if (second == 0xffffu) {
    ran(k, TS_TAKEN);
    stop(c, k, WEREWOLF_SCORED_PC);
    return;
  }
  PORT_COVER(werewolf_second_freed);
  stop_with(c, k, WEREWOLF_SECOND_FREE_PC, TS_READS_A);
}

// `$81:988F`: one more chainsaw maniac killed, and the killer paid.
void chainsaw_unhandled(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  count(w, c, W_CHAINSAWS_KILLED, 1);
  ran(k, TS_CHAINSAW_SCORED);
  pay(c, k, CHAINSAW_SCORED_CALL_PC, CHAINSAW_WORTH,
      page(w, c, CHAINSAW_DP_KILLER));
}

// `LDA dp : AND #$8000 : ASL A : ROL A : ROL A`, bit 15 of who killed it
// doubled, and `$80:9D6A`, which finds that side: 0 for the one in `$1E84`,
// 2 for the other. The compare's carry is left.
static uint16_t killer_side(Wram* w, PortCpu* c, ThreadStretchWork* k,
                            uint16_t killer) {
  const uint16_t side = (killer & 0x8000u) ? 2 : 0;
  set_c(c, false);
  cmp16(c, side, wram_r16(w, W_SCORE_SLOT_SIDE));
  ran(k, TS_KILLER_SIDE);
  uint16_t at = 0;
  if (side == wram_r16(w, W_SCORE_SLOT_SIDE)) {
    ran(k, TS_TAKEN);
  } else {
    at = 2;
    ran(k, TS_KILLER_OTHER);
  }
  ran(k, TS_RTL);
  return at;
}

// `$81:989B`: counted by the side that killed it; nothing can touch it, and
// its last pictures.
void chainsaw_scored(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_counted);
  const uint16_t killer = page(w, c, CHAINSAW_DP_KILLER);
  ran(k, TS_CHAINSAW_SIDE);
  const uint16_t at = killer_side(w, c, k, killer);
  count(w, c, (uint16_t)(W_CHAINSAW_KILLS_BY_SIDE + at), 1);
  const uint16_t record = page(w, c, CHAINSAW_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), CHAINSAW_PICTURE_BANK);
  ran(k, TS_CHAINSAW_COUNTED);
  stop_a(c, k, CHAINSAW_LAST_PICTURES_CALL_PC, CHAINSAW_LAST_PICTURES);
}

// `$81:8EF0`: a zombie nobody killed, or one paid for: its record freed.
// The hunting clone's, `$81:8F70`, is the same.
void zombie_unscored(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  const bool clone = c->pc == CLONE_UNSCORED_PC;
  ran(k, TS_LDA_DP);
  stop_a(c, k, clone ? CLONE_FREE_CALL_PC : ZOMBIE_FREE_CALL_PC,
         page(w, c, ZOMBIE_DP_RECORD));
}

// `$81:8EF6`, or `$81:8F76`: and its weight given back, to the thread's
// `RTL`, with A the load.
void zombie_freed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const bool clone = c->pc == CLONE_FREED_PC;
  PORT_COVER_IF(clone, clone_freed, zombie_freed);
  set_c(c, true);
  const uint16_t load = sbc16(c, wram_r16(w, W_SPAWN_LOAD), ZOMBIE_8ED5_LOAD);
  wram_w16(w, W_SPAWN_LOAD, load);
  ran(k, TS_ZOMBIE_FREED);
  c->a = load;
  set_nz16(c, load);
  stop_return(c, k, clone ? CLONE_RTL_PC : ZOMBIE_RTL_PC);
}

// `$81:AC48`: a werewolf a player killed, after it is paid for: one more
// killed, its record touched by nothing and its pictures' bank set, and a
// sound.
void werewolf_counted(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(werewolf_counted);
  count(w, c, W_WEREWOLVES_KILLED, 1);
  const uint16_t record = page(w, c, WEREWOLF_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), WEREWOLF_PICTURE_BANK);
  ran(k, TS_WOLF_COUNTED);
  stop_a(c, k, WEREWOLF_COUNTED_SOUND_PC, WEREWOLF_SFX);
}

// `$81:AC60`: ...and its last pictures.
void werewolf_heard(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_WOLF_LAST);
  stop_a(c, k, WEREWOLF_LAST_PICTURES_CALL_PC, WEREWOLF_LAST_PICTURES);
}

// `$82:EF66`: the vampire a player killed, after it is paid for: one more
// killed, and one more by the side that killed it; on to its end, which
// loads what it uses.
void vampire_counted(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(vampire_counted);
  count(w, c, W_VAMPIRES_KILLED, 1);
  const uint16_t killer = page(w, c, VAMPIRE_DP_KILLER);
  ran(k, TS_VAMPIRE_COUNTED);
  const uint16_t at = killer_side(w, c, k, killer);
  count(w, c, (uint16_t)(W_VAMPIRE_KILLS_BY_SIDE + at), 1);
  ran(k, TS_VAMPIRE_SIDE_COUNTED);
  stop(c, k, VAMPIRE_COUNTED_END_PC);
}

// `$81:E4C1`: dead, and told of nothing more.
void fishman_fate(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(fishman_died);
  ran(k, TS_FISH_FATE);
  stop_ay(c, k, FISHMAN_UNHANDLED_CALL_PC, 0, 0);
}

// Its weight given back, and its record to be freed: the difference leaves
// C and V.
static void weight_back(Wram* w, PortCpu* c, ThreadStretchWork* k,
                        uint16_t load, uint8_t record_at, int block,
                        uint32_t pc) {
  set_c(c, true);
  wram_w16(w, W_SPAWN_LOAD, sbc16(c, wram_r16(w, W_SPAWN_LOAD), load));
  ran(k, block);
  stop_a(c, k, pc, page(w, c, record_at));
}

// `$81:98BF`: the maniac's weight given back, and its record to be freed.
void chainsaw_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_ended);
  weight_back(w, c, k, CHAINSAW_LOAD, CHAINSAW_DP_RECORD, TS_CHAINSAW_ENDED,
              CHAINSAW_FREE_CALL_PC);
}

// `$81:98D1`: its second record freed, if it has one, or its `RTL`.
void chainsaw_freed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t second = second_of(w, c, CHAINSAW_DP_SECOND);
  ran(k, TS_CHAINSAW_SECOND);
  if (second == 0xffffu) {
    ran(k, TS_TAKEN);
    stop_return(c, k, CHAINSAW_RTL_PC);
    return;
  }
  PORT_COVER(chainsaw_second_freed);
  stop_with(c, k, CHAINSAW_SECOND_FREE_PC, TS_READS_A);
}

// `LDA $42 : CMP #$FFFF : BEQ`: is there a second record? True if so.
static bool second_record(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t second = second_of(w, c, FISHMAN_DP_SECOND);
  ran(k, TS_FISH_SECOND);
  if (second != 0xffffu) return true;
  ran(k, TS_TAKEN);
  return false;
}

// `$81:E4C9`: the second record freed, and on to being paid, which loads
// what it uses.
void fishman_unhandled(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  if (second_record(w, c, k)) {
    PORT_COVER(fishman_second_freed);
    stop_with(c, k, FISHMAN_SECOND_FREE_PC, TS_READS_A);
    return;
  }
  stop(c, k, FISHMAN_SCORED_PC);
}

// `$81:E4DF` and `$81:E572`: counted, by the side that killed it, and
// heard.
void fishman_counted(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(fishman_counted);
  wram_w16(w, W_FISHMEN_KILLED, (uint16_t)(wram_r16(w, W_FISHMEN_KILLED) + 1));
  const uint16_t killer = page(w, c, FISHMAN_DP_KILLER);
  ran(k, TS_FISH_COUNTED);
  const uint16_t at = killer_side(w, c, k, killer);
  const uint16_t kills = (uint16_t)(W_KILLS_BY_SIDE + at);
  wram_w16(w, kills, (uint16_t)(wram_r16(w, kills) + 1));
  wram_w16(w, (uint16_t)(page(w, c, FISHMAN_DP_RECORD) + ACTOR_COLLIDE_ID), 0);
  ran(k, TS_FISH_UNTOUCHABLE);
  stop_a(c, k,
         c->pc == FISHMAN_COUNTED_PC ? FISHMAN_SOUND_CALL_PC
                                     : FISHMAN_PATROL_SOUND_CALL_PC,
         FISHMAN_SOUND);
}

// `$81:E59A`: the patrol's weight given back, and its record freed.
void fishman_patrol_ended(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(fishman_patrol_ended);
  weight_back(w, c, k, FISHMAN_LOAD, FISHMAN_DP_RECORD, TS_FISH_ENDED,
              FISHMAN_PATROL_FREE_PC);
}

// `$81:E5AC`: and the second record, by `JML`, or the thread's `RTL`.
void fishman_patrol_freed(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  (void)rom;
  if (second_record(w, c, k)) {
    PORT_COVER(fishman_patrol_second_freed);
    stop_with(c, k, FISHMAN_PATROL_SECOND_FREE_PC, TS_READS_A);
    return;
  }
  stop_return(c, k, FISHMAN_PATROL_RTL_PC);
}

// `$81:F808`: its weight, and its sound.
void bolt_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(bolt_entered);
  load_up(w, c, BOLT_BUDGET);
  ran(k, TS_BOLT_ENTER);
  stop_a(c, k, BOLT_SOUND_CALL_PC, BOLT_SOUND);
}

// `$81:F819`: `JSR $F89D`, to its record.
void bolt_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, BOLT_MADE_RETURN);
  ran(k, TS_JSR);
  stop(c, k, BOLT_ALLOC_PC);
}

// `$81:F8A1`: its record, its handler, and back to its first sleep.
void bolt_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  PORT_COVER(bolt_made);
  const uint16_t record = c->a;
  set_page(w, c, BOLT_DP_RECORD, record);
  set_page(w, c, BOLT_DP_SPRITE, record);
  const uint16_t way = page(w, c, BOLT_DP_WAY);
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, BOLT_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), BOLT_START_HEIGHT);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, BOLT_DP_Y));
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      rom_word(rom, BOLT_FLAGS + way)));
  wram_w16(w, (uint16_t)(record + ACTOR_META),
           rom_word(rom, BOLT_PICTURES + 2u * way));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), BOLT_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID),
           rom_word(rom, BOLT_IDS + page(w, c, BOLT_DP_PLAYER)));
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      BOLT_DRAWN));
  set_page(w, c, BOLT_DP_TOLD, 0);
  set_page(w, c, BOLT_DP_WHICH, 0);
  set_page(w, c, BOLT_DP_PICTURE_LEFT, 0);
  set_page(w, c, BOLT_DP_FRAMES_LEFT, BOLT_FRAMES);
  ran(k, TS_BOLT_MADE);
  c->a = BOLT_HANDLER;
  c->y = BOLT_HANDLER_BANK;
  set_nz16(c, BOLT_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  pull16(w, c);
  ran(k, TS_RTS);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, BOLT_SLEEP_PC, 0x0001);
}

// `$80:89C2`: the screen dimmed, and on to the first wait.
void pause_dim(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(pause_dimmed);
  wram_w16(w, W_BRIGHTNESS_SHADOW, PAUSE_DIM);
  ran(k, TS_PAUSE_DIM);
  stop_nz(c, k, PAUSE_HELD_PC, PAUSE_DIM);
}

// `$80:89E9`: the volume back up.
void pause_over(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(pause_over);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, PAUSE_VOLUME_UP_CALL_PC, PAUSE_VOLUME_UP);
}

// `$80:89F0`: the screen bright again, and the `RTL`.
void pause_resumed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(pause_resumed);
  wram_w16(w, W_BRIGHTNESS_SHADOW, PAUSE_BRIGHT);
  ran(k, TS_PAUSE_BRIGHT);
  c->a = PAUSE_BRIGHT;
  set_nz16(c, PAUSE_BRIGHT);
  stop_return(c, k, PAUSE_RTL_PC);
}

// `$80:8537`: the main loop's two questions, after the HUD's refresh. With
// nobody in the game, `SEC : RTL` with A nought; with no neighbours left,
// the level's end; otherwise a sleep.
void main_frame_rest(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  const uint16_t players = wram_r16(w, W_HUD_PANEL_ON) |
                           wram_r16(w, W_HUD_PANEL_ON + 2);
  ran(k, TS_MAIN_PLAYERS);
  if (players == 0) {
    PORT_COVER(main_frame_rest_nobody);
    ran(k, TS_TAKEN);
    c->a = players;
    set_nz16(c, players);
    stop_return(c, k, MAINLOOP_NO_PLAYERS_PC);
    return;
  }
  const uint16_t left = wram_r16(w, W_NEIGHBOURS_LEFT);
  ran(k, TS_MAIN_NEIGHBOURS);
  if (left == 0) {
    PORT_COVER(main_frame_rest_saved);
    stop_nz(c, k, MAINLOOP_NO_NEIGHBOURS_PC, left);
    return;
  }
  PORT_COVER(main_frame_rest);
  ran(k, TS_TAKEN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, MAINLOOP_YIELD_PC, MAINLOOP_YIELD_TICKS);
}

// `$80:F9D0`: a point of health, if they have one, and the sound. With none
// the `RTS`, with A nought and X the player.
void stung(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t player = page(w, c, STUNG_DP_PLAYER);
  const uint16_t health = wram_r16(w, (uint16_t)(W_PLAYER_HEALTH + player));
  ran(k, TS_STUNG);
  if (health == 0) {
    PORT_COVER(stung_spared);
    ran(k, TS_TAKEN);
    c->a = health;
    c->x = player;
    set_nz16(c, health);
    stop_return(c, k, STUNG_SPARED_PC);
    return;
  }
  PORT_COVER(stung);
  wram_w16(w, (uint16_t)(W_PLAYER_HEALTH + player), (uint16_t)(health - 1));
  ran(k, TS_STUNG_HURT);
  stop_a(c, k, STUNG_SOUND_CALL_PC, STUNG_SOUND);
}

// `$80:F9E2`: the picture, and `JSR player_unhandled`.
void stung_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  PORT_COVER(stung_heard);
  const uint16_t way = page(w, c, STUNG_DP_WAY);
  const uint16_t record = page(w, c, STUNG_DP_RECORD);
  const uint16_t picture = rom_word(rom, STUNG_PICTURES + way);
  wram_w16(w, (uint16_t)(record + ACTOR_META), picture);
  push16(w, c, STUNG_HEARD_RETURN);
  ran(k, TS_STUNG_SHOWN);
  stop_nz(c, k, STUNG_UNHANDLED_PC, picture);
}

// `$80:F9F2`: 75 ticks.
void stung_held(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(stung_held);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, STUNG_YIELD_PC, STUNG_TICKS);
}

// `$81:C6D9`: `JMP $C6EC`, and the state for its next pass.
void footballer_off_pictured(Wram* w, const Rom* rom, PortCpu* c,
                             ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(footballer_off_pictured);
  ran(k, TS_JMP);
  set_page(w, c, FOOTBALLER_DP_STATE, FOOTBALLER_STATE_SENT_OFF);
  ran(k, TS_FOOTBALLER_OFF);
  c->a = FOOTBALLER_STATE_SENT_OFF;
  set_nz16(c, FOOTBALLER_STATE_SENT_OFF);
  stop_return(c, k, FOOTBALLER_OFF_RTS_PC);
}

// `$81:BAEC`: its flashing look, and a sleep.
void ant_flash(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(ant_flash);
  wram_w16(w, (uint16_t)(page(w, c, ANT_DP_RECORD) + ACTOR_ATTR),
           ANT_FLASH_ATTR);
  ran(k, TS_ANT_FLASH);
  stop_a(c, k, ANT_FLASH_YIELD_PC, ANT_FLASH_TICKS);
}

// `$81:BAFB`: carry clear, back to the thread, with A nought and Y the
// record.
void ant_flashed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(ant_flashed);
  const uint16_t record = page(w, c, ANT_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), 0);
  set_c(c, false);
  ran(k, TS_ANT_FLASHED);
  c->a = 0;
  c->y = record;
  set_nz16(c, 0);
  stop_return(c, k, ANT_FLASHED_RTL_PC);
}

// `$81:983A`: its weight, seven passes to its first picture, and a record.
void chainsaw_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_entered);
  load_up(w, c, CHAINSAW_LOAD);
  set_page(w, c, CHAINSAW_DP_PICTURE_WAIT, CHAINSAW_FIRST_PICTURE_WAIT);
  push16(w, c, CHAINSAW_MADE_RETURN);
  ran(k, TS_CHAINSAW_ENTER);
  stop_nz(c, k, CHAINSAW_RECORD_CALL_PC, CHAINSAW_FIRST_PICTURE_WAIT);
}

// `$81:9733`: where it is, its record, and its first state. The state is
// set by `$81:9215`, whose `RTS` goes to `$81:9854`, and neither reads a
// register.
void chainsaw_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_made);
  const uint16_t record = page(w, c, CHAINSAW_DP_RECORD);
  const uint16_t x = page(w, c, 0x00);
  const uint16_t y = page(w, c, 0x02);
  set_page(w, c, CHAINSAW_DP_X, x);
  set_page(w, c, CHAINSAW_DP_FINE_X, (uint16_t)(x << 2));
  set_page(w, c, CHAINSAW_DP_Y, y);
  set_page(w, c, CHAINSAW_DP_FINE_Y, (uint16_t)(y << 2));
  set_page(w, c, CHAINSAW_DP_TURN, CHAINSAW_START_TURN);
  set_page(w, c, CHAINSAW_DP_WAY, 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META), CHAINSAW_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), CHAINSAW_START_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), CHAINSAW_ATTR);
  set_page(w, c, CHAINSAW_DP_7E, 0);
  set_page(w, c, CHAINSAW_DP_KILLER, 0);
  set_page(w, c, CHAINSAW_DP_HEALTH, CHAINSAW_HEALTH);
  set_page(w, c, CHAINSAW_DP_SAW, 0xffffu);
  set_page(w, c, CHAINSAW_DP_4A, CHAINSAW_4A);
  // The second `ASL` of the place down leaves the carry.
  set_c(c, (y & 0x4000u) != 0);
  pull16(w, c);
  ran(k, TS_CHAINSAW_MADE);
  // Back in the start: its way, and the state that wanders.
  set_page(w, c, CHAINSAW_DP_WAY, CHAINSAW_START_WAY);
  push16(w, c, (uint16_t)(CHAINSAW_SET_PC - 1));
  ran(k, TS_CHAINSAW_WAYS);
  stop_nz(c, k, CHAINSAW_WANDER_CALL_PC, CHAINSAW_START_WAY);
}

// `$81:9854`: its entry in the level's list.
void chainsaw_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_set);
  ran(k, TS_LDA_DP);
  stop_a(c, k, CHAINSAW_MARK_CALL_PC, page(w, c, CHAINSAW_DP_LIST));
}

// `$81:985A`: `JSR $9811`, which sounds it on a level with no samples of
// its own, and asks for its first pictures. The compare's carry is left.
void chainsaw_marked(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, (uint16_t)(CHAINSAW_SHOWN_RETURN));
  ran(k, TS_JSR);
  const uint16_t sounds = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, sounds, 0);
  ran(k, TS_CHAINSAW_SOUND_TEST);
  if (sounds == 0) {
    PORT_COVER(chainsaw_sounded);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, CHAINSAW_SOUND_CALL_PC, CHAINSAW_SOUND);
    return;
  }
  PORT_COVER(chainsaw_unheard);
  ran(k, TS_TAKEN);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, CHAINSAW_PICTURES_CALL_PC, CHAINSAW_FIRST_PICTURES);
}

// `$81:9820`: back from the sound.
void chainsaw_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(chainsaw_heard);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, CHAINSAW_PICTURES_CALL_PC, CHAINSAW_FIRST_PICTURES);
}

// `$81:9827`: back in the start, what can touch it and its handler.
void chainsaw_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_shown);
  pull16(w, c);
  ran(k, TS_RTS);
  wram_w16(w, (uint16_t)(page(w, c, CHAINSAW_DP_RECORD) + ACTOR_COLLIDE_ID),
           CHAINSAW_COLLIDE_ID);
  ran(k, TS_CHAINSAW_HANDLER);
  stop_ay(c, k, CHAINSAW_HANDLER_CALL_PC, CHAINSAW_HANDLER,
          CHAINSAW_HANDLER_BANK);
}

// `$81:986F`: the first sleep.
void chainsaw_handled(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(chainsaw_handled);
  set_page(w, c, 0x2c, 0);
  ran(k, TS_CHAINSAW_FIRST);
  stop_a(c, k, CHAINSAW_YIELD_PC, CHAINSAW_YIELD_TICKS);
}

// `$81:D708`: with no room it ends; with room, its weight and a record
// asked for.
void walker_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    PORT_COVER(walker_no_room);
    ran(k, TS_TAKEN);
    stop_return(c, k, WALKER_NO_ROOM_PC);
    return;
  }
  PORT_COVER(walker_entered);
  const uint16_t load = load_up(w, c, WALKER_LOAD);
  push16(w, c, WALKER_MADE_RETURN);
  ran(k, TS_WALKER_ENTER);
  stop_nz(c, k, WALKER_ALLOC_PC, load);
}

// `$81:D691`: its record, and its first pictures asked for.
void walker_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(walker_made);
  creeper_record(w, c, WALKER_DP_X, WALKER_DP_Y, WALKER_PICTURE,
                 WALKER_PICTURE_BANK);
  set_page(w, c, WALKER_DP_HEALTH, WALKER_HEALTH);
  set_page(w, c, WALKER_DP_PICTURE, 0);
  set_page(w, c, WALKER_DP_PICTURE_LEFT, 0);
  set_page(w, c, WALKER_DP_ENDED, 0);
  set_page(w, c, WALKER_DP_SCORED, 0);
  set_page(w, c, 0x7e, 0);
  ran(k, TS_WALKER_MADE);
  stop_a(c, k, WALKER_PICTURES_CALL_PC, WALKER_FIRST_PICTURES);
}

// `$81:D6E5`: its handler, the way it first walks, and the first sleep.
void walker_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(walker_shown);
  ran(k, TS_WALKER_SHOWN);
  c->a = WALKER_HANDLER;
  c->y = WALKER_HANDLER_BANK;
  set_nz16(c, WALKER_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  pull16(w, c);
  ran(k, TS_RTS);
  push16(w, c, WALKER_DRAW_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_WALKER_DRAW);
  // One of the four straight ways: up, right, down or left, doubled, and
  // two on. The second `ASL` leaves C.
  const uint16_t way =
      (uint16_t)(asl16(c, asl16(c, (uint16_t)(draw(w, c, k) & 0x0003u))) + 2);
  set_page(w, c, WALKER_DP_WAY, way);
  set_page(w, c, WALKER_DP_STATE, WALKER_STATE_WALK);
  pull16(w, c);
  ran(k, TS_WALKER_WAY);
  set_page(w, c, WALKER_DP_SCORED, 0);
  ran(k, TS_WALKER_FIRST);
  stop_a(c, k, WALKER_SLEEP_PC, WALKER_SLEEP_FRAMES);
}

// `$80:DC1E`: covered, and a tick's sleep in `$80:F354`.
void slimed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(slimed);
  // What they fire with, the walk's pace and its timer, and `$5A`.
  static const uint8_t CLEARED[] = {0x1e, 0x20, 0x54, 0x56, 0x5a};
  for (unsigned i = 0; i < sizeof CLEARED; i++) set_page(w, c, CLEARED[i], 0);
  const uint16_t cover = page(w, c, SLIMED_DP_COVER);
  const uint16_t record = page(w, c, SLIMED_DP_RECORD);
  wram_w16(w, (uint16_t)(cover + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      SLIMED_COVER_OVER));
  wram_w16(w, (uint16_t)(cover + ACTOR_META), SLIMED_COVER_PICTURE);
  wram_w16(w, (uint16_t)(cover + ACTOR_META_BANK), SLIMED_COVER_BANK);
  wram_w16(w, (uint16_t)(cover + ACTOR_X), page(w, c, SLIMED_DP_X));
  wram_w16(w, (uint16_t)(cover + ACTOR_Y),
           (uint16_t)(page(w, c, SLIMED_DP_Y) + 1));
  wram_w16(w, (uint16_t)(cover + ACTOR_Z), SLIMED_COVER_HEIGHT);
  set_page(w, c, SLIMED_DP_STATE, SLIMED_STATE);
  set_page(w, c, SLIMED_DP_ENDS_BY, SLIMED_ENDS_BY);
  set_page(w, c, SLIMED_DP_TICKS, SLIMED_TICKS);
  push16(w, c, SLIMED_REST_RETURN);
  ran(k, TS_SLIMED);
  wram_w16(w, (uint16_t)(W_PLAYER_FLAG + page(w, c, SLIMED_DP_PLAYER)), 0);
  ran(k, TS_SLIMED_REST);
  stop_a(c, k, SLIMED_YIELD_PC, 0x0001);
}

// `$80:F360`, back to the slime's `$80:DC63`: the word cleared again, and
// what the player holds put aside: the swap reads A and Y. Then the
// standing pose, which loads what it uses.
void slimed_rested(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(slimed_rested);
  const uint16_t player = page(w, c, SLIMED_DP_PLAYER);
  wram_w16(w, (uint16_t)(W_PLAYER_FLAG + player), 0);
  pull16(w, c);
  ran(k, TS_SLIMED_RESTED);
  c->a = SLIMED_WEAPON;
  c->x = player;
  c->y = SLIMED_ITEM;
  set_nz16(c, SLIMED_ITEM);
  push16(w, c, SLIMED_HANDS_RETURN);
  player_hands_swap(w, c);
  ran(k, TS_HANDS_SWAP);
  pull16(w, c);
  ran(k, TS_SLIMED_HANDS);
  stop(c, k, POSE_STAND_BEGIN_PC);
}

// The splash's bank on the record, and its pictures.
static void splash(Wram* w, PortCpu* c, ThreadStretchWork* k, int block,
                   uint32_t pc, uint16_t pictures) {
  wram_w16(w, (uint16_t)(page(w, c, LEAP_DP_RECORD) + LEAP_RECORD_PICTURE_BANK),
           LEAP_PICTURE_BANK);
  ran(k, block);
  stop_a(c, k, pc, pictures);
}

// `$80:DD79`: down in the water, and the splash asked for.
void leap_splash(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(leap_splash);
  set_page(w, c, LEAP_DP_X, page(w, c, LEAP_DP_AIM_X));
  set_page(w, c, LEAP_DP_Y, page(w, c, LEAP_DP_AIM_Y));
  splash(w, c, k, TS_LEAP_SPLASH, LEAP_SPLASH_CALL_PC, LEAP_SPLASH_PICTURES);
}

void soak_splash(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(soak_splash);
  splash(w, c, k, TS_SOAK_SPLASH, SOAK_SPLASH_CALL_PC, SOAK_SPLASH_PICTURES);
}

// The spin's picture for the way it is at, and its sleep.
static void stagger_picture(Wram* w, const Rom* rom, PortCpu* c,
                            ThreadStretchWork* k) {
  wram_w16(w, (uint16_t)(page(w, c, STAGGER_DP_RECORD) + ACTOR_META),
           rom_word(rom, STAGGER_SPIN_PICTURES + page(w, c, STAGGER_DP_WAY)));
  ran(k, TS_STAGGER_PICTURE);
  stop_a(c, k, STAGGER_SPIN_YIELD_PC, STAGGER_SPIN_TICKS);
}

// `$81:9643`: its handler, three dazes, a quarter turn back, what it was
// drawn with kept and cleared, and eight spins.
void stagger_begin(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  PORT_COVER(stagger_began);
  c->a = STAGGER_HANDLER;
  c->y = STAGGER_BANK;
  ran(k, TS_STAGGER_HANDLER);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  set_page(w, c, STAGGER_DP_DAZES, STAGGER_DAZES);
  set_page(w, c, STAGGER_DP_4A, STAGGER_DP_4A_VALUE);
  set_page(w, c, STAGGER_DP_WAY,
           (uint16_t)(page(w, c, STAGGER_DP_FACING) - 2));
  const uint16_t record = page(w, c, STAGGER_DP_RECORD);
  const uint16_t flags = wram_r16(w, (uint16_t)(record + ACTOR_FLAGS));
  set_page(w, c, STAGGER_DP_FLAGS, flags);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(flags & ~STAGGER_FLAG_CLEARED));
  set_page(w, c, STAGGER_DP_SPINS, STAGGER_SPINS);
  ran(k, TS_STAGGER_BEGIN);
  stagger_picture(w, rom, c, k);
}

// `$81:9680`: a spin on, or with none left its flags back, dazed, and its
// pictures.
void stagger_spin(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, STAGGER_DP_WAY,
           (uint16_t)((page(w, c, STAGGER_DP_WAY) + 2) & 0x000eu));
  const uint16_t left = (uint16_t)(page(w, c, STAGGER_DP_SPINS) - 1);
  set_page(w, c, STAGGER_DP_SPINS, left);
  ran(k, TS_STAGGER_TURN);
  if (left != 0) {
    PORT_COVER(stagger_spun);
    ran(k, TS_TAKEN);
    stagger_picture(w, rom, c, k);
    return;
  }
  PORT_COVER(stagger_spun_out);
  const uint16_t record = page(w, c, STAGGER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), page(w, c, STAGGER_DP_FLAGS));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), STAGGER_COLLIDE_DAZED);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK),
           STAGGER_PICTURE_BANK_DAZED);
  ran(k, TS_STAGGER_SHOWN);
  stop_a(c, k, STAGGER_SHOWN_CALL_PC, STAGGER_SHOWN_LIST);
}

// `$81:96A7`.
void stagger_dazed(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, STAGGER_DP_STATE, STAGGER_RESUME);
  ran(k, TS_STAGGER_DAZED);
  stop_a(c, k, STAGGER_DAZE_CALL_PC, STAGGER_DAZE_LIST);
}

// `$81:96B3`: dazed again, or its last pictures.
void stagger_daze(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t left = (uint16_t)(page(w, c, STAGGER_DP_DAZES) - 1);
  set_page(w, c, STAGGER_DP_DAZES, left);
  ran(k, TS_STAGGER_DAZE);
  if (!(left & 0x8000u)) {
    PORT_COVER(stagger_dazed_again);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, STAGGER_DAZE_CALL_PC, STAGGER_DAZE_LIST);
    return;
  }
  PORT_COVER(stagger_dazed_last);
  ran(k, TS_STAGGER_LAST);
  stop_a(c, k, STAGGER_LAST_CALL_PC, STAGGER_LAST_LIST);
}

// `$81:96BE`: its own pictures, id and handler back, and to the setter at
// `$81:9215`, whose `RTS` goes to whatever called the stagger: the
// handler's registers go on.
void stagger_over(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(stagger_over);
  const uint16_t record = page(w, c, STAGGER_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK),
           STAGGER_OWN_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_META), STAGGER_OWN_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), STAGGER_COLLIDE_OWN);
  set_page(w, c, STAGGER_DP_4A, STAGGER_DP_4A_VALUE);
  c->a = STAGGER_OWN_HANDLER;
  c->y = STAGGER_BANK;
  ran(k, TS_STAGGER_OVER);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  ran(k, TS_STAGGER_BACK);
  stop_with(c, k, STAGGER_BACK_PC, TS_READS_AXY);
}

// --- a locked door's buzz ----------------------------------------------------

// `$82:DEFB`: one buzzing already, and this one ends, its `RTL` with A that
// word. The word is read through the data bank, which shows low WRAM.
void door_buzz(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t buzzing = wram_r16(w, W_DOOR_BUZZING);
  ran(k, TS_DOOR_ASK);
  if (buzzing != 0) {
    PORT_COVER(door_buzzing_already);
    ran(k, TS_TAKEN);
    c->a = buzzing;
    set_nz16(c, buzzing);
    stop_return(c, k, DOOR_END_PC);
    return;
  }
  PORT_COVER(door_buzz_begun);
  wram_w16(w, W_DOOR_BUZZING, (uint16_t)(buzzing + 1));
  ran(k, TS_DOOR_BUZZ);
  stop_a(c, k, DOOR_BUZZ_SOUND_PC, DOOR_BUZZ_SFX);
}

// `$82:DF1F`.
void door_buzzed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_DOOR_BUZZING, 0);
  ran(k, TS_DOOR_DONE);
  stop_return(c, k, DOOR_END_PC);
}

// --- a slime's start ---------------------------------------------------------

// `$81:CCCF`: its weight, and `slime_begin`, which asks for a record.
void slime_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, SLIME_LOAD);
  ran(k, TS_SLIME_ENTER);
  stop_nz(c, k, SLIME_BEGIN_CALL_PC, load);
}

// `$81:CCAC`: its handler, and back from `slime_begin` to the draw.
void slime_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  c->a = SLIME_HANDLER;
  c->y = SLIME_HANDLER_BANK;
  ran(k, TS_SLIME_HANDLER);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  pull16(w, c);
  ran(k, TS_RTS);
  push16(w, c, SLIME_WAY_RETURN);
  ran(k, TS_JSR);
  stop(c, k, SLIME_DRAW_PC);
}

// `$81:C9E8`: the draw in A becomes a way, and the thread's first sleep.
void slime_way(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t way = (uint16_t)((c->a & 0x0003u) * 4 + 2);
  set_page(w, c, SLIME_DP_WAY, way);
  set_c(c, false);  // the `ASL`s' carry
  set_page(w, c, SLIME_DP_STATE, SLIME_STATE_FIRST);
  ran(k, TS_SLIME_WAY);
  pull16(w, c);
  ran(k, TS_RTS);
  set_page(w, c, SLIME_DP_22, 0);
  ran(k, TS_SLIME_FIRST);
  stop_a(c, k, SLIME_FIRST_YIELD_PC, SLIME_YIELD_TICKS);
}

// `$82:DE08`: a frame of the two words stepping, and a `WAI`; at the last,
// its words shown, `$80:C219`, which reads A and X. The table is in bank
// $7E. The compare's flags are left.
void bystander_step(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  wram_w16(w, W_BYSTANDER_GROWS,
           (uint16_t)(wram_r16(w, W_BYSTANDER_GROWS) + 2));
  const uint16_t shrinks = (uint16_t)(wram_r16(w, W_BYSTANDER_SHRINKS) - 1);
  wram_w16(w, W_BYSTANDER_SHRINKS, shrinks);
  cmp16(c, shrinks, BYSTANDER_SHRUNK);
  ran(k, TS_BYSTANDER_STEP);
  if (shrinks != BYSTANDER_SHRUNK) {
    PORT_COVER(bystander_stepped);
    ran(k, TS_TAKEN);
    stop(c, k, BYSTANDER_WAIT_PC);
    return;
  }
  PORT_COVER(bystander_stepped_last);
  const uint16_t at = asl16(c, page(w, c, BYSTANDER_DP_KIND));
  ran(k, TS_BYSTANDER_SAY);
  c->x = rom_word(rom, BYSTANDER_WORDS + at);
  c->a = BYSTANDER_WORDS_BANK;
  set_nz16(c, BYSTANDER_WORDS_BANK);
  stop_with(c, k, BYSTANDER_SAY_PC, TS_READS_A | TS_READS_X);
}

// `$82:DDA7`, with a player in the box: too soon after the last time, its
// `RTS` with A how long; otherwise the time kept, the players' flags
// cleared, and a sleep.
void bystander_meets(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  // `LDA $7E6DB0 : SEC : SBC $0020 : BPL : EOR #$FFFF : INC`.
  set_c(c, true);
  uint16_t since =
      sbc16(c, wram_r16(w, W_BYSTANDER_MET_AT), wram_r16(w, W_FRAME_COUNT));
  ran(k, TS_BYSTANDER_MEETS);
  if (since & 0x8000u) {
    since = (uint16_t)((since ^ 0xffffu) + 1);
    ran(k, TS_BYSTANDER_NEGATED);
  } else {
    ran(k, TS_TAKEN);
  }
  cmp16(c, since, BYSTANDER_MEET_GAP);
  ran(k, TS_BYSTANDER_GAP);
  if (since < BYSTANDER_MEET_GAP) {
    PORT_COVER(bystander_too_soon);
    c->a = since;
    stop_return(c, k, BYSTANDER_TOO_SOON_PC);
    return;
  }
  PORT_COVER(bystander_meets);
  ran(k, TS_TAKEN);
  wram_w16(w, W_BYSTANDER_MET_AT, wram_r16(w, W_FRAME_COUNT));
  wram_w16(w, W_PLAYER_FLAG, 0);
  wram_w16(w, W_PLAYER_FLAG + 2, 0);
  ran(k, TS_BYSTANDER_KEPT);
  stop_a(c, k, BYSTANDER_MEETS_SLEEP_PC, BYSTANDER_MEETS_TICKS);
}

// `$82:DDCF` and `$82:DDD6`: each player's side of the panel, whose `BNE`
// reads only the Z of the `LDX`.
void bystander_hushed(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BYSTANDER_LDX);
  stop_nz(c, k, BYSTANDER_HUSH_CALL_PC, 0x0000);
}

void bystander_hushed_2(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BYSTANDER_LDX);
  stop_nz(c, k, BYSTANDER_HUSH_2_CALL_PC, 0x0002);
}

// `$82:DE31`: the pads kept, and the other of its two pictures. Then
// `$80:BD1F`, with A the picture, X the record and Y the offset.
static void bystander_flips(Wram* w, const Rom* rom, PortCpu* c,
                            ThreadStretchWork* k) {
  set_page(w, c, BYSTANDER_DP_PADS, wram_r16(w, W_JOY_RAW));
  set_page(w, c, BYSTANDER_DP_PADS + 2, wram_r16(w, W_JOY_RAW + 2));
  const uint16_t flip = page(w, c, BYSTANDER_DP_FLIP) ^ 0x0001u;
  set_page(w, c, BYSTANDER_DP_FLIP, flip);
  const uint16_t at = asl16(c, flip);
  const uint16_t record = page(w, c, BYSTANDER_DP_SLOT);
  const uint16_t picture = bus_r16(
      w, rom, (uint32_t)c->db << 16 |
                  (uint16_t)(page(w, c, BYSTANDER_DP_PICTURE) + at));
  wram_w16(w, (uint16_t)(record + ACTOR_META), picture);
  ran(k, TS_BYSTANDER_FLIP);
  c->y = at;
  c->x = record;
  c->a = picture;
  set_nz16(c, picture);
  stop_with(c, k, BYSTANDER_FLIP_CALL_PC, TS_READS_AXY);
}

// `$82:DE2F`, its words up: the first picture of the two next.
void bystander_said(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  set_page(w, c, BYSTANDER_DP_FLIP, 0);
  ran(k, TS_BYSTANDER_SAID);
  bystander_flips(w, rom, c, k);
}

// `$82:DEF7`, after a `WAI`: one frame fewer, and another `WAI`, which
// counts A down; or the `RTL`.
void wait_frames(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  const uint16_t left = (uint16_t)(c->a - 1);
  ran(k, TS_WAIT_FRAMES);
  if (left != 0) {
    PORT_COVER(wait_frames_more);
    ran(k, TS_TAKEN);
    stop_a(c, k, WAIT_FRAMES_WAI_PC, left);
    return;
  }
  PORT_COVER(wait_frames_done);
  c->a = left;
  set_nz16(c, left);
  stop_return(c, k, WAIT_FRAMES_RTL_PC);
}

// `$82:DE56`, ten frames on: neither pad changed, and the pictures go on;
// or one did, and its first picture is put back, and `$80:C2F7` with A the
// picture, X nought and Y the record.
void bystander_looked(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  const uint16_t first = wram_r16(w, W_JOY_RAW);
  cmp16(c, first, page(w, c, BYSTANDER_DP_PADS));
  ran(k, TS_BYSTANDER_LOOKED);
  if (first == page(w, c, BYSTANDER_DP_PADS)) {
    const uint16_t second = wram_r16(w, W_JOY_RAW + 2);
    cmp16(c, second, page(w, c, BYSTANDER_DP_PADS + 2));
    ran(k, TS_BYSTANDER_LOOKED_B);
    if (second == page(w, c, BYSTANDER_DP_PADS + 2)) {
      PORT_COVER(bystander_watched);
      ran(k, TS_TAKEN);
      bystander_flips(w, rom, c, k);
      return;
    }
  } else {
    ran(k, TS_TAKEN);
  }
  PORT_COVER(bystander_left_be);
  const uint16_t record = page(w, c, BYSTANDER_DP_SLOT);
  const uint16_t picture =
      bus_r16(w, rom, (uint32_t)c->db << 16 | page(w, c, BYSTANDER_DP_PICTURE));
  wram_w16(w, (uint16_t)(record + ACTOR_META), picture);
  ran(k, TS_BYSTANDER_DONE);
  c->y = record;
  c->x = 0;
  c->a = picture;
  set_nz16(c, picture);
  stop_with(c, k, BYSTANDER_DONE_CALL_PC, TS_READS_AXY);
}

// `$82:DD64`, back from what it showed: five ticks, or its end.
void bystander_back(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  const uint16_t end = page(w, c, BYSTANDER_DP_END);
  ran(k, TS_BYSTANDER_BACK);
  if (end == 0) {
    PORT_COVER(bystander_back_slept);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, BYSTANDER_YIELD_PC, BYSTANDER_YIELD_TICKS);
    return;
  }
  PORT_COVER(bystander_back_ended);
  ran(k, TS_BYSTANDER_END);
  stop_a(c, k, BYSTANDER_END_PC, page(w, c, BYSTANDER_DP_SLOT));
}

// --- the vampire's states that sleep -----------------------------------------

// The loop, from a state's `RTS`: the sleep, or with `$2E` set its end,
// which loads what it uses.
static void vampire_return(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  pull16(w, c);
  const uint16_t ended = page(w, c, VAMPIRE_DP_ENDED);
  ran(k, TS_VAMPIRE_TAIL);
  if (ended != 0) {
    PORT_COVER(vampire_loop_ended);
    stop_nz(c, k, VAMPIRE_FRAME_ENDED_PC, ended);
    return;
  }
  PORT_COVER(vampire_loop_slept);
  ran(k, TS_TAKEN);
  ran(k, TS_VAMPIRE_SLEEP);
  stop_a(c, k, VAMPIRE_FRAME_SLEEP_PC, page(w, c, VAMPIRE_DP_SLEEP));
}

// `$82:EB5E` and `$82:EB74`: the next state.
static void vampire_set(Wram* w, PortCpu* c, uint16_t state,
                        ThreadStretchWork* k) {
  set_page(w, c, VAMPIRE_DP_STATE, state);
  ran(k, TS_VAMPIRE_SET);
}

// Its record drawn, `LDY $08 : LDA $0000,Y : ORA #$8000 : STA $0000,Y`.
static void vampire_show(Wram* w, PortCpu* c) {
  const uint16_t record = page(w, c, VAMPIRE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
}

// `$82:EA35`: landed from the swoop. Sound `$27`, where the sample set is
// the one with it, and the pictures of landing. The compare's carry is
// left.
void vampire_land(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t samples = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, samples, VAMPIRE_LAND_SOUNDS);
  ran(k, TS_VAMPIRE_LAND_ASK);
  if (samples == VAMPIRE_LAND_SOUNDS) {
    PORT_COVER(vampire_land_heard);
    ran(k, TS_VAMPIRE_LAND_SOUND);
    stop_a(c, k, VAMPIRE_LAND_SFX_CALL_PC, VAMPIRE_LAND_SFX);
    return;
  }
  PORT_COVER(vampire_land_unheard);
  ran(k, TS_TAKEN);
  vampire_land_sounded(w, rom, c, k);
}

// `$82:EA44`.
void vampire_land_sounded(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_VAMPIRE_LAND_PICTURES);
  stop_a(c, k, VAMPIRE_LAND_PICTURES_CALL_PC, VAMPIRE_LAND_PICTURES);
}

// `$82:EA4B`: its health, and things that touch it told to its handler
// again. Then a draw, which reads only the carry.
void vampire_landed(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, VAMPIRE_DP_HURT, VAMPIRE_LANDED_HEALTH);
  ran(k, TS_VAMPIRE_LANDED);
  c->a = VAMPIRE_HANDLER;
  c->y = VAMPIRE_HANDLER_BANK;
  set_nz16(c, VAMPIRE_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  stop(c, k, VAMPIRE_LAND_DRAW_PC);
}

// `$82:EDFD`: it fires, drawn, from the next frame.
static void vampire_go_fire(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, VAMPIRE_DP_STATE, VAMPIRE_STATE_FIRE);
  vampire_show(w, c);
  ran(k, TS_VAMPIRE_GO_FIRE);
  vampire_return(w, c, k);
}

// `$82:EA5E`: the draw says whether it hides or darts after firing.
void vampire_land_way(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, VAMPIRE_DP_AFTER, (uint16_t)(c->a & VAMPIRE_AFTER_DART));
  ran(k, TS_VAMPIRE_LAND_WAY);
  vampire_go_fire(w, c, k);
}

// `$82:EE29`: a tracker from where it is, sent the way `$22` says.
static void vampire_spawn(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, VAMPIRE_DP_SPAWN_X, page(w, c, VAMPIRE_DP_X));
  set_page(w, c, VAMPIRE_DP_SPAWN_Y, page(w, c, VAMPIRE_DP_Y));
  set_page(w, c, VAMPIRE_DP_SPAWN_WAY, page(w, c, VAMPIRE_DP_TRACKER_WAY));
  ran(k, TS_VAMPIRE_SPAWN);
  stop_ay(c, k, VAMPIRE_SPAWN_CALL_PC, VAMPIRE_TRACKER_THREAD, VAMPIRE_BANK);
}

// `$82:EE1B`: its firing pictures played, as many trackers as its strength
// leaves room for, the first the way it faces. The last `LSR` leaves C.
void vampire_fired(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_c(c, true);
  uint16_t n = sbc16(c, VAMPIRE_TRACKERS_FROM, page(w, c, VAMPIRE_DP_STRENGTH));
  for (int i = 0; i < 5; i++) {  // the `LSR`s
    set_c(c, (n & 1) != 0);
    n = (uint16_t)(n >> 1);
  }
  set_page(w, c, VAMPIRE_DP_TRACKERS, (uint16_t)(n + 1));
  ran(k, TS_VAMPIRE_FIRED);
  vampire_spawn(w, c, k);
}

// `$82:EE3F`: three ticks' sleep before the next, or after the last its
// last pictures.
void vampire_spawned(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  const uint16_t left = (uint16_t)(page(w, c, VAMPIRE_DP_TRACKERS) - 1);
  set_page(w, c, VAMPIRE_DP_TRACKERS, left);
  ran(k, TS_VAMPIRE_SPAWNED);
  if (left != 0) {
    PORT_COVER(vampire_spawns_more);
    ran(k, TS_VAMPIRE_PAUSE);
    stop_a(c, k, VAMPIRE_SPAWN_SLEEP_PC, VAMPIRE_SPAWN_TICKS);
    return;
  }
  PORT_COVER(vampire_spawned_all);
  ran(k, TS_TAKEN);
  const uint16_t at = asl16(c, page(w, c, VAMPIRE_DP_WAY));
  ran(k, TS_VAMPIRE_LAST);
  stop_a(c, k, VAMPIRE_FIRED_CALL_PC, rom_word(rom, VAMPIRE_FIRED_PICTURES + at));
}

// `$82:EE4A`: the next tracker a way round from the last, and from the
// first way to the eighth.
void vampire_spawn_again(Wram* w, const Rom* rom, PortCpu* c,
                         ThreadStretchWork* k) {
  (void)rom;
  const uint16_t way = (uint16_t)(page(w, c, VAMPIRE_DP_TRACKER_WAY) - 2);
  set_page(w, c, VAMPIRE_DP_TRACKER_WAY, way);
  ran(k, TS_VAMPIRE_AGAIN);
  if (way != 0) {
    PORT_COVER(vampire_way_on);
    ran(k, TS_TAKEN);
  } else {
    PORT_COVER(vampire_way_wrapped);
    set_page(w, c, VAMPIRE_DP_TRACKER_WAY, (VAMPIRE_WAYS - 1) * 2);
    ran(k, TS_VAMPIRE_WRAP);
  }
  vampire_spawn(w, c, k);
}

// `$82:EE62`: after firing, by `$36`, through `$82:E7AF`.
void vampire_next(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t after = page(w, c, VAMPIRE_DP_AFTER);
  ran(k, TS_VAMPIRE_NEXT);
  switch (after) {
    case VAMPIRE_AFTER_HIDE:
      PORT_COVER(vampire_next_hides);
      vampire_set(w, c, VAMPIRE_STATE_WATCH_B, k);
      break;
    case VAMPIRE_AFTER_FIRE:
      PORT_COVER(vampire_next_fires);
      vampire_set(w, c, VAMPIRE_STATE_WATCH, k);
      break;
    default:
      PORT_COVER(vampire_next_darts);
      set_page(w, c, VAMPIRE_DP_STATE, VAMPIRE_STATE_HOLD);
      vampire_show(w, c);
      ran(k, TS_VAMPIRE_SET_HOLD);
      break;
  }
  vampire_return(w, c, k);
}

// `$82:EBA3`: its going played, it is not drawn, its record is put at the
// corner of the level, and it keeps where whoever it watched was.
void vampire_hidden(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, VAMPIRE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) &
                      ~ACTOR_DRAW));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), VAMPIRE_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_X), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), 0);
  const uint16_t target = page(w, c, VAMPIRE_DP_TARGET);
  set_page(w, c, VAMPIRE_DP_AHEAD_X, wram_r16(w, (uint16_t)(target + ACTOR_X)));
  set_page(w, c, VAMPIRE_DP_AHEAD_Y, wram_r16(w, (uint16_t)(target + ACTOR_Y)));
  set_page(w, c, VAMPIRE_DP_STATE, VAMPIRE_STATE_PLACE);
  ran(k, TS_VAMPIRE_HIDDEN);
  vampire_return(w, c, k);
}

// `$82:EC61`: back, so things that touch it are told to its handler again.
// It watches.
void vampire_back(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, VAMPIRE_DP_RECORD) + ACTOR_COLLIDE_ID),
           VAMPIRE_COLLIDE_ID);
  ran(k, TS_VAMPIRE_BACK);
  c->a = VAMPIRE_HANDLER;
  c->y = VAMPIRE_HANDLER_BANK;
  set_nz16(c, VAMPIRE_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  ran(k, TS_VAMPIRE_BACK_ON);
  vampire_set(w, c, VAMPIRE_STATE_WATCH, k);
  vampire_return(w, c, k);
}

// --- the vampire's start --------------------------------------------------------

// `$82:EF36`: its place in the level's list, to be marked gone.
void vampire_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(vampire_entered);
  ran(k, TS_LDA_DP);
  stop_a(c, k, VAMPIRE_GONE_CALL_PC, page(w, c, VAMPIRE_DP_GONE));
}

// `$82:EF3C`: its weight, and `JSR $EF8B` to its record.
void vampire_gone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, VAMPIRE_LOAD);
  push16(w, c, VAMPIRE_MADE_RETURN);
  ran(k, TS_VAMPIRE_LOAD);
  stop_nz(c, k, VAMPIRE_ALLOC_PC, load);
}

// `$82:E827`, then the `RTS` of the start's `JSR` and the first sleep: it
// comes at whoever is nearest, from the next frame.
static void vampire_started(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, VAMPIRE_DP_SLEEP, 1);
  set_page(w, c, VAMPIRE_DP_STATE, VAMPIRE_STATE_CHASE);
  set_page(w, c, VAMPIRE_DP_FRAMES, VAMPIRE_FLAP_FRAMES);
  set_page(w, c, VAMPIRE_DP_PICTURE,
           (uint16_t)(page(w, c, VAMPIRE_DP_PICTURE) & 0x0001u));
  const uint16_t record = page(w, c, VAMPIRE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_PRIORITY_TOP));
  ran(k, TS_VAMPIRE_RESET);
  // No handler: `LDA #$0000 : TAY`.
  c->a = 0;
  c->y = 0;
  set_nz16(c, 0);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  ran(k, TS_VAMPIRE_ALIVE);
  ran(k, TS_TAKEN);
  pull16(w, c);
  ran(k, TS_RTS);
  ran(k, TS_VAMPIRE_SLEEP);
  stop_a(c, k, VAMPIRE_FRAME_SLEEP_PC, page(w, c, VAMPIRE_DP_SLEEP));
}

// `$82:EF8F`: its record, at the place it was begun at, with its picture
// and its id, drawn; its first turn and its strength; and with the sample
// set that has it, its sound. The compare's carry is left.
void vampire_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  set_page(w, c, VAMPIRE_DP_RECORD, record);
  const uint16_t x = page(w, c, VAMPIRE_DP_SPAWN_X);
  set_page(w, c, VAMPIRE_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, VAMPIRE_DP_SPAWN_Y);
  set_page(w, c, VAMPIRE_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), VAMPIRE_START_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), VAMPIRE_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), VAMPIRE_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), VAMPIRE_START_ATTR);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  set_page(w, c, VAMPIRE_DP_TURN, VAMPIRE_START_TURN);
  set_page(w, c, VAMPIRE_DP_STRENGTH, VAMPIRE_START_STRENGTH);
  set_page(w, c, VAMPIRE_DP_ENDED, 0);
  set_page(w, c, VAMPIRE_DP_HIT_ID, 0);
  set_page(w, c, VAMPIRE_DP_FREEZE_HITS, 0);
  set_page(w, c, VAMPIRE_DP_AFTER, 0);
  const uint16_t samples = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, samples, VAMPIRE_LAND_SOUNDS);
  ran(k, TS_VAMPIRE_MADE);
  if (samples == VAMPIRE_LAND_SOUNDS) {
    PORT_COVER(vampire_start_heard);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, VAMPIRE_START_SFX_CALL_PC, VAMPIRE_START_SFX);
    return;
  }
  PORT_COVER(vampire_start_unheard);
  ran(k, TS_TAKEN);
  vampire_sounded(w, rom, c, k);
}

// `$82:EFED`: `JMP $E827`.
void vampire_sounded(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_VAMPIRE_START);
  vampire_started(w, c, k);
}

// --- a creature bubbled ------------------------------------------------------

// What it was keeps on the stack: its handler, a byte of bank and a word,
// and its picture, bank and id. Then the bubble's look, and its handler.
void bubbled(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(bubbled);
  const uint16_t record = page(w, c, WEED_DP_RECORD);
  const uint16_t thread = wram_r16(w, W_SCHED_CUR_TASK);
  // `SEP #$20 : PHA : REP #$20`: the bank a byte.
  push8(w, c, (uint8_t)wram_r16(w, (uint16_t)(W_THREAD_HANDLER_BANK + thread)));
  push16(w, c, wram_r16(w, (uint16_t)(W_THREAD_HANDLER + thread)));
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_META)));
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_META_BANK)));
  push16(w, c, wram_r16(w, (uint16_t)(record + ACTOR_COLLIDE_ID)));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), BUBBLED_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), BUBBLED_PICTURE_BANK);
  ran(k, TS_BUBBLED);
  stop_ay(c, k, BUBBLED_HANDLER_CALL_PC, BUBBLED_HANDLER, BUBBLED_BANK);
}

// Its id, bank and picture back, and its handler by `JML`: the handler's
// bank comes back a byte, into an 8-bit Y.
void bubble_over(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(bubble_over);
  const uint16_t record = page(w, c, WEED_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), pull16(w, c));
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), pull16(w, c));
  wram_w16(w, (uint16_t)(record + ACTOR_META), pull16(w, c));
  c->a = pull16(w, c);
  c->y = pull8(w, c);
  set_nz8(c, (uint8_t)c->y);
  ran(k, TS_BUBBLE_OVER);
  stop_with(c, k, BUBBLE_OVER_JML_PC, TS_READS_A | TS_READS_Y);
}

// --- the starts of records 36's and 48's things -------------------------------

// `$82:F25D`: its weight, and `JSR $F2EC` to its record.
void breakable_enter(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(breakable_entered);
  const uint16_t load = load_up(w, c, BREAKABLE_LOAD);
  push16(w, c, BREAKABLE_MADE_RETURN);
  ran(k, TS_BREAKABLE_ENTER);
  stop_nz(c, k, BREAKABLE_ALLOC_PC, load);
}

// `$82:F2F0`: its record, where it was begun, drawn and touchable, its first
// picture for two ticks; back from the `JSR`, five hits to take, and to its
// handler. The record keeps the word at `$0008`, whatever that is to it.
void breakable_made(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  set_page(w, c, HITS_WAIT_DP_RECORD, record);
  const uint16_t x = page(w, c, 0x00);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  set_page(w, c, BREAKABLE_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, 0x02);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  set_page(w, c, BREAKABLE_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), BREAKABLE_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), BREAKABLE_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), BREAKABLE_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  set_page(w, c, HITS_WAIT_DP_PICTURE, 0);
  set_page(w, c, HITS_WAIT_DP_HIT_BY, 0);
  set_page(w, c, HITS_WAIT_DP_LEFT, BREAKABLE_TICKS);
  ran(k, TS_BREAKABLE_MADE);
  pull16(w, c);
  set_page(w, c, HITS_WAIT_DP_HITS, BREAKABLE_HITS);
  ran(k, TS_BREAKABLE_HANDLER);
  stop_ay(c, k, BREAKABLE_HANDLER_CALL_PC, BREAKABLE_HANDLER, BREAKABLE_BANK);
}

// `$82:F2CA`: taken away or broken, its weight given back, and its record
// to be freed.
void breakable_gone(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(breakable_ended);
  weight_back(w, c, k, BREAKABLE_LOAD, HITS_WAIT_DP_RECORD,
              TS_BREAKABLE_ENDED, BREAKABLE_FREE_PC);
}

// `$82:F2C2`: broken. A place in the level's list is marked gone; with
// none, straight to its end.
void breakable_broken(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  const uint16_t mark = page(w, c, BREAKABLE_DP_MARK);
  ran(k, TS_BREAKABLE_BROKEN);
  if (mark != 0) {
    PORT_COVER(breakable_marked);
    stop_a(c, k, BREAKABLE_MARK_CALL_PC, mark);
    return;
  }
  PORT_COVER(breakable_unmarked);
  ran(k, TS_TAKEN);
  breakable_gone(w, rom, c, k);
}

// `$81:A455`: its weight and its count, and `JSR $A410` to `record_begin`.
void frankenstein_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(frankenstein_entered);
  load_up(w, c, FRANKENSTEIN_LOAD);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_LEFT, FRANKENSTEIN_COUNT);
  push16(w, c, FRANKENSTEIN_BEGUN_RETURN);
  ran(k, TS_FRANKENSTEIN_ENTER);
  stop_nz(c, k, FRANKENSTEIN_BEGIN_CALL_PC, FRANKENSTEIN_COUNT);
}

// `$81:A414`: its record's picture, drawn over everything and touchable, its
// place kept, and the rest of its page cleared, `$81:A191` too; back from the
// `JSR`, and to its handler.
void frankenstein_begun(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, FRANKENSTEIN_WAIT_DP_PICTURE, 0);
  const uint16_t record = page(w, c, FRANKENSTEIN_WAIT_DP_RECORD);
  const uint16_t x = page(w, c, 0x00);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  const uint16_t y = page(w, c, 0x02);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_META), FRANKENSTEIN_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), FRANKENSTEIN_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      FRANKENSTEIN_FLAGS));
  wram_w16(w, (uint16_t)(record + ACTOR_ATTR), FRANKENSTEIN_ATTR);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_LEFT, 0);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_PICTURE, 0);
  set_page(w, c, 0x12, 0);
  set_page(w, c, 0x7e, 0);
  set_page(w, c, FRANKENSTEIN_WAIT_DP_GONE, 0);
  ran(k, TS_FRANKENSTEIN_BEGUN);
  // `$81:A191`.
  set_page(w, c, 0x2e, 0xffff);
  set_page(w, c, 0x36, 0xffff);
  set_page(w, c, 0x3e, 0xffff);
  set_page(w, c, 0x46, 0xffff);
  set_page(w, c, 0x2c, 0);
  ran(k, TS_FRANKENSTEIN_CLEARS);
  ran(k, TS_RTS);
  pull16(w, c);
  ran(k, TS_FRANKENSTEIN_HANDLER);
  stop_ay(c, k, FRANKENSTEIN_HANDLER_CALL_PC, FRANKENSTEIN_HANDLER,
          FRANKENSTEIN_BANK);
}

// --- the decoy's start ---------------------------------------------------------

// `$81:F159`: its weight, and `JSR $F200` to its record.
void decoy_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(decoy_entered);
  const uint16_t load = load_up(w, c, DECOY_LOAD);
  push16(w, c, DECOY_MADE_RETURN);
  ran(k, TS_DECOY_ENTER);
  stop_nz(c, k, DECOY_ALLOC_PC, load);
}

// `$81:F204`: one more out, its record where it was begun, drawn, its
// pictures from the first, a hundred turns, and its first pictures played.
void decoy_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  set_page(w, c, DECOY_DP_RECORD, record);
  set_page(w, c, DECOY_DP_SPRITE, record);
  wram_w16(w, W_DECOYS_OUT, (uint16_t)(wram_r16(w, W_DECOYS_OUT) + 1));
  set_c(c, false);
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, DECOY_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, DECOY_DP_Y));
  wram_w16(w, (uint16_t)(record + ACTOR_META), DECOY_START_PICTURE);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), DECOY_START_PICTURE_BANK);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD), wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), DECOY_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      ACTOR_DRAW));
  set_page(w, c, DECOY_DP_PICTURE, 0);
  set_page(w, c, DECOY_DP_HIT, 0);
  set_page(w, c, DECOY_DP_40, 0x0040);
  set_page(w, c, DECOY_DP_TURNS_LEFT, DECOY_TURNS);
  ran(k, TS_DECOY_MADE);
  stop_a(c, k, DECOY_PICTURES_CALL_PC, DECOY_START_PICTURES);
}

// `$81:F166`, back from its start: its first sleep.
void decoy_first(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, DECOY_FIRST_SLEEP_PC, DECOY_FIRST_TICKS);
}

// --- a tracker's start and end, and the vampire's puff -----------------------

// `$82:F03E`: its weight, and `tracker_begin`, which asks for a record.
void tracker_enter(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, TRACKER_LOAD);
  ran(k, TS_TRACKER_ENTER);
  stop_nz(c, k, TRACKER_BEGIN_CALL_PC, load);
}

// `$82:F04B`: the record `tracker_begin` made, and a tick's sleep.
void tracker_begun(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, TRACKER_DP_RECORD, c->a);
  ran(k, TS_TRACKER_BEGUN);
  stop_a(c, k, TRACKER_SLEEP_PC, 0x0001);
}

// `$82:F05E`: its loop over, its last pictures.
void tracker_ended(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, TRACKER_DP_RECORD) + ACTOR_META_BANK),
           TRACKER_END_PICTURE_BANK);
  ran(k, TS_TRACKER_ENDED);
  stop_a(c, k, TRACKER_END_CALL_PC, TRACKER_END_PICTURES);
}

// `$82:F1E6`: its weight, and a record asked for.
void puff_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, PUFF_LOAD);
  ran(k, TS_PUFF_ENTER);
  stop_nz(c, k, PUFF_ALLOC_CALL_PC, load);
}

// The record in A, at the place it was asked for, with its picture and its
// flags: a puff's, and a piece's.
static void puff_record(Wram* w, PortCpu* c, uint16_t picture, uint16_t bank,
                        uint16_t flags) {
  const uint16_t record = c->a;
  set_page(w, c, PUFF_DP_RECORD, record);
  wram_w16(w, (uint16_t)(record + ACTOR_X), page(w, c, PUFF_DP_X));
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), page(w, c, PUFF_DP_Y));
  wram_w16(w, (uint16_t)(record + ACTOR_META), picture);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), bank);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) | flags));
}

// `$82:F1F4`: the record in A, at the place it was asked for, drawn.
void puff_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  puff_record(w, c, PUFF_PICTURE, PUFF_PICTURE_BANK, ACTOR_DRAW);
  ran(k, TS_PUFF_MADE);
  stop_a(c, k, PUFF_PICTURES_CALL_PC, PUFF_PICTURES);
}

// `$83:B1DD`: a piece of the Snakeoid: its weight, and a record asked for.
void piece_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, PIECE_LOAD);
  ran(k, TS_PIECE_ENTER);
  stop_nz(c, k, PIECE_ALLOC_CALL_PC, load);
}

// --- the potions' pieces -------------------------------------------------------

// --- the wanderer ----------------------------------------------------------

// `$80:DB42`: its record's `$0E` cleared, and its handler.
void wander_begin(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(wander_begun);
  wram_w16(w, (uint16_t)(page(w, c, POSE_DP_RECORD) + 0x0e), 0);
  ran(k, TS_WANDER_BEGIN);
  stop_ay(c, k, WANDER_HANDLER_CALL_PC, WANDER_HANDLER, WANDER_HANDLER_BANK);
}

// `$80:DB5E`, drunk: state 8, its frames and its end. Then a tick's rest,
// which loads what it uses.
void wander_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, POSE_DP_RECORD) + 0x0e), WANDER_RECORD_0E);
  set_page(w, c, GHOST_DP_STATE, WANDER_STATE);
  set_page(w, c, GHOST_DP_FRAMES_LEFT, WANDER_FRAMES);
  set_page(w, c, WANDER_DP_76, WANDER_76);
  set_page(w, c, GHOST_DP_ENDS_BY, WANDER_ENDS_BY);
  ran(k, TS_WANDER_HEARD);
  stop_nz(c, k, WANDER_REST_CALL_PC, WANDER_ENDS_BY);
}

// `$80:DB7D`: nothing held, and the flashing, `$80:F2C7`, which reads all
// three.
void wander_rested(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, GHOST_DP_FIRE_A, 0);
  set_page(w, c, GHOST_DP_FIRE_B, 0);
  ran(k, TS_WANDER_RESTED);
  stop_axy(c, k, WANDER_FLASH_CALL_PC, WANDER_FLASH_WORD, WANDER_FLASH_TICKS,
           WANDER_FLASH_TIMES);
}

// `$80:DB8D`: what it holds, and the swap's `JMP`, which reads A and Y.
void wander_flashed(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_WANDER_FLASHED);
  stop_ay(c, k, WANDER_SWAP_PC, WANDER_HELD_WEAPON, WANDER_HELD_ITEM);
}

// `$80:D3DC`: the timer, and the 1500 frames. The state's `RTS` goes back
// to the pose loop with A the frames as they were read, and X and Y as the
// state left them; at the last frame, `JMP $DBDA`.
static void wander_count(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t timer = page(w, c, POSE_DP_TIMER);
  ran(k, TS_WANDER_TIMER);
  if (timer == 0) {
    ran(k, TS_TAKEN);
  } else {
    set_page(w, c, POSE_DP_TIMER, (uint16_t)(timer - 1));
    ran(k, TS_WANDER_TIMER_DEC);
  }
  const uint16_t left = page(w, c, GHOST_DP_FRAMES_LEFT);
  c->a = left;
  ran(k, TS_WANDER_LEFT);
  if (left == 0) {
    ran(k, TS_TAKEN);
    set_nz16(c, left);
    stop_return(c, k, WANDER_STATE_RTS_PC);
    return;
  }
  set_page(w, c, GHOST_DP_FRAMES_LEFT, (uint16_t)(left - 1));
  set_nz16(c, (uint16_t)(left - 1));
  ran(k, TS_WANDER_LEFT_DEC);
  if (left != 1) {
    ran(k, TS_TAKEN);
    stop_return(c, k, WANDER_STATE_RTS_PC);
    return;
  }
  PORT_COVER(wander_over);
  set_page(w, c, GHOST_DP_PACE, 0);
  set_page(w, c, GHOST_DP_ENDS_BY, 0);
  ran(k, TS_WANDER_OVER);
  stop(c, k, WANDER_OVER_PC);
}

// `$80:D3D1`: the way in A, as the pad's, and doubled.
static void wander_way(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, PLAYER_DP_BUTTONS, c->a);
  const uint16_t way = asl16(c, c->a);
  set_page(w, c, PSN_DP_DIR, way);
  ran(k, TS_WANDER_WAY);
  if (way == 0) {
    ran(k, TS_TAKEN);
  } else {
    set_page(w, c, PSN_DP_DIR_HELD, way);
    ran(k, TS_WANDER_FACE);
    ran(k, TS_TAKEN);  // its `BRA`
  }
  wander_count(w, c, k);
}

// `$80:D390`: where the player is, to ask who is nearest.
static void wander_ask(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_WANDER_ASK);
  stop_xy(c, k, WANDER_NEAREST_CALL_PC, page(w, c, GHOST_DP_X),
          page(w, c, GHOST_DP_Y));
}

// `$80:D362`, back from the draw: one in thirty-two it turns from the way
// the pad points, one in thirty-two it follows it, and otherwise it heads
// for whoever is nearest. X is the ROM's, for the state's `RTS`.
void wander_drawn(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t drawn = (uint16_t)(c->a & 0x001fu);
  ran(k, TS_WANDER_AND);
  cmp16(c, drawn, 1);
  ran(k, TS_WANDER_IS);
  const uint16_t player = page(w, c, RANDOM_DP_PLAYER);
  const uint16_t pad = wram_r16(w, (uint16_t)(W_WANDER_PAD_DIR + player));
  if (drawn == 1) {
    ran(k, TS_TAKEN);
    c->x = player;
    ran(k, TS_WANDER_AWAY_PAD);
    if (pad == 0) {
      ran(k, TS_TAKEN);
      wander_ask(w, c, k);
      return;
    }
    c->x = pad;
    const uint16_t away =
        rom_word(rom, ((uint32_t)POSE_BANK << 16) + WANDER_AWAY + pad);
    cmp16(c, away, page(w, c, PLAYER_DP_BUTTONS));
    ran(k, TS_WANDER_AWAY);
    if (away != page(w, c, PLAYER_DP_BUTTONS)) {
      PORT_COVER(wander_turned_away);
      ran(k, TS_TAKEN);
      c->a = away;
      wander_way(w, c, k);
      return;
    }
    ran(k, TS_BRANCH);
    ran(k, TS_TAKEN);  // `BRA $D390`
    wander_ask(w, c, k);
    return;
  }
  cmp16(c, drawn, 2);
  ran(k, TS_WANDER_IS);
  if (drawn == 2) {
    ran(k, TS_TAKEN);
    c->x = player;
    set_c(c, (pad & 1u) != 0);
    const uint16_t way = (uint16_t)(pad >> 1);
    ran(k, TS_WANDER_PAD);
    ran(k, TS_BRANCH);  // `BEQ`
    if (way == 0) {
      ran(k, TS_TAKEN);
      wander_ask(w, c, k);
      return;
    }
    cmp16(c, way, page(w, c, PLAYER_DP_BUTTONS));
    ran(k, TS_WANDER_PAD_SAME);
    if (way == page(w, c, PLAYER_DP_BUTTONS)) {
      ran(k, TS_TAKEN);
      wander_ask(w, c, k);
      return;
    }
    PORT_COVER(wander_followed_pad);
    ran(k, TS_BRANCH);
    ran(k, TS_TAKEN);  // `BRA $D3D1`
    c->a = way;
    wander_way(w, c, k);
    return;
  }
  ran(k, TS_BRANCH);
  ran(k, TS_TAKEN);  // `BRA $D390`
  wander_ask(w, c, k);
}

// `$80:D398`, back from asking who is nearest, with how far in A and who in
// X. Near, it heads for them, `$80:B22A`, which reads X and Y; far and
// stood still, a draw for a way; far and moving, on.
void wander_nearest(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  cmp16(c, c->a, WANDER_NEAR);
  ran(k, TS_WANDER_NEAR_TEST);
  if (c->a < WANDER_NEAR) {
    PORT_COVER(wander_near);
    set_page(w, c, GHOST_DP_PACE, 0);
    ran(k, TS_WANDER_NEAR);
    c->y = c->x;
    c->x = page(w, c, POSE_DP_RECORD);
    set_nz16(c, c->x);
    stop_with(c, k, WANDER_BEARING_CALL_PC, TS_READS_X | TS_READS_Y);
    return;
  }
  ran(k, TS_TAKEN);
  set_page(w, c, GHOST_DP_PACE, WANDER_SLOW);
  const uint16_t x = page(w, c, GHOST_DP_X);
  const uint16_t y = page(w, c, GHOST_DP_Y);
  cmp16(c, x, page(w, c, WANDER_DP_LAST_X));
  ran(k, TS_WANDER_FAR);
  bool still = false;
  if (x == page(w, c, WANDER_DP_LAST_X)) {
    cmp16(c, y, page(w, c, WANDER_DP_LAST_Y));
    ran(k, TS_WANDER_FAR_Y);
    still = y == page(w, c, WANDER_DP_LAST_Y);
  }
  if (still) {
    PORT_COVER(wander_stood);
    stop(c, k, WANDER_REDRAW_CALL_PC);
    return;
  }
  PORT_COVER(wander_far);
  ran(k, TS_TAKEN);
  set_page(w, c, WANDER_DP_LAST_X, x);
  set_page(w, c, WANDER_DP_LAST_Y, y);
  ran(k, TS_WANDER_MOVED);
  ran(k, TS_TAKEN);  // its `BRA`
  wander_count(w, c, k);
}

// `$80:D3A6`, the way toward the nearest in A.
void wander_bearing(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BRANCH);
  ran(k, TS_TAKEN);  // `BRA $D3D1`
  wander_way(w, c, k);
}

// `$80:D3BD`, stood still a frame: one of four ways at random.
void wander_redrawn(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  // `AND #3 : ASL : ASL : INC : INC : LSR`.
  const uint16_t four = (uint16_t)(((c->a & 3u) << 2) + 2);
  set_c(c, false);  // the `LSR` of an even number
  c->a = (uint16_t)(four >> 1);
  ran(k, TS_WANDER_REDRAWN);
  ran(k, TS_TAKEN);  // its `BRA`
  wander_way(w, c, k);
}

// `$80:DBEA`: bit 4 turned over, and its words cleared, to can be touched.
// The routines after load what they use.
void wander_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(wander_ended);
  const uint16_t record = page(w, c, POSE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) ^
                      FLASH_BIT));
  set_page(w, c, GHOST_DP_STATE, 0);
  set_page(w, c, GHOST_DP_PACE, 0);
  set_page(w, c, GHOST_DP_ENDS_BY, 0);
  set_page(w, c, WANDER_DP_76, 0);
  ran(k, TS_WANDER_ENDED);
  stop_nz(c, k, WANDER_ENDED_CALL_PC, 0);
}

// `$80:DBDA`: the flashing, unless something asks it to end.
void wander_ends(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t ends_by = page(w, c, GHOST_DP_ENDS_BY);
  ran(k, TS_WANDER_ENDS_TEST);
  if (ends_by != 0) {
    PORT_COVER(wander_ends_asked);
    ran(k, TS_TAKEN);
    wander_ended(w, rom, c, k);
    return;
  }
  PORT_COVER(wander_ends_spent);
  ran(k, TS_WANDER_ENDS_FLASH);
  stop_axy(c, k, WANDER_ENDS_FLASH_CALL_PC, WANDER_FLASH_WORD,
           WANDER_FLASH_TICKS, WANDER_FLASH_TIMES);
}

// `$80:EDE0`: the random potion's draw, to where the one drawn begins, with
// A and X the place in the table. The first is the monster, and asks the
// ground where the player stands, as an enemy's, which reads X and Y.
void random_drawn(Wram* w, const Rom* rom, PortCpu* c,
                  ThreadStretchWork* k) {
  ran(k, TS_RANDOM_DRAW);
  // `AND #$0007 : ASL : TAX`: the shift's carry is clear.
  const uint16_t at = (uint16_t)((draw(w, c, k) & 7u) << 1);
  set_c(c, false);
  ran(k, TS_RANDOM_DRAWN);
  ran(k, TS_RANDOM_JMP);
  PORT_COVER_IF(at == 0, random_drew_monster, random_drew_other);
  if (at == 0) {
    // `$80:EDFC`.
    ran(k, TS_RANDOM_MONSTER);
    c->a = at;
    stop_xy(c, k, RANDOM_MONSTER_ASK_CALL_PC, page(w, c, RANDOM_DP_X),
            page(w, c, RANDOM_DP_Y));
    return;
  }
  c->a = at;
  c->x = at;
  set_nz16(c, at);
  stop_with(c, k, (c->pc & 0xff0000u) | rom_word(rom, RANDOM_TABLE + at),
            TS_READS_AXY);
}

// `$80:EE04`: on solid ground nothing at all, its `RTS`; otherwise one
// fewer, which loads what it uses.
void random_monster_asked(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_BRANCH);
  if (flag(c, PORT_P_C)) {
    PORT_COVER(random_monster_blocked);
    ran(k, TS_TAKEN);
    stop_return(c, k, RANDOM_NOTHING_PC);
    return;
  }
  PORT_COVER(random_monster);
  stop(c, k, RANDOM_MONSTER_FEWER_PC);
}

// `$80:EE17`: health back to ten, and one fewer.
void random_healed(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(random_healed);
  const uint16_t player = page(w, c, RANDOM_DP_PLAYER);
  wram_w16(w, (uint16_t)(W_RANDOM_HEALTH + player), RANDOM_FULL_HEALTH);
  ran(k, TS_RANDOM_HEALED);
  stop_nz(c, k, RANDOM_HEALED_FEWER_PC, RANDOM_FULL_HEALTH);
}

// `$80:EE2D`: `$50`, health halved and one more, and one fewer. The `LSR`
// leaves C.
void random_poisoned(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(random_poisoned);
  set_page(w, c, RANDOM_DP_50, RANDOM_50);
  const uint16_t player = page(w, c, RANDOM_DP_PLAYER);
  const uint16_t health = wram_r16(w, (uint16_t)(W_RANDOM_HEALTH + player));
  set_c(c, (health & 1u) != 0);
  const uint16_t now = (uint16_t)((health >> 1) + 1);
  wram_w16(w, (uint16_t)(W_RANDOM_HEALTH + player), now);
  ran(k, TS_RANDOM_POISONED);
  stop_nz(c, k, RANDOM_POISONED_FEWER_PC, now);
}

// `$80:EE5B`: the running shoes, and the `RTS`.
void random_sped(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(random_sped);
  set_page(w, c, PSN_DP_T3_TAIL, ITEM_SPEED_BITS);
  set_page(w, c, PSN_DP_T3, ITEM_SPEED_FRAMES);
  ran(k, TS_RANDOM_SPED);
  c->a = ITEM_SPEED_FRAMES;
  set_nz16(c, ITEM_SPEED_FRAMES);
  stop_return(c, k, RANDOM_SPED_RTS_PC);
}

// `$80:EE66`: one fewer of the item held, in decimal; the last gone, the
// next one selected. `$80:EB48` is the same code, the box's. With some left
// it is the `RTS`, with A how many and X where.
void one_fewer(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const bool box = c->pc == BOX_FEWER_ENTRY_PC;
  const uint16_t player = page(w, c, RANDOM_DP_PLAYER);
  const uint16_t held = wram_r16(w, (uint16_t)(W_RANDOM_HELD + player));
  const uint16_t doubled = asl16(c, held);
  set_c(c, false);  // `CLC`
  const uint16_t at = adc16(c, doubled, page(w, c, RANDOM_DP_ITEMS));
  bool carry = true, overflow = false;
  const uint16_t left = bcd_sub16(wram_r16(w, at), 0x0001, &carry, &overflow);
  wram_w16(w, at, left);
  set_c(c, carry);
  set_v(c, overflow);
  set_nz16(c, left);
  ran(k, TS_ONE_FEWER);
  if (left != 0) {
    PORT_COVER(one_fewer_left);
    ran(k, TS_TAKEN);
    c->a = left;
    c->x = at;
    stop_return(c, k, box ? BOX_FEWER_LEFT_PC : RANDOM_NOTHING_PC);
    return;
  }
  PORT_COVER(one_fewer_none);
  stop(c, k, box ? BOX_FEWER_NEXT_PC : ONE_FEWER_NEXT_PC);
}
// --- the box's spirits -------------------------------------------------------

// `JSR $F024`: `LDA #1`, and the sleep, with `back` under it.
static void spirit_sleeps(Wram* w, PortCpu* c, ThreadStretchWork* k,
                          uint16_t back) {
  push16(w, c, back);
  ran(k, TS_JSR);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SPIRIT_YIELD_PC, 0x0001);
}

// `$81:EEB7`: the load up, and its record asked for under `JSR $F099`.
void spirit_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t load = load_up(w, c, ARTIFACT_LOAD);
  push16(w, c, SPIRIT_SET_RETURN);
  ran(k, TS_ARTIFACT_ENTER);  // the same instructions as weapon 4's
  stop_nz(c, k, SPIRIT_ALLOC_CALL_PC, load);
}

// `$81:F09D`: its record where the player stood, and no handler.
void spirit_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(spirit_made);
  const uint16_t r = c->a;
  set_page(w, c, SPIRIT_DP_RECORD, r);
  const uint16_t x = page(w, c, SPIRIT_DP_X_GIVEN);
  const uint16_t y = page(w, c, SPIRIT_DP_Y_GIVEN);
  set_page(w, c, SPIRIT_DP_X, x);
  wram_w16(w, (uint16_t)(r + ACTOR_X), x);
  wram_w16(w, (uint16_t)(r + ACTOR_Z), 0);
  set_page(w, c, SPIRIT_DP_Y, y);
  wram_w16(w, (uint16_t)(r + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(r + ACTOR_META), SPIRIT_META);
  wram_w16(w, (uint16_t)(r + ACTOR_META_BANK), SPIRIT_META_BANK);
  wram_w16(w, (uint16_t)(r + 0x0c), wram_r16(w, W_SPIRIT_0008));
  wram_w16(w, (uint16_t)(r + 0x0e), 0);
  wram_w16(w, (uint16_t)(r + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(r + ACTOR_FLAGS)) | 0x8008u));
  set_page(w, c, SPIRIT_DP_WAY, 1);
  set_page(w, c, SPIRIT_DP_BEARING, 0);
  set_page(w, c, SPIRIT_DP_TURNED, 0);
  set_page(w, c, SPIRIT_DP_PICTURE, 0);
  set_page(w, c, SPIRIT_DP_LIST, SPIRIT_PICTURES);
  set_c(c, false);  // its `CLC`, which nothing after writes over
  ran(k, TS_SP_MADE);
  stop_ay(c, k, SPIRIT_HANDLER_CALL_PC, 0, 0);
}

// `$81:F0F2`, back from the draw: which of sixteen records, by the PPU's
// multiply, which reads A and X.
void spirit_drawn(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_SP_DRAWN);
  c->x = (uint16_t)(c->a & 0x000fu);
  c->a = SPIRIT_STRIDE;
  set_nz16(c, SPIRIT_STRIDE);
  stop_with(c, k, SPIRIT_MULTIPLY_CALL_PC, TS_READS_A | TS_READS_X);
}

// One axis of a look or a chase: `LDA : SEC : SBC : BPL`, `EOR : INC` when
// under nought, and `CMP #$0100 : BCS`. True within 256.
static bool spirit_within(PortCpu* c, ThreadStretchWork* k, uint16_t from,
                          uint16_t to, int sub, uint16_t* apart) {
  set_c(c, true);
  uint16_t d = sbc16(c, from, to);
  ran(k, sub);
  if (d & 0x8000u) {
    d = (uint16_t)((d ^ 0xffffu) + 1);
    ran(k, TS_SR_NEG);
  } else {
    ran(k, TS_TAKEN);
  }
  *apart = d;
  cmp16(c, d, SPIRIT_FAR);
  ran(k, TS_WANDER_IS);  // `CMP # : BCS`, as `CMP # : BEQ` costs
  if (d >= SPIRIT_FAR) {
    ran(k, TS_TAKEN);
    return false;
  }
  return true;
}

// Is the record one a spirit goes for: alive and touchable (bit 15 and bit
// 0 of its flags), and of kind 3 or 4? The `LSR` and the compares leave C.
static bool spirit_wants(Wram* w, PortCpu* c, ThreadStretchWork* k,
                         uint16_t at) {
  const uint16_t flags = wram_r16(w, (uint16_t)(at + ACTOR_FLAGS));
  ran(k, TS_SR_FLAGS);
  if (!(flags & 0x8000u)) {
    ran(k, TS_TAKEN);
    return false;
  }
  set_c(c, (flags & 1u) != 0);
  ran(k, TS_SR_LSR);
  if (!(flags & 1u)) {
    ran(k, TS_TAKEN);
    return false;
  }
  const uint16_t kind = wram_r16(w, (uint16_t)(at + 0x0e));
  cmp16(c, kind, 3);
  ran(k, TS_SR_KIND);
  if (kind == 3) {
    ran(k, TS_TAKEN);
    return true;
  }
  cmp16(c, kind, 4);
  ran(k, TS_SR_KIND4);
  if (kind != 4) {
    ran(k, TS_TAKEN);
    return false;
  }
  return true;
}

// `$81:F03C`: the next record that will do, or none with the looks spent.
// Carry set if one is found.
static bool spirit_look(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  uint16_t at = page(w, c, SPIRIT_DP_AT);
  const uint16_t owner = page(w, c, SPIRIT_DP_OWNER);
  ran(k, TS_SR_HEAD);
  for (;;) {
    const uint16_t left = (uint16_t)(page(w, c, SPIRIT_DP_LOOKS) - 1);
    set_page(w, c, SPIRIT_DP_LOOKS, left);
    ran(k, TS_SR_COUNT);
    if (left & 0x8000u) {
      set_c(c, false);
      ran(k, TS_SR_NONE);
      return false;
    }
    ran(k, TS_TAKEN);
    set_c(c, false);
    at = adc16(c, at, SPIRIT_STRIDE);
    set_page(w, c, SPIRIT_DP_AT, at);
    cmp16(c, at, SPIRIT_LAST);
    ran(k, TS_SR_NEXT);
    if (at == SPIRIT_LAST) {
      ran(k, TS_TAKEN);
    } else {
      ran(k, TS_BRANCH);  // `BCC`
      if (at < SPIRIT_LAST) {
        ran(k, TS_TAKEN);
      } else {
        at = SPIRIT_FIRST;
        set_page(w, c, SPIRIT_DP_AT, at);
        ran(k, TS_SR_WRAP);
        ran(k, TS_TAKEN);
        continue;
      }
    }
    if (!spirit_wants(w, c, k, at)) continue;
    uint16_t apart;
    if (!spirit_within(c, k, wram_r16(w, (uint16_t)(at + ACTOR_X)),
                       wram_r16(w, (uint16_t)(owner + ACTOR_X)), TS_SR_SUB,
                       &apart))
      continue;
    if (!spirit_within(c, k, wram_r16(w, (uint16_t)(at + ACTOR_Y)),
                       wram_r16(w, (uint16_t)(owner + ACTOR_Y)), TS_SR_SUB,
                       &apart))
      continue;
    set_c(c, true);
    set_page(w, c, SPIRIT_DP_TARGET, at);
    ran(k, TS_SR_FOUND);
    return true;
  }
}

// `$81:EEC4`: ten tries, and a look. Something found is chased; nothing, and
// the spirit flies off, by a draw that reads the carry the look left.
static void spirit_seek(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, SPIRIT_DP_TRIES, SPIRIT_TRIES);
  ran(k, TS_SP_SEEK);
  const bool found = spirit_look(w, c, k);
  ran(k, TS_BRANCH);  // `BCS $EED1`
  if (found) {
    PORT_COVER(spirit_found);
    ran(k, TS_TAKEN);
    spirit_sleeps(w, c, k, SPIRIT_CHASE_RETURN);
    return;
  }
  // `JMP $EFDA`: one spirit fewer, and forty ticks of flying off.
  PORT_COVER(spirit_gave_up);
  ran(k, TS_SP_JMP);
  wram_w16(w, W_BOX_SPIRITS, (uint16_t)(wram_r16(w, W_BOX_SPIRITS) - 1));
  set_page(w, c, SPIRIT_DP_STEPS, SPIRIT_FLY_TICKS);
  ran(k, TS_SP_FLYOFF);
  stop_nz(c, k, SPIRIT_FLY_CALL_PC, SPIRIT_FLY_TICKS);
}

// `$81:F0FD`, back from the PPU: where it begins to look, its looks, and the
// setup's `RTS` to the first look.
void spirit_placed(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  set_c(c, false);
  set_page(w, c, SPIRIT_DP_AT, adc16(c, c->a, SPIRIT_FIRST));
  set_page(w, c, SPIRIT_DP_LOOKS, SPIRIT_LOOKS);
  pull16(w, c);
  ran(k, TS_SP_PLACED);
  spirit_seek(w, c, k);
}

// `$81:EFB8`: a step of the way's, and another, a tick each; then the chase
// goes on.
static void spirit_step(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t record = page(w, c, SPIRIT_DP_RECORD);
  set_c(c, false);
  const uint16_t x = adc16(c, page(w, c, SPIRIT_DP_X), page(w, c, SPIRIT_DP_STEP_X));
  set_page(w, c, SPIRIT_DP_X, x);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  set_c(c, false);
  const uint16_t y = adc16(c, page(w, c, SPIRIT_DP_Y), page(w, c, SPIRIT_DP_STEP_Y));
  set_page(w, c, SPIRIT_DP_Y, y);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  const uint16_t left = (uint16_t)(page(w, c, SPIRIT_DP_STEPS) - 1);
  set_page(w, c, SPIRIT_DP_STEPS, left);
  ran(k, TS_SP_MOVE);
  if (left == 0) {
    // `JMP $EED1`, and its `JSR $F024`.
    ran(k, TS_TAKEN);
    ran(k, TS_SP_JMP);
    spirit_sleeps(w, c, k, SPIRIT_CHASE_RETURN);
    return;
  }
  spirit_sleeps(w, c, k, SPIRIT_STEP_RETURN);
}

// `$81:EFF7`: a step of the way it flies, and a tick.
static void spirit_fly_step(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t record = page(w, c, SPIRIT_DP_RECORD);
  set_c(c, false);
  wram_w16(w, (uint16_t)(record + ACTOR_X),
           adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_X)),
                 page(w, c, SPIRIT_DP_STEP_X)));
  set_c(c, false);
  wram_w16(w, (uint16_t)(record + ACTOR_Y),
           adc16(c, wram_r16(w, (uint16_t)(record + ACTOR_Y)),
                 page(w, c, SPIRIT_DP_STEP_Y)));
  ran(k, TS_SP_FLY_MOVE);
  spirit_sleeps(w, c, k, SPIRIT_FLY_RETURN);
}

// `$81:EF4E`: no tries left, another look; otherwise the way toward it,
// `$80:B22A`, which reads X and Y.
static void spirit_far(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t tries = (uint16_t)(page(w, c, SPIRIT_DP_TRIES) - 1);
  set_page(w, c, SPIRIT_DP_TRIES, tries);
  ran(k, TS_SP_TRIES);
  if (tries & 0x8000u) {
    PORT_COVER(spirit_tired);
    ran(k, TS_SP_JMP);
    spirit_seek(w, c, k);
    return;
  }
  PORT_COVER(spirit_chased);
  ran(k, TS_TAKEN);
  ran(k, TS_SP_ASK);
  c->y = page(w, c, SPIRIT_DP_TARGET);
  c->x = page(w, c, SPIRIT_DP_RECORD);
  set_nz16(c, c->x);
  stop_with(c, k, SPIRIT_BEARING_CALL_PC, TS_READS_X | TS_READS_Y);
}

// `$81:EED4`: the one it chases, gone, far, near enough to tell, or between.
static void spirit_chase(Wram* w, const Rom* rom, PortCpu* c,
                         ThreadStretchWork* k) {
  const uint16_t target = page(w, c, SPIRIT_DP_TARGET);
  ran(k, TS_SP_CK_TARGET);
  // The same tests as a look's, but each failure is the same branch.
  const uint16_t flags = wram_r16(w, (uint16_t)(target + ACTOR_FLAGS));
  bool gone = !(flags & 0x8000u);
  if (!gone) {
    set_c(c, (flags & 1u) != 0);
    ran(k, TS_SR_LSR);
    gone = !(flags & 1u);
  }
  if (!gone) {
    const uint16_t kind = wram_r16(w, (uint16_t)(target + 0x0e));
    cmp16(c, kind, 3);
    ran(k, TS_SR_KIND);
    if (kind == 3) {
      ran(k, TS_TAKEN);
    } else {
      cmp16(c, kind, 4);
      ran(k, TS_SR_KIND4);
      gone = kind != 4;
    }
  }
  if (gone) {
    PORT_COVER(spirit_lost);
    ran(k, TS_TAKEN);
    spirit_seek(w, c, k);
    return;
  }
  const uint16_t record = page(w, c, SPIRIT_DP_RECORD);
  uint16_t apart;
  // `LDY $0A` is in the first axis's run, the second has none.
  if (!spirit_within(c, k, wram_r16(w, (uint16_t)(record + ACTOR_X)),
                     wram_r16(w, (uint16_t)(target + ACTOR_X)), TS_SP_CK_SUB,
                     &apart)) {
    spirit_seek(w, c, k);
    return;
  }
  cmp16(c, apart, SPIRIT_NEAR);
  ran(k, TS_WANDER_IS);
  if (apart >= SPIRIT_NEAR) {
    ran(k, TS_TAKEN);
    spirit_far(w, c, k);
    return;
  }
  if (!spirit_within(c, k, wram_r16(w, (uint16_t)(record + ACTOR_Y)),
                     wram_r16(w, (uint16_t)(target + ACTOR_Y)), TS_SP_CK_SUB_Y,
                     &apart)) {
    spirit_seek(w, c, k);
    return;
  }
  cmp16(c, apart, SPIRIT_NEAR);
  ran(k, TS_WANDER_IS);
  if (apart >= SPIRIT_NEAR) {
    ran(k, TS_TAKEN);
    spirit_far(w, c, k);
    return;
  }
  // `$81:EF1B`: everything in a box about it is told, which loads what it
  // uses.
  PORT_COVER(spirit_told);
  const uint16_t x = wram_r16(w, (uint16_t)(record + ACTOR_X));
  const uint16_t y = wram_r16(w, (uint16_t)(record + ACTOR_Y));
  set_c(c, true);
  const uint16_t left = sbc16(c, x, SPIRIT_NEAR);
  wram_w16(w, W_SPIRIT_BOX_LEFT, left);
  set_c(c, false);
  wram_w16(w, W_SPIRIT_BOX_RIGHT, adc16(c, left, SPIRIT_BOX));
  set_c(c, true);
  const uint16_t top = sbc16(c, y, SPIRIT_NEAR);
  wram_w16(w, W_SPIRIT_BOX_TOP, top);
  set_c(c, false);
  wram_w16(w, W_SPIRIT_BOX_BOTTOM, adc16(c, top, SPIRIT_BOX));
  const uint16_t id = rom_word(
      rom, ((uint32_t)c->db << 16) + SPIRIT_IDS + page(w, c, SPIRIT_DP_ROW));
  wram_w16(w, W_SPIRIT_BOX_ID, id);
  ran(k, TS_SP_BOX);
  stop_nz(c, k, SPIRIT_TELL_CALL_PC, id);
}

// `$81:F02B`, a tick on: the next of its six pictures, and the `RTS` to
// where it slept.
void spirit_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  uint16_t picture = (uint16_t)(page(w, c, SPIRIT_DP_PICTURE) + 1);
  cmp16(c, picture, 6);
  ran(k, TS_SP_WOKE);
  if (picture == 6) {
    picture = 0;
    ran(k, TS_LDA_IMM);
  } else {
    ran(k, TS_TAKEN);
  }
  set_page(w, c, SPIRIT_DP_PICTURE, picture);
  const uint16_t doubled = asl16(c, picture);
  ran(k, TS_SP_PICTURE);
  // `$81:FF2A`, as weapon 4's shot shows its.
  const uint16_t record = page(w, c, SPIRIT_DP_RECORD);
  const uint32_t list = ((uint32_t)c->db << 16) + page(w, c, SPIRIT_DP_LIST);
  const uint16_t at = asl16(c, doubled);
  const uint16_t mask = bus_r16(w, rom, (list + at) & 0xffffffu);
  ran(k, TS_ARTIFACT_PICTURE);
  const uint16_t flags = wram_r16(w, (uint16_t)(record + ACTOR_FLAGS));
  if (mask & 0x8000u) {
    ran(k, TS_TAKEN);
    wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), (uint16_t)(flags & mask));
    ran(k, TS_ARTIFACT_AND);
  } else {
    wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), (uint16_t)(flags | mask));
    ran(k, TS_ARTIFACT_ORA);
    ran(k, TS_TAKEN);
  }
  wram_w16(w, (uint16_t)(record + ACTOR_META),
           bus_r16(w, rom, (list + at + 2) & 0xffffffu));
  ran(k, TS_ARTIFACT_SHOWN);
  const uint16_t back = pull16(w, c);
  if (back == SPIRIT_CHASE_RETURN) {
    spirit_chase(w, rom, c, k);
    return;
  }
  if (back == SPIRIT_STEP_RETURN) {
    // `BRA $EFB8`.
    ran(k, TS_BRANCH);
    ran(k, TS_TAKEN);
    spirit_step(w, c, k);
    return;
  }
  // `$81:F00E`: a step more, or the end, which loads what it uses.
  const uint16_t left = (uint16_t)(page(w, c, SPIRIT_DP_STEPS) - 1);
  set_page(w, c, SPIRIT_DP_STEPS, left);
  ran(k, TS_SP_FLY_COUNT);
  if (left != 0) {
    ran(k, TS_TAKEN);
    spirit_fly_step(w, c, k);
    return;
  }
  PORT_COVER(spirit_gone);
  stop_nz(c, k, SPIRIT_END_PC, left);
}

// `$81:EF4B`, back from telling: another look.
void spirit_told(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_SP_JMP);
  spirit_seek(w, c, k);
}

// `$81:EF5D`, the way toward it in A: a step round toward that, of eight,
// the way's steps, and the first.
void spirit_bearing(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  const uint16_t bearing = c->a;
  set_page(w, c, SPIRIT_DP_BEARING, bearing);
  uint16_t way = page(w, c, SPIRIT_DP_WAY);
  cmp16(c, way, bearing);
  ran(k, TS_SP_TURN_TEST);
  if (way == bearing) {
    PORT_COVER(spirit_on_course);
    ran(k, TS_TAKEN);
  } else {
    // How far round each way, in eighths.
    set_c(c, true);
    uint16_t cw = sbc16(c, bearing, way);
    ran(k, TS_SP_TURN_CW);
    if (cw & 0x8000u) {
      set_c(c, false);
      cw = adc16(c, cw, 8);
      ran(k, TS_SP_TURN_ADD);
    } else {
      ran(k, TS_TAKEN);
    }
    set_page(w, c, SPIRIT_DP_STEPS, cw);
    set_c(c, true);
    uint16_t ccw = sbc16(c, way, bearing);
    ran(k, TS_SP_TURN_CCW);
    if (ccw & 0x8000u) {
      set_c(c, false);
      ccw = adc16(c, ccw, 8);
      ran(k, TS_SP_TURN_ADD);
    } else {
      ran(k, TS_TAKEN);
    }
    cmp16(c, ccw, cw);
    ran(k, TS_SP_TURN_CMP);
    bool up;
    if (ccw == cw) {
      // A tie goes the way it turned last.
      ran(k, TS_TAKEN);
      ran(k, TS_SP_TURN_TIE);
      up = page(w, c, SPIRIT_DP_TURNED) != 0;
      if (!up) ran(k, TS_TAKEN);
    } else {
      ran(k, TS_BRANCH);  // `BCS`
      up = ccw > cw;
      if (up) {
        ran(k, TS_TAKEN);
      } else {
        ran(k, TS_BRANCH);  // `BRA`
        ran(k, TS_TAKEN);
      }
    }
    if (up) {
      PORT_COVER(spirit_turned_up);
      way = (uint16_t)(way + 1);
      set_page(w, c, SPIRIT_DP_WAY, way);
      set_page(w, c, SPIRIT_DP_TURNED,
               (uint16_t)(page(w, c, SPIRIT_DP_TURNED) + 1));
      ran(k, TS_SP_TURN_UP);
      ran(k, TS_TAKEN);
    } else {
      PORT_COVER(spirit_turned_down);
      way = (uint16_t)(way - 1);
      set_page(w, c, SPIRIT_DP_WAY, way);
      set_page(w, c, SPIRIT_DP_TURNED, 0);
      ran(k, TS_SP_TURN_DOWN);
    }
    ran(k, TS_SP_TURN_WRAP);
    if (way == 0) {
      ran(k, TS_SP_TURN_EIGHT);
      ran(k, TS_TAKEN);
      way = 8;
    } else {
      ran(k, TS_TAKEN);
      cmp16(c, way, 9);
      ran(k, TS_WANDER_IS);
      if (way == 9) {
        ran(k, TS_LDA_IMM);
        way = 1;
      } else {
        ran(k, TS_TAKEN);
      }
    }
  }
  // `$81:EFA4`: the way, its steps, and two of them.
  set_page(w, c, SPIRIT_DP_WAY, way);
  const uint16_t row = (uint16_t)(way << 2);
  set_c(c, ((way << 1) & 0x8000u) != 0);
  const uint32_t steps = ((uint32_t)c->db << 16) + SPIRIT_STEPS + row;
  set_page(w, c, SPIRIT_DP_STEP_X, bus_r16(w, rom, steps & 0xffffffu));
  set_page(w, c, SPIRIT_DP_STEP_Y, bus_r16(w, rom, (steps + 2) & 0xffffffu));
  set_page(w, c, SPIRIT_DP_STEPS, 2);
  ran(k, TS_SP_WAY);
  spirit_step(w, c, k);
}

// `$81:EFE6`, back from the draw: one way of eight, and the first step.
void spirit_fly(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t row = (uint16_t)(((c->a & 7u) + 1) << 2);
  set_c(c, false);
  const uint32_t steps = ((uint32_t)c->db << 16) + SPIRIT_STEPS + row;
  set_page(w, c, SPIRIT_DP_STEP_X, bus_r16(w, rom, steps & 0xffffffu));
  set_page(w, c, SPIRIT_DP_STEP_Y, bus_r16(w, rom, (steps + 2) & 0xffffffu));
  ran(k, TS_SP_FLY_WAY);
  spirit_fly_step(w, c, k);
}

// --- the box ------------------------------------------------------------------

// `$80:EBE6`: refused while spirits are out, its `RTS` with A how many.
// The compare's flags are left.
void box_open(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t out = wram_r16(w, W_BOX_SPIRITS);
  cmp16(c, out, 1);
  ran(k, TS_BOX_TEST);
  if (out >= 1) {
    PORT_COVER(box_busy);
    ran(k, TS_TAKEN);
    c->a = out;
    stop_return(c, k, BOX_BUSY_RTS_PC);
    return;
  }
  PORT_COVER(box_opened);
  stop(c, k, BOX_UNHANDLED_CALL_PC);
}

// `$80:EBFB`: where the spirits begin, the box's picture, and the first.
void box_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, BOX_DP_X, page(w, c, GHOST_DP_X));
  set_page(w, c, BOX_DP_Y, page(w, c, GHOST_DP_Y));
  const uint16_t row = page(w, c, POSE_DP_PICTURES_ROW);
  set_page(w, c, BOX_DP_ROW, row);
  wram_w16(w, (uint16_t)(page(w, c, POSE_DP_RECORD) + ACTOR_META),
           rom_word(rom, ((uint32_t)POSE_BANK << 16) + BOX_PICTURES + row));
  ran(k, TS_BOX_HEARD);
  stop_ay(c, k, BOX_SPAWN_CALL_PC, BOX_SPIRIT, BOX_SPIRIT_BANK);
}

// `$80:EC19`, `$80:EC2D` and `$80:EC41`: one more out, and a sleep: five
// ticks after the first two, one after the third.
void box_spawned(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_BOX_SPIRITS, (uint16_t)(wram_r16(w, W_BOX_SPIRITS) + 1));
  const bool last = c->pc == BOX_SPAWNED_3_PC;
  ran(k, TS_BOX_SPAWNED);
  stop_a(c, k,
         c->pc == BOX_SPAWNED_PC ? BOX_SLEEP_PC
         : last                  ? BOX_WAIT_PC
                                 : BOX_SLEEP_2_PC,
         last ? 1 : BOX_TICKS);
}

// `$80:EC4B`: a tick more while any spirit is out; then the handler back,
// which loads what it uses.
void box_waited(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t out = wram_r16(w, W_BOX_SPIRITS);
  ran(k, TS_BOX_WAITED);
  if (out != 0) {
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, BOX_WAIT_PC, 0x0001);
    return;
  }
  PORT_COVER(box_all_gone);
  stop_nz(c, k, BOX_HANDLED_CALL_PC, out);
}

// `$80:EC53`: carry clear, opened.
void box_done(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  set_c(c, false);
  ran(k, TS_CLC);
  stop_return(c, k, BOX_BUSY_RTS_PC);
}

// `$80:EB66`: a box refused is not spent, its `RTS`; one opened is one
// fewer.
void box_back(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_BOX_BACK);
  if (flag(c, PORT_P_C)) {
    ran(k, TS_TAKEN);
    stop_return(c, k, BOX_REFUSED_PC);
    return;
  }
  set_page(w, c, PSN_DP_DIR, 0);
  ran(k, TS_STZ_24);
  stop(c, k, BOX_FEWER_PC);
}

// `$80:EFFF`, the weapon put away: the pictures of drinking, by the player.
void potion_pictured(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  PORT_COVER(potion_pictured);
  ran(k, TS_POTION_PICTURED);
  stop_a(c, k, POTION_PICTURES_CALL_PC,
         rom_word(rom, ((uint32_t)POSE_BANK << 16) + POTION_PICTURES +
                           page(w, c, POSE_DP_PICTURES_ROW)));
}

// `$80:F2D9`: bit 4 of the record's flags turned over, and a sleep.
static void flash_hide(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t record = page(w, c, POSE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) ^
                      FLASH_BIT));
  ran(k, TS_FLASH_HIDE);
  stop_a(c, k, FLASH_HIDE_YIELD_PC, page(w, c, FLASH_DP_TICKS));
}

// `$80:F2C7`, with the word in A, the ticks in X and the flashes in Y: bit
// 4 set, and the first half of the first flash.
void flash_begin(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(flash_begun);
  set_page(w, c, FLASH_DP_TICKS, c->x);
  set_page(w, c, FLASH_DP_LEFT, c->y);
  const uint16_t record = page(w, c, POSE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + FLASH_RECORD_10), c->a);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      FLASH_BIT));
  ran(k, TS_FLASH_BEGIN);
  flash_hide(w, c, k);
}

// `$80:F2EA`: bit 4 set again, and a sleep.
void flash_shown(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, POSE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                      FLASH_BIT));
  ran(k, TS_FLASH_SHOW);
  stop_a(c, k, FLASH_SHOW_YIELD_PC, page(w, c, FLASH_DP_TICKS));
}

// `$80:F2FB`: another flash, or the last, its `RTS`.
void flash_hidden(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t left = (uint16_t)(page(w, c, FLASH_DP_LEFT) - 1);
  set_page(w, c, FLASH_DP_LEFT, left);
  ran(k, TS_FLASH_COUNT);
  if (left != 0) {
    PORT_COVER(flash_again);
    ran(k, TS_TAKEN);
    flash_hide(w, c, k);
    return;
  }
  PORT_COVER(flash_over);
  set_nz16(c, left);
  stop_return(c, k, FLASH_RTS_PC);
}

// `$80:DACE`, told of nothing: nothing held, and the drink.
void ghost_begin(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(ghost_begun);
  set_page(w, c, GHOST_DP_FIRE_A, 0);
  set_page(w, c, GHOST_DP_FIRE_B, 0);
  ran(k, TS_GHOST_BEGIN);
  stop(c, k, GHOST_DRINK_CALL_PC);
}

// `$80:DADC`: state 4, and a tick's rest.
void ghost_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, GHOST_DP_STATE, GHOST_STATE);
  ran(k, TS_GHOST_HEARD);
  stop_nz(c, k, GHOST_REST_CALL_PC, GHOST_STATE);
}

// `$80:DAE4`: its end, its frames, and the flashing.
void ghost_rested(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, GHOST_DP_ENDS_BY, GHOST_ENDS_BY);
  set_page(w, c, GHOST_DP_FRAMES_LEFT, GHOST_FRAMES);
  set_page(w, c, GHOST_DP_PACE, 0);
  ran(k, TS_GHOST_RESTED);
  stop_axy(c, k, GHOST_FLASH_CALL_PC, GHOST_FLASH_WORD, GHOST_FLASH_TICKS,
           GHOST_FLASH_TIMES);
}

// `$80:DAFC`: what it holds, to the swap, which reads A and Y.
void ghost_flashed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_GHOST_FLASHED);
  stop_ay(c, k, GHOST_SWAP_CALL_PC, GHOST_HELD_WEAPON, GHOST_HELD_ITEM);
}

// `$80:DB2B`: bit 4 turned over, and its words cleared, to the hands back,
// which load what they use.
void ghost_ended(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(ghost_ended);
  const uint16_t record = page(w, c, POSE_DP_RECORD);
  const uint16_t flags =
      (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) ^ FLASH_BIT);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), flags);
  set_page(w, c, GHOST_DP_STATE, 0);
  set_page(w, c, GHOST_DP_ENDS_BY, 0);
  set_page(w, c, GHOST_DP_1C, 0);
  ran(k, TS_GHOST_ENDED);
  stop_nz(c, k, GHOST_ENDED_CALL_PC, flags);
}

// `$80:DB08`: the potion spent, with nothing at `$72`: is the ground where
// the player stands solid? Or something asks it to end, which skips that and
// the flashing.
void ghost_ends(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t ends_by = page(w, c, GHOST_DP_ENDS_BY);
  ran(k, TS_GHOST_ENDS_TEST);
  if (ends_by != 0) {
    PORT_COVER(ghost_ends_asked);
    ran(k, TS_TAKEN);
    ghost_ended(w, rom, c, k);
    return;
  }
  PORT_COVER(ghost_ends_spent);
  ran(k, TS_GHOST_ENDS_ASK);
  stop_xy(c, k, GHOST_ENDS_ASK_CALL_PC, page(w, c, GHOST_DP_X),
          page(w, c, GHOST_DP_Y));
}

// `$80:DB14`: on solid ground, five frames more, the `RTS`; or the end,
// which loads what it uses.
void ghost_ends_asked(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_GHOST_ENDS_ASKED);
  if (!flag(c, PORT_P_C)) {
    PORT_COVER(ghost_ends_clear);
    ran(k, TS_TAKEN);
    stop(c, k, GHOST_ENDS_UNHANDLED_PC);
    return;
  }
  PORT_COVER(ghost_ends_later);
  set_page(w, c, GHOST_DP_FRAMES_LEFT, GHOST_LATER);
  ran(k, TS_GHOST_ENDS_LATER);
  c->a = GHOST_LATER;
  set_nz16(c, GHOST_LATER);
  stop_return(c, k, GHOST_ENDS_LATER_PC);
}

// `$80:DB1F`: the flashing again.
void ghost_ends_flash(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_GHOST_ENDS_FLASH);
  stop_axy(c, k, GHOST_ENDS_FLASH_CALL_PC, GHOST_FLASH_WORD,
           GHOST_FLASH_TICKS, GHOST_FLASH_TIMES);
}

// --- weapon 4's shot -----------------------------------------------------------

// `$81:EAE6`: the load up, and where its owner is, under `JSR $EB46`, to the
// record's `JSL`.
void artifact_enter(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  load_up(w, c, ARTIFACT_LOAD);
  push16(w, c, ARTIFACT_SET_RETURN);
  ran(k, TS_ARTIFACT_ENTER);
  set_page(w, c, ARTIFACT_DP_PICTURES, ARTIFACT_PICTURES);
  const uint16_t owner = page(w, c, ARTIFACT_DP_OWNER);
  set_page(w, c, ARTIFACT_DP_OWNER_X, wram_r16(w, (uint16_t)(owner + ACTOR_X)));
  const uint16_t y = wram_r16(w, (uint16_t)(owner + ACTOR_Y));
  set_page(w, c, ARTIFACT_DP_OWNER_Y, y);
  ran(k, TS_ARTIFACT_ASK);
  stop_nz(c, k, ARTIFACT_ALLOC_CALL_PC, y);
}

// `$81:EB5B`: its record, off the screen, with no handler.
void artifact_made(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  PORT_COVER(artifact_made);
  const uint16_t r = c->a;
  set_page(w, c, ARTIFACT_DP_RECORD, r);
  set_page(w, c, ARTIFACT_DP_STEP, 0);
  wram_w16(w, (uint16_t)(r + ACTOR_X), ARTIFACT_OFF);
  wram_w16(w, (uint16_t)(r + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(r + ACTOR_Y), ARTIFACT_OFF);
  wram_w16(w, (uint16_t)(r + ACTOR_META_BANK), ARTIFACT_META_BANK);
  wram_w16(w, (uint16_t)(r + ACTOR_META), ARTIFACT_META);
  wram_w16(w, (uint16_t)(r + 0x0c), wram_r16(w, W_ARTIFACT_0008));
  wram_w16(w, (uint16_t)(r + 0x0e),
           bus_r16(w, rom, (ARTIFACT_IDS + page(w, c, ARTIFACT_DP_PLAYER)) &
                               0xffffffu));
  wram_w16(w, (uint16_t)(r + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(r + ACTOR_FLAGS)) | 0x8000u));
  ran(k, TS_ARTIFACT_MADE);
  stop_ay(c, k, ARTIFACT_HANDLER_CALL_PC, 0, 0);
}

// `$81:EB9D`: the setup's `RTS`, and the sound.
void artifact_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  pull16(w, c);
  ran(k, TS_ARTIFACT_SET);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, ARTIFACT_SOUND_CALL_PC, ARTIFACT_SFX);
}

// `$81:EAFA`: the steps begun, and the first sleep.
void artifact_heard(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, ARTIFACT_DP_STEP, ARTIFACT_FIRST_STEP);
  ran(k, TS_ARTIFACT_HEARD);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, ARTIFACT_YIELD_PC, ARTIFACT_TICKS);
}

// `$81:EB06`: the next step, its picture and its place; or after the
// eighth, the load down and the record let go, which load what they use.
void artifact_woke(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  const uint16_t step = (uint16_t)(page(w, c, ARTIFACT_DP_STEP) + 2);
  set_page(w, c, ARTIFACT_DP_STEP, step);
  cmp16(c, step, ARTIFACT_LAST_STEP);
  ran(k, TS_ARTIFACT_STEP);
  if (step == ARTIFACT_LAST_STEP) {
    PORT_COVER(artifact_ended);
    ran(k, TS_TAKEN);
    stop(c, k, ARTIFACT_END_PC);
    return;
  }
  PORT_COVER(artifact_stepped);
  ran(k, TS_ARTIFACT_SHOW);
  // `$81:FF2A`: the step's picture, as `$80:F300` shows one.
  const uint16_t record = page(w, c, ARTIFACT_DP_RECORD);
  const uint32_t list = ((uint32_t)c->db << 16) + page(w, c, ARTIFACT_DP_PICTURES);
  const uint16_t at = asl16(c, step);
  const uint16_t mask = bus_r16(w, rom, (list + at) & 0xffffffu);
  ran(k, TS_ARTIFACT_PICTURE);
  const uint16_t flags = wram_r16(w, (uint16_t)(record + ACTOR_FLAGS));
  if (mask & 0x8000u) {
    PORT_COVER(artifact_masked);
    ran(k, TS_TAKEN);
    wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), (uint16_t)(flags & mask));
    ran(k, TS_ARTIFACT_AND);
  } else {
    wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), (uint16_t)(flags | mask));
    ran(k, TS_ARTIFACT_ORA);
    ran(k, TS_TAKEN);
  }
  wram_w16(w, (uint16_t)(record + ACTOR_META),
           bus_r16(w, rom, (list + at + 2) & 0xffffffu));
  ran(k, TS_ARTIFACT_SHOWN);
  // Its place: the owner's, and the step's two words. The first add takes
  // the `ASL`'s carry, and the second the first's.
  const uint16_t owner = page(w, c, ARTIFACT_DP_OWNER);
  const uint16_t row = asl16(c, step);
  const uint32_t steps = ((uint32_t)c->db << 16) + (ARTIFACT_STEPS & 0xffffu) + row;
  const uint16_t x = adc16(c, wram_r16(w, (uint16_t)(owner + ACTOR_X)),
                           bus_r16(w, rom, steps & 0xffffffu));
  const uint16_t y = adc16(c, wram_r16(w, (uint16_t)(owner + ACTOR_Y)),
                           bus_r16(w, rom, (steps + 2) & 0xffffffu));
  wram_w16(w, (uint16_t)(record + ACTOR_Y), y);
  wram_w16(w, (uint16_t)(record + ACTOR_X), x);
  ran(k, TS_ARTIFACT_PLACE);
  ran(k, TS_TAKEN);  // its `BRA`
  ran(k, TS_LDA_IMM);
  stop_a(c, k, ARTIFACT_YIELD_PC, ARTIFACT_TICKS);
}

// --- a sparkle -----------------------------------------------------------------

// `$83:B55E`: its placement, retired.
void sparkle_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LDA_DP);
  stop_a(c, k, SPARKLE_MARK_CALL_PC, page(w, c, SPARKLE_DP_PLACEMENT));
}

// `$83:B564`: where it is kept, and a record asked for, under `JSR $B616`.
void sparkle_marked(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  jsr_and_back(w, c, (uint16_t)(SPARKLE_PLACE_RETURN - 2), k);
  set_page(w, c, SPARKLE_DP_X, page(w, c, SPARKLE_DP_PLACE_X));
  const uint16_t y = page(w, c, SPARKLE_DP_PLACE_Y);
  set_page(w, c, SPARKLE_DP_Y, y);
  set_page(w, c, SPARKLE_DP_10, 0);
  set_page(w, c, SPARKLE_DP_BLINK, 0);
  set_page(w, c, SPARKLE_DP_DONE, 0);
  ran(k, TS_SPARKLE_PLACE);
  push16(w, c, SPARKLE_SET_RETURN);
  ran(k, TS_JSR);
  stop_nz(c, k, SPARKLE_ALLOC_CALL_PC, y);
}

// `$83:B61A`: its record, with no handler.
void sparkle_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(sparkle_made);
  const uint16_t r = c->a;
  set_page(w, c, SPARKLE_DP_RECORD, r);
  wram_w16(w, (uint16_t)(r + ACTOR_X), page(w, c, SPARKLE_DP_PLACE_X));
  wram_w16(w, (uint16_t)(r + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(r + ACTOR_Y), page(w, c, SPARKLE_DP_PLACE_Y));
  wram_w16(w, (uint16_t)(r + ACTOR_META_BANK), SPARKLE_PICTURE_BANK);
  wram_w16(w, (uint16_t)(r + ACTOR_META), SPARKLE_PICTURE);
  wram_w16(w, (uint16_t)(r + 0x0e), SPARKLE_RECORD_0E);
  wram_w16(w, (uint16_t)(r + 0x0c), wram_r16(w, W_SPARKLE_0008));
  wram_w16(w, (uint16_t)(r + 0x10), SPARKLE_RECORD_10);
  wram_w16(w, (uint16_t)(r + ACTOR_FLAGS),
           (uint16_t)(wram_r16(w, (uint16_t)(r + ACTOR_FLAGS)) |
                      SPARKLE_FLAGS));
  ran(k, TS_SPARKLE_MADE);
  stop_ay(c, k, SPARKLE_HANDLER_CALL_PC, 0, 0);
}

// Back in the loop from `$83:B57F`: three ticks more, or, once a player came
// near, the record let go.
static void sparkle_back(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  c->pc = (uint32_t)(c->pc & 0xff0000u) | (uint16_t)(pull16(w, c) + 1);
  const uint16_t done = page(w, c, SPARKLE_DP_DONE);
  ran(k, TS_SPARKLE_BACK);
  if (done == 0) {
    PORT_COVER(sparkle_waits);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SPARKLE_YIELD_PC, SPARKLE_TICKS);
    return;
  }
  PORT_COVER(sparkle_let_go);
  ran(k, TS_LDA_DP);
  stop_a(c, k, SPARKLE_FREE_CALL_PC, page(w, c, SPARKLE_DP_RECORD));
}

// `$83:B659`: the setup's `RTS`, and the loop's first sleep.
void sparkle_set(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  pull16(w, c);
  ran(k, TS_SPARKLE_SET);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SPARKLE_YIELD_PC, SPARKLE_TICKS);
}

// `$83:B571`: is a player near? `$80:B2A5` reads all three.
void sparkle_woke(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  push16(w, c, SPARKLE_ASK_RETURN);
  ran(k, TS_JSR);
  ran(k, TS_SPARKLE_ASK);
  stop_axy(c, k, SPARKLE_ASK_CALL_PC, SPARKLE_NEAR, page(w, c, SPARKLE_DP_X),
           page(w, c, SPARKLE_DP_Y));
}

// `$83:B58A`: a player came near, or a frame of the blink, or the
// countdown's end and its tick.
void sparkle_asked(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  const uint16_t found = c->a;
  ran(k, TS_SPARKLE_FOUND_TEST);
  if (found != 0) {
    PORT_COVER(sparkle_found);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SPARKLE_FOUND_SOUND_PC, SPARKLE_SFX_FOUND);
    return;
  }
  const uint16_t left = (uint16_t)(page(w, c, SPARKLE_DP_BLINK) - 1);
  ran(k, TS_SPARKLE_COUNT);
  if (!(left & 0x8000u)) {
    PORT_COVER(sparkle_blinked);
    set_page(w, c, SPARKLE_DP_BLINK, left);
    // `AND #8 : LSR : LSR`: the second picture while bit 3 is set.
    const uint16_t which = (uint16_t)((left & SPARKLE_BLINK_BIT) >> 2);
    set_c(c, false);
    wram_w16(w, (uint16_t)(page(w, c, SPARKLE_DP_RECORD) + ACTOR_META),
             rom_word(rom, ((uint32_t)(c->pc >> 16) << 16) + SPARKLE_PICTURES +
                               which));
    ran(k, TS_SPARKLE_BLINK);
    sparkle_back(w, c, k);
    return;
  }
  ran(k, TS_TAKEN);
  push16(w, c, left);
  const uint16_t samples = wram_r16(w, W_APU_SOUNDS);
  cmp16(c, samples, SPARKLE_SOUNDS);
  ran(k, TS_SPARKLE_SOUNDS);
  if (samples == SPARKLE_SOUNDS) {
    PORT_COVER(sparkle_ticked);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SPARKLE_TICK_SOUND_PC, SPARKLE_SFX_TICK);
    return;
  }
  PORT_COVER(sparkle_quiet);
  ran(k, TS_TAKEN);
  sparkle_heard(w, rom, c, k);
}

// `$83:B5B3`: the countdown started again.
void sparkle_heard(Wram* w, const Rom* rom, PortCpu* c,
                   ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, SPARKLE_DP_BLINK, SPARKLE_BLINK);
  pull16(w, c);  // `PLA`
  ran(k, TS_SPARKLE_AGAIN);
  sparkle_back(w, c, k);
}

// `$83:B5C8`: its record's countdown cleared and its picture bank changed,
// and the last sound.
void sparkle_pictured(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = page(w, c, SPARKLE_DP_RECORD);
  wram_w16(w, (uint16_t)(record + 0x0e), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), SPARKLE_GONE_PICTURE_BANK);
  ran(k, TS_SPARKLE_PICTURED);
  stop_a(c, k, SPARKLE_GONE_SOUND_PC, SPARKLE_SFX_GONE);
}

// `$83:B5E4`: done, and back to the loop, which lets the record go.
void sparkle_gone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, SPARKLE_DP_DONE,
           (uint16_t)(page(w, c, SPARKLE_DP_DONE) - 1));
  ran(k, TS_SPARKLE_GONE);
  sparkle_back(w, c, k);
}

// `$83:B1EB`: its record, as a puff's, and its sound.
void piece_made(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  puff_record(w, c, PIECE_PICTURE, PIECE_PICTURE_BANK, PIECE_FLAGS);
  ran(k, TS_PIECE_MADE);
  stop_a(c, k, PIECE_SOUND_CALL_PC, PIECE_SOUND);
}

// `$83:B226`: its pictures.
void piece_heard(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_PIECE_HEARD);
  stop_a(c, k, PIECE_PICTURES_CALL_PC, PIECE_PICTURES);
}

// --- the colour pulse's setup ------------------------------------------------

// `$80:A0EF`: the colour without its green is both where the pulse starts and
// where it turns up again.
void pulse_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t floor = (uint16_t)(wram_r16(w, W_PALCYCLE_PULSE_LEVEL) &
                                    PALCYCLE_PULSE_NO_GREEN);
  set_page(w, c, PALCYCLE_PULSE_DP_FLOOR, floor);
  set_page(w, c, PALCYCLE_PULSE_DP_NOW, floor);
  set_page(w, c, PALCYCLE_PULSE_DP_STEP, PALCYCLE_PULSE_STEP);
  ran(k, TS_PULSE_ENTER);
  stop_a(c, k, PALCYCLE_PULSE_YIELD_PC, PALCYCLE_PULSE_TICKS);
}

// --- the big figure's start, and the saucer's --------------------------------

// `JSL` to a routine that is done here, and its `RTL`: the return is left on
// the stack below as the ROM leaves it.
static void jsl_and_back(Wram* w, PortCpu* c, uint16_t jsl_at) {
  push8(w, c, (uint8_t)(c->pc >> 16));
  push16(w, c, (uint16_t)(jsl_at + 3));
  pull16(w, c);
  pull8(w, c);
}

// --- the monster potion -----------------------------------------------------

// `$80:D9B3`: the change's pictures, by the player.
void monster_pictured(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  ran(k, TS_MONSTER_PICTURES);
  stop_a(c, k, MONSTER_PICTURES_CALL_PC,
         rom_word(rom, MONSTER_PICTURES + page(w, c, POSE_DP_PICTURES_ROW)));
}

// `$80:D9BC`, after them: the monster's words, and the swap, which reads A
// and Y.
void monster_begun(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(monster_begun);
  set_page(w, c, MONSTER_DP_FRAMES_LEFT, MONSTER_FRAMES);
  set_page(w, c, POSE_DP_PICTURES_SET, 0x0001);
  set_page(w, c, PSN_DP_FIRE_A, 0);
  set_page(w, c, PSN_DP_FIRE_B, 0);
  set_page(w, c, PSN_DP_T3_TAIL, 0);
  set_page(w, c, PSN_DP_DIR_HELD, MONSTER_FACING);
  set_page(w, c, PSN_DP_DIR, 0);
  set_page(w, c, PLAYER_DP_STATE, PLAYER_STATE_MONSTER);
  set_page(w, c, FLASHING_DP_ENDS_BY, MONSTER_ENDS_BY);
  ran(k, TS_MONSTER_BEGUN);
  stop_ay(c, k, MONSTER_SWAP_CALL_PC, MONSTER_WEAPON, MONSTER_ITEM);
}

// --- a player out by the exit -----------------------------------------------

// `$80:FB00`: the player's weight off the level's load, to the `JSR` that
// leaves them untouchable. The `BMI` after is not taken: below nought it
// spins, and `TS_NEEDS_PLAYER_LOAD` turns that down. The difference leaves
// C and V.
void player_left(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_c(c, true);
  const uint16_t load = sbc16(c, wram_r16(w, W_SPAWN_LOAD), PLAYER_LOAD);
  wram_w16(w, W_SPAWN_LOAD, load);
  ran(k, TS_LEFT_LOAD);
  ran(k, TS_BRANCH);
  stop_nz(c, k, PLAYER_LEFT_CALL_PC, load);
}

// `$80:FAF6`: the state ended, by the routine at `$72`, if it has one: one
// of several, so all three go on, with A its address less one.
void player_leaves(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t ends_by = page(w, c, FLASHING_DP_ENDS_BY);
  ran(k, TS_LEAVE_ENDS_ASK);
  if (ends_by == 0) {
    PORT_COVER(player_leaves_as_is);
    ran(k, TS_TAKEN);
    player_left(w, rom, c, k);
    return;
  }
  // `PEA $FAFF : DEC : PHA : RTS`.
  PORT_COVER(player_leaves_ended);
  push16(w, c, PLAYER_LEAVES_BACK);
  const uint16_t to = (uint16_t)(ends_by - 1);
  push16(w, c, to);
  ran(k, TS_LEAVE_ENDS);
  c->a = to;
  set_nz16(c, to);
  stop_with(c, k, PLAYER_LEAVES_RTS_PC, TS_READS_AXY);
}

// `$80:FB18`, after the rest: their side of the panel, whose `BNE` reads
// only Z.
void player_left_panel(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_LEFT_PANEL);
  stop_nz(c, k, PLAYER_LEFT_PANEL_CALL_PC, page(w, c, PLAYER_DP_INDEX));
}

// `$80:FB1E`: a picture of nothing, and the player out; eighty ticks.
void player_left_shown(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, (uint16_t)(page(w, c, POSE_DP_RECORD) + ACTOR_META),
           PLAYER_LEFT_PICTURE);
  wram_w16(w, (uint16_t)(W_PLAYERS_OUT + page(w, c, PLAYER_DP_INDEX)), 0x0001);
  ran(k, TS_LEFT_SHOWN);
  stop_a(c, k, PLAYER_LEFT_SLEEP_PC, PLAYER_LEFT_TICKS);
}

// `LDA #$7FFF`, to the long sleep.
static void player_gone_sleeps(PortCpu* c, ThreadStretchWork* k) {
  ran(k, TS_LDA_IMM);
  stop_a(c, k, PLAYER_GONE_SLEEP_PC, PLAYER_GONE_TICKS);
}

// `$80:FB35`: with a record for each player the two words differ from the
// first alone, and the player's is let go. Then the long sleep.
void player_gone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t first = wram_r16(w, W_PLAYER_RECORDS);
  set_c(c, false);
  const uint16_t both = adc16(c, first, wram_r16(w, W_PLAYER_RECORDS + 2));
  cmp16(c, both, first);
  ran(k, TS_GONE_RECORDS);
  if (both == first) {
    PORT_COVER(player_gone_alone);
    ran(k, TS_TAKEN);
  } else {
    PORT_COVER(player_gone_let_go);
    wram_w16(w, (uint16_t)(W_PLAYER_RECORDS + page(w, c, PLAYER_DP_INDEX)), 0);
    ran(k, TS_GONE_CLEARED);
  }
  player_gone_sleeps(c, k);
}

// `$80:FB50`: `BRA`, and the long sleep again. A thread wakes here only after
// 32,767 frames, nine minutes on, so only a two-player game played on that
// long after one player went out by the exit brings it.
void player_gone_again(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  PORT_COVER(player_gone_again);
  ran(k, TS_BRANCH);
  ran(k, TS_TAKEN);
  player_gone_sleeps(c, k);
}

// `$80:DA54`: the monster ended. With its routine still at `$72` it is the
// exit asking, and there is nothing to show: its words cleared, and to the
// `JSR` that gives the hands back. Otherwise the potion's end, which loads
// what it uses.
void monster_ends(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t ends_by = page(w, c, FLASHING_DP_ENDS_BY);
  set_nz16(c, ends_by);  // `LDA $72`, which nothing after sets again
  ran(k, TS_MONSTER_ENDS_ASK);
  if (ends_by == 0) {
    stop(c, k, MONSTER_ENDS_SHOWN_PC);
    return;
  }
  PORT_COVER(monster_ends_unshown);
  ran(k, TS_TAKEN);
  monster_ends_after(w, rom, c, k);
}

// `$80:DA5E`, the potion spent and the player's handler and touch put away:
// the end's pictures, by the player, read through the data bank.
void monster_ends_shown(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  PORT_COVER(monster_ends_pictured);
  ran(k, TS_MONSTER_ENDS_PICTURES);
  stop_a(c, k, MONSTER_ENDS_PICTURES_CALL_PC,
         bus_r16(w, rom,
                 (((uint32_t)c->db << 16) + MONSTER_ENDS_PICTURES +
                  page(w, c, POSE_DP_PICTURES_ROW)) &
                     0xffffffu));
}

// `$80:DA67`: its words cleared, and to the `JSR` that gives the hands back,
// which loads what it uses.
void monster_ends_after(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  if (c->pc == MONSTER_ENDS_AFTER_PC) PORT_COVER(monster_ends_shown);
  set_page(w, c, MONSTER_DP_PUNCH, 0);
  set_page(w, c, POSE_DP_PICTURES_SET, 0);
  set_page(w, c, PLAYER_DP_STATE, 0);
  set_page(w, c, FLASHING_DP_ENDS_BY, 0);
  ran(k, TS_MONSTER_ENDED);
  stop(c, k, MONSTER_ENDS_CALL_PC);
}

// --- the monster's punch, standing ------------------------------------------

// `JSR $F051` at `jsr_at`: the fist's box. With the cycle at nought it only
// returns, A nought, to code that is not known here; otherwise its four
// sides and who is punching go to page zero, and it stops at the `JSL` that
// tells those in it, which loads what it uses. The sums leave C and V.
static void punch_told(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k, uint16_t jsr_at) {
  push16(w, c, (uint16_t)(jsr_at + 2));
  ran(k, TS_JSR);
  const uint16_t cycle = page(w, c, POSE_DP_CYCLE);
  ran(k, TS_PUNCH_TOLD_HEAD);
  if (cycle == 0) {
    PORT_COVER(punch_told_nobody);
    ran(k, TS_TAKEN);
    pull16(w, c);
    ran(k, TS_RTS);
    c->a = cycle;
    set_nz16(c, cycle);
    stop_return(c, k, (c->pc & 0xff0000u) | (uint16_t)(jsr_at + 3));
    return;
  }
  PORT_COVER(punch_told);
  const uint16_t at = asl16(c, asl16(c, page(w, c, PSN_DP_DIR_HELD)));
  const uint32_t boxes = (c->pc & 0xff0000u) | POSE_PUNCH_BOXES;
  static const uint16_t SIDES[] = {W_BOX_LEFT, W_BOX_RIGHT, W_BOX_TOP,
                                   W_BOX_BOTTOM};
  for (int side = 0; side < 4; side++) {
    // `LDA $30 : PHA`, the left, `PLA`, the right; then the same for `$32`.
    uint16_t from;
    if (side % 2 == 0) {
      from = page(w, c, side == 0 ? STEP_DP_X : STEP_DP_Y);
      push16(w, c, from);
    } else {
      from = pull16(w, c);
    }
    set_c(c, false);
    wram_w16(w, SIDES[side],
             adc16(c, from, rom_word(rom, boxes + (uint16_t)(at + 2 * side))));
  }
  const uint16_t id =
      rom_word(rom, ((c->pc & 0xff0000u) | POSE_PUNCH_IDS) +
                        page(w, c, POSE_DP_PICTURES_ROW));
  wram_w16(w, W_BOX_ID, id);
  ran(k, TS_PUNCH_BOX);
  stop_nz(c, k, PUNCH_TELL_PC, id);
}

// `$80:EF82`, back from the sound: the first picture's box.
void punch_first(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  punch_told(w, rom, c, k, PUNCH_FIRST_JSR);
}

// `$80:EF8F`, four ticks on: the second picture, `$80:F300`, which reads A.
void punch_again(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_c(c, false);
  const uint16_t picture =
      adc16(c, page(w, c, POSE_DP_PUNCH_PICTURE), PUNCH_NEXT_PICTURE);
  ran(k, TS_PUNCH_AGAIN);
  stop_a(c, k, PUNCH_SHOW_CALL_PC, picture);
}

// `$80:EF98`, its picture shown: the cycle at two, and its box.
void punch_second(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, POSE_DP_CYCLE, PUNCH_SECOND_CYCLE);
  ran(k, TS_PUNCH_SECOND);
  punch_told(w, rom, c, k, PUNCH_SECOND_JSR);
}

// `$80:EFAA`, four ticks on: `INC $18`, and the box again.
void punch_third(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_page(w, c, POSE_DP_CYCLE, (uint16_t)(page(w, c, POSE_DP_CYCLE) + 1));
  ran(k, TS_PUNCH_THIRD);
  punch_told(w, rom, c, k, PUNCH_THIRD_JSR);
}

// `$80:EFB9`, four ticks on: the cycle back to nought, and the pose's `RTS`.
void punch_over(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, POSE_DP_CYCLE, 0);
  ran(k, TS_PUNCH_OVER);
  stop_return(c, k, PUNCH_RTS_PC);
}

// --- the fourth's tile, broken open -----------------------------------------

// `$80:EA02`, back from the block: the place and the way, and on into
// `$82:DC57`.
void fourth_prize(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  set_c(c, false);
  c->x = adc16(c, page(w, c, WALK_DP_X), FOURTH_PRIZE_ACROSS);
  set_c(c, true);
  c->y = sbc16(c, page(w, c, WALK_DP_Y), FOURTH_PRIZE_UP);
  c->a = page(w, c, WALK_DP_FACING);
  push8(w, c, (uint8_t)(c->pc >> 16));
  push16(w, c, FOURTH_PRIZE_RETURN);
  ran(k, TS_FOURTH_BACK);
  fourth_draw(w, rom, c, k);
}

// `$82:DC57`: what a broken tile leaves at X and Y, by a byte at random, for
// one facing the way in A. The player's fourth tile calls it, and so does
// the bazooka's shot (`port/shot5.h`). Nothing, or a way it does not want,
// is its `RTL`; a thing is put back in the level's list, `$80:C97F`, which
// reads all three; and the thread beside the player is begun.
void fourth_draw(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  push16(w, c, c->x);
  wram_w16(w, W_FOURTH_FACING, c->a);
  c->pc = FOURTH_PRIZE_DRAW_PC;
  jsl_and_back(w, c, (uint16_t)FOURTH_PRIZE_DRAW_PC);
  ran(k, TS_FOURTH_DRAW);
  const uint16_t drawn = draw(w, c, k);
  const uint16_t prize = rom_word(rom, FOURTH_PRIZES + drawn) & 0x00ffu;
  c->x = pull16(w, c);
  c->a = prize;
  cmp16(c, prize, FOURTH_PRIZE_NONE);
  ran(k, TS_FOURTH_PRIZE);
  if (prize == FOURTH_PRIZE_NONE) {
    PORT_COVER(fourth_prize_none);
    ran(k, TS_TAKEN);
    stop_return(c, k, FOURTH_PRIZE_RTL_PC);
    return;
  }
  cmp16(c, prize, FOURTH_PRIZE_BESIDE);
  ran(k, TS_FOURTH_NOT_NONE);
  if (prize != FOURTH_PRIZE_BESIDE) {
    PORT_COVER(fourth_prize_item);
    stop_with(c, k, FOURTH_PRIZE_ITEM_PC, TS_READS_AXY);
    return;
  }
  ran(k, TS_TAKEN);
  // `CMP #6 : BEQ : BCC` and `CMP #$0E : BCC`: not between the two.
  const uint16_t facing = wram_r16(w, W_FOURTH_FACING);
  c->a = facing;
  cmp16(c, facing, FOURTH_FACING_LOW);
  ran(k, TS_FOURTH_FACING);
  const bool low = facing <= FOURTH_FACING_LOW;
  if (facing != FOURTH_FACING_LOW) ran(k, TS_BRANCH);
  if (low) ran(k, TS_TAKEN);
  if (!low) {
    cmp16(c, facing, FOURTH_FACING_HIGH);
    ran(k, TS_FOURTH_FACING_B);
    if (facing < FOURTH_FACING_HIGH) {
      PORT_COVER(fourth_prize_away);
      ran(k, TS_TAKEN);
      stop_return(c, k, FOURTH_PRIZE_RTL_PC);
      return;
    }
  }
  PORT_COVER(fourth_prize_beside);
  set_c(c, true);
  set_page(w, c, 0x00, sbc16(c, c->x, FOURTH_BESIDE_LEFT));
  set_c(c, true);
  set_page(w, c, 0x02, sbc16(c, c->y, FOURTH_BESIDE_UP));
  ran(k, TS_FOURTH_BESIDE);
  stop_ay(c, k, FOURTH_PRIZE_THREAD_PC, FOURTH_BESIDE_THREAD,
          FOURTH_BESIDE_THREAD_BANK);
}

// The four words of an upload for `boss_bg_queue_one`, in the order both
// starts store them; then the queue, which loads what it uses.
static void upload_words(Wram* w, PortCpu* c, ThreadStretchWork* k,
                         uint16_t src, uint16_t bank, uint32_t pc) {
  wram_w16(w, W_BOSS_BG_ONE_SRC, src);
  wram_w16(w, W_BOSS_BG_ONE_BANK, bank);
  wram_w16(w, W_BOSS_BG_ONE_BYTES, FIGURE_TILES_BYTES);
  wram_w16(w, W_BOSS_BG_ONE_VRAM, FIGURE_TILES_VRAM);
  stop_nz(c, k, pc, FIGURE_TILES_VRAM);
}

// `$82:9569`: its weight, and its colours, `$82:8138`, which reads A and Y.
void figure_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  load_up(w, c, FIGURE_LOAD);
  push16(w, c, FIGURE_START_RETURN);
  ran(k, TS_FIGURE_ENTER);
  ran(k, TS_FIGURE_COLOURS);
  stop_ay(c, k, FIGURE_COLOURS_CALL_PC, FIGURE_COLOURS, FIGURE_COLOURS_BANK);
}

// `$82:94EE`: its tiles queued.
void figure_coloured(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_FIGURE_COLOURED);
  upload_words(w, c, k, FIGURE_TILES, FIGURE_TILES_BANK, FIGURE_QUEUE_CALL_PC);
}

// `$82:9511`: `JSL $82:80E0`, which is `LDA $1D54 : RTL`, and while that is
// not zero its tiles have not all gone up. Then it is placed, and its first
// part asked for.
void figure_waited(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  jsl_and_back(w, c, (uint16_t)c->pc);
  const uint16_t cursor = wram_r16(w, W_BG_DMA_CURSOR);
  ran(k, TS_FIGURE_WAIT_ASK);
  if (cursor != 0) {
    PORT_COVER(figure_waits);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, FIGURE_YIELD_PC, 0x0001);
    return;
  }
  PORT_COVER(figure_placed);
  wram_w16(w, W_BOSS_PLANE_AT_X, FIGURE_PLANE_AT_X);
  wram_w16(w, W_BOSS_PLANE_AT_Y, FIGURE_PLANE_AT_Y);
  wram_w16(w, W_BOSS_X, page(w, c, FIGURE_DP_PLACE_X));
  const uint16_t y = page(w, c, FIGURE_DP_PLACE_Y);
  set_page(w, c, BOSS_DP_HOME_Y, y);
  wram_w16(w, W_BOSS_Y, y);
  set_page(w, c, BOSS_DP_TIMER, 0);
  push16(w, c, FIGURE_PART_RETURNS[0]);
  ran(k, TS_FIGURE_PLACED);
  stop_nz(c, k, FIGURE_PART_CALL_PC, y);
}

// `$82:94B8`, with the part's record in A: kept on the figure's page, and
// the next asked for; after the fourth, the figure's words, its handler, and
// `JSR $89D2` to choose what it does first.
void figure_part(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t record = c->a;
  wram_w16(w, (uint16_t)(record + ACTOR_X), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Z), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_Y), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_META_BANK), 0);
  wram_w16(w, (uint16_t)(record + ACTOR_COLLIDE_ID), FIGURE_PART_COLLIDE_ID);
  wram_w16(w, (uint16_t)(record + ACTOR_THREAD),
           wram_r16(w, W_SCHED_CUR_TASK));
  const uint16_t flags = (uint16_t)(wram_r16(w, (uint16_t)(record + ACTOR_FLAGS)) |
                                    FIGURE_PART_FLAGS);
  wram_w16(w, (uint16_t)(record + ACTOR_FLAGS), flags);
  ran(k, TS_FIGURE_PART);

  const uint16_t back = pull16(w, c);
  int part = 0;
  while (FIGURE_PART_RETURNS[part] != back) part++;
  set_page(w, c, (uint8_t)(BOSS_PARTS_DP_FIRST + part * BOSS_PARTS_DP_STRIDE),
           record);
  if (part < FIGURE_PARTS - 1) {
    PORT_COVER(figure_part_made);
    push16(w, c, FIGURE_PART_RETURNS[part + 1]);
    ran(k, TS_FIGURE_PART_KEPT);
    stop_nz(c, k, FIGURE_PART_CALL_PC, flags);
    return;
  }

  // `$82:9545`, after the fourth.
  PORT_COVER(figure_parts_made);
  set_page(w, c, BOSS_DP_FACING, 0);
  set_page(w, c, BOSS_DP_DEAD, 0);
  set_page(w, c, BOSS_DP_HIT, 0);
  set_page(w, c, BOSS_DP_FLASH_LEFT, 0);
  set_page(w, c, BOSS_DP_STRIDE_LEFT, 0);
  set_page(w, c, BOSS_DP_STRIDE, 0);
  ran(k, TS_FIGURE_PARTS_KEPT);
  // `JSR $94A4`: none of the four spits out.
  push16(w, c, 0x9553);
  for (uint8_t at = 0; at < 4 * 8; at += 8)
    set_page(w, c, (uint8_t)(BOSS_DP_SPIT_RECORD + at), BOSS_SPIT_NONE);
  set_page(w, c, BOSS_DP_SPIT, 0);
  set_page(w, c, BOSS_DP_SPITS, 0);
  pull16(w, c);
  ran(k, TS_FIGURE_NO_SPITS);

  ran(k, TS_FIGURE_HANDLER);
  c->a = FIGURE_HANDLER;
  c->y = FIGURE_HANDLER_BANK;
  set_nz16(c, FIGURE_HANDLER_BANK);
  thread_set_handler(w, c);
  ran(k, TS_SET_HANDLER);
  set_page(w, c, FIGURE_DP_3C, FIGURE_3C);
  set_page(w, c, BOSS_DP_TEMPER, BOSS_TEMPER_CALM);
  pull16(w, c);
  ran(k, TS_FIGURE_CALM);

  push16(w, c, FIGURE_CHOOSE_RETURN);
  ran(k, TS_JSR);
  stop_nz(c, k, BOSS_CHOOSE_PC, BOSS_TEMPER_CALM);
}

// `$82:873C`: its weight, and its colours.
void saucer_enter(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  load_up(w, c, SAUCER_LOAD);
  ran(k, TS_SAUCER_ENTER);
  stop_ay(c, k, SAUCER_COLOURS_CALL_PC, SAUCER_COLOURS, SAUCER_COLOURS_BANK);
}

// `$82:8750`: where it is, and the figure `boss_bg_queue` is to draw.
void saucer_coloured(Wram* w, const Rom* rom, PortCpu* c,
                     ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_BOSS_X, page(w, c, SAUCER_DP_PLACE_X));
  wram_w16(w, W_BOSS_Y, page(w, c, SAUCER_DP_PLACE_Y));
  wram_w16(w, BOSS_BG_DP_SRC, SAUCER_FIGURE);
  wram_w16(w, BOSS_BG_DP_SRC_BANK, SAUCER_FIGURE_BANK);
  ran(k, TS_SAUCER_COLOURED);
  stop_nz(c, k, SAUCER_DRAW_CALL_PC, SAUCER_FIGURE_BANK);
}

// `$82:876A`: its tiles queued.
void saucer_drawn(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  ran(k, TS_SAUCER_DRAWN);
  upload_words(w, c, k, SAUCER_TILES, FIGURE_TILES_BANK, SAUCER_QUEUE_CALL_PC);
}

// `$82:8786`, and `JSR $84CE` as far as its call: its words, and who is
// nearest to where it is.
void saucer_queued(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, SAUCER_DP_LIGHTS_WAIT, 0x0001);
  set_page(w, c, SAUCER_DP_LIGHTS_PHASE, 0);
  set_page(w, c, SAUCER_DP_FACING, 0);
  set_page(w, c, SAUCER_DP_12, 0);
  set_page(w, c, SAUCER_DP_SHOT_WAIT, 0);
  set_page(w, c, SAUCER_DP_REACH, 0);
  set_page(w, c, SAUCER_DP_HATCH, 0xffff);
  set_page(w, c, SAUCER_DP_HEALTH, SAUCER_FULL_HEALTH);
  set_page(w, c, SAUCER_DP_SHOTS_LEFT, SAUCER_SHOTS);
  push16(w, c, SAUCER_START_RETURN);
  ran(k, TS_SAUCER_QUEUED);
  set_page(w, c, SAUCER_DP_STATE, SAUCER_STATE_HUNT);
  ran(k, TS_SAUCER_NEAREST_ASK);
  stop_xy(c, k, SAUCER_NEAREST_CALL_PC, wram_r16(w, W_BOSS_X),
          wram_r16(w, W_BOSS_Y));
}

// --- the saucer shot down ----------------------------------------------------

// `$82:87C0`: whoever hit it last is paid.
void saucer_shot_down(Wram* w, const Rom* rom, PortCpu* c,
                      ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(saucer_downed_paid);
  ran(k, TS_SAUCER_SHOT_DOWN);
  pay(c, k, SAUCER_SCORE_CALL_PC, SAUCER_AWARD, page(w, c, SAUCER_DP_HIT_BY));
}

// `$82:883F`, and `$82:88E5` after its plane has gone up: the mosaic off at
// the frame's end.
static void saucer_mosaic_off_ask(PortCpu* c, ThreadStretchWork* k,
                                  uint32_t call) {
  ran(k, TS_LDA_LDY_IMM);
  stop_ay(c, k, call, SAUCER_JOB_MOSAIC_OFF, SAUCER_JOB_BANK);
}

// `$82:87C9`: counted by the side that hit it, and `JSR $8835`, to shut its
// hatch if it is open: the hatch's record freed, which reads A.
void saucer_scored(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  const uint16_t hit_by = page(w, c, SAUCER_DP_HIT_BY);
  ran(k, TS_SAUCER_SCORED);
  jsl_and_back(w, c, 0x87d1u);
  const uint16_t at = killer_side(w, c, k, hit_by);
  count(w, c, (uint16_t)(W_SAUCERS_DOWNED_BY_SIDE + at), 1);
  push16(w, c, SAUCER_DEATH_RETURN);
  const uint16_t hatch = page(w, c, SAUCER_DP_HATCH);
  cmp16(c, hatch, 0xffffu);
  ran(k, TS_SAUCER_COUNTED);
  if (hatch == 0xffffu) {
    PORT_COVER(saucer_downed_shut);
    ran(k, TS_TAKEN);
    saucer_mosaic_off_ask(c, k, SAUCER_MOSAIC_OFF_CALL_PC);
    return;
  }
  PORT_COVER(saucer_downed_open);
  push16(w, c, SAUCER_DEATH_HATCH_RETURN);
  ran(k, TS_SAUCER_HATCH_ASK);
  stop_a(c, k, SAUCER_HATCH_FREE_CALL_PC, page(w, c, SAUCER_DP_HATCH));
}

// `$82:849C`: its hatch freed, and no more hits.
void saucer_hatch_freed(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, SAUCER_DP_HATCH, 0xffffu);
  ran(k, TS_SAUCER_HATCH_FREED);
  stop_ay(c, k, SAUCER_UNHANDLED_CALL_PC, 0, 0);
}

// `$82:883F`, back from shutting it.
void saucer_mosaic_off(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  saucer_mosaic_off_ask(c, k, SAUCER_MOSAIC_OFF_CALL_PC);
}

// `$82:8849`: its colours, by the tick, and the sound on the flash's.
static void saucer_fall(Wram* w, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t flash = wram_r16(w, W_SCHED_TICK) & SAUCER_FALL_TICK_BIT;
  ran(k, TS_SAUCER_FALL_TICK);
  if (flash != 0) {
    PORT_COVER(saucer_falls_flashing);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SAUCER_FALL_SOUND_CALL_PC, SAUCER_FALL_SOUND);
    return;
  }
  PORT_COVER(saucer_falls_lit);
  ran(k, TS_LDA_LDY_IMM);
  stop_ay(c, k, SAUCER_OWN_COLOURS_CALL_PC, SAUCER_COLOURS,
          SAUCER_COLOURS_BANK);
}

void saucer_falls(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  saucer_fall(w, c, k);
}

// `$82:8864`, and `$82:88A9` after the last shake: the flash's colours.
static void saucer_flash_ask(PortCpu* c, ThreadStretchWork* k, uint32_t call) {
  ran(k, TS_LDA_LDY_IMM);
  stop_ay(c, k, call, SAUCER_FALL_COLOURS, SAUCER_FALL_COLOURS_BANK);
}

void saucer_fall_heard(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  saucer_flash_ask(c, k, SAUCER_FLASH_CALL_PC);
}

// A draw from `rng`, in A, as a shake: `AND #$0007 : SEC : SBC #$0003 : CLC
// : ADC place : SEC : SBC #from`, where the picture is drawn from. The last
// difference leaves C and V.
static uint16_t saucer_shake(PortCpu* c, uint16_t place, uint16_t from) {
  set_c(c, true);
  uint16_t at = sbc16(c, (uint16_t)(c->a & SAUCER_SHAKE_MASK), SAUCER_SHAKE_LEFT);
  set_c(c, false);
  at = adc16(c, at, place);
  set_c(c, true);
  return sbc16(c, at, from);
}

// `$82:8872`, with a draw: the picture shaken across, and another draw,
// which reads only the carry.
void saucer_shake_x(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  const uint16_t x = saucer_shake(c, wram_r16(w, W_BOSS_X), SAUCER_PICTURE_X_FROM);
  wram_w16(w, W_SAUCER_PICTURE_X, x);
  ran(k, TS_SAUCER_SHAKE_X);
  stop_nz(c, k, SAUCER_SHAKE_Y_CALL_PC, x);
}

// `$82:8888`, with another: ...and up or down, and two ticks' sleep.
void saucer_shake_y(Wram* w, const Rom* rom, PortCpu* c,
                    ThreadStretchWork* k) {
  (void)rom;
  wram_w16(w, W_SAUCER_PICTURE_Y,
           saucer_shake(c, wram_r16(w, W_BOSS_Y), SAUCER_PICTURE_Y_FROM));
  ran(k, TS_SAUCER_SHAKE_Y);
  stop_a(c, k, SAUCER_SHAKE_SLEEP_PC, SAUCER_SHAKE_TICKS);
}

// `$82:88A1`: another shake, until a tick with none of bits 1-4.
void saucer_shake_woke(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  const uint16_t more = wram_r16(w, W_SCHED_TICK) & SAUCER_FALL_TICK_MASK;
  ran(k, TS_SAUCER_FALL_WOKE);
  if (more != 0) {
    ran(k, TS_TAKEN);
    saucer_fall(w, c, k);
    return;
  }
  PORT_COVER(saucer_fallen);
  saucer_flash_ask(c, k, SAUCER_LAST_FLASH_CALL_PC);
}

// `$82:88B3`: the sound once more.
void saucer_last_flashed(Wram* w, const Rom* rom, PortCpu* c,
                         ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SAUCER_LAST_SOUND_CALL_PC, SAUCER_FALL_SOUND);
}

// `$82:88BA`: fifteen mosaics to come, and the first queued.
void saucer_last_heard(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  set_page(w, c, SAUCER_DP_MOSAICS_LEFT, SAUCER_MOSAICS);
  ran(k, TS_SAUCER_LAST_HEARD);
  stop_ay(c, k, SAUCER_MOSAIC_CALL_PC, SAUCER_JOB_MOSAIC, SAUCER_JOB_BANK);
}

// `$82:88C9`: two ticks between them.
void saucer_mosaic_queued(Wram* w, const Rom* rom, PortCpu* c,
                          ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SAUCER_MOSAIC_SLEEP_PC, SAUCER_MOSAIC_TICKS);
}

// `$82:88D0`: the next, or its plane cleared after the last, which loads
// what it uses.
void saucer_mosaic_woke(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)rom;
  count(w, c, (uint16_t)(c->d + SAUCER_DP_MOSAICS_LEFT), -1);
  ran(k, TS_SAUCER_MOSAIC_COUNT);
  if (page(w, c, SAUCER_DP_MOSAICS_LEFT) != 0) {
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_LDY_IMM);
    stop_ay(c, k, SAUCER_MOSAIC_CALL_PC, SAUCER_JOB_MOSAIC, SAUCER_JOB_BANK);
    return;
  }
  PORT_COVER(saucer_mosaics_over);
  stop(c, k, SAUCER_PLANE_CLEAR_CALL_PC);
}

// `$82:88D8`: a tick's sleep.
void saucer_plane_waits(Wram* w, const Rom* rom, PortCpu* c,
                        ThreadStretchWork* k) {
  (void)w;
  (void)rom;
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SAUCER_PLANE_SLEEP_PC, SAUCER_PLANE_TICKS);
}

// `$82:88DF`: `JSL $82:80E0`, which is `LDA $1D54 : RTL`, and while that is
// not zero its plane has not all been cleared.
void saucer_plane_woke(Wram* w, const Rom* rom, PortCpu* c,
                       ThreadStretchWork* k) {
  (void)rom;
  jsl_and_back(w, c, (uint16_t)c->pc);
  const uint16_t cursor = wram_r16(w, W_BG_DMA_CURSOR);
  ran(k, TS_FIGURE_WAIT_ASK);
  if (cursor != 0) {
    PORT_COVER(saucer_plane_clearing);
    ran(k, TS_TAKEN);
    ran(k, TS_LDA_IMM);
    stop_a(c, k, SAUCER_PLANE_SLEEP_PC, SAUCER_PLANE_TICKS);
    return;
  }
  PORT_COVER(saucer_plane_cleared);
  saucer_mosaic_off_ask(c, k, SAUCER_LAST_MOSAIC_OFF_CALL_PC);
}

// `$82:88EF`: back from `JSR $8835`, and its weight off the level's load,
// and the thread's `RTL` with A the load.
void saucer_gone(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  (void)rom;
  PORT_COVER(saucer_gone);
  pull16(w, c);
  set_c(c, true);
  const uint16_t load = sbc16(c, wram_r16(w, W_SPAWN_LOAD), SAUCER_LOAD);
  wram_w16(w, W_SPAWN_LOAD, load);
  ran(k, TS_SAUCER_GONE);
  c->a = load;
  set_nz16(c, load);
  stop_return(c, k, SAUCER_ENDS_PC);
}

// `$82:84DD`, with the nearest record in X: the spot on the side it is on,
// as `port/saucer.c`'s `take_aim` sets it, and back for the first sleep.
void saucer_aimed(Wram* w, const Rom* rom, PortCpu* c, ThreadStretchWork* k) {
  const uint16_t nearest = c->x;
  const uint16_t me = wram_r16(w, W_BOSS_X);
  cmp16(c, me, wram_r16(w, (uint16_t)(nearest + ACTOR_X)));
  const uint16_t side = flag(c, PORT_P_C) ? 2 : 0;
  set_c(c, false);
  set_page(w, c, SAUCER_DP_AIM_X,
           adc16(c, rom_word(rom, (uint32_t)SAUCER_BANK << 16 |
                                      (uint16_t)(SAUCER_SPOT_ASIDE + side)),
                 me));
  set_c(c, false);
  set_page(w, c, SAUCER_DP_LINE_X,
           adc16(c, rom_word(rom, (uint32_t)SAUCER_BANK << 16 |
                                      (uint16_t)(SAUCER_LINE_ASIDE + side)),
                 me));
  set_page(w, c, SAUCER_DP_REAIM_WAIT, 0x0001);
  pull16(w, c);
  ran(k, TS_SAUCER_AIMED);
  ran(k, TS_LDA_IMM);
  stop_a(c, k, SAUCER_YIELD_PC, SAUCER_YIELD_TICKS);
}
