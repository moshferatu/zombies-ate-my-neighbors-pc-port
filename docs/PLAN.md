# Native PC Port of *Zombies Ate My Neighbors* (SNES) — Plan

Rewritten 2026-10-09. The first plan kept the console's video chip and sound
chip emulated for good, as `snesrev/zelda3` does. That changed on 2026-10-08.
The plan before this one is in git.

## The goal

**`zamn.exe` links nothing of LakeSnes.** The game's code, the picture, the
sound, the clock and the saved states are the port's own. LakeSnes stays in
the tree for the test programs, which run it beside the port and compare.

The game still loads everything from the user's ROM when it starts. Nothing
of the ROM is in the repository.

## Where it stands

| Phase of the first plan | State |
|---|---|
| 0. A reference emulator in a window | Done |
| 1. Analysis and the memory map | Done |
| 2. Assets read from the ROM | Done |
| 3. The game's code in C, under the harness | 1,838 rows. No session meets the 65816 |
| 4. The emulator cut loose | `zamn.exe` links none of it (2026-10-30). This plan |
| 5. Widescreen, quick save, pads, cheats, a launcher | Done, ahead of 4 |

The picture is drawn by `src/video`, and `zamn.exe` has no emulated PPU in
it. `build/zamn_with_ppu` is the same game with one, for the check.

The sound is made by `src/sound` (2026-10-28): the boot loader and the
game's driver in C, on a DSP of the port's own, exact to the cycle and the
sample on every movie. See `docs/sound.md`.

**`zamn.exe` links nothing of LakeSnes (2026-10-30).** It runs on
`zamn_machine`, which is the port's own:

| Piece | In place of | What it is |
|---|---|---|
| `src/cpu/none.c` | `cpu.c` | The registers, the reset and the wait for an interrupt. It runs no instruction: if the game reaches one no port runs, it says where and stops |
| `src/machine/console.c` | `snes.c`, `snes_other.c` | The clock, the bus, WRAM, the console's registers, the NMI, the pads read each frame. No IRQ timers, manual pad reads or `$2180`: if the game uses one, it says which and stops |
| `src/machine/dma.c` | `dma.c` | DMA, and HDMA a line at a time |
| `src/machine/cart.c` | `cart.c` | The ROM loaded and mapped: LoROM, NTSC |
| `src/machine/pads.c` | `input.c` | The buttons held |
| `src/machine/state.c` | `statehandler.c` | A saved state written and read a field at a time |
| `src/machine/save.c` | `snes_saveState`, `snes_loadState` | A saved state in the port's layout, which both games use |
| nothing | `apu.c`, `spc.c`, `dsp.c` | The port's sound is attached before the console is reset |

Each keeps LakeSnes's functions and structures, since the harness, the
picture and the sound share them with the test programs. A saved state is
the port's layout (`save.c`), and since `zamn_with_ppu` saves with it too,
on LakeSnes's console, a quick save loads in either build. Since 2026-12-03
the headers are the port's too: `src/machine/{snes,cpu,dma,cart,input,
statehandler}.h`, which LakeSnes is built against, and `zamn` is compiled
with nothing of LakeSnes in its include path. `zamn_with_ppu` and the test
programs still link LakeSnes, and `--stock` and `-r`, which run some of
the game on the 65816, are in `zamn_with_ppu` alone.

## The survey of 2026-10-09

110 sessions: the 54 movies of the corpus at their usual lengths, and each
of the 56 level records started with `--level` under `level1.zmv` for 4,700
frames. 609,850 frames. Each was run twice: in the game with `--profile`,
which counts what the 65816 still executes, and in `zamn_trace`, which counts
what the stock ROM executes. Nothing was built for it.

### The game's code

**By work the 65816 is nearly gone. By code it is not.**

| Measure | The 65816 still runs | Of the stock ROM's |
|---|---|---|
| Instructions executed, waits left out | 25,859,710 | 2,290,971,949: 1.13% |
| ...without one pause, see below | 7,963,192 | 0.35% |
| Cycles of work | 741,454,158 | 60,915,677,430: 1.22% |
| Calls not served by a port | 286,356 | 4,703,179: 6.1% |
| Distinct instructions | 11,297 | 27,494: 41.1% |
| Bytes of code | 26,697 | 62,439: 42.8% |

So 16,197 instructions of the 27,494 these sessions reach are never executed
by the 65816 in any of them. The other 11,297 are, at least once. The corpus
alone gives 10,185 of 26,581. The records reach 1,112 the corpus does not.

What the 11,297 are:

- **6,127 run as often as in the stock ROM.** Nothing has taken them. Most
  run seldom: a level's start, a screen's setup, a creature's first frame.
- **5,170 run less often than in the stock ROM.** A port takes them some of
  the time. The ROM runs them when a port turns a call down, or leaves by a
  path it does not have. 39 routines turned down 4,254 calls of 15,830,512.
  `player_frame` is 1,989 of those.
- **They are rare.** 3,484 ran fewer than ten times in 609,850 frames, and
  7,847 fewer than a hundred. 1,097 ran a thousand times or more.
- **They are in 496 runs of adjacent code**, 146 of them 64 bytes or longer.
  Two 4 KB blocks have none left: `$80:B000` and `$82:C000`. The most are
  left in `$82:9000` and `$82:D000`, three quarters of each.

Two things the ranking showed that are not code to port:

- **The pause is a wait nobody declared.** `$80:89C8` to `$80:89E7` spins
  on the pads' word until Start is let go, pressed and let go. It is
  17,896,518 instructions in one movie, `level21-exit`. It belongs in
  `src/cosim/waits.h` with the other thirteen. (It is there now, and
  ported: see step 2's notes.)
- **The waits are where the 65816 spends its time**: 374,719,039
  instructions in the thirteen declared ones. Each spins on a word only the
  NMI changes, or on the sound chip's answer.

**Code no session reaches.** Following every branch and call out of the code
that did run finds 8,476 more bytes of code: 1,681 in bank `$80`, 1,409 in
`$81`, 4,103 in `$82` and 1,283 in `$83`. That is a lower bound. Code
reached only through a table of addresses is not found this way. 48,386
bytes of the four banks were touched by nothing, as code or as data.

**How a port is driven.** This decides the size of step 2.

- A port is entered at an address of the ROM's and leaves by an instruction
  of the ROM's: a return, a call, a jump, or `JSL thread_yield`. The harness
  already makes eight kinds of that instruction itself, 15,177,851 times in
  these sessions. The core makes the rest.
- A thread's stack is WRAM, and the ports that need it write it as the ROM
  does. The scheduler, both dispatchers and the NMI handler are ported with
  no instruction of the core's between them.
- The registry and its 368 adapters in `src/cosim/routines.c` call nothing
  of the emulator. Neither does `src/port`. Only the engine in
  `src/cosim/cosim.c` does, through fifteen functions.
- The frontend calls sixteen functions of the emulator and reads six of
  its fields.
- An NMI fell due inside a ported call 55,182 times, one frame in eleven.
  Those are mostly the frames the console could not finish in time, and
  the long loads.

### The console

103 registers are touched. 52 are the video chip's, which `src/video` has.

| What | Used |
|---|---|
| Interrupts | 608,094 NMIs. No IRQ, ever. The timers are written once, at reset |
| Pads | The automatic read: `$4218` to `$421B`, and the wait on `$4212`. `$4016` and `$4017` are never touched |
| Multiplier | 3,795 products, from two places. The divider is cleared at reset and never used |
| DMA | Channel 0 only, to the chip only: sprites (`$2104`), VRAM (`$2118`) and colours (`$2122`). 1,423,455 transfers |
| HDMA | Channels 5, 6 and 7. `$420C` is written 725 times, from four places |
| WRAM's own port, `$2180` | Never |
| Speed, `$420D` | Written from three places. It is not left set |
| Sound's four ports | 185,039,098 reads of `$2143`, nearly all of them the wait for an answer |

### The sound

- The whole audio program runs on the SPC700. It is David Warhol's driver
  of 1992: 2,999 bytes at `$0600`, with 36,547 bytes of samples. The 65816
  sends it one-byte commands and uploads songs and sample sets through it.
- All of it is read now: `src/sound/driver.c` is the driver to the cycle,
  and `src/sound/player.c` is the driver again with its state in structs:
  four sequence slots, eight voices, a priority to each, or more. The player
  is what the game runs; the driver is kept for the tests.
- The DSP as each of the 56 levels' songs starts: every voice on ADSR, echo
  on with a delay of 3 and feedback up to `$6E`, no noise and no pitch
  modulation. That is one moment of each song. Whether an effect turns
  noise on later was not looked at.
- The frontend ran more sound machines on LakeSnes, for two things. One
  brought back effects the driver drops for want of a slot or a voice. One
  played monster sounds from sample sets the level did not load. Both
  existed only because the driver has four slots, eight voices and room for
  one set, and both are now settings of the player.

## The plan

### Step 1. The game's code, until no session meets the 65816

The work is the same as it has been: a routine at a time, verified per call
against the ROM, ranked by `tools/native_share.py --residue`. What changes
is the target and the ranking.

1. **Rank by code and not by work.** By work the list is finished. What is
   left is 11,297 instructions that run seldom, and a rarely run instruction
   stops a game with no CPU as surely as a common one.
2. **The paths the ports turn down.** 39 routines, 4,254 calls.
3. **Every wait becomes a wait.** Thirteen declared and the pause. In C each
   is "until the NMI has changed this word", and the driver of step 2 runs
   frames until it has.
4. **Code no session reaches.** At least 8,476 bytes. A movie comes before a
   port, as now. Where no movie can be made, a poke.
5. **A map of the ROM's code**, kept by a tool: each byte of the four banks
   as ported, not ported, or data. It is what says the work is done, since
   a movie can only say what it reached.

Done when all 110 sessions run with the 65816 executing nothing, and the map
has no code byte that is not ported.

**The map, begun 2026-10-29.** `tools/code_map.py` follows the code from the
vectors and from where each registry row leaves, using the tracer's record
of jumps through tables and returns (`flows.csv`), and sorts each byte. Over
118 sessions (the 56 movies, the 56 records under `--level`, and six made
with a `--poke`, below; `tools/code_map_survey.py` runs them), the four
banks:

| | Bytes | Never run in a session |
|---|---|---|
| Core: reached, and in no port's stretch | 6,243 | 2,559 |
| Guarded: run only when a guard turns a call down | 0 | 0 |
| Ported: inside a port's stretch | 63,942 | 3,329 |
| Data | 22,790 | |
| Touched by nothing | 38,097 | |

The game's own run of the same sessions has the 65816 executing nothing
(but in the two where the Snakeoid bites, until its bite was ported,
below). So of the core bytes a session ran, each was run by a port every
time in play. The map reaches them on the core by a chain of exits no
session followed in that order. Each is a row missing for a case nobody
played, or a way the ports never go. The map assumes every exit can happen
from every way in, so it errs towards the core.

The first count was 13,117 core bytes, 7,677 of them run. Four things the
map got wrong made up most of the difference. It let a port's stretch go
through a return wherever the ROM's code could, including on ways the port's
guard turns down; now only ports the game saw do it (`exits.csv`, which the
game's `--profile` now writes). A return into an address a `PEA` pushed was
the 65816's even when only a port runs that `PEA` (the actor handlers that
`thread_call_handler` calls). And a port entered only on a guard's way down
left onto core code, not guarded code; and the same for a return the
65816 runs only on that way, which came back to a core caller as core
(2,235 bytes of it, about 1,000 in the snakeoid's thread in bank `$82`). A
table of 56 entries at `$82:D1EE`, one per level, is now read from the ROM.

Walked again with only the exits the game saw each port take, the core is
976 bytes, 155 of them never run. So 5,092 of the core bytes are behind an
exit no session took: a case nobody played, where the 65816 would run code
no port stands for. That is the list to port, or to show cannot happen.
The second walk still finds 363 instructions a port ran every time in
play. They are in the player's states, reached by a chain of hand-overs
each taken somewhere: the map pairs each return with every call to its
routine, in an order no session went.

**Sessions for the exits nobody took** (2026-10-29). Followed back, nearly
all of those 5,092 bytes are behind four exits: the game over (2,313
bytes), the Snakeoid coming up to bite beside a player (1,111) and under
one (779 with the next), and Frankenstein's monster finding a player (714). No
movie reaches any. `zamn_trace` takes `--poke` now, as the game does, and
the survey has six sessions more:

* four game overs, health held at nought: a low score; a score that goes in
  the table with a name typed (`movies/game-over-name.zmv`), twice; and
  both players' scores going in (`level1-2p.zmv`);
* levels 20 and 40 under `movies/hold-y.zmv`, a player standing still with
  Y held and health held up. The Snakeoid goes only for a held pad, and it
  comes up beside them and bites.

The low score was all ported. A score that goes in was not: the name's
screen is the cursor's fourth (`port/cursor.h`), which the ports turned
down, and the filing was the ROM's. Both are ported now
(`port/game_over.h`), and all four game overs run with the 65816
executing nothing.

The bite was the last thing left: each of the two sessions had the 65816
run about 280,000 instructions at 22 places. It is ported now
(`port/snakeoid.h`): its coming up and going under (`$82:9C02`,
`$82:9CEC`), the bite beside and under them (`$82:A538`-`$82:A730`), the
two scripts its pictures play from, and three jobs of the vertical blank's,
its shake (`$82:9CA6`, and its copy at `$82:9D4D`) and the big figures'
layer blanked (`$82:82B5`, `port/vblank.h`). Its ground test at `$82:A214`
is `$82:90F7`'s, eight pixels lower, and shares that port. All 21 stretch
starts and the three jobs check against the ROM, and in both sessions the
65816 now runs nothing.

Neither of those bit from under the player or from a side above, so two
sessions more move the Snakeoid there on one frame (`--poke` of its place
on its page, `$0700`), in `code_map_survey.py`. Under them it comes up at
once. From above, the player's water hits it while it is up, and in time
it dies: the first session of the survey to reach its death. That was the
65816's: from `$82:A8FE`, after the kill is paid (`port/begin.h`), its
track cleared, its coming up, twenty ticks of pieces bursting off it and
its colours flashing, a mosaic growing from the fifth, and its end. Ported
now (`port/snakeoid.h`): twelve stretches more, the piece's thread at
`$83:B1DD` beside the vampire's puff, which it is but for four words
(`port/thread_stretches.h`), and the two mosaic jobs, which are copies of
the saucer's (`port/vblank.h`). Both sessions run with the 65816 executing
nothing.

They also showed a cost the model had wrong. Its flash writes the colour
bit to its body's record through `$0000,Y`, and after a bite from under
there is no body: Y is `$FFFF`, and the low byte of each access is in the
cartridge, two cycles quicker than WRAM. The port counts those bytes now.

`zamn_headless` takes `--level`, as the tracer and the game do, which is
how the places were found: `--watch` on the Snakeoid's page while it chased.

**Frankenstein's monster** (`ts_frankenstein_enter`, `port/waits.h`) waits
for a player within 80. Until this round it was called record 48's thing,
or the watcher; the words of the bonus for killing two of them,
FRANKENSTEIN DESTROY BONUS, give its name. The record-48 session stands
150 away. A one-frame poke of the player's place, `$0130` and `$0132` on
page `$0100`, wakes it, and until now the 65816 ran it from there: about
1,000 bytes from `$81:9F9D` to `$81:A535`, and its collide handler,
`$81:A594`. With that handler not ported, `sprite_build_oam` turned down
every pass while it was awake.

Ported now. Its handler is `frankenstein_collide` (`port/collide.h`), one
more of the family, which answers `$61` as `$70` and `$70` as `$63`, and
turns away anything that touches one of its own four things. Its thread is
`port/frankenstein.h`, nine stretches: its waking, a frame of its four
states (walking, turning, deciding, attacking, reached by a pushed
address), its throws and the four things it moves itself, and its death,
which waits for the things to be gone and is then paid for as any kill is.
Two sessions more reach it, in `code_map_survey.py`: the player moved
about it by pokes, near, middling and far, and the player firing down at
it with three weapons in turn, the freeze, the bubble and `$61`, until it
dies. In both, the game hands the 65816 nothing.

**The screen after a level**, `$82:BD6A`, was the largest piece of code
left that the sessions run: LEVEL COMPLETE, the neighbours saved and paid
for, the bonuses the level's record lists, the score counting up, the
lives, and the password every fourth level. It is about 2,100 bytes, and
it is a tree of calls with a sleep or a sound at nearly every level of it:
a bonus's words flash inside its handler, inside the state that walks the
list, inside the loop the screen ticks in. So it is written another way
(`port/level_end.h`): as blocks, each from an address of the ROM's to the
next it goes to, with the stack saying where an `RTS` goes. A stretch
begins at any of the 52 places the screen is come back to after a call,
and its guard runs it on a copy and turns it down if it would go back to
an address the port does not know. Five of the sixteen bonus handlers are
ported, the ones the sessions reach; the rest are called by a `JSR
($C346,X)`, which the harness does not make, so a stretch that would call
one is turned down. Eight more links (`port/links.h`) stand between it and
what it calls. It writes the hardware once, `$212C`, which its trace
times.

Only two corpus movies reach the screen, and neither saves ten neighbours,
pays a bonus or sees the password. Three sessions more poke what it counts
as it begins, under `level21-exit.zmv`: ten saved and a life due on level
20, eleven saved and five lives on level 24, four saved on level 29.

**The rest of the bonuses and the password, 2026-10-29.** The other eleven
bonus handlers are ported. Their words name them: TEN CHEERLEADER, MASSIVE
DESTRUCTION, PASS COMPLETION, WEED CUTTING, NO BAZOOKA FIRED, MARTIAN
BUBBLED, MONSTER FROZEN, EXTERMINATION, CHAINSAW BEGONE, FISH FRY and
VAMPIRE DESTROYED. Each tests a tally of the level's, a word a player, in
one of four ways, and pays by `$82:D774` as the others do, so they are one
routine and a row each (`port/level_end.h`). No level lists MONSTER
FROZEN. The screen reads a level's list through the record on the main
thread's page, `$0C10`, so seven sessions more put another level's record
there as the screen begins and poke the tallies its list pays for: every
other bonus is paid in one of them, three for both players.
`password_write`, `$82:B0DE`, is ported too (`port/password_check.h`): the
four letters `$82:B018` reads, from the same tables. In all ten sessions
of the screen the port matches the ROM call for call.

**Three kills paid for, the same day.** The map's core held what a
werewolf, the vampire (`port/vampire.h`) and the hunting clone do after a
player kills one and `score_add` comes back. The werewolf counts the kill
at `$1F80`, plays a sound and its last pictures. The vampire counts it at
`$1F82`, and once more by the killer's side at `$1FEC`, which is the tally
VAMPIRE DESTROYED pays for; and on the screen it is drawn caped. Until
then it was called the seeker, for what it does; the code calls it the
vampire now, and the older paragraphs below follow. The clone's end is the
zombie's at other addresses. Each is a
stretch in `port/thread_stretches.h`, beside the chainsaw maniac's, which
is the same work.

No session killed any of the three, and holding fire on their levels did
not either: they come at the player from the side, or from above, and the
player of `hold-y.zmv` fires down. So three sessions more, in
`code_map_survey.py`. The vampire of level 48 is held under the firing
player for fifty frames, its strength poked to nought, and the one hit
that lands kills it. For that `--poke` takes a last frame now,
`first-last:addr=value`, since the tools take 32 pokes at most. The
werewolf there and the hunting clones of level 31 are left as their
handlers leave them after a fatal hit: the shot's id parked, the health
under nought. All three kills check against the ROM.

The vampire's session went further than any had: with its strength spent
it flies off, four pixels a frame the way it drew, until it is off the
level or off the screen (`$82:EA7E` and `$82:EA8E`). That was the 65816's,
and is ported now (`port/vampire.h`).

**The map again, the same day**, over 135 sessions:

| | Bytes | Never run in a session |
|---|---|---|
| Core | 1,082 | 211 |
| Guarded | 1,111 | 223 |
| Ported | 69,472 | 3,370 |
| Data | 26,116 | |
| Touched by nothing | 33,291 | |

The game's own run of all 135 has the 65816 executing nothing. Walked with
only the exits the game saw, the core is 976 bytes, so 106 are behind an
exit no session took. The guarded bytes are the screen after a level's,
which a port runs every time: its state is an address it pushes and goes
to by an `RTS`, and the map's walk of a port's stretch does not follow
one, so it finds that code only on the way the screen's guard turns down.
It is the map's to fix.

Not counted yet: what of the 38,097 bytes is code.

### Step 2. A driver with no CPU

Run the registry without the core. The pieces exist: `PortCpu` in
`src/port/cpu.h` is the register set, the stack is WRAM, and `leave` in
`cosim.c` makes the instruction a port ends on.

- **A loop.** Look the address up, run the port, make the instruction it
  left by, look the next address up. An address nothing has is an error
  that names it.
- **The NMI as a call**: the push the 65816 makes, then the handler's
  ports.
- **`WAI` and the waits** run the frame to its NMI.
- **A clock**: 262 lines of 1,364 cycles, the refresh each line, a DMA's
  hold on the CPU, and where the NMI falls. Each port already says what it
  cost. See the first decision below.

It is built in the test programs first, as a second way to run the same
registry, and compared with the core's way a scheduler pass at a time.

**Begun, 2026-10-09.** The harness takes the interrupt and waits out the
`WAI` itself, so the core is called for one thing: an instruction no port
has. Each place it takes over is counted, with how the program counter got
there. That list is the work of step 1 by address:

| How the core got there | Places | Times |
|---|---|---|
| A port returned to code that is not ported | 888 | 637,120 |
| A port stopped on an instruction the harness does not make | 61 | 5,796 |
| A port turned the call down | 34 | 4,024 |
| Reset: the boot code | 1 | 110 |
| A port called code that is not ported | 5 | 84 |

Over the same 110 sessions. The 893 places returned to or called are in
276 routines. When the list is empty for a session, the core executed
nothing in it.

**Later that day**, after the first work down the list: 878 places
returned to, 45 left standing, 34 declined. The core executed 400.6
million instructions over the survey, and 392.8 million of them are seven
loops that wait. So item 3 of step 1, the waits, is nearly all of the
core's work, and almost none of its places.

**The waits, the same day.** Item 3 of step 1 is done for the twelve that
wait on a word of WRAM: `port/hold.h`, one turn of a loop a call. The core
executes 7.5 million instructions over the survey where it executed 400.6
million. The places are 973, ten more, because the instruction after a
wait is the ROM's still. What a driver with no CPU does with a turn that
says "not yet" is its own choice: the harness spends a turn's cycles, and
one that runs the frame to its NMI would be right too.

**Links, the same day.** A call, a jump or a return that stands between
two ports is a registry row of its own, a link, and the harness makes it.
The giant ant's thread is written that way: three of its four copies,
as stretches from one call to the next. The places are 883 and the core
executes 6,805,266 instructions over the survey. Most of what it runs
now on levels 25 and 45 is the ant's three state routines and the
boss's thread.

**The big figure's thread, the same day.** Level 25's boss was two of
every five instructions the core still ran. Its turn and its eight states
are ported, each state a C function that calls the ports it uses and
stops only on a call with no exact price. The places are 852 and
the core executes 4,091,951 instructions over the survey.

**The giant ant's states, 2026-10-10.** What it does when it is not
chasing, how one is set up and what it carries are ported, and the chase
no longer turns a leap down. So is the job that shakes the screen under
the boss. The places are 821 and the core executes 3,399,313
instructions over the survey.

**The tentacle and the hunting clone, the same day.** The bonus levels'
purple tentacle was what the core ran most, and is ported with the second
of the clones' two threads. The places are 788 and the core executes
2,052,960 instructions over the survey.

**The Snakeoid, the same day.** The mound of levels 20, 40 and 47 was
what the core ran most, and is ported as far as its coming up to bite.
The places are 766 and the core executes 1,005,323
instructions over the survey.

**The spray and the thrown things, the same day.** Two of the threads
`player_fire` starts were what the core ran most: the one weapons 1 and 13
share and the one weapons 7 to 11 share. Both are ported whole. The places
are 755 and the core executes 577,131 instructions
over the survey.

**The fishman's bite and its going about, 2026-10-11.** The place the
core ran most was the fishman's bite, and after it what the one that comes
ashore does on land. Both are in `port/fishman.c`. The places are
750 and the core executes 445,564 instructions over the survey.

**Three waits, 2026-10-11.** The three places the core ran most were
threads asleep in a loop, waiting for a player to come near or for hits.
They are in `port/waits.c`. The places are 745 and the core executes
386,484 instructions over the survey.

**A player's start and two states, 2026-10-11.** The second stretch of
a player's start is in `port/page.c`, the standing pose's beginning takes
the first stand, and the turning and the flashing states have rows of
their own for frames the whole frame turns down. The places are 743 and
the core executes 361,406 instructions over the survey.

**The reset, 2026-10-16.** The vector's stretch, in emulation mode, through
`init_ppu_regs`, with the emulation bit carried by the harness. The survey
has no places left: over its 110 sessions the core executes no instruction
of the game. Step 1 is done by the survey's measure. Its map of the ROM's
code, and the code no session reaches, are not.

**The monster potion, the fourth tile and the bystander's words,
2026-10-16.** The potion drunk, the change, the monster's punch standing and
a player out by the exit; the fourth tile reaction; what a bystander shows,
with the first rows in a thread's code to write a register; a martian's
tables read across the bank's end as the ROM reads them; and the chainsaw's
stagger. The survey's places are one, the reset, and the core executes its
7,920 instructions and no others.

**Small places, two bounces and the water off a trampoline, 2026-10-16.**
The places of one or two instructions are gone; a walk may bounce twice and
a trampoline's landing in the water is ported; four frames that were turned
down are not; five threads' starts, a bubble, the level's ending, what was
held put back, the saucer's mosaic and `--level`'s stub are ports. The front
end's read of `$213F` is answered as the console the cartridge was made for.
The places are 54 and the core executes 8,610 instructions over the survey,
690 of them not the reset's.

**Using an item, the walk's doors and the vampire struck, 2026-10-15.** The
item use is a port for the items the corpus uses; a door with a key opens
and the walk stops at its block and goes on from the door's `RTS`; the
vampire struck plays its pictures and goes on; a neighbour past the level's
gate, the swipe's cut and the vampire's and the decoy's starts are ports too.
`verify` gives back a sound's wait in any call. The places are 102 and the
core executes 10,589 instructions over the survey.

**Six handlers priced, the exit door, the fishman's dive and a player out,
2026-10-15.** Six short collision handlers say which pieces of themselves
they ran, so a box that tells them is priced; the monster's punch knocks
walls down; the exit door's thread, the fishman's dive from the ground, five
creatures' ends and a player out of lives are ports. The places are 125 and
the core executes 12,335 instructions over the survey.

**Two leaps, the poses that sleep, the Snakeoid's start and the pause,
2026-10-15.** A walk may leap twice and a swim climbs out; a pose handler's
frame may go on into a pose that sleeps, which needed a routine that leaves
by its returns or its sleeps. The Snakeoid's start, the pause, the bolt's
start, the fishman's death and the square's thread on level 5 are ports.
The places are 174 and the core executes 15,011 instructions over the
survey.

**The game's clear, the game over and the demonstration, 2026-10-15.**
The third stretch of the game's clear is a port, with a word the NMI reads
written when the copy reaches it. The game over and the demonstration's
part of the front end are ported between their calls, with four
creatures' pieces and about forty places that were only a call. The places
are 221 and the core executes 21,541 instructions over the survey.

**The trampoline, the slime's splash and level 17's starts, 2026-10-14.**
The trampoline is ported but for its higher bounce, a player caught in a
slime's splash is two thread stretches, and level 17's spider and walker
begin in five. The places are 320 and the core executes 53,334
instructions over the survey.

**The bazooka and the big figures' starts, 2026-10-14.** Weapon 5's shot,
the bazooka's, is ported but for two calls, and the starts of level 25's
figure and level 21's saucer are thread stretches, with the upload both
queue as `boss_bg_queue_one`. The places are 340 and the core executes
57,771 instructions over the survey.

**The vampire's sleeping states, 2026-10-14.** The vampire's hiding, coming
back, firing and landing are ported, with the tracker's start and end and
the puff it comes back in; the doll's frame is no longer turned down when it
has no target, and the colour pulse's setup is a stretch. The places are 358
and the core executes 60,954 instructions over the survey.

**A frame turned down and four threads' starts, 2026-10-14.** A call one
row turns down goes on to the next row at the same address, which takes
the frames `player_frame` turns down; a locked door's buzz, the swipe's
sleep, a slime's start and the tough zombie's are ported. The places are
383 and the core executes 65,378 instructions over the survey.

**A player's leap into the water and three threads, 2026-10-14.** The
walk leaps a player into the water, both landings are ported, the first
as a frame that stops at its sound and two stretches after it; the
bystander's words, the footballer's start and level 29's stagger are
ported too. The places are 401 and the core executes 70,451 instructions
over the survey.

**A player's hit and death, and seven threads, 2026-10-13.** A player's
frame takes a hit, stopping where one that shows sleeps, and a death is
stretches to the life taken; the lives cheat is told to the port. The
carried start, the walk's square, a bonus object flying off, the
bystander's setup, a frozen creature and the chainsaw maniac's cut are
ported. The places are 422 and the core executes
78,057 instructions over the survey.

**The passes that sleep in the middle, 2026-10-13.** The martian that
fires while it arrives, the fishman that stops to look about and the
werewolf's strike and crouch stop where they sleep, and what follows is
ported. So is how the martian, the fishman and the werewolf start, and a
`WAI` can be a link. The places are 450 and the core executes
94,287 instructions over the survey.

**Four threads between their calls, 2026-10-13.** The weed's snap, the
follower's look at its tile, the main thread's first instructions and the
martian walker's are ported. The places are 512 and the core executes
125,901 instructions over the survey.

**The neighbours' threads, 2026-10-13.** The eleven threads' starts, what
they do when told, and the routines they do it with are ported. The places
are 558 and the core executes 149,547 instructions over the survey.

**The radar's panel, 2026-10-12.** The radar's panel, its three jobs and
the animated tiles' first pass are ported. The places are 613 and the core
executes 170,675 instructions over the survey.

**The screens of words, 2026-10-12.** The password's screen and the top
scores are ported between their calls. The places are 630 and the core
executes 191,637 instructions over the survey.

**The two screens before a game, 2026-10-12.** The title's menu and the
players' screen are ported between their calls, presses included. The
places are 662 and the core executes 210,414 instructions over the survey.

**The front end's thread, 2026-10-12.** `$80:9126` is ported between its
calls as far as the title's menu, with the routine that starts a song. The
places are 691 and the core executes 236,543 instructions over the survey.

**The screen before a level, 2026-10-12.** `$82:AC07` is ported between
its calls and its waits, with the big letters' end and the colour fade's
beginning. The places are 717 and the core executes 269,330 instructions
over the survey.

**The logo screens' routine, 2026-10-12.** `$83:8000` is ported between
its calls and its waits, and `vbl_queue_a_remove` with it. The places are
726 and the core executes 281,839 instructions over the survey.

**A level loaded from its record, 2026-10-12.** `level_load` is ported
between its calls, with the ends of three routines it calls. The places
are 733 and the core executes 296,059 instructions over the survey.

**The water's edge and a level's scene, 2026-10-12.** The walk has its
first tile reaction, and nine rows serve what a level's beginning calls.
The places are 749 and the core executes 324,045 instructions over the
survey.

**No 65816 in the game, 2026-10-30.** `zamn.exe` is linked with
`src/cpu/none.c` where LakeSnes's `cpu.c` was: the registers, the reset's
bus reads and vector, and the wait for an interrupt, in the same layout of a
saved state, and no instruction. If the game reaches one that no port runs
it says the address, shows it in a box when a player is at the window, and
stops. The harness is the driver; its clock is the console's
(`src/machine/console.c`, step 3). `--stock` and `-r` need the 65816 and are
in `zamn_with_ppu` alone.

The first build of it stopped at 16:9 on `$81:99C9`. Widescreen moves thirty
words in the cartridge, all of them in ported code, and the game then takes
ways the corpus at the console's width never did; the 65816 had been running
them quietly. Seven ports also kept a stock word as a number, so in their
code the patch did nothing. `zamn_cosim verify --widescreen` now checks the
ports against the patched cartridge (`docs/cosim.md`), the seven read their
words, and every way the sweep found is ported:

| Check | Result |
|---|---|
| The corpus, `verify` | 128,184,852 calls, 0 diverged |
| The corpus at 16:9, 16:10 and 21:9, `verify --widescreen` | 377,044,607 calls; one routine's answers differ, below |
| The corpus at the three widths in the game | 168 sessions, the 65816 executing nothing in each |
| The picture at the console's width, 16:9 and 21:9 | 78,360,128 lines each, the same in `zamn.exe` as with the PPU |
| A quick save from either build, loaded in the other | The same bytes, the same picture to the end |

Not settled: at 21:9 only, where the sprite cull is widened at a map's
end, `sprite_build_oam` leaves a scratch byte at `$3A` one from the ROM's and
is priced wrong on some passes, in six of the 56 movies. Its picture is the
same in both builds, and it turns nothing down. A blast that tells an
ordinary enemy of a hit it dies of or survives is priced at the row's
figure, since `$81:8888`'s deep exits have no table.

**What a player met with no 65816, 2026-10-30.** A few minutes of play
stopped `zamn.exe` at eight addresses no movie had reached. The items and
weapons are where a player goes that the corpus does not. Each is ported now,
with a movie and a survey session (`tools/code_map_survey.py`) that reaches it:

| Stopped at | What it was | Movie |
|---|---|---|
| `$80:85C9` | a level's door: the fade out and the level's end | `level21-exit.zmv`'s sessions |
| `$83:B55E` | a sparkle of gold on level 48 | `level48-sparkle.zmv` |
| `$81:EAE6` | weapon 4's shot | `fire-walk.zmv` |
| `$80:E4BA` | the running shoes' second step | `item-walk.zmv` |
| `$80:D6DC` | the monster potion's end, its punch and a wall it pushes | `item-walk.zmv`, `monster-wall.zmv` |
| `$80:D1FF` | the ghost potion, the random potion's eight draws, the box and its spirits | `item-walk.zmv` |
| `$80:E035` | the trampoline's bounce with nothing held | `trampoline.zmv` |
| `$80:DEC5` | weapon 5's kick into the water | `kick-pool.zmv` |

The corpus still passes, 128,185,011 calls with none diverged, and the 18
new sessions and the corpus at three widths run in the game with the 65816
executing nothing; the picture at the three widths is the same, 78,360,128
lines each. Not reached by any session: a door that stops the first
of the shoes' two steps; a leap onto a bit-0 tile; the box's far partner and
a wanderer that is hit, which need two players; the sparkle's quiet path.

**Past level 1's door, 2026-10-31.** The next stop was `$80:84DB`, the main
thread after the fade: the credits after level 49, the last level's ending
after 48, and otherwise the screen after a level and the step to the next
(`$80:8909`). Both are stretches now (`level_next`, `level_step`), with links
where the ROM's returns land. No corpus movie had shown it missing, because
the game does not reach `level21-exit.zmv`'s door: it plays that movie apart
from the tracer. `level1_door` and `credits_door` in the survey end level 1
by `--poke`, and the game reaches the door in those. The ending after level
48, `$80:8BBB`, is the next stop on that path, and is not ported. The step's
wrap past the count of records is unreached, since 49 never steps.

**The cast after level 48, 2026-11-01.** That stop is ported: `port/cast.h`.
The screen parades the eighteen kinds of monster and counts up how many of
each were killed, over a storm of five threads, and waits for Start. It is
written as blocks, as the screen after a level is, with a trace of its runs
and register writes, so every row is `hw`. The two sets of pictures it sends
first are `port/dma.h`'s table of sends, four rows of which share their
entries with the screen before a level's own stretches: those want bank
`$82` and this calls them with the main thread's, `$00`. `pictures_play`
now takes a list through `$00-$3F` as well. `level48-cast.zmv` is level 1's
door with two presses of Start after it, because a press cannot be poked:
the vblank handler reads the pads every frame. The survey's `cast48`,
`cast48_kills` and `cast48_most` run it, and the game reaches the cast in
each, as it did not under `level21-exit.zmv`. `$82:E019`, after the storm's
loop, is not ported: nothing goes there.

**The giant spider, 2026-11-01.** `$83:AD36` is ported: `port/giant_spider.h`.
It is the boss of levels 36 and 48, a red spider on the big figures' layer,
and `$83:AD36` is where its thread goes on once a player has come within
250 of its point. It comes up out of the floor under the first layer's
mosaic, then goes about on six records, lays small spiders, and webs a
player: three webs that fly and spread, and leave web tiles on the floor.
It has six lives and dies in puffs and flashes. On level 36 it leaves a
gold sparkle; on level 48 it begins `$83:C687`, what comes after it, which
is the next stop: a second boss of about 4 KB. It is written as blocks, as
the cast is, and makes three calls itself: the draws, whether the last
picture is up, and its wide test, which is the Snakeoid's. Its handler,
`$83:B13D`, is called from `thread_call_handler` and priced in pieces; so is
the small spiders' handler, `$83:B525`, which no session had reached before
the giant spider began them, and the game stopped on it next. Its tiles go
up by a job of their own, `boss_bg_tiles_job` (`$82:8259`), and its two
mosaic jobs are the saucer's to the byte. It took the registry past 2048,
so `COSIM_MAX_ROUTINES` is 4096. The survey's six `spider*` sessions run it,
from the player poked beside its point to its death on both levels.

**Dr. Tongue, 2026-11-01.** `$83:C687` is ported: `port/dr_tongue.h`. It is
what the giant spider begins as it dies on level 48, the last of the bosses:
Dr. Tongue, who blinks until a player comes within 65, drinks his potion, and
becomes his head on the big figures' layer in three pictures under the
mosaic. The head is six records and seven states: it sweeps above the
nearest player, licks down, goes up and down at a side, licks across, and
charges. On its first two lives it licks with up to three tongues, and on its
last two it spits shots (`$83:CA4A`) that home in on the nearest player. It
has four lives of 35 health, puffs between them, and dies in puffs and
flashes, paying 20,000 and putting down the map's block at (4, 2). Its
handler, `$83:C994`, its shot's, `$83:CC03`, its two mosaic jobs and its
colours' thread, `$80:A36E` (`palcycle_head`), are ported with it. It is
written as the giant spider is, as blocks, but the blocks were generated
from the listing by a script and named by hand, 475 runs of them. The
layer's blanking, `$82:8113`, which the giant spider had folded into its own
stretch, is now `boss_bg_clear` (`port/bossbg.h`), a row of its own that
both call, with link rows for the call after a sleep and for the `RTL` after
its job is asked for. With it level 48 plays through to the end with
nothing for a 65816 to run. The survey's seven `tongue48*` sessions run it.

**The map again, 2026-11-02.** Over the survey's 168 sessions the game's
run stopped once, in `spider48_shot`, at `$81:84D6`: a small spider frozen
by the ice weapon. `freeze_begin` and `freeze_pass` are ported, but their
rows took only a data bank of `$81`, and a frozen creature runs on its own
thread, whose bank for the spiders is `$83`. The freeze reads nothing but
low WRAM through it, so both now take any bank that sees low WRAM, and
match the ROM on every call. With that the 65816 runs nothing in any of the
168. The map, all exits assumed:

| | Bytes | Never run in a session |
|---|---|---|
| Core: reached, and in no port's stretch | 1,306 | 190 |
| Guarded: run only when a guard turns a call down | 1,070 | 223 |
| Ported: inside a port's stretch | 79,326 | 2,866 |
| Data | 32,897 | |
| Touched by nothing | 16,473 | |

With only the exits the game saw taken, the core is 1,287 bytes, 180 of
them never run. The largest piece of that, 88 bytes at `$80:FF6E`, is the
bank's `$FF` fill, walked into from an orphan; the next, 61 at `$80:DB96`,
is the wanderer's handler, which is ported and is core only by a chain of
exits no session took. Most of the guarded code is the level-end bonuses'
handlers, which the 65816 would run only if `level_end_ticked` turned one
down, and it has a port for every one in the table.

### Step 3. A machine with no console

Small, by the survey.

- WRAM as an array, which `Wram` is already.
- The frame: `src/video`'s chip called directly for each line.
- DMA on channel 0 to three registers, and HDMA on three channels.
- The pads' latch, the multiplier, and `$4210` and `$4212`.
- No IRQ, no divider, no manual pad read, no `$2180`.

Then `zamn.exe` is `main_sdl.c` on the driver and this, with the sound.

**Done in LakeSnes's shape, 2026-10-30.** `src/machine` is the console the
game runs on: the clock and the bus (`console.c`), DMA and HDMA (`dma.c`),
the cartridge (`cart.c`, LoROM and NTSC, anything else refused as it is
loaded), the pads (`pads.c`) and a saved state's writer (`state.c`). Each
keeps the functions and structures of the file it replaces, because the
harness, `src/video` and `src/sound` are shared with the test programs,
which still run LakeSnes beside the port. There is no sound chip in it: the
port's sound is attached before the console is reset. `zamn_machine` is
these as object files, and `zamn.exe` links no LakeSnes library at all.

What the list above asks beyond that, a console cut to what this game uses,
was done on 2026-12-03: the IRQ timers, the manual pad reads and `$2180`
are gone from `src/machine`, and reaching one stops the game with a message,
as an unported instruction does. PAL's timing was never in it. Their fields
stay in the structure, which LakeSnes shares, and are not in a saved state.
Checked by quick saves at three frames on three movies: the same bytes but
the two timer words, which the reset sets and the cut console ignores.

**Saved states in the port's layout, 2026-12-03.** `src/machine/save.c`
writes WRAM, the clock, the NMI, the pads, the console's other registers,
the 65816's registers, DMA, the cartridge's RAM if any, then `src/video`'s
share and the sound's through their hooks. What the game never uses is not
in it. Both games link it, so `zamn_with_ppu` saves the same layout from
LakeSnes's console; where the PPU is beside the chip it is the chip that is
saved, and the PPU is given what was loaded. The quick save's magic is
`ZQS2`: an older file is refused, as one of another ROM is. LakeSnes's own
`snes_saveState` is left to `zamn_headless` and `zamn_bot_host`. Checked
by booting fresh and loading a save, at three frames of the attract demo
and just after four movies end, against the run that made it: the same 240
pictures after, and the same bytes saved a frame after. From `zamn.exe`
into `zamn.exe` and `zamn_with_ppu` under all three renderers, and from
`zamn_with_ppu` into both. Broken on purpose, a field left out of the load
and the PPU not given the chip's memories were each caught.

### Step 4. The sound

Independent of steps 1 to 3. Done: items 1, 2 and 4 on 2026-10-28, item 3
on 2026-10-29; see `docs/sound.md`.

Item 3 came out other than written. With the console's timing kept (the
first decision below), the game must still send each byte and wait for its
answer, and the answer must come on the console's cycle, which depends on
everything the driver did before it. So the uploads stay, and what went is
the second engine: the player with the console's settings is the program on
the chip, answers the ports itself, and is checked against the SPC700 on
every movie, port, DSP write and sample. `driver.c` left the game and stays
for the tests. Reading a set from the ROM instead would need the game not to
wait, which is the "drop it" side of that decision.

1. **The DSP**, written again: BRR decoding, ADSR, pitch, echo with its
   filter, the mix. It is a fixed specification. Checked sample for sample
   against LakeSnes's, on the register writes of every song and effect.
2. **The driver, in C**, as the game's code was done: the sequencer that
   reads a song and drives the DSP. Checked against the SPC700 running the
   original, by the DSP writes each makes and when.
3. **The uploads go.** A song and its samples are read from the ROM.
   `src/assets/music.c` already decodes every data set. (Done as one engine
   on the chip instead; see above.)
4. **The frontend's two extra machines go.** A driver of our own can have
   more slots and voices than four and eight, and all four sample sets
   loaded. The dropped effects and the missing monster sounds become
   settings of one engine.

The hard part is what the game sees of the sound chip: how long it takes to
answer a command. See the risks.

### Step 5. What is left

- **Saved states** in a layout of the port's own: WRAM, the registers, the
  clock, `src/video`'s share, the sound. Done 2026-12-03 (step 3 above).
- **The launcher's icon and heading**, drawn when the game is built, by
  `src/video` and not the PPU. Done 2026-12-03: `zamn_icon` and `zamn_logo`
  boot the game as `zamn` does (`tools/title.c`), on `zamn_machine` with
  every port and the port's sound, and link nothing of LakeSnes. The heading
  turns the layers off and sets the backdrop in the chip's registers where
  it did in the PPU's. Both files are byte for byte what LakeSnes drew; with
  the backdrop left alone, the heading's tool refuses the title.
- **The link.** As with the PPU: the console is split into libraries, and
  `zamn.exe` is linked against none. A call of LakeSnes from anywhere in
  the game is then a link error. `zamn_with_ppu` grows into the build that
  has all of it. Done 2026-10-30, and the headers on 2026-12-03: they
  are the port's (`src/machine/*.h`), LakeSnes is built against them, and
  no object in `zamn` is compiled with LakeSnes's directory in its path.

## How each step is checked

The way the picture was. The test build runs the port and LakeSnes side by
side and compares, and the corpus is the standing check.

| Step | Compared |
|---|---|
| 1 | Every call: 128 KB of WRAM and the registers, as now |
| 2 | Every scheduler pass: WRAM and the clock, driver against core |
| 3 | The same, and every register write by address, value and cycle |
| 4 | Every sample from the DSP. Every DSP write from the driver |
| 5 | A state saved by one build loads in the other. The link itself |

Each new check gets things broken on purpose, to show it catches them.

## Decisions that are the user's

1. **Timing.** With no CPU there are no cycles unless the port counts them.
   - *Keep the console's timing.* The ports already report their costs and
     the harness holds them exact. The game slows where the console did,
     and a movie stays in step with the emulator, which is what makes the
     corpus a check.
   - *Drop it.* The game never slows, and no movie can be compared frame
     for frame again.
   - Recommended: keep it. "Never slows" can be a setting later.
2. **The rare code.** Three ways to get the 65816 out.
   - *Port all of it by hand.* The most work. The only one that leaves
     readable C throughout.
   - *An interpreter of our own for what is left.* LakeSnes leaves sooner.
     It is still emulation of the game's code.
   - *Translate what is left by machine.* Native, and not readable.
   - Recommended: by hand.
3. **The sound driver.** Port it to C, or write an SPC700 of our own and
   run the original. Recommended: port it. The second removes LakeSnes and
   keeps an emulator.
4. **Old quick saves** stop loading when the layout changes. Recommended:
   let them, and have the test build convert one if it is wanted. Decided
   2026-12-03: they stop loading, and nothing converts them.

## Order

1. **The driver and its clock, in the test build.** It is the design risk,
   it is small, and it turns "what is left" into an address per movie.
2. **Step 1**, by the driver's list and the ranking by code. This is most
   of the work.
3. **The DSP**, then the sound driver, alongside. Neither waits on step 1.
4. **The machine**, when a movie first runs through on the driver.
5. **States, the art, the link.**

## Risks

- **Step 1 is larger than the share of work says.** 99% by work is 59% by
  code, and the code that is left is the code the movies reach least.
- **Code nothing reaches.** A game with no CPU has nothing to fall back
  on. An address nothing has must stop the game with its name, and the map
  of step 1 is what keeps that from happening in play.
- **The sound chip's answer.** The game waits on it, and how long it waits
  moves everything after it. A native driver answers at its own time. If
  timing is kept, that time has to be modelled to the frame, or the movies
  keyed to the game's own ticks and not to frames. Not looked at yet.
- **Level 25.** Three movies part from the stock console under lockstep
  today, on timing. A second clock will meet the same thing.

## Not established

- How much code is behind tables of addresses that no session used.
- Which of the 8,476 bytes are dead code.
- Whether any effect uses the DSP's noise or pitch modulation.
- How the sound chip's answering time is distributed.
- What the three HDMA channels each write, beyond the wave on channel 6.
- That the 56 records were played well. Each ran `level1.zmv`'s buttons on
  another level's map.

## The ROM

- **Mapping:** LoROM, 1,048,576 bytes, no header.
- **Chips:** none. No SRAM. The game saves by password.
- **Region:** NTSC.
- **Vectors:** RESET `$80AE`, NMI `$816C`. IRQ is never taken.
- **Code:** banks `$80` to `$83`. Level records in `$9F`. Sound from `$91`.

## Resources

- `Piranhaplant/Necrofy`: the level, tile, sprite and palette formats.
- `snesrev/zelda3`: the harness's pattern.
- LakeSnes, in `third_party/lakesnes`: the reference.
- `docs/cosim.md`, `docs/threads.md`, `docs/video.md`: how the harness, the
  threads and the picture were done.
- `PROGRESS.md`: what has been done, by date.
