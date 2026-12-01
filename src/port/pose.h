// The player's poses: standing, walking, and walking with a weapon out.
//
// The player's thread runs a small state machine of its own every frame, after
// the buttons are read (`player_state_normal`, in `port/player.h`). The word
// at `$28` names a pose handler, which the loop enters by a computed `RTS`. A
// handler mostly waits: for the buttons to change, or for the pose timer to
// run out. Then it picks the next picture. These are the three the player
// spends nearly all of a level in, as readable C:
//
//   $80:D53D  stand         standing still
//   $80:D6A8  walk          walking
//   $80:D704  walk_firing   walking with a hand weapon out
//   $80:D6B8  walk_band_b   walking with a weapon of the second band held
//   $80:D6DC  walk_6c       walking as the monster the potion makes
//
// and with them what they jump to when the buttons change, `$80:D4E9`, which
// starts whichever pose the direction now asks for. Then three in which the
// player is off the ground and the buttons do nothing:
//
//   $80:DDF0  arc_ready   the picture before a leap, held a few frames
//   $80:DD41  arc         through the air
//   $80:DE0D  arc         the same again, with another landing
//
// and four of a player on a trampoline:
//
//   $80:DFDA  bounce         up from it and down onto it again
//   $80:E035  bounce_wait    on it, between two bounces
//   $80:E180  bounce_off     off it, across the ground
//   $80:E2DA  bounce_landed  down beside it, until they get up
//
// and three of its other bounce, straight up and down where they are:
//
//   $80:E0B1  bounce_up    rising fast
//   $80:E0D0  bounce_top   slowing, at the top, and starting down
//   $80:E106  bounce_fall  falling
//
// and one in the water:
//
//   $80:DCA2  swim   swimming
//
// ## What a pose handler does
//
// **When this frame's buttons differ from last frame's, the pose starts
// again.** Holding a direction starts a walk, and holding none starts a stand.
// Starting a pose picks the table its pictures come from, by whether a weapon
// is out, and shows the first.
//
// **Standing shows one picture and waits.** Nothing changes until the buttons
// do.
//
// **Walking steps through four pictures**, one every time the pose timer runs
// out. The timer starts from 4, or with bit 15 of `$54` set from 6 or 2 by its
// bit 14. `player_state_normal` is what counts it down.
//
// **A hand weapon is a second picture**, in a display record of its own. A
// pose with one out shows it, by the way the player faces, and every other
// pose hides it.
//
// **A handler with a weapon out fires**, once nothing is left of the last
// shot's delay (`$80:ED30`). Firing takes a round of the weapon, in decimal,
// and starts the shot: a thread of its own, handed where the player is and
// which way they face. The weapon says which thread and how long until the
// next. With no rounds left nothing happens.
//
// **A weapon of the second band fires from the walk**, on the step that
// starts the cycle again, and that step's pictures are the ones with it out.
//
// **The monster's walk is a punch.** Its four pictures are a swing, and the
// pose starts again when the fourth has been shown. The first makes a sound.
// At each of the last
// three, everything in a box in front of the fist is told (`$80:F051`), and
// the tile the fist is at is looked at (`$80:F0D7`): one that can be knocked
// down starts a thread that does it.
//
// **A player in the air has a height and a speed upward.** Each frame the
// height takes the speed, and every fourth frame gravity takes one from the
// speed. Across the ground they go by fractions: each axis adds its part to
// a sum, and for every 36 in the sum the player moves that axis's step. The
// picture is one of three for each way of facing: going up, high and coming
// down, and near the ground. High up they are drawn over everything.
//
// **A leap is aimed at the point at `$60` and `$62`.** `player_span` works
// out each axis's part and step, the pose is the first flight's, and the
// movement none. Nobody can touch the player and their thread is told of
// nothing until they land, and the hand weapon is put away. The first
// picture in the air is shown and held fifteen frames, and then they rise at
// four. The pictures are the leap's own: `$10` is a table's, by the player.
// The walk leaps a player into the water (`port/walk.h`).
//
// **The first leap comes down in the water**, with sound `$1F`. A frame
// that lands stops at the sound's `JSL`, `$80:DD75`, and `port/player_frame.h`
// says what comes after.
//
// **The second leap lands on the ground.** The player is put where it was
// aimed (`$60` and `$62`), can be touched and is told of things again, has
// back what they held, and is in the ordinary state. Then they stand or
// walk, by whether a direction is held. The Y button is let go of first, so
// a Y held through the landing is not a press.
//
// **The walk puts a player on a trampoline** (`port/walk.h`), at `$80:DFAC`.
// It is a leap with nowhere to go: the speed, the first picture held fifteen
// frames and the hand weapon put away, but no span, and the player can still
// be touched. Their thread is told of nothing.
//
// **A bounce is the same flight, straight up.** Going up, at ten pixels
// and above, the player is drawn over everything and is in state 6. Coming
// down they show the falling picture whatever the height.
//
// **Down from a bounce, the player is put on the tile the walk found**,
// `$60` and `$62`, and the tile there is looked at (`terrain_tile_bit3`).
// With bit 3 they wait on it ten frames, and without they stand.
//
// **A wait that ends with a direction held jumps off**, if the bounce got as
// far as five (`$48`), and the other player is near where it would land, a
// hundred pixels that way (`partner_near`): in a game of one they always
// are. The sound is `$1B`, the speed upward is six, nobody can touch the
// player and their thread is told of nothing. Two points the way they go
// are looked at, the first and, without bit 3 there, one further on
// (`$5A` says which), and what the tile there is goes to `$5C`.
//
// **Bouncing off goes by a table and not by fractions.** `$5A` picks a row
// for the way they go, and the row has two steps: one for three frames in
// four and another for the fourth, by the frame count.
//
// **A wait that does not jump off bounces again where they are**, `$80:E090`:
// with no direction held, before the bounce got to five, or with the other
// player too far. A jump off that would land on a tile with bit 0 and not
// bit 8 does the same, once it has begun. The sound is `$1B` again, the speed
// at `$48` goes up by one until it is six, and the flight starts at that
// speed. It is straight up: no fractions across the ground, no drawing over
// everything and no state 6. Its pictures are the second half of the
// facing's eight: the first while the speed is four or more, the second
// above two, the third about the top, the fourth at minus three and four,
// and the first again falling faster. Down on the ground, the tile where
// they are is looked at as a bounce's is (`$80:E855`).
//
// **Down from it on a tile with bit 3**, they wait on the trampoline again.
// Bit 7 of this frame's buttons is set first, and the frame keeps that as
// last frame's. **Down on other ground**, they lie there, with a word of a
// table for what can touch them, until the timer runs out. Then they can be
// touched and are told of things again, are drawn under what is high, are
// in the ordinary state, and stand or walk. **Down in the water** (bit 8 of
// `$5C`) they are all that too, but for standing: sound `$18`, and the
// frame stops at its `JSL`, as the first leap's landing does.
//
// **Swimming is eight pictures**, one every ten frames, and the same eight
// whichever way the player faces. The handler names the movement afresh each
// frame: the swim (`port/walk.h`), unless the player faces nowhere.
//
// ## The pieces on their own
//
// A handler the port turns down is the ROM's for that frame, and the ROM
// still reaches the pieces it is made of. Four of them are entries too:
//
//   $80:D4E9  begin        the pose the direction asks for
//   $80:D4F4  stand_begin  a stand
//   $80:D65B  walk_begin   a walk
//   $80:ED30  fire         a shot, if the last one's delay has run out
//
// **Weapon 5's shot goes on to a pose of its own**, which sleeps five ticks
// before it does anything. `pose_fire` takes the round and starts the shot,
// and says so: `PoseLog::recoils`.
//
// ## Two poses that sleep inside themselves
//
// A handler is called once a frame and returns. These two do not return for
// many frames: they call `thread_yield` themselves. So each is a run of
// stretches from one sleep to the next, and each stretch ends at a `JSL
// thread_yield` with the ticks in A.
//
//   $80:DE9D  recoil_begin   weapon 5's kick: its picture, and the step set
//
// The rest of the kick is `port/lunge.h`.
//
//   $80:EE82  band_b_aim     a second-band weapon raised
//   $80:EEA8  band_b_shoot   the shot
//   $80:EEB7  band_b_lower   the picture after it
//
// The hold that follows, `$80:EED3`, is `fired_wait` in
// `port/player_small.h`.
//
// **A weapon of the second band fired standing is three pictures.** The
// first is held four ticks, the shot is made, the first is held four more,
// and the second is shown. Then the pose waits up to eight frames for the
// direction the pad holds to change, and returns. That return is the
// handler's own, to the frame it left many frames ago.
//
// ## A frame that goes on into a sleep
//
// A handler that fires weapon 5 goes on into its pose, and a stand begun
// with a second-band weapon ready goes on into that weapon's standing shot,
// `$80:EE82`. Either way the frame ends at the pose's first sleep, its `JSL
// thread_yield`, and the stretches above take over from there when it wakes.
// `PoseLog::sleep` says which. The shot is reached by `JSR`, so its return
// address is on the stack under the sleep: `PoseLog::sleep_under`.
//
// The five handlers that walk or stand reach both with nothing else of
// theirs on the stack. A landing or a bounce that begins a stand reaches the
// standing shot from further in, and that is the ROM's: `pose_may_sleep`
// says which handlers may.
//
// ## What is the ROM's
//
// Of the monster's walk, a punch that lands on a wall that comes down.
// `pose_supported` says which frames those are.
//
// ## The monster's punch, standing
//
// A stand begun with `$6C` set is the monster's punch, `$80:EF67`: the first
// of its pictures by the way it faces, kept at `$2E`, and a sound. The pose
// stops where the sound is asked for, and the rest is calls and sleeps
// between stretches in `port/thread_stretches.h`. Only a handler that may
// sleep may punch: to the others `pose_supported` says no.
//
// ## Its contract with the ROM
//
// It writes WRAM exactly as the ROM does. Of the registers, carry and
// overflow can outlive a handler. The loop goes on to `LDA $2A`, and with no
// movement handler to run, nothing between there and `thread_yield` writes
// overflow, and only a compare in `$80:CE25` writes carry, which that
// routine does not always reach. So the yield's `PHP` parks what the handler
// left. See `port/flags.h`. A, X and Y are loaded before anything reads them.
//
// Port code: libc only.

#ifndef PORT_POSE_H
#define PORT_POSE_H

#include <stdbool.h>
#include <stdint.h>

#include "assets/rom.h"
#include "port/cpu.h"
#include "port/oam.h"
#include "port/player_small.h"  // PlayerSpan
#include "port/step.h"         // PartnerRegs
#include "port/wram.h"

// The tables are in bank `$80`, which is the player thread's data bank.
#define POSE_BANK 0x80u

// The handlers, as `$28` names them, and an `RTS` of each.
#define POSE_STAND_PC 0x80d53du
#define POSE_STAND_RTS_PC 0x80d557u
#define POSE_WALK_PC 0x80d6a8u
#define POSE_WALK_RTS_PC 0x80d700u
#define POSE_WALK_FIRING_PC 0x80d704u
// ...and where its shot's `JSR` comes back to, which after weapon 5's kick
// is by the stand that kick ends with.
#define POSE_WALK_FIRING_SHOT_PC 0x80d711u
#define POSE_WALK_FIRING_RTS_PC 0x80d700u
// ...and the two the walking and standing handlers end at when they jump to
// show or put away the hand weapon.
#define POSE_WEAPON_SHOWN_RTS_PC 0x80ecf9u
#define POSE_WEAPON_HIDDEN_RTS_PC 0x80ed0fu

#define POSE_HANDLER_STAND 0xd53du
#define POSE_HANDLER_WALK 0xd6a8u
#define POSE_HANDLER_WALK_BAND_B 0xd6b8u
#define POSE_HANDLER_WALK_6C 0xd6dcu
#define POSE_HANDLER_WALK_FIRING 0xd704u
#define POSE_HANDLER_ARC 0xdd41u
#define POSE_HANDLER_ARC_READY 0xddf0u
#define POSE_HANDLER_ARC_B 0xde0du
#define POSE_HANDLER_BOUNCE 0xdfdau
#define POSE_HANDLER_BOUNCE_WAIT 0xe035u
#define POSE_HANDLER_BOUNCE_OFF 0xe180u
#define POSE_HANDLER_BOUNCE_LANDED 0xe2dau
#define POSE_HANDLER_BOUNCE_UP 0xe0b1u
#define POSE_HANDLER_BOUNCE_TOP 0xe0d0u
#define POSE_HANDLER_BOUNCE_FALL 0xe106u
#define POSE_HANDLER_SWIM 0xdca2u

#define POSE_ARC_PC 0x80dd41u
#define POSE_ARC_RTS_PC 0x80dda4u
#define POSE_ARC_READY_PC 0x80ddf0u
#define POSE_ARC_READY_RTS_PC 0x80ddf4u
#define POSE_ARC_B_PC 0x80de0du
#define POSE_ARC_B_RTS_PC 0x80de75u

#define POSE_SWIM_PC 0x80dca2u
#define POSE_SWIM_RTS_PC 0x80dcc8u
// The trampoline's, each an entry of its own for a frame `player_frame`
// turns down. All but the last end at `$80:F300`'s `RTS`, or at one of the
// standing pose's when they come down off it. The last leaves by its own
// `RTS` while the timer runs, by the pose it begins on getting up, or at the
// sound in the water (`POSE_SOAK_SOUND_PC`).
#define POSE_BOUNCE_PC 0x80dfdau
#define POSE_BOUNCE_WAIT_PC 0x80e035u
#define POSE_BOUNCE_UP_PC 0x80e0b1u
#define POSE_BOUNCE_TOP_PC 0x80e0d0u
#define POSE_BOUNCE_FALL_PC 0x80e106u
#define POSE_BOUNCE_OFF_PC 0x80e180u
#define POSE_BOUNCE_LANDED_PC 0x80e2dau
#define POSE_BOUNCE_LANDED_RTS_PC 0x80e314u
#define POSE_WALK_BAND_B_PC 0x80d6b8u
#define POSE_WALK_6C_PC 0x80d6dcu
#define POSE_BEGIN_PC 0x80d4e9u
#define POSE_STAND_BEGIN_PC 0x80d4f4u
#define POSE_WALK_BEGIN_PC 0x80d65bu
#define POSE_WALK_BEGIN_RTS_PC 0x80d6a7u
// The shot. It ends at either `RTS`, or at the sleep weapon 5's pose begins
// with: `JSL thread_yield`, five ticks in A.
#define POSE_FIRE_PC 0x80ed30u
#define POSE_FIRE_RTS_PC 0x80ed85u
#define POSE_FIRE_EMPTY_RTS_PC 0x80ed87u
#define POSE_RECOIL_YIELD_PC 0x80de99u
#define POSE_RECOIL_TICKS 5
#define POSE_RECOIL_BEGIN_PC 0x80de9du
#define POSE_RECOIL_BEGUN_YIELD_PC 0x80dec1u
#define POSE_BAND_B_AIM_PC 0x80ee82u
#define POSE_BAND_B_AIM_YIELD_PC 0x80eea4u
#define POSE_BAND_B_SHOOT_PC 0x80eea8u
#define POSE_BAND_B_SHOOT_YIELD_PC 0x80eeb3u
#define POSE_BAND_B_LOWER_PC 0x80eeb7u
#define POSE_BAND_B_HOLD_YIELD_PC 0x80eecfu

// The pose tables `$14` points at: four bytes a picture, a mask for the
// record's flags and a picture number. A mask with bit 15 is ANDed in and any
// other is ORed in, which is how a picture mirrors or does not. A standing
// table has one picture for each way of facing, and a walking table four.
#define POSE_FRAMES_STAND 0xd55bu
#define POSE_FRAMES_STAND_FIRING 0xd57bu
#define POSE_FRAMES_WALK 0xd75fu
#define POSE_FRAMES_WALK_FIRING 0xd7dfu
#define POSE_FRAMES_WALK_BAND_B 0xd85fu
#define POSE_FRAMES_WALK_6C 0xd8dfu
#define POSE_FRAMES_ARC 0xfe68u  // four pictures for each facing
#define POSE_FRAMES_PUNCH 0xefbcu
// Where the punch stops: `LDA #$23`, and the sound's `JSL`.
#define POSE_PUNCH_SOUND_PC 0x80ef7bu
// The monster's punch. A box for each facing, eight bytes: what to add to
// where the player is for its left, right, top and bottom. Who the box says
// is punching is by `$0C`.
#define POSE_PUNCH_BOXES 0xf08fu
#define POSE_PUNCH_IDS 0xf08bu

// Fields on the player's page, beyond those `port/player.h` names.
#define POSE_DP_RECORD 0x08       // the player's display record
#define POSE_DP_WEAPON 0x0a       // ...and the hand weapon's
#define POSE_DP_PICTURES_ROW 0x0c // with `$6A`, which picture table is `$10`
#define POSE_DP_PICTURES 0x10     // picture numbers index this, in bank `$90`
#define POSE_DP_WEAPON_PICTURES 0x12  // ...and the weapon's, likewise
#define POSE_DP_FRAMES 0x14       // the pose table in use
#define POSE_DP_TIMER 0x16        // frames until the next picture
#define POSE_DP_CYCLE 0x18        // the walk cycle, 0 to 3
#define POSE_DP_MOVE 0x2a         // the movement handler, or 0 standing still
#define POSE_DP_ARC_PICTURE 0x2e  // in the air: which of the facing's pictures
#define POSE_DP_SHOT_PICTURE 0x2e // a standing shot: its picture, then its hold
#define POSE_DP_PUNCH_PICTURE 0x2e  // the punch: its first picture
#define POSE_DP_HELD_DIR 0x6e     // ...and the direction held as the hold began
#define POSE_DP_REACH_X 0x34      // the monster: where the fist is
#define POSE_DP_REACH_Y 0x36
#define POSE_DP_RISE 0x38         // ...the speed upward
#define POSE_DP_RISE_COUNT 0x3a   // ...frames, counted down: gravity's clock
#define POSE_DP_ARC_PART_X 0x3c   // ...what each frame adds to the sums
#define POSE_DP_ARC_PART_Y 0x3e
#define POSE_DP_ARC_STEP_X 0x40   // ...and the step every 36 of a sum is worth
#define POSE_DP_ARC_STEP_Y 0x42
#define POSE_DP_ARC_SUM_X 0x44
#define POSE_DP_ARC_SUM_Y 0x46
// The speed upward a leap starts at, plus one, which a bounce reads.
#define POSE_DP_LAUNCH 0x48
#define POSE_DP_BOUNCE_WAY 0x4a   // the trampoline: the way a jump off goes
#define POSE_DP_SHOT_DELAY 0x4c   // frames until the weapon may fire again
#define POSE_DP_PACE 0x54         // bits 15 and 14 change how fast it walks
#define POSE_DP_OFF_ROW 0x5a      // bouncing off: the row of steps for the way
#define POSE_DP_OFF_TILE 0x5c     // ...and the attributes of where it lands
#define POSE_DP_PICTURES_SET 0x6a // with `$0C`, which picture table is `$10`
#define POSE_DP_6C 0x6c           // nonzero is a pose of its own, `$80:EF67`
#define POSE_DP_STATE 0x70        // the player's state: picks the movement

// For the harness, and only for it: what happened, which with the path is
// what it takes to price the ROM's instructions.
typedef enum {
  POSE_WEAPON_UNTOUCHED,
  POSE_WEAPON_NOT_OUT,     // hidden: no hand weapon out
  POSE_WEAPON_NO_FACING,   // hidden: the player faces nowhere
  POSE_WEAPON_NO_PICTURE,  // hidden: this facing has no picture of it
  POSE_WEAPON_SHOWN,
} PoseWeapon;

typedef enum {
  POSE_FIRE_NONE,
  POSE_FIRE_EMPTY,  // asked to, with no rounds left
  POSE_FIRE_SHOT,
} PoseFire;

typedef enum {
  POSE_WALK_PLAIN,
  POSE_WALK_FIRING,
  POSE_WALK_BAND_B,
  POSE_WALK_6C,
} PoseWalk;

typedef enum {
  POSE_AWAKE,
  POSE_SLEEP_RECOIL,  // weapon 5's pose: `POSE_RECOIL_YIELD_PC`
  POSE_SLEEP_AIM,     // the second band's standing shot: `POSE_BAND_B_AIM_YIELD_PC`
} PoseSleep;

typedef struct {
  bool changed;        // the buttons changed, so the pose started again
  bool delayed;        // the last shot's delay was still running
  bool waiting;        // a walk: the pose timer was still running
  bool hid_first;      // walk_firing: the weapon was put away before the change
  bool restood;        // stand: a second-band weapon or `$6C` restarted it
  bool moving;         // a pose started with a direction held
  bool stood;          // a stand started...
  bool stand_firing;   // ...with a hand weapon out
  bool stand_band_b;   // ...or with a second-band weapon held
  bool walked;         // a walk started...
  PoseWalk walk;       // ...of this kind
  bool walk_band_b;    // ...asked for by a second-band weapon
  bool stepped;        // the walk cycle moved on...
  int pace;            // ...and the timer started again from this
  int frames, frames_masked;  // pictures shown, and of those with an AND
  PoseWeapon weapon;
  PoseFire fire;
  int shot_slot;       // the thread slot the shot took, doubled, or -1 for none
  bool recoils;        // ...weapon 5's, which goes on to a pose of its own
  int ticks;           // a stretch of a pose that sleeps: how long
  PoseSleep sleep;     // the frame goes on into a pose that sleeps...
  uint16_t sleep_under;  // ...under the shot's `JSR`, whose return this is, or 0
  uint32_t ends_at;    // ...or the `RTS` a walking or standing handler ends at
  bool aim_reset;      // band_b_aim: a picture set that starts the cycle again
  int hides, hides_kept;  // the weapon hidden, and left alone in state `$0C`
  int arc_x, arc_y;    // in the air: steps taken along each axis
  bool arc_slowed;     // ...gravity took one from the speed
  bool arc_high;       // ...high enough to be drawn over everything
  bool arc_falling;    // ......and on the way down
  bool landed;         // ...or down from the second leap
  bool splashed;       // ...or from the first, into the water: stopped at the sound
  bool off_fourth;     // bouncing off: a fourth frame, which has its own step
  bool bounce_down;    // a bounce came down...
  bool on_trampoline;  // ...on a tile with bit 3, so they wait on it again
  bool wait_low;       // a wait over before the bounce got to five...
  bool wait_still;     // ...or with no direction held
  bool partner_asked;  // the other player asked about...
  bool jumped_off;     // ...and a wait on it ended in a jump off it
  PartnerRegs partner;
  int tile_looks;      // ...and one or two looks at where it lands
  bool off_bit0;       // ......where the tile has bit 0
  bool bounced_again;  // the other bounce begun, from a wait or a jump off...
  bool launch_raised;  // ...its speed a step higher
  bool rising_fast;    // bounce_up: the speed still four or more
  int top_picture;     // bounce_top: which of its four ends it took...
  bool top_negative;   // ...the speed under nought
  bool fall_down;      // bounce_fall: down...
  bool fall_under;     // ...under nought, not at it
  bool off_down;       // down from the jump off...
  bool off_again;      // ...on the trampoline again
  bool got_up;         // down beside it, and the wait over
  bool soaked;         // ...in the water: stopped at the sound
  int handlers_set;    // the thread's handler named or cleared, by `JSR`
  bool band_b_fired;   // the second band's walk: a step that fires
  bool punched;        // the monster's walk: those in the fist's box told...
  ActorNotifyWork told;  // ...and what telling them took
  bool reached;        // ...and the tile the fist is at looked at
  bool wall_broken;    // ......which can be knocked down, and is begun to be
  int wall_slot;       // ......by a thread in this slot, doubled, or -1
  bool sounded;        // ...or the swing's first picture, and its sound
  bool punch_begun;    // a stand that is the punch: it stops at its sound
  bool stroked;        // swimming: the next picture shown...
  bool stroke_wrapped; // ......which was the first again
  bool swims;          // ...and the movement is the swim
  bool unported;       // the frame reached something that is the ROM's
  bool c, v;           // carry and overflow as the handler leaves them
  bool c_set, v_set;   // ...and whether it wrote each at all
} PoseLog;

// Would the port run this frame of the handler `handler` names the way the
// ROM does? False when it would fire weapon 5, or reach a pose that is not
// here. It runs the handler to find out, so `w` is a copy.
bool pose_supported(Wram* w, const Rom* rom, uint16_t page, uint16_t handler);

// May a frame of the handler `handler` names go on into a pose that sleeps?
// True for the five that walk or stand.
bool pose_may_sleep(uint16_t handler);

// One frame of each handler, for the player whose page is `page`. `log` may
// be NULL.
void pose_stand(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_walk(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_walk_firing(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
// The firing walk from after its shot.
void pose_walk_firing_shot(Wram* w, const Rom* rom, uint16_t page,
                           PoseLog* log);
void pose_walk_band_b(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_walk_6c(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_arc(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_arc_ready(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_wait(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_off(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_landed(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_up(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_top(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_bounce_fall(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_swim(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);

// The pieces, for a frame whose handler is the ROM's. Each is asked of a
// copy first, like a handler: `log->unported` says it reached something that
// is the ROM's. `pose_fire` sets it for weapon 5 too, with `log->recoils`,
// having done everything the ROM does before that pose's sleep.
void pose_begin(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);

// `$80:DD0D`, a leap. `log` and `span` are where it says what it did, and
// neither may be NULL. It always finishes: nothing in it is the ROM's.
#define POSE_LEAP_PC 0x80dd0du
// The first leap's landing: the sound's `JSL`, with the sound in A.
#define POSE_SPLASH_SOUND_PC 0x80dd75u
#define POSE_SPLASH_SOUND 0x001f
// ...and down in the water off the trampoline, the same way.
#define POSE_SOAK_SOUND_PC 0x80e2fbu
#define POSE_SOAK_SOUND 0x0018
void pose_leap(Wram* w, const Rom* rom, uint16_t page, PoseLog* log,
               PlayerSpan* span);
// `$80:DDBD`, out of the water toward the point at `$60` and `$62`, which
// the swim found clear: sound `$18`, and the second leap's first picture,
// held five frames. As for `pose_leap`, it always finishes and neither
// pointer may be NULL. It returns where the swim would have.
#define POSE_CLIMB_OUT_PC 0x80ddbdu
void pose_climb_out(Wram* w, const Rom* rom, uint16_t page, PoseLog* log,
                    PlayerSpan* span);
// `$80:DFAC`, onto a trampoline. It always finishes, and `log` may not be
// NULL.
#define POSE_BOUNCE_BEGIN_PC 0x80dfacu
void pose_bounce_begin(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_stand_begin(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_walk_begin(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_fire(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);

// The stretches of the two poses that sleep. `log->ticks` is what the sleep
// each ends at is given.
void pose_recoil_begin(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_band_b_aim(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_band_b_shoot(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);
void pose_band_b_lower(Wram* w, const Rom* rom, uint16_t page, PoseLog* log);

// `$80:F300` as a call of its own, for the poses that are still the ROM's.
// A is how far into the pose table. The entry there is a word to put in the
// record's flags and a picture's number. False unless both tables are in
// the cartridge and the record is a record.
#define POSE_SHOW_PC 0x80f300u
#define POSE_SHOW_RTS_PC 0x80f326u
bool pose_show_supported(const Wram* w, const Rom* rom, uint16_t page,
                         uint16_t at);
// True if the word was a mask.
bool pose_show(Wram* w, const Rom* rom, PortCpu* c);

#endif
