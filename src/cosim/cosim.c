#include "cosim/cosim.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dma.h"

#include "analysis/movie_apply.h"
#include "analysis/w65816.h"
#include "cosim/profile.h"
#include "cosim/waits.h"
#include "port/apu.h"
#include "port/coverage.h"
#include "port/thread.h"

// One in-flight call. Calls nest — an NMI can land inside a routine and the
// handler can call another registered routine — so these live on a stack.
typedef struct {
  int index;          // which registry entry
  uint16_t entry_sp;  // SP as the routine was entered
  uint16_t min_sp;    // lowest SP seen during the call — see dead_stack()
  uint16_t left_sp;   // SP where a stretch stopped, if that is above entry_sp
  uint32_t ret_pc;    // where it will return to, read off the stack at entry
  uint64_t cycles;    // core cycle count at entry
  bool hdma;          // ...and whether the PPU was stealing any, at entry
  CosimRegs in;
  Wram* before;  // WRAM as the routine found it
  // --- resumable routines only ---
  // A yielding call is not one comparison but a chain of them, one per segment
  // between suspensions. `before`, `in`, `min_sp` and `cycles` above are all
  // retaken at each resumption, so each segment is diffed against the state the
  // routine actually resumed with rather than the state it was first entered
  // with — which is the whole point, because arbitrary other threads ran in
  // between and moved WRAM under it.
  void* ctx;            // the port's parked state; zeroed at entry
  bool suspended;       // parked inside thread_yield, waiting to be resumed
  bool segment_spoiled; // an interrupt landed mid-segment; do not diff this one
  uint32_t resume_pc;   // where the current suspension will come back to
  long segment;         // which segment is in flight, from 0
  // Where the ROM's APU traffic stood when this segment began. Everything
  // logged after it is this call's, which is how a nested call's sends are kept
  // out of its caller's comparison — the caller's window simply also contains
  // them, exactly as its own sends would be.
  uint32_t apu_mark;
  // A routine that leaves by one of its `exits` rather than by returning. It
  // ends when the ROM reaches one, whatever the stack pointer says, and the
  // port writes the stack itself, so nothing is waived as dead stack.
  bool jump;
  // The CPU's own clock at entry (`Snes::stolenCycles`), and where the ROM's
  // register writes stood in `CosimPriv::hw_rom`. See `compare_hw`. This clock
  // and `cycles` above both have the interrupts set aside so far taken off.
  uint64_t cpu0;
  int hw_mark;
  // 1 for a call made inside an interrupt set aside in another, whose log
  // entries are its own and not the other's. And the bytes of WRAM those
  // interrupts changed, which its diff leaves out: `waive` is `WRAM_SIZE`
  // bytes, allocated on first use, and `waived` says whether any is set.
  // See `CosimRoutine::through_interrupts`.
  uint8_t level;
  uint8_t* waive;
  bool waived;
  // What the port said at the entry and what it priced the call at, for a
  // routine asked first. See `CosimRoutine::writes_nothing`.
  CosimRegs told;
  int told_cost;
} CosimCall;

#define COSIM_MAX_DEPTH 8

// A substituted call's cycle budget, and where the CPU sits while it is spent.
//
// Burning a budget executes no instructions — `snes_runCycles` drives the PPU,
// the APU and the timers, and the CPU is driven separately by
// `snes_runCpuCycle` — so an NMI that falls due inside a burn is not *taken*
// inside it. `cpu->nmiWanted` is a single bool, so a burn long enough to cross
// two vblank boundaries silently collapses two of the game's NMIs into one, and
// a burn of any length hands the handler to the core late.
//
// So the budget is spent with the CPU parked on the routine's own entry
// instruction, in pieces, and stopped the moment an interrupt comes due. The
// core then takes it from that instruction — which is exactly where the ROM's
// version of the routine would have been — runs the handler through the normal
// loop, and `RTI`s back to the entry instruction, where the rest of the budget
// is spent. Nothing about this is specific to long routines; it is the same
// code path for a 92-cycle one, which simply never stops early.
// Video boundaries also stop the budget, even with NMI disabled, so the caller
// of `cosim_frame` can present each completed picture before continuing it.
//
// The same argument applies to one kind of *write*, and that is what `commit`
// is. A routine which publishes work to the NMI by writing a queue count last
// would, in the ROM, have that store land at the end of its instructions. Run
// atomically it lands at the start of the budget instead, and every interrupt
// the budget takes sees a job the hardware would not have seen yet. So the word
// is held back and written when the budget runs out, next to the registers.
// See `CosimRoutine::commit`.
typedef struct {
  int count;
  const CosimCommitSpan* span;
  uint16_t delta[COSIM_MAX_COMMIT];  // for an `add` span
  uint8_t was[COSIM_MAX_COMMIT][COSIM_COMMIT_BYTES];   // before the port ran
  uint8_t now[COSIM_MAX_COMMIT][COSIM_COMMIT_BYTES];   // ...and after
  int due[COSIM_MAX_COMMIT];  // the cycle each is written at, or -1: the end
  bool sent[COSIM_MAX_COMMIT];
  // When a slot table's search reads the slot it takes, in cycles into the
  // budget, and the slot it found then; -1 for each until it is known.
  int decide[COSIM_MAX_COMMIT];
  int slot_to[COSIM_MAX_COMMIT];
  // A slot table's job that landed somewhere other than where the port put
  // it: the slot the port took, and the one it went to. -1 when none moved.
  int moved_from, moved_to;
} CosimCommit;

typedef struct {
  const CosimRoutine* routine;
  CosimRegs out;   // what to publish when the budget runs out
  uint32_t entry;  // the instruction the CPU is parked on meanwhile
  int left;        // cycles still owed
  int piece;       // how finely to spend them — see cycles_burn_modelled()
  CosimCommit commit;  // ...and the WRAM words, published with them
  bool jump;  // leaves by `out.pc`, not by the routine's `ret_op`
  // The register writes to make on the way, for a routine that makes them
  // (`CosimRoutine::hw`), and how far through them and the budget it is.
  // `spent` counts the budget as the trace does, from the entry. The buffer
  // belongs to the slot and outlives the burn.
  CosimHwEvent* ev;
  int ev_n, ev_cap, ev_i;
  int spent;
  // How much later than priced the events are running, because waits went
  // round, and how far through the wait in hand the burn is. See `burn_wait`.
  int shift;
  uint8_t wstep;
  // Where the ROM's stack pointer is, as far through as the burn has got: the
  // routine's own (`out.s`) until a stack event says otherwise.
  uint16_t sp;
  // The last thing the burn did was an instruction of a run or a wait, and
  // `latched` is what the core's poll inside it saw. See `burn_wait`.
  bool polled, latched;
  // The table the events were priced from, and how far through a run event
  // the burn is: which instruction, and which time over.
  const CosimRun* runs;
  bool fast;
  int ins_i, rep_i;
  // A `draws_late` routine's draw, in the budget's cycles: an interrupt
  // before it undoes the call (`burn_undo`). -1 when there is none, and once
  // the burn has taken an interrupt.
  int undo_at;
} CosimBurn;

// One register access the ROM made inside a call being verified: every write,
// and the reads of the APU's ports. `clock` is the CPU's own clock as the
// access began, less the interrupts set aside so far, and `level` is 1 for an
// access made inside one of those.
typedef struct {
  uint64_t clock;
  uint16_t addr;
  uint8_t val;
  bool read;
  uint8_t level;
} CosimHwAccess;

// `thread_yield`, `$80:8353`. Reaching it is how a segment ends; see
// `docs/threads.md`.
#define THREAD_YIELD_ENTRY 0x808353

// ---------------------------------------------------------------------------
// The APU: the one output a WRAM diff cannot see
// ---------------------------------------------------------------------------
//
// `port/apu.h` hands the actual bus traffic to a hook, because the port cannot
// wait for an SPC700 and, under `verify`, must not write to one — the ROM
// already did, and the port is being replayed over a snapshot of the past. That
// leaves a real hole: a port that computed the sequence counter correctly and
// then sent nothing at all would pass every byte of every diff, because the
// ports are not memory.
//
// So the traffic is compared too, and by the same rule as everything else here:
// watch what the *ROM's own instruction* put on the bus. `$80:CCD1  STX $2142`
// is that instruction — X is the command, A the parameter — which is exactly
// where `zamn_assets verify-music` hooks for the same reason.
//
// Two logs, both process-global for the reason the coverage counters are: they
// describe the run and not a `Cosim`. Only calls inside an interception are
// logged, which used to keep a data-set upload's 23,820 commands out — until
// `$80:CCC8` was registered on its own entry and every one of them became an
// interception, one command per call. The ring is 64 deep and nothing ported
// sends more than one command per call, so a window is always 1 and the extra
// volume costs nothing. The traced routines (`CosimRoutine::hw`) are not
// compared here at all: their traffic is in the register log, reads and all.
#define APU_SEND_STORE 0x80ccd1
#define COSIM_APU_LOG 64

typedef struct {
  uint16_t cmd_param[COSIM_APU_LOG];  // cmd << 8 | param
  uint32_t count;                     // monotonic; may run past the buffer
} ApuLog;

static ApuLog g_apu_rom;   // what the ROM's instructions sent, across the run
static ApuLog g_apu_port;  // what the port asked for, during one segment

// A guard answers "can the port serve this call?" by *running the port* on a
// throwaway copy of WRAM. That is fine for memory and it is not fine for a
// sound card: five nested guards asking about one pickup would play the pickup
// five times, and in native mode they would be real. So the hook is muted for
// the length of a dry run, the same way `guard_allows` saves and restores the
// coverage counters — for exactly the same reason, and one line apart.
static bool g_apu_dry;

// A ring on both sides: `count` is monotonic for the ROM's log, which runs for
// the whole movie, and reset per segment for the port's. Reads index it the
// same way, which is the point — a log that wrote linearly and read modulo
// would quietly start comparing every call against the first one.
static void apu_log_add(ApuLog* log, uint8_t cmd, uint8_t param) {
  log->cmd_param[log->count % COSIM_APU_LOG] =
      (uint16_t)((uint16_t)cmd << 8 | param);
  log->count++;
}

// The hook `verify` installs: record, send nothing. Writing to the emulated
// APU here would be sending every sound effect twice.
static void apu_record(void* ctx, uint8_t seq, uint8_t cmd, uint8_t param) {
  (void)ctx;
  (void)seq;  // the sequence counter is WRAM, and the diff already checks it
  if (g_apu_dry) return;
  apu_log_add(&g_apu_port, cmd, param);
}

// ...and the one `run` installs: do it for real, including the wait.
//
// **Mostly the wait does not happen.** A sound effect usually finds the SPC
// caught up from sounds ago: the first read already matches and the loop body
// is never entered. Not always: on level 11, with the weed whacker going and
// plants being cut, the SPC is still busy and the wait runs for dozens of
// scanlines. The one path that enters it for far longer — a data-set
// upload's back-to-back commands — never comes through here: `$80:CCC8` and
// the uploader are substituted with the wait in their trace (`HW_WAIT8`),
// made read by read on the ROM's cycles. This hook is what `apu_play_sfx` and
// the collision handlers that call it use.
//
// The loop is still written to burn the machine's time rather than the APU's,
// with `snes_runCycles` and not `apu_runCycles`. Two reasons, and the first holds
// whether or not the body ever runs: fast-forwarding the APU alone moves it
// forward without moving `snes->cycles`, which puts the APU on a different clock
// from the rest of the machine — the last thing lockstep wants. And the second is
// what the ROM's `CPY $2143 : BNE` actually buys for the price of its two
// instructions: the beam moves, HDMA fires, the APU catches up, and an NMI comes
// due if one is due. It runs no CPU opcodes, which is right — the only opcodes
// the ROM would have run here are the two this loop stands in for. That it is
// *still* not enough for an upload is exactly the finding.
//
// HDMA fires only if something answers it. The core raises a request once a
// scanline, as one bool, and each of the ROM's reads answers it through
// `dma_handleDma`; `snes_runCycles` alone does not. So a wait across many lines
// did one line's transfer and dropped the rest, and the table fell behind for
// the rest of the frame: the survivor radar's dimmed box slid down under its
// frame and flashed. It did on every frame a sound effect had to wait, 94 of 6,996
// ticks of level 11 with the radar up and the weed whacker cutting plants, up
// to 46 lines lost, where now the box is on the stock lines on all of them. The
// same hole `burn_slice` closes, below. Each piece of the wait now answers
// whatever came due in it, as the read that ends it would, and a piece is
// shorter than a scanline so none is missed. A request is set in the horizontal
// blank, and 32 cycles late is still inside it.
//
// The bound keeps a wedged SPC from hanging the harness rather than failing it,
// and it is generous on purpose: `verify` measured the ROM's own worst case at
// 85,450 master cycles, a frame and a half.
#define APU_SPIN_LIMIT 262144
// The longest a real 65816 access takes: see `COSIM_BURN_PIECE`, below.
#define COSIM_ACCESS_CYCLES 12
//
// ...except while a substituted routine's port is running. The port runs the
// whole routine at its first cycle, so a sound made then reaches the SPC700 as
// much as the whole routine early: a pickup's, inside a sprite pass of 130,000
// cycles, went 125,000 early on `level25-2p`, and thirteen frames later the
// SPC700 answered the squirt gun's sound 49,000 cycles later than it did for
// the ROM, which was enough to run the native side past a vblank. So those are
// held here and made by the burn (`burn_hold_apu`), as the ROM's `CPY $2143 :
// BNE` and its three stores are made, at the end of the routine's budget.
#define APU_HELD_MAX 8
typedef struct {
  uint8_t seq, cmd, param;
} ApuHeld;
static ApuHeld g_apu_held[APU_HELD_MAX];
static int g_apu_held_n;
static bool g_apu_hold;  // a port is running whose budget the burn will spend

static void apu_drive(void* ctx, uint8_t seq, uint8_t cmd, uint8_t param) {
  Snes* snes = (Snes*)ctx;
  if (g_apu_dry) return;
  if (g_apu_hold && g_apu_held_n < APU_HELD_MAX) {
    g_apu_held[g_apu_held_n++] = (ApuHeld){seq, cmd, param};
    return;
  }
  // Reading through `snes_readBBus` rather than off `apu->outPorts` is what the
  // ROM's `CPY $2143` does, catch-up and all.
  for (int spun = 0;
       spun < APU_SPIN_LIMIT &&
       snes_readBBus(snes, APU_PORT_SEQ & 0xff) != seq;
       spun += 32) {
    snes_runCycles(snes, 32);
    dma_handleDma(snes->dma, COSIM_ACCESS_CYCLES);
  }
  snes_writeBBus(snes, APU_PORT_CMD & 0xff, cmd);
  snes_writeBBus(snes, APU_PORT_PARAM & 0xff, param);
  snes_writeBBus(snes, APU_PORT_SEQ & 0xff, (uint8_t)(seq + 1));
}

static void run_native_segment(Cosim* c, CosimCall* call);
static uint32_t cpu_pc24(Snes* snes);
static void hw_on_write(Snes* snes, uint32_t adr, uint8_t val, uint64_t clock,
                        void* ctx);
static void hw_on_read(Snes* snes, uint32_t adr, uint8_t val, uint64_t clock,
                       void* ctx);

struct CosimPriv {
  CosimCall stack[COSIM_MAX_DEPTH];
  int depth;
  Wram* scratch;  // where the C port runs during a verify
  // Where a routine's guard runs, in both modes: a throwaway copy of live WRAM,
  // so asking "can the port handle this call?" can be answered by running the
  // port and looking, without any of it being kept. Allocated only if some
  // routine actually declares a guard.
  Wram* guard;
  // Native mode only: bytes a substituted call is expected to have left stale,
  // because the ROM's version would have pushed there and the port has no stack
  // in WRAM at all. See cosim_stale().
  uint8_t* stale;
  // The block the 24 thread stacks occupy, read out of the ROM at init rather
  // than declared. See stack_area().
  uint32_t stack_lo, stack_hi;
  // The port's window onto the APU, held here so it outlives every call that
  // uses it. See the `ApuLog` comment above.
  ApuPorts apu;
  // Budgets still being spent, innermost last. These nest for the same reason
  // `stack` does: a burn stops for an interrupt, and the handler can call a
  // registered routine, whose own budget is spent before the outer one resumes.
  CosimBurn burn[COSIM_MAX_DEPTH];
  int burn_depth;
  // Verify only: the ROM's register writes while a call is being checked, in
  // order. Emptied whenever a call starts with none around it. See
  // `hw_on_write`.
  CosimHwAccess* hw_rom;
  int hw_rom_n, hw_rom_cap;
  // Verify only: the interrupt being set aside, if one is, in `irq_call` (see
  // `CosimRoutine::through_interrupts`). It ends when the CPU is back at
  // `irq_pc` with `irq_sp`. `irq_skip_*` is what all of them so far took, on
  // the CPU's clock and on the machine's.
  CosimCall* irq_call;
  uint32_t irq_pc;
  uint16_t irq_sp;
  uint64_t irq_cpu_at, irq_all_at;
  uint64_t irq_skip_cpu, irq_skip_all;
  Wram* irq_before;
  // Where the call instruction just made went, or 0 if the last instruction
  // was not a call. It is what says an entry was reached by a call, for the
  // call share. `called_held` is one an interrupt came between, kept until
  // its `RTI` is back there with `called_held_sp`. See `call_made`.
  uint32_t called_pc;
  uint32_t called_held;
  uint16_t called_held_sp;
  // The core executed an instruction on this step, or took an interrupt.
  bool core_ran;
  // Where the core has taken over (`CosimTakeover`), and which of them its
  // instructions are being counted against: -1 before the first.
  CosimTakeover* took;
  int took_n, took_cap, took_cur;
  // The last step was an instruction of the core's.
  bool core_running;
  // The port that last ran, and how the program counter was last handed on:
  // by which kind of instruction, or by which routine standing aside.
  const CosimRoutine* port;
  uint8_t handed_how;
  const CosimRoutine* handed_by;
  // An interrupt landed in the core's code here. Coming back is no takeover.
  bool core_held;
  uint32_t core_held_pc;
  uint16_t core_held_sp;
  // A port stood the CPU on the instruction it leaves by with an interrupt
  // latched, which is taken first. The instruction is made when the `RTI`
  // is back on it. See `leave`.
  bool stood;
  uint32_t stood_pc;
  uint16_t stood_sp;
  const CosimRoutine* stood_by;
  // Every routine's entry, by address, for the question asked before each
  // instruction: does one begin here? A hash table of `entry_mask + 1` slots,
  // each the address in `entry_key` and the first row with it in
  // `entry_slot` (-1 for none), and `entry_next` chaining any later rows with
  // the same entry, in the registry's order. Built over the whole registry,
  // enabled or not. See `entry_at`.
  uint32_t* entry_key;
  int* entry_slot;
  int* entry_next;
  uint32_t entry_mask;
  // A `draws_late` routine's WRAM and registers at its entry, and what an
  // undone call has already spent, owed back to it when the `RTI` is at
  // `credit_entry` with `credit_sp`. One of each is enough: the undo is
  // decided at the burn's first interrupt, and no other routine runs before.
  Wram* undo;
  Cpu undo_cpu;
  int credit;
  uint32_t credit_entry;
  uint16_t credit_sp;
};

// ---------------------------------------------------------------------------
// Reading the CPU
// ---------------------------------------------------------------------------

// The stack lives in bank 0, and bank 0 below $2000 is the WRAM mirror. Every
// stack ZAMN uses — the boot stack at $01FF, the per-thread stacks in
// $10xx-$12xx, the scheduler's at $125F and NMI's at $129F — is inside it, so
// reading `snes->ram` directly is both correct and free of the side effects
// `snes_read()` has on hardware registers.
static uint8_t stack_r8(Snes* snes, uint16_t addr) {
  return addr < 0x2000 ? snes->ram[addr] : snes_read(snes, addr);
}

static void regs_capture(Snes* snes, CosimRegs* r) {
  Cpu* cpu = snes->cpu;
  r->a = cpu->a;
  r->x = cpu->x;
  r->y = cpu->y;
  r->n = cpu->n;
  r->z = cpu->z;
  r->c = cpu->c;
  r->v = cpu->v;
  r->d = cpu->dp;
  r->db = cpu->db;
  r->s = cpu->sp;
  r->fastrom = snes->fastMem;
  r->p = (uint8_t)(cpu->n << 7 | cpu->v << 6 | cpu->mf << 5 | cpu->xf << 4 |
                   cpu->d << 3 | cpu->i << 2 | cpu->z << 1 | cpu->c);
  r->pc = ((uint32_t)cpu->k << 16) | cpu->pc;
  r->e = cpu->e;
  r->joy[0] = snes->portAutoRead[0];
  r->joy[1] = snes->portAutoRead[1];
  r->flags = COSIM_FLAG_N | COSIM_FLAG_Z | COSIM_FLAG_C | COSIM_FLAG_V;
  r->regs = COSIM_REG_ALL;
  r->p_keep = 0;
}

// Where a routine will return to, from the return address its caller pushed.
static uint32_t return_pc(Snes* snes, CosimReturn kind) {
  Cpu* cpu = snes->cpu;
  uint16_t sp = cpu->sp;
  uint16_t lo = stack_r8(snes, (uint16_t)(sp + 1));
  uint16_t hi = stack_r8(snes, (uint16_t)(sp + 2));
  uint16_t off = (uint16_t)(((hi << 8) | lo) + 1);
  uint8_t bank = kind == COSIM_RTL ? stack_r8(snes, (uint16_t)(sp + 3)) : cpu->k;
  return ((uint32_t)bank << 16) | off;
}

static uint16_t return_sp(uint16_t entry_sp, CosimReturn kind) {
  return (uint16_t)(entry_sp + (kind == COSIM_RTL ? 3 : 2));
}

// Only interpose at a clean instruction boundary — the same gate the Phase 2
// verifiers use.
static bool at_instruction(Snes* snes) {
  Cpu* cpu = snes->cpu;
  return !cpu->resetWanted && !cpu->stopped && !cpu->waiting && !cpu->intWanted;
}

static uint32_t cpu_pc24(Snes* snes) {
  return ((uint32_t)snes->cpu->k << 16) | snes->cpu->pc;
}

// ---------------------------------------------------------------------------
// How an entry was reached
// ---------------------------------------------------------------------------
//
// The call share is calls served over calls made, and both are counted from
// what the CPU did. A call is made when a `JSR` or `JSL` executes, whether the
// core made it or `leave` did. It is served when a port takes the entry *that
// call went to*, on the next step.
//
// The PC alone cannot say either. A registered entry may begin with a `JSR`,
// which the port stands in for and nobody executes. And an entry may be
// reached by an `RTL`, by a jump, or by falling into it, which serves no call.

// An instruction has been made. `callee` is where it called, or 0.
static void call_made(Cosim* c, uint32_t callee) {
  c->priv->called_pc = callee;
  if (callee) c->work.calls_total++;
}

// An interrupt has been taken. A call it came between is still owed its
// entry, which the handler's `RTI` goes back to.
static void call_interrupted(Cosim* c, uint16_t sp) {
  if (!c->priv->called_pc) return;
  c->priv->called_held = c->priv->called_pc;
  c->priv->called_held_sp = sp;
  c->priv->called_pc = 0;
}

// An `RTI` has been made, by whoever made it.
static void call_resumed(Cosim* c) {
  CosimPriv* p = c->priv;
  if (!p->called_held) return;
  if (cpu_pc24(c->snes) != p->called_held || c->snes->cpu->sp != p->called_held_sp)
    return;
  p->called_pc = p->called_held;
  p->called_held = 0;
}

// A port is taking the entry the CPU is on. Was it called?
static bool call_served(Cosim* c) {
  const bool called = c->priv->called_pc == cpu_pc24(c->snes);
  c->priv->called_pc = 0;
  if (called) c->work.calls_native++;
  return called;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

// Everything above the thread stacks that is also stack: the scheduler's own,
// topped at $125F, NMI's at $129F, and the thread bookkeeping tables between
// them. The bottom end is not a constant — see stack_area_lo() — because it is
// a table in the ROM, and this file had it wrong by sixteen stacks.
//
// The top end was wrong too, and by more than it looks. NMI's stack tops at
// $129F, as the paragraph above always said, and the next byte is not stack at
// all: `$12A0` is vblank queue A's sixteen slots and `$12E0` is queue B's
// eight. Rounding this constant up to $1300 exempted all 96 bytes of both
// queues from the lockstep diff, so every difference in a slot table was
// written off as dead stack -- silently, and for the whole life of the pass.
// What made it hard to see is that the counts at $0C and $0E live in the zero
// page and were compared all along: a divergence showed up as its own
// bookkeeping being off by one, with the job that went missing invisible.
// See "The queues were never being compared" in docs/cosim.md.
#define STACK_AREA_HI 0x12a0

// Where the thread stacks start, read out of the ROM instead of described.
//
// `$80:830E` is a 24-entry table of initial stack pointers, one per scheduler
// slot, and `thread_spawn` installs slot n's entry with `TCS`. The table *is*
// the map, so there is no reason to keep a second copy of it in a comment: the
// entries are 24 values exactly 48 bytes apart, which makes the block
// contiguous from $7E:0CF6 up to $7E:1175.
//
// This replaces a hardcoded $1000. That number came from `docs/wram-map.md`,
// which says "$7E:1120-$7E:114F, 48 B, active thread stacks" — a trace had seen
// *one* stack, slot 23's, and the note described it as all of them. Sixteen of
// the twenty-four are below $1000, so their dead bytes were being reported as
// unexplained divergences, which is what the "Cause B" investigation in
// `docs/cosim.md` was chasing.
//
// The low end is clamped to $0D00 rather than $0CF6. The 24 direct pages run to
// $0CFF and slot 11's owns $0C80-$0CFF, whose offsets $76-$7F are live state —
// `STEP_DP_SPEED_CLASS` is one of them. Waiving those ten bytes would blind the
// diff to real data in order to excuse stack residue nothing has ever been seen
// to leave there. Reporting them if it ever happens is the cheaper mistake.
static uint32_t stack_area_lo(const Rom* rom) {
  uint32_t lo = 0xffffu;
  for (uint32_t slot = 0; slot < 24 * 2; slot += 2) {
    uint32_t top = rom_word(rom, THREAD_SP_TABLE + slot);
    if (top < lo) lo = top;
  }
  lo -= 0x2f;  // the stacks are 48 bytes each and grow down from their top
  return lo < 0x0d00u ? 0x0d00u : lo;
}

// Is this one of the calls, jumps, returns and waits `leave_step` makes? A
// link has to be. (Not the `RTI`: that is the handler's own.) A `WAI` is one
// where an interrupt comes back to a second, or a call comes back to one.
static bool link_opcode(const Rom* rom, uint32_t pc) {
  uint32_t avail = 0;
  const uint8_t* op = rom_ptr(rom, pc, &avail);
  if (!op) return false;
  switch (*op) {
    case 0x60:  // RTS
    case 0x6b:  // RTL
    case 0x20:  // JSR abs
    case 0x22:  // JSL
    case 0x4c:  // JMP abs
    case 0x5c:  // JML
    case 0x80:  // BRA
    case 0x82:  // BRL
    case 0xcb:  // WAI
      return true;
    default:
      return false;
  }
}

static uint32_t entry_hash(uint32_t pc) { return pc * 0x9e3779b1u >> 12; }

static void entries_index(Cosim* c) {
  CosimPriv* p = c->priv;
  uint32_t size = 64;
  while (size < 2u * (uint32_t)c->stat_count) size *= 2;
  p->entry_mask = size - 1;
  p->entry_key = malloc(size * sizeof *p->entry_key);
  p->entry_slot = malloc(size * sizeof *p->entry_slot);
  p->entry_next = malloc(((size_t)c->stat_count + 1) * sizeof *p->entry_next);
  if (!p->entry_key || !p->entry_slot || !p->entry_next) {
    fprintf(stderr, "error: no memory for the routines' entries\n");
    exit(2);
  }
  for (uint32_t h = 0; h < size; h++) p->entry_slot[h] = -1;
  // From the last row back, so that each chain is in the registry's order.
  for (int i = c->stat_count - 1; i >= 0; i--) {
    const uint32_t pc = c->stats[i].routine->entry;
    uint32_t h = entry_hash(pc) & p->entry_mask;
    while (p->entry_slot[h] >= 0 && p->entry_key[h] != pc)
      h = (h + 1) & p->entry_mask;
    p->entry_key[h] = pc;
    p->entry_next[i] = p->entry_slot[h];
    p->entry_slot[h] = i;
  }
}

// The first enabled row from `i` on in its address's chain, or -1.
static int entry_enabled_from(const Cosim* c, int i) {
  for (; i >= 0; i = c->priv->entry_next[i])
    if (cosim_mask_get(&c->enabled, i)) return i;
  return -1;
}

// The first enabled routine that begins at `pc`, in the registry's order, or
// -1. This is asked before every instruction the core executes.
static int entry_at(const Cosim* c, uint32_t pc) {
  const CosimPriv* p = c->priv;
  uint32_t h = entry_hash(pc) & p->entry_mask;
  int i;
  while ((i = p->entry_slot[h]) >= 0 && p->entry_key[h] != pc)
    h = (h + 1) & p->entry_mask;
  return entry_enabled_from(c, i);
}

// The next enabled routine after row `i` that begins where it does, or -1.
static int entry_after(const Cosim* c, int i) {
  return entry_enabled_from(c, c->priv->entry_next[i]);
}

void cosim_init(Cosim* c, Snes* snes, CosimMode mode) {
  memset(c, 0, sizeof *c);
  c->snes = snes;
  c->rom.data = snes->cart->rom;
  c->rom.size = snes->cart->romSize;
  c->mode = mode;

  int count = 0;
  const CosimRoutine* all = cosim_routines(&count);
  // The registry outgrew a 32-bit mask once and the symptom was `verify`
  // silently measuring nothing — see `Cosim::enabled`. Say so instead.
  if (count > COSIM_MAX_ROUTINES) {
    fprintf(stderr,
            "error: %d routines registered but COSIM_MAX_ROUTINES is %d — widen\n"
            "       it, and Cosim::enabled with it, in cosim.h.\n",
            count, COSIM_MAX_ROUTINES);
    exit(2);
  }
  c->stats = calloc((size_t)count, sizeof *c->stats);
  if (!c->stats) {
    fprintf(stderr, "error: no memory for %d routines' counts\n", count);
    exit(2);
  }
  c->stat_count = count;
  for (int i = 0; i < count; i++) {
    c->stats[i].routine = &all[i];
    c->stats[i].cycles_min = -1;
    if (all[i].link && !link_opcode(&c->rom, all[i].entry)) {
      fprintf(stderr,
              "error: %s is registered as a link, and $%06X is not an\n"
              "       instruction the harness makes.\n",
              all[i].name, (unsigned)all[i].entry);
      exit(2);
    }
  }

  c->priv = (CosimPriv*)calloc(1, sizeof(CosimPriv));
  c->priv->took_cur = -1;
  c->priv->stack_lo = stack_area_lo(&c->rom);
  c->priv->stack_hi = STACK_AREA_HI;
  entries_index(c);
  // Verify mode needs somewhere to rewind to and somewhere to run; native mode
  // works on the emulator's memory in place and needs neither.
  if (mode == COSIM_VERIFY) {
    c->priv->scratch = (Wram*)malloc(sizeof(Wram));
    for (int i = 0; i < COSIM_MAX_DEPTH; i++)
      c->priv->stack[i].before = (Wram*)malloc(sizeof(Wram));
  } else {
    c->priv->stale = (uint8_t*)calloc(WRAM_SIZE, 1);
  }
  // Room for a resumable routine's parked state, in both modes — this is the
  // whole of what "the port is suspended here" means, and it being plain
  // copyable data is the reason the port suspends this way at all. One buffer
  // per nesting level, sized for the largest context any routine declares.
  size_t ctx_max = 0;
  for (int i = 0; i < count; i++) {
    if (all[i].run_yield && (size_t)all[i].ctx_size > ctx_max)
      ctx_max = (size_t)all[i].ctx_size;
    if (all[i].supported && !c->priv->guard)
      c->priv->guard = (Wram*)malloc(sizeof(Wram));
  }
  if (ctx_max > 0)
    for (int i = 0; i < COSIM_MAX_DEPTH; i++)
      c->priv->stack[i].ctx = calloc(1, ctx_max);

  // Give the port an APU. Which one depends on what this harness is for: under
  // `verify` the ROM has already made the noise and the port is only asked what
  // it would have sent; under `run` the port *is* the game, so it drives the
  // real ports. Lockstep builds two harnesses and only the substituting one
  // ever runs port code, so the single hook is never contended — see
  // `port/apu.h` on why there is only one.
  c->priv->apu.send = mode == COSIM_VERIFY ? apu_record : apu_drive;
  c->priv->apu.ctx = snes;
  apu_attach(&c->priv->apu);

  // Under `verify` the ROM's register accesses are what the port's are
  // compared with, so the core tells the harness about each one.
  if (mode == COSIM_VERIFY) {
    snes_setWriteHook(snes, hw_on_write, c);
    snes_setReadHook(snes, hw_on_read, c);
  }
}

void cosim_free(Cosim* c) {
  free(c->stats);
  c->stats = NULL;
  c->stat_count = 0;
  if (!c->priv) return;
  apu_attach(NULL);  // the hook lives in `priv`, which is about to go
  if (c->mode == COSIM_VERIFY) {
    snes_setWriteHook(c->snes, NULL, NULL);
    snes_setReadHook(c->snes, NULL, NULL);
  }
  free(c->priv->hw_rom);
  free(c->priv->irq_before);
  free(c->priv->took);
  for (int i = 0; i < COSIM_MAX_DEPTH; i++) free(c->priv->burn[i].ev);
  free(c->priv->scratch);
  free(c->priv->undo);
  free(c->priv->guard);
  free(c->priv->stale);
  free(c->priv->entry_key);
  free(c->priv->entry_slot);
  free(c->priv->entry_next);
  for (int i = 0; i < COSIM_MAX_DEPTH; i++) {
    free(c->priv->stack[i].before);
    free(c->priv->stack[i].ctx);
    free(c->priv->stack[i].waive);
  }
  free(c->priv);
  c->priv = NULL;
}

bool cosim_enable(Cosim* c, const char* name) {
  int count = 0;
  const CosimRoutine* all = cosim_routines(&count);
  for (int i = 0; i < count; i++) {
    if (!strcmp(all[i].name, name)) {
      cosim_mask_set(&c->enabled, i);
      return true;
    }
  }
  return false;
}

void cosim_enable_all(Cosim* c) {
  int count = 0;
  cosim_routines(&count);
  cosim_mask_first(&c->enabled, count);
}

// ---------------------------------------------------------------------------
// The diff
// ---------------------------------------------------------------------------

static bool excluded(const CosimRoutine* r, uint32_t off) {
  for (int i = 0; i < r->exclude_count; i++)
    if (off >= r->excludes[i].offset &&
        off < r->excludes[i].offset + r->excludes[i].length)
      return true;
  return false;
}

// `$7E:1234` / `$7F:0100` for a WRAM offset.
static const char* wram_str(uint32_t off, char* buf, int size) {
  snprintf(buf, size, "$%02X:%04X", off < 0x10000 ? 0x7e : 0x7f, off & 0xffff);
  return buf;
}

static void note(CosimStat* s, const char* fmt, ...) {
  if (s->failed) return;  // keep the first divergence, not the last
  s->failed = true;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s->detail, sizeof s->detail, fmt, ap);
  va_end(ap);
}

// Stack the ROM routine scribbled on and then abandoned.
//
// A 65816 routine that pushes anything leaves the pushed bytes behind: `PHY`
// writes them, `PLA` reads them back, and nothing erases them. The C port has
// no stack in WRAM at all, so those bytes are guaranteed to differ, and they
// are guaranteed not to matter — they sit below the stack pointer the caller
// will resume with, which makes them free space by definition.
//
// The window is derived rather than declared: it runs from the deepest the
// stack pointer got during the call up to where it started. A routine that
// pushed nothing gets an empty window and no leeway at all, and nothing outside
// the few bytes a routine actually touched is ever waved through.
//
// A stretch can stop with less on the stack than it began with: it pulls the
// return addresses it was entered under and goes on in the routines they
// name. What those call then pushes and abandons lies above where the stretch
// began, and under where it stopped, which is free space as well. So for a
// stretch the window's top is whichever of the two is higher.
static bool dead_stack(const CosimRoutine* r, const CosimCall* call,
                       uint32_t off) {
  if (call->jump && r->stack_bytes == 0) return false;
  uint32_t top = call->entry_sp;
  if (call->jump && call->left_sp > top) top = call->left_sp;
  return off > (uint32_t)call->min_sp && off <= top;
}

// Diff the WRAM half. Split out from compare() because a suspension is checked
// on WRAM and the tick count alone — the registers do not survive one.
static void compare_wram(CosimStat* s, const CosimCall* call, const Wram* ours,
                         const Wram* theirs) {
  const CosimRoutine* r = s->routine;
  char buf[32];
  for (uint32_t off = 0; off < WRAM_SIZE; off++) {
    if (ours->bytes[off] == theirs->bytes[off]) continue;
    if (excluded(r, off) || dead_stack(r, call, off)) continue;
    if (call->waived && call->waive[off]) {
      s->irq_waived++;
      if (ours->bytes[off] != call->before->bytes[off]) s->irq_waived_ours++;
      continue;
    }
    note(s, "WRAM %s: ROM $%02X, port $%02X (SP $%04X..$%04X during segment %ld)",
         wram_str(off, buf, sizeof buf), theirs->bytes[off], ours->bytes[off],
         call->min_sp, call->entry_sp, call->segment);
    return;
  }
}

// Diff what each side put on the APU's ports during this segment. See the
// `ApuLog` comment: the ports are not memory, so nothing above can see this.
static void compare_apu(CosimStat* s, const CosimCall* call) {
  uint32_t theirs = g_apu_rom.count - call->apu_mark;
  uint32_t ours = g_apu_port.count;
  if (theirs == 0 && ours == 0) return;  // the overwhelmingly common case

  if (call->apu_mark + COSIM_APU_LOG < g_apu_rom.count ||
      ours > COSIM_APU_LOG) {
    // Never truncate quietly. Nothing ported sends more than one command per
    // call, so reaching this means something is being intercepted that the
    // design above did not anticipate, and that is worth stopping for.
    note(s, "APU: %u commands in one segment overflowed the %d-entry log",
         theirs > ours ? theirs : ours, COSIM_APU_LOG);
    return;
  }
  if (theirs != ours) {
    note(s, "APU: the ROM sent %u command%s, the port %u", theirs,
         theirs == 1 ? "" : "s", ours);
    return;
  }
  for (uint32_t i = 0; i < ours; i++) {
    uint16_t rom = g_apu_rom.cmd_param[(call->apu_mark + i) % COSIM_APU_LOG];
    if (rom == g_apu_port.cmd_param[i]) continue;
    note(s, "APU command %u: ROM $%02X/$%02X, port $%02X/$%02X", i, rom >> 8,
         rom & 0xff, g_apu_port.cmd_param[i] >> 8,
         g_apu_port.cmd_param[i] & 0xff);
    return;
  }
}

// Diff the port's result against the ROM's. `theirs` is the emulator's WRAM,
// which at this point holds what the ROM routine produced.
static void compare(CosimStat* s, const CosimCall* call, const Wram* ours,
                    const Wram* theirs, const CosimRegs* rom_regs,
                    const CosimRegs* our_regs) {
  compare_wram(s, call, ours, theirs);
  if (s->failed) return;
  if (!s->routine->hw) compare_apu(s, call);
  if (s->failed) return;

  if ((our_regs->regs & COSIM_REG_A) && our_regs->a != rom_regs->a)
    note(s, "A: ROM $%04X, port $%04X", rom_regs->a, our_regs->a);
  else if ((our_regs->regs & COSIM_REG_X) && our_regs->x != rom_regs->x)
    note(s, "X: ROM $%04X, port $%04X", rom_regs->x, our_regs->x);
  else if ((our_regs->regs & COSIM_REG_Y) && our_regs->y != rom_regs->y)
    note(s, "Y: ROM $%04X, port $%04X", rom_regs->y, our_regs->y);
  else if ((our_regs->flags & COSIM_FLAG_N) && our_regs->n != rom_regs->n)
    note(s, "flag N: ROM %d, port %d", rom_regs->n, our_regs->n);
  else if ((our_regs->flags & COSIM_FLAG_Z) && our_regs->z != rom_regs->z)
    note(s, "flag Z: ROM %d, port %d", rom_regs->z, our_regs->z);
  else if ((our_regs->flags & COSIM_FLAG_C) && our_regs->c != rom_regs->c)
    note(s, "flag C: ROM %d, port %d", rom_regs->c, our_regs->c);
  else if ((our_regs->flags & COSIM_FLAG_V) && our_regs->v != rom_regs->v)
    note(s, "flag V: ROM %d, port %d", rom_regs->v, our_regs->v);
}

// ...and for a routine that leaves by a jump, every register there is: where
// it went, the stack it left on, the page and bank, and the status byte whole.
// `ours` is NULL for a routine that writes nothing, which has no memory of
// its own to compare.
static void compare_jump(CosimStat* s, const CosimCall* call, const Wram* ours,
                         const Wram* theirs, const CosimRegs* rom_regs,
                         const CosimRegs* our_regs) {
  if (ours) compare_wram(s, call, ours, theirs);
  if (s->failed) return;
  if (!s->routine->hw) compare_apu(s, call);
  if (s->failed) return;

  const uint8_t claimed = (uint8_t)~our_regs->p_keep;
  if (our_regs->pc != rom_regs->pc)
    note(s, "exit: ROM $%06X, port $%06X", rom_regs->pc, our_regs->pc);
  else if ((our_regs->regs & COSIM_REG_A) && our_regs->a != rom_regs->a)
    note(s, "A: ROM $%04X, port $%04X", rom_regs->a, our_regs->a);
  else if ((our_regs->regs & COSIM_REG_X) && our_regs->x != rom_regs->x)
    note(s, "X: ROM $%04X, port $%04X", rom_regs->x, our_regs->x);
  else if ((our_regs->regs & COSIM_REG_Y) && our_regs->y != rom_regs->y)
    note(s, "Y: ROM $%04X, port $%04X", rom_regs->y, our_regs->y);
  else if ((our_regs->p & claimed) != (rom_regs->p & claimed))
    note(s, "P: ROM $%02X, port $%02X (of the bits $%02X)", rom_regs->p,
         our_regs->p, claimed);
  else if (our_regs->s != rom_regs->s)
    note(s, "S: ROM $%04X, port $%04X", rom_regs->s, our_regs->s);
  else if (our_regs->d != rom_regs->d)
    note(s, "D: ROM $%04X, port $%04X", rom_regs->d, our_regs->d);
  else if (our_regs->db != rom_regs->db)
    note(s, "DB: ROM $%02X, port $%02X", rom_regs->db, our_regs->db);
  else if (our_regs->e != rom_regs->e)
    note(s, "E: ROM %d, port %d", rom_regs->e, our_regs->e);
}

// ---------------------------------------------------------------------------
// The hardware registers: what the ROM wrote, and what the port says it wrote
// ---------------------------------------------------------------------------

// What the two kinds of cycle that are not a program fetch cost.
#define COSIM_IDLE_CYCLES 6
#define COSIM_STACK_CYCLES 8  // bank 0 below $2000, which is where the stack is

// The priced trace the last shim handed over with `cosim_hw`. A global for the
// reason `g_cosim_cost` is one, and emptied beside it before every run.
static CosimHwEvent* g_hw;
static int g_hw_n, g_hw_cap;
// ...and the table and speed it was priced with, for the run events in it.
static const CosimRun* g_hw_runs;
static bool g_hw_fast;

static void hw_event_add(CosimHwEvent** ev, int* n, int* cap,
                         const CosimHwEvent* e) {
  if (*n == *cap) {
    *cap = *cap ? *cap * 2 : 256;
    *ev = (CosimHwEvent*)realloc(*ev, (size_t)*cap * sizeof **ev);
  }
  (*ev)[(*n)++] = *e;
}

// How long the CPU's access to a register takes: `snes_getAccessTime` over the
// addresses a trace can name. `$4000-$41FF` is the one slow page.
static int hw_access_cycles(uint16_t reg) {
  return reg >= 0x4000 && reg < 0x4200 ? 12 : 6;
}

// A run's instructions have to add up to the run, or a burn stepping them
// would spend a different budget from the one priced. Checked on first use,
// and fatal, as a registry that outgrew its mask is.
static void hw_check_insns(const CosimRun* r, int block) {
  int cycles = 0, bytes = 0;
  for (int i = 0; i < r->ins_count; i++) {
    cycles += r->ins[i].cycles;
    bytes += r->ins[i].bytes;
  }
  if (cycles == r->cycles && bytes == r->bytes) return;
  fprintf(stderr,
          "error: run %d's instructions add up to %d cycles and %d bytes, "
          "the run to %d and %d\n",
          block, cycles, bytes, r->cycles, r->bytes);
  exit(2);
}

bool cosim_hw(const HwTrace* t, const CosimRun* runs, bool fastrom) {
  g_hw_n = 0;
  g_hw_runs = runs;
  g_hw_fast = fastrom;
  if (t->full) return false;
  const int fetch = fastrom ? 6 : 8;
  int at = 0;
  for (int i = 0; i < t->n; i++) {
    const HwStep* st = &t->step[i];
    if (st->kind == HW_RUN) {
      const CosimRun* r = &runs[st->arg];
      const uint16_t n = st->val ? st->val : 1;
      if (r->ins) {
        hw_check_insns(r, st->arg);
        const CosimHwEvent e = {at, st->arg, n, COSIM_HW_RUN, 0, 0, 0};
        hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &e);
      }
      at += cosim_run_cycles(r, fastrom) * n;
      continue;
    }
    if (st->kind == HW_STACK) {
      const CosimHwEvent s = {at, 0, st->val, COSIM_HW_STACK, 0, 0, 0};
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &s);
      continue;
    }
    if (st->kind == HW_READ) {
      const CosimHwEvent r = {at, st->arg, 0, COSIM_HW_READ,
                              (uint8_t)hw_access_cycles(st->arg), 0, 0};
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &r);
      at += r.len;
      continue;
    }
    if (st->kind == HW_WAIT_LOW) {
      // `LDA abs` is three fetches and its read. `LSR` is a fetch and an
      // idle, and the `BCS` that falls through is two fetches.
      const CosimHwEvent w = {
          at, st->arg, 0, COSIM_HW_WAIT_LOW,
          (uint8_t)hw_access_cycles(st->arg), (uint8_t)(3 * fetch),
          (uint8_t)(3 * fetch + COSIM_IDLE_CYCLES)};
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &w);
      at += w.pre + w.len + w.post;
      continue;
    }
    if (st->kind == HW_WAIT8 || st->kind == HW_WAIT16) {
      // `CMP`/`CPY abs` is three fetches and then its reads, and the `BNE`
      // that falls through is two.
      const bool wide = st->kind == HW_WAIT16;
      const CosimHwEvent w = {
          at, st->arg, st->val,
          (uint8_t)(wide ? COSIM_HW_WAIT16 : COSIM_HW_WAIT8),
          (uint8_t)(hw_access_cycles(st->arg) * (wide ? 2 : 1)),
          (uint8_t)(3 * fetch), (uint8_t)(2 * fetch)};
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &w);
      at += w.pre + w.len + w.post;
      continue;
    }
    const CosimHwEvent w = {at, st->arg, st->val, COSIM_HW_WRITE,
                            (uint8_t)hw_access_cycles(st->arg), 0, 0};
    hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &w);
    at += w.len;
    // The two accesses that start the DMA are the next instruction's first two,
    // so they are inside the next run's price and add nothing here.
    if (st->arg == 0x420b && st->val != 0) {
      const CosimHwEvent x = {at, 0, 0, COSIM_HW_ACCESS, (uint8_t)fetch, 0, 0};
      const CosimHwEvent y = {at + fetch, 0, 0, COSIM_HW_ACCESS, (uint8_t)fetch,
                              0, 0};
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &x);
      hw_event_add(&g_hw, &g_hw_n, &g_hw_cap, &y);
    }
  }
  cosim_cost(at);
  return true;
}

// The banks the B bus and the CPU's registers answer in.
static bool hw_io_bank(uint32_t adr) {
  const uint8_t bank = (uint8_t)(adr >> 16);
  return bank < 0x40 || (bank >= 0x80 && bank < 0xc0);
}

// The APU's four ports and their mirrors.
static bool hw_apu(uint32_t adr) {
  const uint16_t a = (uint16_t)adr;
  return hw_io_bank(adr) && a >= 0x2140 && a < 0x2180;
}

// Which of the CPU's writes are a register's, apart from the APU's.
static bool hw_register(uint32_t adr) {
  const uint16_t a = (uint16_t)adr;
  if (!hw_io_bank(adr) || hw_apu(adr)) return false;
  return (a >= 0x2100 && a < 0x2200) || a == 0x4016 ||
         (a >= 0x4200 && a < 0x4220) || (a >= 0x4300 && a < 0x4380);
}

// The two registers the NMI handler reads for what reading does, or to wait
// on. Nothing else in the ROM reads either.
static bool hw_read_kept(uint32_t adr) {
  const uint16_t a = (uint16_t)adr;
  return hw_io_bank(adr) && (a == 0x4210 || a == 0x4212);
}

// The core's hooks, under `verify`. An access is logged while the innermost
// call is running, which is while some call's window is open; a suspended one
// is not running, and the rest of the game writes the PPU every frame. Every
// register write is kept, and of the reads the APU's, which are the ones a
// sound port waits on, and the NMI handler's two.
static void hw_log(Cosim* c, uint32_t adr, uint8_t val, uint64_t clock,
                   bool read) {
  CosimPriv* p = c->priv;
  if (p->depth == 0 || p->stack[p->depth - 1].suspended) return;
  if (!hw_apu(adr) && !(read ? hw_read_kept(adr) : hw_register(adr))) return;
  if (p->hw_rom_n == p->hw_rom_cap) {
    p->hw_rom_cap = p->hw_rom_cap ? p->hw_rom_cap * 2 : 1024;
    p->hw_rom = (CosimHwAccess*)realloc(
        p->hw_rom, (size_t)p->hw_rom_cap * sizeof *p->hw_rom);
  }
  p->hw_rom[p->hw_rom_n++] =
      (CosimHwAccess){clock - p->irq_skip_cpu, (uint16_t)adr, val, read,
                      (uint8_t)(p->irq_call != NULL)};
}

static void hw_on_write(Snes* snes, uint32_t adr, uint8_t val, uint64_t clock,
                        void* ctx) {
  (void)snes;
  hw_log((Cosim*)ctx, adr, val, clock, false);
}

static void hw_on_read(Snes* snes, uint32_t adr, uint8_t val, uint64_t clock,
                       void* ctx) {
  (void)snes;
  hw_log((Cosim*)ctx, adr, val, clock, true);
}

// The next access in the log that is this call's own, made at its level and
// not inside an interrupt set aside in it, or NULL.
static const CosimHwAccess* hw_next(const CosimPriv* p, const CosimCall* call,
                                    int* k) {
  while (*k < p->hw_rom_n && p->hw_rom[*k].level != call->level) (*k)++;
  return *k < p->hw_rom_n ? &p->hw_rom[(*k)++] : NULL;
}

// Diff the register accesses. For a routine that makes none of its own, only
// count the writes the ROM made: see `CosimStat::hw_unmodelled`. The APU's
// are not counted there, because `ApuLog` checks those.
//
// A wait is checked read by read. Each read the ROM made has to be where the
// model puts it, and the model puts the next one a whole loop later whenever
// the one before did not match, so every read and every write after it is
// held to the cycle however long the SPC700 took.
static void compare_hw(const Cosim* c, CosimStat* s, const CosimCall* call) {
  const CosimPriv* p = c->priv;
  int k = call->hw_mark;
  if (!s->routine->hw) {
    const CosimHwAccess* a;
    while ((a = hw_next(p, call, &k)) != NULL)
      if (!a->read && !hw_apu(a->addr)) s->hw_unmodelled++;
    return;
  }
  long shift = 0, writes = 0, waits = 0, spins = 0;
  for (int i = 0; i < g_hw_n; i++) {
    const CosimHwEvent* e = &g_hw[i];
    if (e->kind == COSIM_HW_ACCESS || e->kind == COSIM_HW_STACK ||
        e->kind == COSIM_HW_RUN)
      continue;
    if (e->kind == COSIM_HW_READ) {
      const CosimHwAccess* r = hw_next(p, call, &k);
      const long at = r ? (long)(r->clock - call->cpu0) : -1;
      if (!r || !r->read || r->addr != e->addr || at != e->at + shift) {
        if (!r)
          note(s, "hardware: the port reads $%04X at cycle %ld, the ROM no more",
               e->addr, e->at + shift);
        else
          note(s, "hardware: ROM %s $%04X at cycle %ld, port reads $%04X at %ld",
               r->read ? "read" : "wrote", r->addr, at, e->addr, e->at + shift);
        return;
      }
      continue;
    }
    if (e->kind == COSIM_HW_WRITE) {
      const CosimHwAccess* w = hw_next(p, call, &k);
      if (!w) {
        note(s, "hardware: the ROM made %ld write%s, the port more", writes,
             writes == 1 ? "" : "s");
        return;
      }
      const long at = (long)(w->clock - call->cpu0);
      if (w->read || w->addr != e->addr || w->val != e->val ||
          at != e->at + shift) {
        note(s,
             "hardware write %ld: ROM %s $%04X = $%02X at cycle %ld, port $%04X "
             "= $%02X at %ld",
             writes, w->read ? "read" : "wrote", w->addr, w->val, at, e->addr,
             e->val, e->at + shift);
        return;
      }
      writes++;
      continue;
    }
    const bool wide = e->kind == COSIM_HW_WAIT16;
    for (;;) {
      const long at = e->at + shift + e->pre;
      const CosimHwAccess* lo = hw_next(p, call, &k);
      const CosimHwAccess* hi = wide && lo ? hw_next(p, call, &k) : NULL;
      if (!lo || (wide && !hi) || !lo->read || lo->addr != e->addr ||
          (long)(lo->clock - call->cpu0) != at ||
          (wide && (!hi->read || hi->addr != e->addr + 1 ||
                    (long)(hi->clock - call->cpu0) !=
                        at + hw_access_cycles(e->addr)))) {
        if (!lo)
          note(s, "wait %ld: the port reads $%04X at cycle %ld, the ROM no more",
               waits, e->addr, at);
        else
          note(s,
               "wait %ld: ROM %s $%04X at cycle %ld, port reads $%04X at %ld",
               waits, lo->read ? "read" : "wrote", lo->addr,
               (long)(lo->clock - call->cpu0), e->addr, at);
        return;
      }
      const uint16_t got =
          (uint16_t)(lo->val | (wide ? (uint16_t)(hi->val << 8) : 0));
      if (cosim_hw_wait_met(e, got)) break;
      shift += cosim_hw_spin(e);
      spins++;
    }
    waits++;
  }
  const CosimHwAccess* extra = hw_next(p, call, &k);
  if (extra) {
    note(s, "hardware: the ROM %s $%04X after the port's last, at cycle %ld",
         extra->read ? "read" : "wrote", extra->addr,
         (long)(extra->clock - call->cpu0));
    return;
  }
  s->hw_writes += writes;
  s->hw_waits += waits;
  s->hw_spins += spins;
}

// How much longer than priced the ROM's waits made this call: a whole loop for
// each read that did not end one. It is what a burn would have added, given
// the same answers from the SPC700, so it is part of what the model says the
// call cost. `compare_hw` is what checks the reads themselves.
static long hw_spun(const Cosim* c, const CosimCall* call) {
  const CosimPriv* p = c->priv;
  int k = call->hw_mark;
  long shift = 0;
  for (int i = 0; i < g_hw_n; i++) {
    const CosimHwEvent* e = &g_hw[i];
    if (e->kind == COSIM_HW_ACCESS || e->kind == COSIM_HW_STACK ||
        e->kind == COSIM_HW_RUN)
      continue;
    if (e->kind == COSIM_HW_WRITE || e->kind == COSIM_HW_READ) {
      if (!hw_next(p, call, &k)) return shift;
      continue;
    }
    for (;;) {
      const CosimHwAccess* lo = hw_next(p, call, &k);
      if (!lo) return shift;
      uint16_t got = lo->val;
      if (e->kind == COSIM_HW_WAIT16) {
        const CosimHwAccess* hi = hw_next(p, call, &k);
        if (!hi) return shift;
        got = (uint16_t)(got | hi->val << 8);
      }
      if (cosim_hw_wait_met(e, got)) break;
      shift += cosim_hw_spin(e);
    }
  }
  return shift;
}

// The same for a call that does not trace the hardware. Its sounds are
// priced as sounds that did not wait, `CPY $2143` met on its first read, as
// a substituted one is: under `run` the wait is `apu_drive`'s. Each read of
// `$2143` past the write that ends a wait is one more `CPY $2143 : BNE`.
static long apu_spun(const Cosim* c, const CosimCall* call) {
  const int fetch = call->in.fastrom ? 6 : 8;
  const long spin = 5 * fetch + 6 + 6;  // five bytes, the read, the branch
  int k = call->hw_mark;
  long reads = 0, writes = 0;
  const CosimHwAccess* a;
  while ((a = hw_next(c->priv, call, &k)) != NULL) {
    if (a->addr != APU_PORT_SEQ) continue;
    if (a->read) reads++;
    else writes++;
  }
  return reads > writes ? (reads - writes) * spin : 0;
}

// ---------------------------------------------------------------------------
// Interrupts inside a call that runs through them
// ---------------------------------------------------------------------------
//
// See `CosimRoutine::through_interrupts`. One is set aside at a time: the
// handler does not nest, and an interrupt that lands inside it is part of it.

// The CPU is about to take an interrupt inside `call`.
static void irq_open(Cosim* c, CosimCall* call) {
  CosimPriv* p = c->priv;
  Snes* snes = c->snes;
  p->irq_call = call;
  p->irq_pc = cpu_pc24(snes);
  p->irq_sp = snes->cpu->sp;
  p->irq_cpu_at = snes->cycles - snes->stolenCycles;
  p->irq_all_at = snes->cycles;
  if (!p->irq_before) p->irq_before = (Wram*)malloc(sizeof(Wram));
  memcpy(p->irq_before, snes->ram, sizeof(Wram));
  c->stats[call->index].irq_windows++;
}

// ...and it is back where it was taken. What it changed is waived for the
// rest of the call, and for any call around it that runs through interrupts
// too, and what it took comes off every clock.
static void irq_close(Cosim* c) {
  CosimPriv* p = c->priv;
  Snes* snes = c->snes;
  p->irq_skip_cpu += snes->cycles - snes->stolenCycles - p->irq_cpu_at;
  p->irq_skip_all += snes->cycles - p->irq_all_at;
  for (CosimCall* call = p->stack; call <= p->irq_call; call++) {
    if (call->suspended ||
        !c->stats[call->index].routine->through_interrupts)
      continue;
    if (!call->waive) call->waive = (uint8_t*)calloc(WRAM_SIZE, 1);
    for (uint32_t off = 0; off < WRAM_SIZE; off++)
      if (snes->ram[off] != p->irq_before->bytes[off]) {
        call->waive[off] = 1;
        call->waived = true;
      }
  }
  p->irq_call = NULL;
}

static bool is_exit(const CosimRoutine* r, uint32_t pc) {
  for (int i = 0; i < r->exit_count; i++)
    if (r->exits[i] == pc) return true;
  return false;
}

static int opcode_at(const Cosim* c, uint32_t pc);

// Has the ROM come to the end of a call that leaves by its exits? See
// `CosimRoutine::returns_on_entry_stack`.
static bool exit_reached(const Cosim* c, const CosimCall* call,
                         const CosimRoutine* r, uint32_t pc) {
  if (!is_exit(r, pc)) return false;
  if (!r->returns_on_entry_stack) return true;
  const int op = opcode_at(c, pc);
  return (op != 0x60 && op != 0x6b) || c->snes->cpu->sp == call->entry_sp;
}

static void record_cycles(CosimStat* s, long cycles) {
  if (s->cycles_min < 0 || cycles < s->cycles_min) s->cycles_min = cycles;
  if (cycles > s->cycles_max) s->cycles_max = cycles;
  s->cycles_mean += ((double)cycles - s->cycles_mean) / (double)s->checked;
}

// ---------------------------------------------------------------------------
// What the call the port just served would have cost
// ---------------------------------------------------------------------------

// What the last shim reported, or -1 if it reported nothing. A global for the
// same reason the coverage counters are one: the shim signature belongs to all
// 111 routines and this concerns four of them, and there is never more than one
// shim running — a port routine calls no other shim, and lockstep steps its two
// cores one after the other rather than side by side.
static int g_cosim_cost = -1;

void cosim_cost(int cycles) { g_cosim_cost = cycles; }

// ...and when the shim says its commit spans are written.
static int g_commit_due[COSIM_MAX_COMMIT];

void cosim_commit_due(int span, int cycles) {
  if (span >= 0 && span < COSIM_MAX_COMMIT) g_commit_due[span] = cycles;
}

static int g_commit_decide[COSIM_MAX_COMMIT];

void cosim_commit_decide(int span, int cycles) {
  if (span >= 0 && span < COSIM_MAX_COMMIT) g_commit_decide[span] = cycles;
}

// ...and when it first draws a random number. See `CosimRoutine::draws_late`.
static int g_draw_at = -1;

void cosim_draw_at(int cycles) { g_draw_at = cycles; }

// Compare a reported cost against what the ROM's own instructions really took.
// See `cosim_cost` for why a right answer here is a multiple of 40 rather than
// zero, and `CosimStat::model_hdma` for when it is neither.
//
// Is the PPU stealing cycles from the CPU? See `CosimStat::model_hdma`: an
// armed channel transfers at the start of every scanline, and those cycles land
// inside a routine's measured cost without being any part of what the routine
// did.
static bool hdma_armed(const Snes* snes) {
  for (int i = 0; i < 8; i++)
    if (snes->dma->channel[i].hdmaActive) return true;
  return false;
}

// What a substituted run would have paid for this call, less what it cost. See
// `CosimStat::budget_residual` — this is the drift, one call at a time.
static void record_budget(CosimStat* s, const CosimRoutine* r, long actual) {
  long long resid;
  if (g_cosim_cost >= 0) {
    // `actual` carries the refreshes the ROM's own instructions collected; a
    // burn collects its own, so the whole refreshes in the error are not owed.
    const long err = actual - g_cosim_cost;
    const long refresh =
        err > 0 ? (err / COSIM_REFRESH_CYCLES) * COSIM_REFRESH_CYCLES : 0;
    resid = -(long long)(err - refresh);
  } else {
    resid = (long long)r->cycles - actual;
  }
  s->budget_residual += resid;
  s->budget_calls++;
}

static void record_model(CosimStat* s, long actual, const CosimRegs* in,
                         bool hdma) {
  if (g_cosim_cost < 0) return;
  const long err = actual - (long)g_cosim_cost;

  s->modelled++;
  if (s->modelled == 1) {
    s->model_err_min = s->model_err_max = err;
  } else {
    if (err < s->model_err_min) s->model_err_min = err;
    if (err > s->model_err_max) s->model_err_max = err;
  }
  s->model_err_mean += ((double)err - s->model_err_mean) / (double)s->modelled;
  if (hdma) {
    // Only the direction is checkable here: the model must never claim a call
    // cost *more* than the ROM took, whatever the PPU was doing alongside.
    s->model_hdma++;
    if (err >= 0) return;
  } else if (err >= 0 && err % COSIM_REFRESH_CYCLES == 0) {
    s->model_refresh_exact++;
    return;
  }
  if (!s->model_bad) {
    s->model_bad = true;
    s->model_bad_model = g_cosim_cost;
    s->model_bad_actual = actual;
    s->model_bad_d = in->d;
    s->model_bad_db = in->db;
  }
}

// ---------------------------------------------------------------------------
// The engine
// ---------------------------------------------------------------------------

// Write back whatever the shim claimed to model, and nothing else.
static void native_publish(Cosim* c, const CosimRegs* out) {
  Cpu* cpu = c->snes->cpu;
  if (out->regs & COSIM_REG_A) cpu->a = out->a;
  if (out->regs & COSIM_REG_X) cpu->x = out->x;
  if (out->regs & COSIM_REG_Y) cpu->y = out->y;
  if (out->flags & COSIM_FLAG_N) cpu->n = out->n;
  if (out->flags & COSIM_FLAG_Z) cpu->z = out->z;
  if (out->flags & COSIM_FLAG_C) cpu->c = out->c;
  if (out->flags & COSIM_FLAG_V) cpu->v = out->v;
}

// The longest run of cycles a real 65816 access can take, and the size a
// reported cost is burned in. See `cycles_burn_modelled`.
#define COSIM_BURN_PIECE 12

// --- The instruction a substituted routine leaves by --------------------------
//
// A port ends standing on one instruction of the routine's own: the `RTS` or
// `RTL` it returns by, or the exit a jump names. For a long time the core
// executed that one, because its stack and bank handling were one fewer thing
// to get wrong. But it is the routine's instruction and the routine is the
// port's, and over twelve movies those single instructions were a quarter of
// everything the 65816 still executed: 1.2 million `RTL`s out of the
// scheduler into a thread, 1.1 million into a vblank job, every native
// frame's `JSL thread_yield`.
//
// So the harness makes it, when it is one of the eight that only move
// control: `RTS`, `RTL`, `JSR abs`, `JSL`, `JMP abs`, `JML`, the `RTI` the
// NMI handler ends on, and the `WAI` the scheduler stops at. What each does to the stack
// and the program counter is below, in the order the 65816 does it, and its
// cycles are spent the way a reported cost is. An interrupt is polled where
// the core polls it, before the last cycle, so one that falls due inside is
// taken after the instruction and before the next, as it is under the ROM.
//
// Anything else is left standing for the core, as before: a `WAI`, a store to
// a register, a stack that is not in low WRAM. So is an instruction another
// port begins on, which is that port's to run.

static bool is_entry(const Cosim* c, uint32_t pc) {
  return entry_at(c, pc) >= 0;
}

// The program counter has been stood somewhere, and this is how. It matters
// only if the core is what runs next: see `CosimTakeover`.
static void handed(Cosim* c, CosimTookHow how, const CosimRoutine* by) {
  c->priv->handed_how = (uint8_t)how;
  c->priv->handed_by = by;
}

// A port has the machine, so whatever the core runs next it is taking over.
static void port_runs(Cosim* c, const CosimRoutine* r) {
  c->priv->port = r;
  c->priv->core_running = false;
}

typedef struct {
  int cycles;  // the whole instruction
  int last;    // ...of which after the interrupt poll
} LeaveCost;

static uint8_t leave_pull(Cpu* cpu, const uint8_t* ram) {
  cpu->sp++;
  return ram[cpu->sp];
}

static void leave_push(Cpu* cpu, uint8_t* ram, uint8_t v) {
  ram[cpu->sp] = v;
  cpu->sp--;
}

// The stack they use is at most four bytes either side of the pointer.
static bool leave_stack_ok(const Cpu* cpu) {
  return !cpu->e && cpu->sp >= 0x0104u && cpu->sp < 0x1ffbu;
}

// `PLP`, and what an `RTI` does first: an 8-bit index width takes the high
// bytes of X and Y with it.
static void leave_set_flags(Cpu* cpu, uint8_t p) {
  cpu->n = p & 0x80;
  cpu->v = p & 0x40;
  cpu->mf = p & 0x20;
  cpu->xf = p & 0x10;
  cpu->d = p & 0x08;
  cpu->i = p & 0x04;
  cpu->z = p & 0x02;
  cpu->c = p & 0x01;
  if (cpu->xf) {
    cpu->x &= 0xff;
    cpu->y &= 0xff;
  }
}

// Make the instruction the CPU is standing on, if it is one of the ten.
// False when it is not, and then nothing has changed.
static bool leave_step(Cosim* c, LeaveCost* cost) {
  Snes* snes = c->snes;
  Cpu* cpu = snes->cpu;
  const uint32_t pc = cpu_pc24(snes);
  uint32_t avail = 0;
  const uint8_t* op = rom_ptr(&c->rom, pc, &avail);
  if (!op || avail < 4 || (pc & 0xffffu) < 0x8000u) return false;
  if (!leave_stack_ok(cpu)) return false;
  const int fetch = snes->fastMem && (pc >> 16) >= 0x80u ? 6 : 8;
  const uint16_t operand = (uint16_t)(op[1] | op[2] << 8);
  uint32_t callee = 0;

  switch (op[0]) {
    case 0x60: {  // RTS: two idles, the address, an idle
      const uint8_t lo = leave_pull(cpu, snes->ram);
      const uint8_t hi = leave_pull(cpu, snes->ram);
      cpu->pc = (uint16_t)((lo | hi << 8) + 1);
      *cost = (LeaveCost){fetch + 3 * COSIM_IDLE_CYCLES + 2 * COSIM_STACK_CYCLES,
                          COSIM_IDLE_CYCLES};
      break;
    }
    case 0x6b: {  // RTL: two idles, the address, the bank
      const uint8_t lo = leave_pull(cpu, snes->ram);
      const uint8_t hi = leave_pull(cpu, snes->ram);
      cpu->pc = (uint16_t)((lo | hi << 8) + 1);
      cpu->k = leave_pull(cpu, snes->ram);
      *cost = (LeaveCost){fetch + 2 * COSIM_IDLE_CYCLES + 3 * COSIM_STACK_CYCLES,
                          COSIM_STACK_CYCLES};
      break;
    }
    case 0x20: {  // JSR abs: the operand, an idle, the last byte's address
      const uint16_t back = (uint16_t)(cpu->pc + 2);
      leave_push(cpu, snes->ram, (uint8_t)(back >> 8));
      leave_push(cpu, snes->ram, (uint8_t)back);
      cpu->pc = operand;
      callee = (uint32_t)cpu->k << 16 | operand;
      *cost = (LeaveCost){3 * fetch + COSIM_IDLE_CYCLES + 2 * COSIM_STACK_CYCLES,
                          COSIM_STACK_CYCLES};
      break;
    }
    case 0x22: {  // JSL: the bank it is in, then the last byte's address
      const uint16_t back = (uint16_t)(cpu->pc + 3);
      leave_push(cpu, snes->ram, cpu->k);
      leave_push(cpu, snes->ram, (uint8_t)(back >> 8));
      leave_push(cpu, snes->ram, (uint8_t)back);
      cpu->pc = operand;
      cpu->k = op[3];
      callee = (uint32_t)cpu->k << 16 | operand;
      *cost = (LeaveCost){4 * fetch + COSIM_IDLE_CYCLES + 3 * COSIM_STACK_CYCLES,
                          COSIM_STACK_CYCLES};
      break;
    }
    case 0x4c:  // JMP abs
      cpu->pc = operand;
      *cost = (LeaveCost){3 * fetch, fetch};
      break;
    case 0x5c:  // JML: the bank is its fourth byte
      cpu->pc = operand;
      cpu->k = op[3];
      *cost = (LeaveCost){4 * fetch, fetch};
      break;
    case 0x80:  // BRA: always taken, so the idle a taken branch ends on
      cpu->pc = (uint16_t)(cpu->pc + 2 + (int8_t)op[1]);
      *cost = (LeaveCost){2 * fetch + COSIM_IDLE_CYCLES, COSIM_IDLE_CYCLES};
      break;
    case 0x82:  // BRL: the same, a word away
      cpu->pc = (uint16_t)(cpu->pc + 3 + operand);
      *cost = (LeaveCost){3 * fetch + COSIM_IDLE_CYCLES, COSIM_IDLE_CYCLES};
      break;
    case 0x40: {  // RTI: two idles, the status byte, the address, the bank
      leave_set_flags(cpu, leave_pull(cpu, snes->ram));
      const uint8_t lo = leave_pull(cpu, snes->ram);
      const uint8_t hi = leave_pull(cpu, snes->ram);
      cpu->pc = (uint16_t)(lo | hi << 8);
      cpu->k = leave_pull(cpu, snes->ram);
      *cost = (LeaveCost){fetch + 2 * COSIM_IDLE_CYCLES + 4 * COSIM_STACK_CYCLES,
                          COSIM_STACK_CYCLES};
      break;
    }
    case 0xcb:  // WAI: two idles, and nothing more until an interrupt
      cpu->pc = (uint16_t)(cpu->pc + 1);
      cpu->waiting = true;
      // It does not poll: the interrupt it waits for is what ends it.
      *cost = (LeaveCost){fetch + 2 * COSIM_IDLE_CYCLES, 0};
      break;
    default:
      return false;
  }

  // A call the game made, whoever made the instruction: see `call_made`.
  call_made(c, callee);
  if (callee && c->profile) cosim_profile_call(c->profile, pc, callee);
  if (op[0] == 0x40) call_resumed(c);
  const bool returned = op[0] == 0x60 || op[0] == 0x6b || op[0] == 0x40;
  handed(c, returned ? COSIM_TOOK_RETURN : COSIM_TOOK_CALL, c->priv->port);
  return true;
}

static void burn_slice(Cosim* c, int cycles);
static bool interrupt_due(const Snes* snes);

// The CPU has just been stood on the instruction a port leaves by.
//
// A port stepped an instruction at a time may end on one whose poll saw an
// interrupt (`burn_spend`). The ROM takes it before the next instruction, so
// that one is not made yet: it is left standing, and made when the handler's
// `RTI` comes back to it.
static bool leave_make(Cosim* c);

static void leave(Cosim* c) {
  Snes* snes = c->snes;
  CosimPriv* p = c->priv;
  if (is_entry(c, cpu_pc24(snes))) return;
  if (snes->cpu->intWanted) {
    p->stood = true;
    p->stood_pc = cpu_pc24(snes);
    p->stood_sp = snes->cpu->sp;
    p->stood_by = p->port;
    return;
  }
  if (!leave_make(c)) handed(c, COSIM_TOOK_EXIT, c->priv->port);
}

// Make the instruction the CPU is on and spend what it costs. False when it
// is not one the harness makes.
static bool leave_make(Cosim* c) {
  Snes* snes = c->snes;
  LeaveCost cost;
  if (!leave_step(c, &cost)) return false;

  const uint64_t before = snes->cycles;
  int head = cost.cycles - cost.last;
  while (head > 0) {
    const int piece = head < COSIM_BURN_PIECE ? head : COSIM_BURN_PIECE;
    burn_slice(c, piece);
    head -= piece;
  }
  if (cost.last) {
    const bool polled = interrupt_due(snes);
    burn_slice(c, cost.last);
    snes->cpu->intWanted = polled;
  }
  c->work.cycles_native += snes->cycles - before;
  c->work.leaves++;
  return true;
}

// The CPU is on a link, with no interrupt wanted. See `CosimRoutine::link`.
static bool link_make(Cosim* c, const CosimRoutine* r, CosimStat* s) {
  call_served(c);
  port_runs(c, r);
  if (!leave_make(c)) {
    handed(c, COSIM_TOOK_EXIT, r);
    return false;
  }
  s->calls++;
  s->checked++;
  s->passed++;
  return true;
}

// Publish a finished routine's registers and stand the CPU on its own
// RTS/RTL, for `leave` to make.
static void native_return(Cosim* c, const CosimRoutine* r, const CosimRegs* out) {
  Cpu* cpu = c->snes->cpu;
  native_publish(c, out);

  // The ROM's version of this routine pushes; the port does not, so the bytes
  // it would have written keep whatever they held before. Note them, so the
  // whole-program diff can tell "stale because nobody pushed here" apart from
  // "wrong". `stack_bytes` is not a guess — it is what `verify` measured the
  // ROM's stack pointer actually doing.
  for (int i = 0; i < r->stack_bytes; i++) {
    uint32_t off = (uint32_t)(uint16_t)(cpu->sp - i);
    if (off < WRAM_SIZE) c->priv->stale[off] = 1;
  }

  cpu->k = (uint8_t)(r->ret_op >> 16);
  cpu->pc = (uint16_t)r->ret_op;
  leave(c);
}

// Everything a jump hands over except where to: that waits for the budget. The
// status byte goes in the way `PLP` puts it, so an 8-bit index width takes the
// high bytes of X and Y with it.
static void jump_publish(Cosim* c, const CosimRegs* out) {
  Cpu* cpu = c->snes->cpu;
  // What the shim does not claim stays as the CPU has it.
  const uint8_t held =
      (uint8_t)(cpu->n << 7 | cpu->v << 6 | cpu->mf << 5 | cpu->xf << 4 |
                cpu->d << 3 | cpu->i << 2 | cpu->z << 1 | cpu->c);
  const uint8_t p =
      (uint8_t)((out->p & ~out->p_keep) | (held & out->p_keep));
  if (out->regs & COSIM_REG_A) cpu->a = out->a;
  if (out->regs & COSIM_REG_X) cpu->x = out->x;
  if (out->regs & COSIM_REG_Y) cpu->y = out->y;
  cpu->sp = out->s;
  cpu->dp = out->d;
  cpu->db = out->db;
  cpu->n = p & 0x80;
  cpu->v = p & 0x40;
  cpu->mf = p & 0x20;
  cpu->xf = p & 0x10;
  cpu->d = p & 0x08;
  cpu->i = p & 0x04;
  cpu->z = p & 0x02;
  cpu->c = p & 0x01;
  // Only the reset's stretch changes it, leaving emulation mode for good.
  cpu->e = out->e;
  if (cpu->xf) {
    cpu->x &= 0xff;
    cpu->y &= 0xff;
  }
}

static void jump_go(Cosim* c, const CosimRegs* out) {
  c->snes->cpu->k = (uint8_t)(out->pc >> 16);
  c->snes->cpu->pc = (uint16_t)out->pc;
  // An interrupt the burn stopped for may have left it where the ROM's was.
  c->snes->cpu->sp = out->s;
  leave(c);
}

// Advance the machine by a slice of a budget, the way a busy CPU advances it.
//
// **`snes_runCycles` on its own is not what the ROM does with its time.** Every
// access the 65816 makes goes through `snes_cpuRead`/`Write`/`Idle`, and all
// three call `dma_handleDma` first — which is the *only* place HDMA is ever
// performed. A burn that skipped it left a hole in the frame where HDMA should
// have been: `hdmaRunRequested` is a single bool set once per scanline, so a
// substituted routine spanning 200 lines suppressed 199 of them and the PPU
// drew a picture the console never would. `lzss_decompress` spans four to
// seventy-one *frames*.
//
// Nothing here says how many cycles it takes; `dma_handleDma` advances the same
// clock the burn does, exactly as it does under the CPU. The cost of HDMA lands
// in `cycles_native` alongside the budget, which is where the ROM would have put
// it too — it is time the game spent and did not choose to spend.
//
// **...and one call to it is one scanline's HDMA, however long the slice.** A
// budget spent in one piece (`burn_plan`, whenever the cost is the routine's
// fixed one, which is always in the frontend) can span a dozen scanlines, and
// the request it is answering is that same single bool: every line after the
// first went without its transfer, and the table fell that many lines behind
// for the rest of the frame. Reported in play-testing as the survivor radar's
// dimmed box sliding down out of its frame and flashing, worse on busy levels:
// the box is a window HDMA opens and shuts from a table in ROM (`$82:E691`,
// 48 lines shut and 58 open), the same every frame, and under `--stock` it is
// on picture lines 48 to 105 on every tick. Substituted, on level 7, its top
// was anywhere from line 49 to line 67.
//
// So while any channel is doing HDMA the slice is spent a scanline at a time,
// each piece ending just past the point in the line where the core raises the
// request (`hPos` 1104), with the transfer done between pieces -- which is
// where the console does it, the CPU being stopped for it wherever it is.
// With no HDMA on, nothing is different: one piece, as before, so the timing
// of everything that does not use HDMA is to the cycle what it was.
#define COSIM_HDMA_AT 1104
#define COSIM_LINE_CYCLES 1364
static bool hdma_on(const Dma* dma) {
  for (int i = 0; i < 8; i++)
    if (dma->channel[i].hdmaActive) return true;
  return false;
}

static void burn_slice(Cosim* c, int cycles) {
  Snes* snes = c->snes;
  // What `dma_handleDma` is given is the length of the CPU access it is
  // interrupting, and it runs the clock on to the end of that access when the
  // transfer is done. Handed a whole budget it ran on for a whole budget, inside
  // the transfer, over any number of lines: the same hole by another door.
  dma_handleDma(snes->dma, hdma_on(snes->dma) ? COSIM_ACCESS_CYCLES : cycles);
  while (cycles > 0 && hdma_on(snes->dma)) {
    int piece = COSIM_HDMA_AT - (int)snes->hPos;
    // The core looks at where the beam is *before* it moves it, so standing
    // on the point is still before it.
    if (piece < 0) piece += COSIM_LINE_CYCLES;
    piece += 4;  // past it, not onto it
    if (piece >= cycles) break;
    snes_runCycles(snes, piece);
    cycles -= piece;
    dma_handleDma(snes->dma, COSIM_ACCESS_CYCLES);
  }
  snes_runCycles(snes, cycles);
}

// Burn a substituted routine's cycle budget, and remember that we did.
//
// Every cycle counted here is a cycle the 65816 would have spent executing the
// routine's own instructions and did not, which makes this the numerator of the
// native work share — measured at the seam rather than inferred from a trace.
static void cycles_burn(Cosim* c, int cycles) {
  if (cycles <= 0) return;
  uint64_t before = c->snes->cycles;
  burn_slice(c, cycles);
  c->work.cycles_native += c->snes->cycles - before;
}

// The longest run of cycles a real 65816 access can take, and the size a
// reported cost is burned in.
//
// `snes_runCycles` adds 40 for a DRAM refresh when *one call* crosses the end of
// a scanline, so a routine's cost handed over in one piece gets one refresh
// however many scanlines it spans, while the ROM executing the same work in
// twelve-cycle bites gets one per scanline. For a 92-cycle call that is nothing;
// for a 7,524-cycle one it is five refreshes the machine never sees. Burning a
// cost in pieces no longer than a single access puts them back exactly where the
// clock says they belong, and costs one loop.
// (`COSIM_BURN_PIECE`, defined above `leave`.)

// Burn a cost the routine reported for itself. See `cosim_cost`: the number
// excludes refresh, which is precisely what this lets the core add.
static void cycles_burn_modelled(Cosim* c, int cycles) {
  uint64_t before = c->snes->cycles;
  while (cycles > 0) {
    const int piece = cycles < COSIM_BURN_PIECE ? cycles : COSIM_BURN_PIECE;
    burn_slice(c, piece);
    cycles -= piece;
  }
  c->work.cycles_native += c->snes->cycles - before;
}

// Which of the routine's own instructions the core is about to be handed.
typedef enum {
  COSIM_TAIL_RETURN,  // native_return: the `RTS`/`RTL` at `ret_op`
  COSIM_TAIL_YIELD,   // native_yield: the `JSL thread_yield` at `yield_op`
  // A jump's exit is outside the window `verify` measures, which ends on
  // arriving at it, so there is nothing to take off.
  COSIM_TAIL_NONE,
} CosimTail;

// What that instruction will cost, so the budget can stop short of it.
//
// **Substituting does not end when the budget does.** `native_return` and
// `native_yield` park the program counter on an instruction *belonging to the
// routine* and let the core execute it, because borrowing the core's stack and
// bank handling is one fewer thing to get wrong. But that instruction is inside
// the window `verify` measures: `actual` runs from the entry PC to the caller's
// return address, so it includes the routine's own `RTS`. Every cost model in
// `routines.c` is calibrated against that window and is right to be. So a budget
// spent in full and *then* followed by the real instruction pays for it twice.
//
// The harness makes that instruction itself now, where it can (`leave`), and
// spends its cycles there. The budget stops short of it all the same.
//
// It went unseen for a long time because an `RTS` here costs exactly 40 cycles,
// which is a DRAM refresh to the cycle — the one residual `record_model` is
// built to forgive. An `RTL` costs 42, and that is what finally showed up.
//
// The subtraction belongs here rather than in a hundred models each remembering
// to leave a return out. The costs are not a table copied out of the core; they
// are the core's own sequence of accesses, priced with the two access times that
// can apply to a registry entry — every `ret_op` and `yield_op` in the registry
// is in a ROM bank at $8000 or above, and the stack is always in low WRAM.
static int tail_cycles(const Snes* snes, const CosimRoutine* r, CosimTail tail) {
  if (tail == COSIM_TAIL_NONE) return 0;
  const uint32_t op = tail == COSIM_TAIL_YIELD ? r->yield_op : r->ret_op;
  // A code fetch, at whichever speed the FastROM bit currently says. Every entry
  // in the registry is in a ROM bank at $8000 or above, so that is the only case
  // priced; anything else declines rather than guessing, which leaves the old
  // double charge in place for it instead of putting a wrong number in silently.
  if ((op >> 16) < 0x80u || (op & 0xffffu) < 0x8000u) return 0;
  const int fetch = snes->fastMem ? 6 : 8;

  if (tail == COSIM_TAIL_YIELD) {
    // `JSL abl` — opcode, two operand bytes, the new bank byte, one idle, and
    // three stack writes (the old bank and the return address).
    return 4 * fetch + COSIM_IDLE_CYCLES + 3 * COSIM_STACK_CYCLES;
  }
  if (r->ret_kind == COSIM_RTL) {
    // `RTL` — opcode, two idles, three stack reads.
    return fetch + 2 * COSIM_IDLE_CYCLES + 3 * COSIM_STACK_CYCLES;
  }
  // `RTS` — opcode, two idles, two stack reads, and a third idle after.
  return fetch + 3 * COSIM_IDLE_CYCLES + 2 * COSIM_STACK_CYCLES;
}

// The cost of the call that just ran: whatever the shim reported, or the
// routine's declared constant if it reported nothing — less the instruction the
// core is about to execute on the port's behalf. See `tail_cycles`.
//
// The two costs differ in more than provenance, which is why they differ in
// piece size. A reported cost excludes refresh and is spent twelve cycles at a
// time so the core puts the refreshes back where the clock says they go. A
// declared mean is what `verify` watched the ROM's own elapsed cycles do,
// refreshes included, so it is spent whole — chopping it up would add a second
// set on top of the ones already inside the average. (A mean therefore has the
// tail's own share of refresh baked in, and the subtraction leaves that behind;
// it is a fraction of one refresh against an average of thousands of cycles, and
// smaller than the spread the mean already stands for.)
static void burn_plan(const Cosim* c, const CosimRoutine* r, CosimTail tail,
                      int* cycles, int* piece) {
  *cycles = g_cosim_cost >= 0 ? g_cosim_cost : r->cycles;
  *cycles -= tail_cycles(c->snes, r, tail);
  if (*cycles < 0) *cycles = 0;
  *piece = g_cosim_cost >= 0 ? COSIM_BURN_PIECE : *cycles;
}

// Spend a whole budget on the spot, without parking the CPU.
//
// What a resumable routine's *segments* use, and only they. A segment is bounded
// by construction — it ends at the `thread_yield` the thread reaches this frame
// — so at most one interrupt can fall due inside one, which is the case the
// core's single `nmiWanted` latch already handles. Parking a segment would mean
// deferring the choice between suspending and returning as well, and there is no
// question about NMI counting to buy with it.
static void cycles_burn_now(Cosim* c, const CosimRoutine* r, CosimTail tail) {
  int cycles, piece;
  burn_plan(c, r, tail, &cycles, &piece);
  if (piece == COSIM_BURN_PIECE) cycles_burn_modelled(c, cycles);
  else cycles_burn(c, cycles);
}

// Has an interrupt fallen due since the CPU last looked?
//
// `cpu->intWanted` is a latch, and only `cpu_checkInt` refreshes it — from
// inside an executing instruction, which during a burn is exactly what is not
// happening. So the condition is recomputed here from the two inputs it is made
// of, rather than read out of a flag that is stale by construction.
static bool interrupt_due(const Snes* snes) {
  const Cpu* cpu = snes->cpu;
  return cpu->nmiWanted || (cpu->irqWanted && !cpu->i);
}

// --- What is asked of the core -------------------------------------------------
//
// Under `run`, an instruction no port has, and nothing else. Taking an
// interrupt and waiting out a `WAI` are not instructions of the ROM's, and
// the harness makes both: the same accesses in the same order as the core's
// `cpu_doInterrupt` and its waiting branch, through the console's own bus, so
// each costs what it did and the machine cannot tell.

static uint8_t status_byte(const Cpu* cpu) {
  return (uint8_t)(cpu->n << 7 | cpu->v << 6 | cpu->mf << 5 | cpu->xf << 4 |
                   cpu->d << 3 | cpu->i << 2 | cpu->z << 1 | cpu->c);
}

static void bus_push(Snes* snes, uint8_t v) {
  Cpu* cpu = snes->cpu;
  snes_cpuWrite(snes, cpu->sp, v);
  cpu->sp--;
  if (cpu->e) cpu->sp = (uint16_t)((cpu->sp & 0xff) | 0x100);
}

// A fetch that is thrown away, an idle, the return address and the status
// byte, and then the vector.
static void take_interrupt(Cosim* c) {
  Snes* snes = c->snes;
  Cpu* cpu = snes->cpu;
  CosimPriv* p = c->priv;
  if (p->core_running) {
    p->core_held = true;
    p->core_held_pc = cpu_pc24(snes);
    p->core_held_sp = cpu->sp;
    p->core_running = false;
  }
  (void)snes_cpuRead(snes, cpu_pc24(snes));
  snes_cpuIdle(snes, false);
  bus_push(snes, cpu->k);
  bus_push(snes, (uint8_t)(cpu->pc >> 8));
  bus_push(snes, (uint8_t)cpu->pc);
  bus_push(snes, status_byte(cpu));
  cpu->i = true;
  cpu->d = false;
  cpu->k = 0;
  cpu->intWanted = false;
  const uint32_t vector = cpu->nmiWanted ? 0xffeau : 0xffeeu;
  cpu->nmiWanted = false;
  const uint8_t lo = snes_cpuRead(snes, vector);
  cpu->pc = (uint16_t)(lo | snes_cpuRead(snes, vector + 1) << 8);
}

// One idle while nothing is wanted. When something is, two, with the poll
// between them, and the interrupt is taken on the step after.
static void wait_for_interrupt(Cosim* c) {
  Snes* snes = c->snes;
  Cpu* cpu = snes->cpu;
  if (!cpu->irqWanted && !cpu->nmiWanted) {
    snes_cpuIdle(snes, true);
    return;
  }
  cpu->waiting = false;
  snes_cpuIdle(snes, false);
  cpu->intWanted = interrupt_due(snes);
  snes_cpuIdle(snes, false);
}

// The core is taking over at `pc`: find its row, or start one.
static void took_note(Cosim* c, uint32_t pc) {
  CosimPriv* p = c->priv;
  const uint8_t how = p->handed_how;
  int i = 0;
  while (i < p->took_n && (p->took[i].pc != pc || p->took[i].how != how)) i++;
  if (i == p->took_n) {
    if (p->took_n == p->took_cap) {
      p->took_cap = p->took_cap ? 2 * p->took_cap : 256;
      p->took = (CosimTakeover*)realloc(p->took,
                                        (size_t)p->took_cap * sizeof *p->took);
    }
    p->took[p->took_n++] = (CosimTakeover){
        .pc = pc,
        .how = how,
        .routine = how == COSIM_TOOK_RESET ? NULL : p->handed_by,
        .first_frame = (long)c->snes->frames,
    };
  }
  p->took[i].times++;
  p->took_cur = i;
}

static void core_instruction(Cosim* c) {
  Snes* snes = c->snes;
  CosimPriv* p = c->priv;
  if (!p->core_running) {
    const bool back = p->core_held && cpu_pc24(snes) == p->core_held_pc &&
                      snes->cpu->sp == p->core_held_sp;
    if (!back) took_note(c, cpu_pc24(snes));
    p->core_held = false;
    p->core_running = true;
  }
  if (p->took_cur >= 0) p->took[p->took_cur].instructions++;
  c->work.core_instructions++;
  snes_runCpuCycle(snes);
}

static bool any_enabled(const Cosim* c) {
  for (int i = 0; i < COSIM_MASK_WORDS; i++)
    if (c->enabled.w[i]) return true;
  return false;
}

// One step of the CPU that no port and no budget has claimed. The order is
// the core's: reset, a `STP`, a `WAI`, an interrupt, an instruction.
static void core_step(Cosim* c) {
  Snes* snes = c->snes;
  const Cpu* cpu = snes->cpu;
  if (c->mode != COSIM_NATIVE || !any_enabled(c) || cpu->resetWanted ||
      cpu->stopped) {
    snes_runCpuCycle(snes);
    return;
  }
  if (cpu->waiting) wait_for_interrupt(c);
  else if (cpu->intWanted) take_interrupt(c);
  else core_instruction(c);
}

// What the stretches this routine publishes hold right now, before it runs.
static void commit_capture(const Cosim* c, const CosimRoutine* r,
                           CosimCommit* k) {
  k->count = r->commit_count;
  k->span = r->commit;
  k->moved_from = -1;
  k->moved_to = -1;
  for (int i = 0; i < k->count; i++) {
    memcpy(k->was[i], c->snes->ram + k->span[i].at, k->span[i].len);
    k->sent[i] = false;
    k->slot_to[i] = -1;
    g_commit_due[i] = -1;
    g_commit_decide[i] = -1;
  }
}

// Take back what the port just published, and keep it for later.
//
// What is left behind is the payload written and the queue not yet claimed,
// which is what an interrupt landing in the middle of the ROM's version would
// have found. An `add` span keeps the difference rather than the value, because
// the handler may move the word while we are holding it.
static void commit_hold(Cosim* c, CosimCommit* k) {
  for (int i = 0; i < k->count; i++) {
    k->due[i] = g_commit_due[i];
    k->decide[i] = g_commit_decide[i];
    uint8_t* at = c->snes->ram + k->span[i].at;
    memcpy(k->now[i], at, k->span[i].len);
    memcpy(at, k->was[i], k->span[i].len);
    if (k->span[i].add)
      k->delta[i] = (uint16_t)((k->now[i][0] | (k->now[i][1] << 8)) -
                               (k->was[i][0] | (k->was[i][1] << 8)));
  }
}

// The budget is spent: publish, in the order the ROM writes them.
//
// A plain span is replayed only where the routine changed something. Replaying
// all of it would undo the handler's own writes to the bytes the routine never
// touched -- `$80:8408` zeroes the slots it dispatched, and those are somebody
// else's jobs.
// A slot table's job, searched for again: the one four-byte slot the port
// filled that was free before it ran, put where the ROM's search would put it
// now. False when the port's change was not that shape, and then the bytes are
// replayed as they are for any other span.
static int slot_job(const CosimCommit* k, int i) {
  const CosimCommitSpan* sp = &k->span[i];
  int job = -1;
  for (int o = 0; o + 4 <= sp->len; o += 4) {
    if (!memcmp(k->now[i] + o, k->was[i] + o, 4)) continue;
    if (job >= 0 || k->was[i][o] || k->was[i][o + 1]) return -1;
    job = o;
  }
  return job;
}

// The ROM's search, on WRAM as it stands: the first zero word from
// `scan_from` down in fours, or slot 0.
static int slot_search(const Cosim* c, const CosimCommitSpan* sp) {
  const Wram* w = (const Wram*)c->snes->ram;
  for (int x = sp->scan_from; x != 0; x -= 4)
    if (wram_r16(w, (uint32_t)sp->at + (uint32_t)x) == 0) return x;
  return 0;
}

// The slot spans whose search falls due by `spent` cycles into the budget.
static void commit_decide_due(Cosim* c, CosimCommit* k, int spent) {
  for (int i = 0; i < k->count; i++)
    if (k->span[i].scan_from && !k->sent[i] && k->slot_to[i] < 0 &&
        k->decide[i] >= 0 && k->decide[i] <= spent)
      k->slot_to[i] = slot_search(c, &k->span[i]);
}

static bool commit_slot(Cosim* c, CosimCommit* k, int i) {
  const CosimCommitSpan* sp = &k->span[i];
  const int job = slot_job(k, i);
  if (job < 0) return false;
  const int to = k->slot_to[i] >= 0 ? k->slot_to[i] : slot_search(c, sp);
  memcpy(c->snes->ram + sp->at + to, k->now[i] + job, 4);
  if (to != job) {
    k->moved_from = job;
    k->moved_to = to;
  }
  return true;
}

static void commit_publish_one(Cosim* c, CosimCommit* k, int i) {
  Wram* w = (Wram*)c->snes->ram;
  const CosimCommitSpan* sp = &k->span[i];
  k->sent[i] = true;
  if (sp->add) {
    wram_w16(w, sp->at, (uint16_t)(wram_r16(w, sp->at) + k->delta[i]));
    return;
  }
  if (sp->scan_from && commit_slot(c, k, i)) return;
  for (uint16_t o = 0; o < sp->len; o++)
    if (k->now[i][o] != k->was[i][o]) c->snes->ram[sp->at + o] = k->now[i][o];
}

static void commit_publish(Cosim* c, CosimCommit* k) {
  for (int i = 0; i < k->count; i++)
    if (!k->sent[i]) commit_publish_one(c, k, i);
  k->count = 0;
}

// The spans due by `spent` cycles into the budget (`cosim_commit_due`).
static void commit_publish_due(Cosim* c, CosimCommit* k, int spent) {
  commit_decide_due(c, k, spent);
  for (int i = 0; i < k->count; i++)
    if (!k->sent[i] && k->due[i] >= 0 && k->due[i] <= spent)
      commit_publish_one(c, k, i);
}

// How many cycles from `spent` the next of them falls due, or -1 if none is
// waiting.
static int commit_next_due(const CosimCommit* k, int spent) {
  int next = -1;
  for (int i = 0; i < k->count; i++) {
    if (!k->sent[i] && k->due[i] >= 0 &&
        (next < 0 || k->due[i] - spent < next))
      next = k->due[i] - spent;
    if (k->span[i].scan_from && !k->sent[i] && k->slot_to[i] < 0 &&
        k->decide[i] > spent && (next < 0 || k->decide[i] - spent < next))
      next = k->decide[i] - spent;
  }
  return next;
}

// Spend as much of the innermost budget as can be spent without standing in the
// way of an interrupt or the frame boundary the frontend is waiting for.
// NMI can be disabled during decompression: waiting only for an interrupt then
// consumes dozens of video frames in one call and freezes the previous picture
// on screen. Keep the remaining budget parked across a video boundary too.
// True when the budget is gone and the call has returned.
//
// The `intWanted` store is the one liberty this takes with the core, and it is
// the honest one: the ROM's version of this routine was executing instructions,
// and one of them would have run `cpu_checkInt` and latched exactly this. Every
// other part of taking the interrupt — the pushes, the vector, the handler, the
// `RTI` — is the core's own, unmodelled.
// Make the next register write, or the next bare access, as the CPU makes it:
// `snes_cpuWrite` is the core's own write, access time and DMA and all.
static void burn_event(Cosim* c, CosimBurn* b) {
  const CosimHwEvent* e = &b->ev[b->ev_i++];
  if (e->kind == COSIM_HW_STACK) {
    b->sp = e->val;
    return;
  }
  const uint64_t stolen = c->snes->stolenCycles;
  if (e->kind == COSIM_HW_WRITE) {
    snes_cpuWrite(c->snes, e->addr, e->val);
  } else if (e->kind == COSIM_HW_READ) {
    (void)snes_cpuRead(c->snes, 0x800000u | e->addr);
  } else {
    dma_handleDma(c->snes->dma, e->len);
    snes_runCycles(c->snes, e->len);
  }
  b->left -= e->len;
  b->spent += e->len;
  c->work.cycles_native_dma += c->snes->stolenCycles - stolen;
}

// One step of a wait: the compare, its fetches and its reads, or the branch
// after it. Each is an instruction, and an interrupt is taken after one only
// if the core's poll inside it saw it: `cpu_checkInt` runs before a `CMP`'s
// read, or between the two reads of a 16-bit one, and between a `BNE`'s two
// fetches. One that falls due after the poll waits for the next instruction.
// Taking it one instruction early moves where the loop is when the handler
// returns, and that moves the store that ends the wait, and the SPC700 sees
// the next command a spin later. The runs either side are stepped the same way
// (`burn_insn`). The reads are `snes_cpuRead`, the core's own, which catches
// the SPC700 up to the cycle before it answers, as the ROM's does.
//
// A read that does not match adds a whole loop to the budget and moves every
// event after the wait by the same. All of it is time spent waiting, as the
// ROM's own loop is (`waits.h`), so it is counted there and not as native.
// Returns the cycles it took.
static uint64_t burn_wait(Cosim* c, CosimBurn* b) {
  const CosimHwEvent* e = &b->ev[b->ev_i];
  Snes* snes = c->snes;
  const uint64_t before = snes->cycles;
  const int fetch = b->fast ? 6 : 8;
  if (b->wstep == 0) {
    burn_slice(c, e->pre);
    const uint32_t bus = 0x800000u | e->addr;
    uint16_t got;
    if (e->kind == COSIM_HW_WAIT16) {
      got = snes_cpuRead(snes, bus);
      b->latched = interrupt_due(snes);
      got = (uint16_t)(got | snes_cpuRead(snes, bus + 1) << 8);
    } else {
      b->latched = interrupt_due(snes);
      got = snes_cpuRead(snes, bus);
    }
    b->left -= e->pre + e->len;
    b->spent += e->pre + e->len;
    b->wstep = cosim_hw_wait_met(e, got) ? 1 : 2;
  } else if (b->wstep == 1) {
    // Not taken: the poll comes after the opcode.
    burn_slice(c, fetch);
    b->latched = interrupt_due(snes);
    burn_slice(c, e->post - fetch);
    b->left -= e->post;
    b->spent += e->post;
    b->wstep = 0;
    b->ev_i++;
  } else {
    // Taken: after the offset, before the idle.
    const int spin = cosim_hw_spin(e);
    b->left += spin;
    b->shift += spin;
    burn_slice(c, e->post);
    b->latched = interrupt_due(snes);
    burn_slice(c, 6);
    b->left -= e->post + 6;
    b->spent += e->post + 6;
    b->wstep = 0;
  }
  b->polled = true;
  const uint64_t took = snes->cycles - before;
  c->work.cycles_wait += took;
  return took;
}

static bool burn_is_wait(const CosimHwEvent* e) {
  return cosim_hw_is_wait(e);
}

// One instruction of a run event, polled where the core polls it.
static void burn_insn(Cosim* c, CosimBurn* b) {
  const CosimHwEvent* e = &b->ev[b->ev_i];
  const CosimRun* r = &b->runs[e->addr];
  const CosimInsn* in = &r->ins[b->ins_i];
  const int cycles = in->cycles + (b->fast ? 0 : 2 * in->bytes);
  const int last = in->last + (!b->fast && in->last_fast ? 2 : 0);
  burn_slice(c, cycles - last);
  b->latched = interrupt_due(c->snes);
  if (last) burn_slice(c, last);
  b->polled = true;
  b->left -= cycles;
  b->spent += cycles;
  if (++b->ins_i < r->ins_count) return;
  b->ins_i = 0;
  if (++b->rep_i < e->val) return;
  b->rep_i = 0;
  b->ev_i++;
}

// Whatever the next event asks for, once it is due. Returns the cycles spent
// waiting, which are not native.
static uint64_t burn_step(Cosim* c, CosimBurn* b) {
  if (b->wstep) return burn_wait(c, b);
  const CosimHwEvent* e = &b->ev[b->ev_i];
  if (burn_is_wait(e)) return burn_wait(c, b);
  if (e->kind == COSIM_HW_RUN) burn_insn(c, b);
  else burn_event(c, b);
  return 0;
}

// Does an interrupt stop the burn here? After a wait's instruction, only if
// its poll saw one; anywhere else, if one is due.
static bool burn_interrupt(const Cosim* c, const CosimBurn* b) {
  return b->polled ? b->latched : interrupt_due(c->snes);
}

// An interrupt is about to be taken with the CPU parked on the entry. Put the
// stack pointer where the ROM's is at this point in the routine, so the frame
// and the handler's pushes land where the ROM's do and the stack pointer the
// handler saves is the ROM's. What the frame leaves below the routine's own
// stack is dead once the routine has gone, and holds the parked registers,
// not the ROM's, so those bytes are marked stale, as a substituted call's own
// pushes are (`native_return`). The frame and the NMI's pushes before it
// moves to its own stack come to 17 bytes; the mark covers 32.
#define COSIM_IRQ_STACK_BYTES 32
static void burn_stack_for_interrupt(Cosim* c, CosimBurn* b) {
  c->snes->cpu->sp = b->sp;
  if (!c->priv->stale) return;
  for (int i = 0; i < COSIM_IRQ_STACK_BYTES; i++) {
    const uint32_t off = (uint16_t)(b->sp - i);
    if (off < WRAM_SIZE) c->priv->stale[off] = 1;
  }
  for (uint32_t off = (uint32_t)b->sp + 1; off <= b->out.s && off < WRAM_SIZE;
       off++)
    c->priv->stale[off] = 1;
}

// Take over what the shim handed over, into the burn's own buffer.
static void burn_take_events(CosimBurn* b) {
  b->ev_n = 0;
  b->ev_i = 0;
  b->spent = 0;
  b->shift = 0;
  b->wstep = 0;
  b->sp = b->out.s;
  b->runs = g_hw_runs;
  b->fast = g_hw_fast;
  b->ins_i = 0;
  b->rep_i = 0;
  for (int i = 0; i < g_hw_n; i++)
    hw_event_add(&b->ev, &b->ev_n, &b->ev_cap, &g_hw[i]);
  // An entry is taken with no interrupt latched. One that has fallen due
  // since the last poll is seen by the first instruction's own, where the
  // burn opens on an instruction, and is taken after it and not before.
  b->polled = b->ev_n > 0 && b->ev[0].kind == COSIM_HW_RUN && b->ev[0].at == 0;
  b->latched = false;
}

// The writes of the store whose poll was the last thing the burn did. A store
// is polled before its last bus cycle, like any instruction, but an interrupt
// that poll sees is taken after the instruction, so its writes are made first:
// taking it before them put a byte of the boot upload on `$2140` 5,334 cycles
// late, and the SPC700 stayed out of step for the rest of the run. A 16-bit
// store's poll is between its two writes, so it is made again there.
static void burn_store_writes(Cosim* c, CosimBurn* b) {
  while (b->polled && b->ev_i < b->ev_n) {
    const CosimHwEvent* e = &b->ev[b->ev_i];
    if (e->kind != COSIM_HW_WRITE || e->at + b->shift - b->spent > 0) return;
    const bool wide = b->ev_i + 1 < b->ev_n &&
                      b->ev[b->ev_i + 1].kind == COSIM_HW_WRITE &&
                      b->ev[b->ev_i + 1].at == e->at + e->len &&
                      b->ev[b->ev_i + 1].addr == (uint16_t)(e->addr + 1);
    burn_event(c, b);
    if (wide) b->latched = interrupt_due(c->snes);
  }
}

// An interrupt falls due before a `draws_late` routine's draw. Put WRAM and
// the registers back as they were at the entry and take it there, with the
// burn gone: the routine runs again when the `RTI` is back, and draws after
// the NMI has stepped the seed, as the ROM does. Only while nothing of the
// burn's has reached the hardware or been published.
static bool burn_undo(Cosim* c, CosimBurn* b) {
  if (b->undo_at < 0 || b->spent >= b->undo_at || b->ev_i > 0 || b->wstep)
    return false;
  for (int i = 0; i < b->commit.count; i++)
    if (b->commit.sent[i]) return false;
  CosimPriv* p = c->priv;
  Cpu* cpu = c->snes->cpu;
  const Cpu* was = &p->undo_cpu;
  memcpy(c->snes->ram, p->undo, sizeof(Wram));
  cpu->a = was->a;
  cpu->x = was->x;
  cpu->y = was->y;
  cpu->sp = was->sp;
  cpu->pc = was->pc;
  cpu->dp = was->dp;
  cpu->k = was->k;
  cpu->db = was->db;
  cpu->c = was->c;
  cpu->z = was->z;
  cpu->v = was->v;
  cpu->n = was->n;
  cpu->i = was->i;
  cpu->d = was->d;
  cpu->xf = was->xf;
  cpu->mf = was->mf;
  cpu->e = was->e;
  // The interrupt's frame is below the entry's stack, where the ROM's is
  // below whatever the routine had pushed by then: dead either way.
  if (p->stale)
    for (int i = 0; i < 2 * COSIM_IRQ_STACK_BYTES; i++) {
      const uint32_t off = (uint16_t)(cpu->sp - i);
      if (off < WRAM_SIZE) p->stale[off] = 1;
    }
  p->credit = b->spent;
  p->credit_entry = b->entry;
  p->credit_sp = cpu->sp;
  p->burn_depth--;
  cpu->intWanted = true;
  core_step(c);
  return true;
}

static bool burn_spend(Cosim* c) {
  CosimBurn* b = &c->priv->burn[c->priv->burn_depth - 1];
  const uint64_t before = c->snes->cycles;
  const uint32_t frame = c->snes->frames;
  const bool vblank = c->snes->inVblank;
  uint64_t waited = 0;
  commit_publish_due(c, &b->commit, b->spent);
  for (;;) {
    burn_store_writes(c, b);
    if (!((b->left > 0 || b->wstep) && !burn_interrupt(c, b) &&
          c->snes->frames == frame && c->snes->inVblank == vblank))
      break;
    if (b->wstep) {
      waited += burn_wait(c, b);
      continue;
    }
    int piece = b->left < b->piece ? b->left : b->piece;
    // ...and at a span that falls due, so an interrupt after it sees it.
    const int due = commit_next_due(&b->commit, b->spent);
    if (due > 0 && due < piece) piece = due;
    // A slice stops at the next event, so each lands on its own cycle.
    if (b->ev_i < b->ev_n) {
      const int to = b->ev[b->ev_i].at + b->shift - b->spent;
      if (to <= 0 || b->ev[b->ev_i].kind == COSIM_HW_RUN) {
        waited += burn_step(c, b);
        continue;
      }
      if (to < piece) piece = to;
    }
    burn_slice(c, piece);
    b->left -= piece;
    b->spent += piece;
    b->polled = false;
    commit_publish_due(c, &b->commit, b->spent);
  }
  // A model short of the ROM's would leave events over. They are still the
  // routine's, and `verify` is what says the model was short.
  if (b->left <= 0 && !b->wstep)
    while (b->ev_i < b->ev_n || b->wstep) waited += burn_step(c, b);
  // A turn of one of the ROM's waits is time spent waiting, whoever spends
  // it. See `waits.h`.
  if (cosim_is_wait_site(b->entry))
    c->work.cycles_wait += c->snes->cycles - before;
  else
    c->work.cycles_native += c->snes->cycles - before - waited;

  if (b->left > 0 || b->wstep) {
    if (burn_interrupt(c, b)) {
      b->polled = false;
      c->work.burns_parked++;
      if (burn_undo(c, b)) return false;
      b->undo_at = -1;
      if (b->jump) burn_stack_for_interrupt(c, b);
      c->snes->cpu->intWanted = true;
      core_step(c);  // taken from the entry instruction
    }
    return false;
  }
  commit_publish(c, &b->commit);
  // The job went to another slot, so the slot the routine hands back does too.
  if (b->commit.moved_from >= 0 && b->out.x == (uint16_t)b->commit.moved_from)
    b->out.x = (uint16_t)b->commit.moved_to;
  // The budget ended on an instruction, and its poll saw an interrupt: it is
  // taken before the instruction the routine leaves by. See `leave`.
  if (b->polled && b->latched) c->snes->cpu->intWanted = true;
  c->priv->port = b->routine;
  if (b->jump) jump_go(c, &b->out);
  else native_return(c, b->routine, &b->out);
  c->priv->burn_depth--;
  return true;
}

// Put an event among the burn's own, in the order of their cycles.
static void burn_event_insert(CosimBurn* b, const CosimHwEvent* e) {
  hw_event_add(&b->ev, &b->ev_n, &b->ev_cap, e);
  for (int i = b->ev_n - 1; i > b->ev_i && b->ev[i - 1].at > b->ev[i].at; i--) {
    const CosimHwEvent t = b->ev[i - 1];
    b->ev[i - 1] = b->ev[i];
    b->ev[i] = t;
  }
}

// The sounds the port asked for while it ran (`apu_drive`), as the ROM makes
// each: `CPY $2143 : BNE` until the SPC700 has the last one, then `STX $2142 :
// STA $2141 : INY : STY $2143`.
//
// The last is put where `apu_play_sfx` puts it, as though it were the end of
// the routine: its `CPY` 232 cycles before the `RTL` (`STY $1E : REP #$30 :
// RTS : PLD`). That is exact for `apu_play_sfx` itself, which is most of
// them, and it has to be: the SPC700 answers on its own clock, and a command
// that reaches it some hundreds of cycles out can be answered a frame out
// several sounds later. For a sound inside a larger routine it is where the
// routine's own cost model says nothing yet, and the end is the nearer guess
// by far: the pickup in a sprite pass is 5,400 cycles from its end, and
// 125,000 from its start.
#define APU_SFX_AFTER_CPY 232  // and 21 fetches of it, at 2 more each slow
static void burn_hold_apu(Cosim* c, CosimBurn* b) {
  const int n = g_apu_held_n;
  g_apu_held_n = 0;
  if (n == 0) return;
  const int fetch = c->snes->fastMem ? 6 : 8;
  const int access = hw_access_cycles(APU_PORT_SEQ);
  // `CPY abs` is three fetches and its read, the `BNE` that falls through two
  // fetches; each store is three fetches and its write; `INY` a fetch and an
  // idle.
  const int wait = 3 * fetch + access + 2 * fetch;
  const int store = 3 * fetch + access;
  const int one = wait + store + store + fetch + 6 + store;
  const int after = APU_SFX_AFTER_CPY + (fetch - 6) * 21;
  int at = b->left - after - (n - 1) * one;
  if (at < 0) at = 0;
  for (int i = 0; i < n; i++) {
    const ApuHeld* h = &g_apu_held[i];
    const int cmd_at = at + wait + 3 * fetch;
    const int param_at = cmd_at + access + 3 * fetch;
    const int seq_at = param_at + access + fetch + 6 + 3 * fetch;
    const CosimHwEvent ev[4] = {
        {at, APU_PORT_SEQ, h->seq, COSIM_HW_WAIT8, (uint8_t)access,
         (uint8_t)(3 * fetch), (uint8_t)(2 * fetch)},
        {cmd_at, APU_PORT_CMD, h->cmd, COSIM_HW_WRITE, (uint8_t)access, 0, 0},
        {param_at, APU_PORT_PARAM, h->param, COSIM_HW_WRITE, (uint8_t)access, 0,
         0},
        {seq_at, APU_PORT_SEQ, (uint8_t)(h->seq + 1), COSIM_HW_WRITE,
         (uint8_t)access, 0, 0},
    };
    for (int j = 0; j < 4; j++) burn_event_insert(b, &ev[j]);
    at += one;
  }
}

// Owe a substituted call its cycles, and start paying.
//
// Nothing is deferred in the common case: a budget that reaches neither an
// interrupt nor a video boundary is spent here in full.
static void burn_begin(Cosim* c, const CosimRoutine* r, const CosimRegs* out,
                       CosimCommit* commit, int credit) {
  const bool jump = r->exit_count > 0;
  const CosimTail tail = jump ? COSIM_TAIL_NONE : COSIM_TAIL_RETURN;
  if (jump) jump_publish(c, out);
  if (c->priv->burn_depth >= COSIM_MAX_DEPTH) {
    // Nowhere to park it. Spending it immediately is the old behaviour and is
    // wrong only in the way the old behaviour was wrong, which beats losing the
    // cycles altogether.
    cycles_burn_now(c, r, tail);
    // ...and its sounds made now, after it, rather than lost.
    const int held = g_apu_held_n;
    g_apu_held_n = 0;
    for (int i = 0; i < held; i++)
      apu_drive(c->snes, g_apu_held[i].seq, g_apu_held[i].cmd,
                g_apu_held[i].param);
    commit_publish(c, commit);
    if (jump) jump_go(c, out);
    else native_return(c, r, out);
    return;
  }
  CosimBurn* b = &c->priv->burn[c->priv->burn_depth++];
  b->routine = r;
  b->out = *out;
  b->entry = r->entry;
  b->commit = *commit;
  b->jump = jump;
  burn_take_events(b);
  burn_plan(c, r, tail, &b->left, &b->piece);
  burn_hold_apu(c, b);
  // A slot table's search, where the shim did not name it: `settle` before
  // the budget runs out.
  for (int i = 0; i < b->commit.count; i++)
    if (b->commit.span[i].scan_from && b->commit.decide[i] < 0) {
      const int at = b->left - b->commit.span[i].settle;
      b->commit.decide[i] = at > 0 ? at : 0;
    }
  b->undo_at = r->draws_late ? g_draw_at : -1;
  // An undone call's second run: what the first spent is spent.
  if (credit > 0) {
    b->spent = credit;
    b->left = b->left > credit ? b->left - credit : 0;
  }
  burn_spend(c);
}

// Is the CPU parked on a substituted routine's entry instruction, waiting out
// the rest of its budget? See `CosimBurn`.
static bool burn_parked(const Cosim* c) {
  return c->priv->burn_depth > 0 && at_instruction(c->snes) &&
         cpu_pc24(c->snes) == c->priv->burn[c->priv->burn_depth - 1].entry;
}

// ...and the mirror image: suspend by jumping to the routine's own
// `JSL thread_yield`, with the sleep count in A where the ROM would have put it.
//
// This is the same idea as `native_return`. The port does not have to model
// parking a stack pointer, choosing the next thread, or coming back: the `JSL`
// is made as the ROM's is (`leave`), and `thread_yield`'s own port parks the
// frame and resumes it.
//
// The registers and flags are published first, and that is not housekeeping.
// `thread_yield` opens with `PHP`, so whatever is set here is what the thread
// carries through the suspension and gets back on resume.
static void native_yield(Cosim* c, const CosimRoutine* r, CosimCall* call,
                         const CosimRegs* out, uint16_t ticks) {
  Cpu* cpu = c->snes->cpu;
  native_publish(c, out);
  cpu->a = ticks;
  cpu->k = (uint8_t)(r->yield_op >> 16);
  cpu->pc = (uint16_t)r->yield_op;
  call->suspended = true;
  call->resume_pc = r->yield_op + 4;  // past the 4-byte JSL
  leave(c);
}

// Run one segment of a substituted routine against the emulator's own memory,
// then either suspend or return.
static void run_native_segment(Cosim* c, CosimCall* call) {
  CosimStat* s = &c->stats[call->index];
  const CosimRoutine* r = s->routine;
  Snes* snes = c->snes;

  port_runs(c, r);
  CosimRegs in, out;
  regs_capture(snes, &in);
  out = in;
  uint16_t ticks = 0;
  g_cosim_cost = -1;
  PortStep step =
      r->run_yield((Wram*)snes->ram, &c->rom, &in, &out, call->ctx, &ticks);

  s->checked++;
  s->passed++;

  // Stand in for the work the ROM's instructions would have done, so the rest
  // of the machine — the PPU's beam position, the APU, DMA — still sees a
  // segment that took about as long as it used to.
  //
  // The delta is measured rather than assumed to be `r->cycles`, because
  // `snes_runCycles` adds 40 for a DRAM refresh when the budget crosses the end
  // of a scanline. Those cycles are the machine's, so they are the port's here:
  // whatever the burn actually advanced the core by is what the ROM's own
  // instructions no longer have to. See `CosimWork`.
  // The tail differs by how the segment ends, and `step` already says which:
  // a suspension hands the core a `JSL thread_yield`, a return hands it an
  // `RTS`/`RTL`, and both are inside the window the segment's cost was measured
  // over. See `tail_cycles`.
  cycles_burn_now(c, r,
                  step == PORT_YIELDED ? COSIM_TAIL_YIELD : COSIM_TAIL_RETURN);

  if (step == PORT_YIELDED) {
    s->yields++;
    native_yield(c, r, call, &out, ticks);
    return;
  }
  native_return(c, r, &out);
  // Pop it: a resumable call keeps a frame for its context, and this is the end
  // of it. It is the top of the stack by construction — anything called during
  // a segment returned before the segment did.
  if (c->priv->depth > 0 && &c->priv->stack[c->priv->depth - 1] == call)
    c->priv->depth--;
}

// Ask a routine's guard whether the port can stand in for the call that is
// about to happen. Read-only as far as the game is concerned: the guard works
// on a copy, which is what lets it answer by running the port and looking.
static bool guard_allows(Cosim* c, const CosimRoutine* r) {
  CosimRegs in;
  if (r->accepts) {
    regs_capture(c->snes, &in);
    if (!r->accepts((const Wram*)c->snes->ram, &in)) return false;
  }
  if (!r->supported) return true;
  memcpy(c->priv->guard, c->snes->ram, sizeof(Wram));
  regs_capture(c->snes, &in);

  // The guard answers by running the port, so it trips branch-coverage marks —
  // and it must, because a *declined* call is only ever seen here: the port is
  // never run again for it. But a call the guard allows will be run for real a
  // moment later, and counting both would double every site in the routine.
  //
  // So: keep what the dry run recorded exactly when the dry run is the only run
  // there will be. Each call is then counted once, by whichever pass was real.
  unsigned long before[PORT_COVER_COUNT];
  port_cover_save(before);
  g_apu_dry = true;  // nothing a dry run asks for reaches the APU — see apu_record
  bool ok = r->supported(c->priv->guard, &c->rom, &in);
  g_hw_n = 0;
  g_apu_dry = false;
  if (ok) port_cover_restore(before);
  return ok;
}

// Substitute at a routine's entry. False if the routine could not be taken over
// — which today means only that the call stack is absurdly deep — in which case
// the ROM's own code runs and nothing is claimed.
static bool run_native(Cosim* c, int index, const CosimRoutine* r, CosimStat* s) {
  Snes* snes = c->snes;

  if (r->run_yield) {
    if (c->priv->depth >= COSIM_MAX_DEPTH) return false;
    CosimCall* call = &c->priv->stack[c->priv->depth++];
    call->index = index;
    call->entry_sp = snes->cpu->sp;
    call->min_sp = snes->cpu->sp;
    call->left_sp = snes->cpu->sp;
    call->suspended = false;
    call->segment_spoiled = false;
    call->segment = 0;
    call->ret_pc = return_pc(snes, r->ret_kind);
    memset(call->ctx, 0, (size_t)r->ctx_size);
    s->calls++;
    // The *call*, not the segments. A routine that suspends fifteen times is
    // still one `JSL` the ROM did not have to serve, and the call share's
    // denominator counts calls.
    call_served(c);
    run_native_segment(c, call);
    return true;
  }

  // A budget spent on the spot has nowhere to keep its writes. Only at an
  // absurd depth, and then the ROM makes them itself.
  if (r->hw && c->priv->burn_depth >= COSIM_MAX_DEPTH) return false;

  // An undone call come back to its entry is the same call, run again.
  CosimPriv* p = c->priv;
  // The interrupt's own calls in between leave it alone.
  int credit = 0;
  if (p->credit > 0 && p->credit_entry == r->entry) {
    if (p->credit_sp == snes->cpu->sp) credit = p->credit;
    p->credit = 0;
  }

  // Before the port runs: leaving it may make the next call.
  if (!credit) call_served(c);
  port_runs(c, r);

  if (r->draws_late) {
    if (!p->undo) p->undo = (Wram*)malloc(sizeof(Wram));
    memcpy(p->undo, snes->ram, sizeof(Wram));
    p->undo_cpu = *snes->cpu;
  }
  g_draw_at = -1;

  CosimRegs in, out;
  regs_capture(snes, &in);
  out = in;
  g_cosim_cost = -1;
  g_hw_n = 0;
  CosimCommit commit;
  commit_capture(c, r, &commit);
  g_apu_hold = true;
  g_apu_held_n = 0;
  r->run((Wram*)snes->ram, &c->rom, &in, &out);
  g_apu_hold = false;
  commit_hold(c, &commit);
  if (r->exit_count > 0 && c->profile)
    cosim_profile_exit(c->profile, r->entry, out.pc, (int)out.s - (int)in.s);

  // Stand in for the work the ROM's instructions would have done, and return
  // when it is paid for. Usually that is here and now; a budget an interrupt
  // falls due inside is parked and finished by the loop. See `CosimBurn`.
  burn_begin(c, r, &out, &commit, credit);

  if (credit) return true;
  s->calls++;
  s->checked++;
  s->passed++;
  return true;
}

// Start a segment: the state the port will be rewound to and run over. Called
// at the routine's entry, and again at every resumption — because between a
// yield and the resumption arbitrary other threads ran, so the state the
// routine picks up with is not the state it left.
static void segment_start(Cosim* c, CosimCall* call) {
  call->entry_sp = c->snes->cpu->sp;
  call->min_sp = c->snes->cpu->sp;
  call->left_sp = c->snes->cpu->sp;
  call->cycles = c->snes->cycles - c->priv->irq_skip_all;
  call->hdma = hdma_armed(c->snes);
  call->segment_spoiled = false;
  call->apu_mark = g_apu_rom.count;
  // Everything the log holds belongs to calls that have ended or are asleep,
  // unless one around this one is still running.
  bool open = false;
  for (int i = 0; i < c->priv->depth; i++)
    if (&c->priv->stack[i] != call && !c->priv->stack[i].suspended) open = true;
  if (!open) c->priv->hw_rom_n = 0;
  call->hw_mark = c->priv->hw_rom_n;
  call->cpu0 =
      c->snes->cycles - c->snes->stolenCycles - c->priv->irq_skip_cpu;
  call->level = c->priv->irq_call ? 1 : 0;
  if (call->waived) memset(call->waive, 0, WRAM_SIZE);
  call->waived = false;
  regs_capture(c->snes, &call->in);
  if (!c->stats[call->index].routine->writes_nothing)
    memcpy(call->before, c->snes->ram, sizeof(Wram));
}

// Ask a routine that writes nothing, before the ROM runs it. The memory is
// the console's own, which the port only reads.
static void ask_first(Cosim* c, CosimCall* call, const CosimRoutine* r) {
  call->told = call->in;
  call->told.flags = 0;
  call->told.regs = COSIM_REG_ALL;
  g_cosim_cost = -1;
  g_hw_n = 0;
  r->run((Wram*)c->snes->ram, &c->rom, &call->in, &call->told);
  call->told_cost = g_cosim_cost;
  g_hw_n = 0;
}

// Begin a verification: remember everything the port will need, and let the ROM
// run the routine.
static void begin_verify(Cosim* c, int index, const CosimRoutine* r, CosimStat* s) {
  s->calls++;
  if (c->priv->depth >= COSIM_MAX_DEPTH) return;  // absurdly deep; just let it run

  CosimCall* call = &c->priv->stack[c->priv->depth++];
  call->index = index;
  call->ret_pc = return_pc(c->snes, r->ret_kind);
  call->suspended = false;
  call->resume_pc = 0;
  call->segment = 0;
  call->jump = r->exit_count > 0;
  if (r->run_yield) memset(call->ctx, 0, (size_t)r->ctx_size);
  segment_start(c, call);
  if (r->writes_nothing) ask_first(c, call, r);
}

// Run the port over one segment and diff what it produced against what the ROM
// just produced. Returns what the port said it did, so the caller can check the
// port and the ROM agree about *whether* the routine suspended.
static PortStep verify_segment(Cosim* c, CosimCall* call, CosimRegs* out,
                               uint16_t* ticks) {
  const CosimRoutine* r = c->stats[call->index].routine;
  memcpy(c->priv->scratch, call->before, sizeof(Wram));
  g_apu_port.count = 0;
  *out = call->in;
  out->flags = 0;
  out->regs = COSIM_REG_ALL;
  g_cosim_cost = -1;
  g_hw_n = 0;
  if (!r->run_yield) {
    r->run(c->priv->scratch, &c->rom, &call->in, out);
    return PORT_RETURNED;
  }
  PortStep step =
      r->run_yield(c->priv->scratch, &c->rom, &call->in, out, call->ctx, ticks);
  // The sleep count *is* the accumulator — it is what the ROM has in A when it
  // executes `JSL thread_yield`. Deciding that here rather than in each shim
  // keeps the two from drifting apart.
  if (step == PORT_YIELDED) out->a = *ticks;
  return step;
}

static void record_segment(Cosim* c, CosimCall* call, CosimStat* s) {
  s->checked++;
  if (g_cosim_cost >= 0)
    g_cosim_cost +=
        (int)(s->routine->hw ? hw_spun(c, call) : apu_spun(c, call));
  const long actual =
      (long)(c->snes->cycles - c->priv->irq_skip_all - call->cycles);
  record_cycles(s, actual);
  // A routine that starts DMA is priced on the CPU's own clock, because the
  // transfers are the core's to time, under `run` as under the ROM. On that
  // clock there is no refresh and no HDMA either, so the model has to be exact.
  const bool hw = c->stats[call->index].routine->hw;
  const long priced =
      hw ? (long)(c->snes->cycles - c->snes->stolenCycles -
                  c->priv->irq_skip_cpu - call->cpu0)
         : actual;
  // Sampled at both ends, because a channel armed at any point in the window
  // will have transferred somewhere inside it.
  record_model(s, priced, &call->in,
               !hw && (call->hdma || hdma_armed(c->snes)));
  record_budget(s, c->stats[call->index].routine, priced);
  int waived = call->jump ? 0 : (int)(call->entry_sp - call->min_sp);
  if (waived > s->stack_waived) s->stack_waived = waived;
}

static void report_first(Cosim* c, CosimStat* s, bool was_failed) {
  if (s->failed && !was_failed && c->verbose)
    printf("  %s: first divergence at call %ld — %s\n", s->routine->name, s->calls,
           s->detail);
}

// The ROM routine has reached its `JSL thread_yield`. That ends a segment: the
// port gets rewound and run over the same input, and everything it produced is
// diffed against what the ROM produced.
//
// A suspension is checked exactly as hard as a return, and that is a deliberate
// answer to the carry bug in `docs/cosim.md`. It would be easy to argue that a
// yield has no outputs because the routine has not finished — but `thread_yield`
// opens with `PHP` and the scheduler resumes with `PLP`, so the flags at the
// `JSL` are parked with the thread and handed back to it. In native mode nothing
// else would ever set them. An unchecked output is an unchecked output whether
// the routine is on its way out or on its way to sleep.
static void suspend_verify(Cosim* c, CosimCall* call) {
  CosimStat* s = &c->stats[call->index];
  bool was_failed = s->failed;

  s->yields++;
  call->resume_pc = return_pc(c->snes, COSIM_RTL);
  call->suspended = true;

  if (call->segment_spoiled) {
    s->interrupted++;
    // The port still has to run, or its context would fall a segment behind the
    // ROM and every later comparison would be meaningless. It just is not
    // scored.
    CosimRegs out;
    uint16_t ticks = 0;
    verify_segment(c, call, &out, &ticks);
    return;
  }

  CosimRegs rom_regs;
  regs_capture(c->snes, &rom_regs);

  CosimRegs out;
  uint16_t ticks = 0xffff;
  PortStep step = verify_segment(c, call, &out, &ticks);
  record_segment(c, call, s);

  if (step != PORT_YIELDED)
    note(s, "segment %ld: the ROM suspended at $%06X, the port returned",
         call->segment, THREAD_YIELD_ENTRY);
  else if (ticks != rom_regs.a)
    // The same difference `compare` would find in A, reported in the terms the
    // routine is written in. A sleep of the wrong length is worth naming.
    note(s, "segment %ld: sleep count — ROM %u ticks, port %u", call->segment,
         rom_regs.a, ticks);
  else
    compare(s, call, c->priv->scratch, (const Wram*)c->snes->ram, &rom_regs, &out);

  if (!s->failed) s->passed++;
  report_first(c, s, was_failed);
}

// ...and it has come back. Everything the port will be rewound to has to be
// retaken from here, not from the entry.
static void resume_verify(Cosim* c, CosimCall* call) {
  call->suspended = false;
  call->segment++;
  segment_start(c, call);
}

// The ROM routine has returned for good. Same as a suspension, plus the
// registers — which are outputs again, because the routine's own code
// re-established them after the last resumption.
static void end_verify(Cosim* c, CosimCall* call) {
  CosimStat* s = &c->stats[call->index];
  bool was_failed = s->failed;

  if (call->segment_spoiled) {
    s->interrupted++;
    return;
  }

  CosimRegs rom_regs;
  regs_capture(c->snes, &rom_regs);

  CosimRegs out;
  uint16_t ticks = 0;
  PortStep step = verify_segment(c, call, &out, &ticks);
  record_segment(c, call, s);

  if (step != PORT_RETURNED)
    note(s, "segment %ld: the ROM returned, the port suspended for %u ticks",
         call->segment, ticks);
  else
    compare(s, call, c->priv->scratch, (const Wram*)c->snes->ram, &rom_regs, &out);
  if (!s->failed) compare_hw(c, s, call);

  if (!s->failed) s->passed++;
  report_first(c, s, was_failed);
}

// ...and a routine that leaves by a jump has reached one of its exits. The ROM
// is standing on the exit instruction and has not executed it, which is where
// the port stopped too.
static void end_jump_verify(Cosim* c, CosimCall* call) {
  CosimStat* s = &c->stats[call->index];
  bool was_failed = s->failed;

  if (call->segment_spoiled) {
    s->interrupted++;
    return;
  }

  CosimRegs rom_regs;
  regs_capture(c->snes, &rom_regs);
  call->left_sp = c->snes->cpu->sp;

  CosimRegs out;
  uint16_t ticks = 0;
  const bool asked = s->routine->writes_nothing;
  if (asked) {
    out = call->told;
    g_cosim_cost = call->told_cost;
    g_hw_n = 0;
  } else {
    verify_segment(c, call, &out, &ticks);
  }
  record_segment(c, call, s);
  compare_jump(s, call, asked ? NULL : c->priv->scratch,
               (const Wram*)c->snes->ram, &rom_regs, &out);
  if (!s->failed) compare_hw(c, s, call);

  if (!s->failed) s->passed++;
  report_first(c, s, was_failed);
}

// The innermost in-flight call that is parked inside `thread_yield` and is
// waiting for exactly this address, or NULL. The stack-pointer test is what
// distinguishes a genuine resumption from the many other times execution
// wanders past the same instruction — while a routine is suspended the whole
// rest of the game is running.
static CosimCall* find_resume(Cosim* c, uint32_t pc) {
  for (int i = c->priv->depth - 1; i >= 0; i--) {
    CosimCall* call = &c->priv->stack[i];
    if (call->suspended && pc == call->resume_pc &&
        c->snes->cpu->sp == call->entry_sp)
      return call;
  }
  return NULL;
}

// The call this `JSL thread_yield` belongs to, or NULL.
//
// Every thread in the game yields, so being at `thread_yield` proves nothing on
// its own. What settles it is the return address the `JSL` just pushed: if it
// points inside the routine's own body, this is that routine suspending. A
// yield from something the routine *called* has a return address in the callee
// and is not matched — correctly, because a nested yield is a different thing
// the port would have to model, and silently treating it as this routine's
// would be exactly the kind of quiet approximation the harness exists to refuse.
static CosimCall* find_yield(Cosim* c) {
  uint32_t site = return_pc(c->snes, COSIM_RTL);
  for (int i = c->priv->depth - 1; i >= 0; i--) {
    CosimCall* call = &c->priv->stack[i];
    const CosimRoutine* r = c->stats[call->index].routine;
    if (call->suspended || !r->run_yield) continue;
    if (site > r->entry && site < r->end) return call;
  }
  return NULL;
}

// What became of a call offered to a row.
typedef enum {
  OFFER_STOOD,     // the core executes the entry instruction
  OFFER_MOVED,     // the PC moved, and the entry instruction is not executed
  OFFER_DECLINED,  // the port turned it down: see `entry_offered`
} EntryOffer;

// The CPU is on the entry of row `i`, which is enabled: offer it the call.
//
// A call the port turns down is offered to the next row that begins at the
// same address, if there is one. `$80:CDFE` is two: a player's whole frame,
// and on a frame that turns down, the `JSR` there with what it calls.
static EntryOffer entry_offered(Cosim* c, int i) {
  const CosimRoutine* r = c->stats[i].routine;
  if (r->link) {
    if (c->mode == COSIM_NATIVE && link_make(c, r, &c->stats[i]))
      return OFFER_MOVED;
    if (c->mode == COSIM_VERIFY) c->stats[i].calls++;
    return OFFER_STOOD;
  }
  // Verified but never substituted — see `CosimRoutine::verify_only`. Nothing
  // is counted, because nothing was offered: the report says `verify only`
  // against a row of zeroes rather than pretending this was a decline.
  if (c->mode == COSIM_NATIVE && r->verify_only) {
    handed(c, COSIM_TOOK_UNSERVED, r);
    return OFFER_STOOD;
  }
  // ...and the mirror. `verify` cannot score this one — an interrupt lands
  // inside the call window — so it does not intercept it either, rather
  // than counting a call it is going to abandon. See
  // `CosimRoutine::run_only`.
  if (c->mode == COSIM_VERIFY && r->run_only) return OFFER_STOOD;
  // The port has said it cannot handle this one. Step aside entirely and
  // let the ROM's own instructions run — in both modes, so that `verify`
  // and `run` decline exactly the same calls.
  if (!guard_allows(c, r)) {
    c->stats[i].calls++;
    c->stats[i].declined++;
    handed(c, COSIM_TOOK_DECLINED, r);
    return OFFER_DECLINED;
  }
  if (c->mode == COSIM_NATIVE)
    return run_native(c, i, r, &c->stats[i]) ? OFFER_MOVED : OFFER_STOOD;
  begin_verify(c, i, r, &c->stats[i]);
  return OFFER_STOOD;
}

static void cosim_step_inner(Cosim* c) {
  Snes* snes = c->snes;

  // How deep the stack got is what tells the diff which bytes the routine was
  // entitled to scribble on. Sampling between instructions is enough: a push
  // leaves SP one below the byte it wrote, so the low-water mark always sits
  // just under the lowest address touched.
  //
  // A suspended call is skipped, and that is not a detail. While a routine is
  // parked the scheduler switches to other threads' stacks entirely, so the
  // stack pointer goes far below anything this routine touched; carrying that
  // low-water mark into the next segment would waive most of a kilobyte of WRAM
  // for free. The window is per segment, and it is retaken at every resumption.
  //
  // An interrupt set aside is skipped too, for the calls it is inside: its
  // pushes are not theirs, and what it changed is waived another way.
  for (int i = 0; i < c->priv->depth; i++) {
    CosimCall* call = &c->priv->stack[i];
    if (c->priv->irq_call && call <= c->priv->irq_call) continue;
    if (!call->suspended && snes->cpu->sp < call->min_sp)
      call->min_sp = snes->cpu->sp;
  }

  // A substituted call with cycles still owed, and the CPU parked on its entry
  // instruction until they are paid. Checked before anything else, because that
  // instruction is a registered entry point and every other test below would
  // read the CPU sitting on it as a fresh call. See `CosimBurn`.
  if (burn_parked(c)) {
    burn_spend(c);
    return;  // returned, took an interrupt, or reached a video boundary
  }

  if (at_instruction(snes)) {
    uint32_t pc = cpu_pc24(snes);

    // The interrupt that came in front of a port's last instruction is over.
    if (c->priv->stood && pc == c->priv->stood_pc &&
        snes->cpu->sp == c->priv->stood_sp) {
      c->priv->stood = false;
      c->priv->port = c->priv->stood_by;
      leave(c);
      return;
    }

    // An interrupt set aside is over when the `RTI` is back where it was taken.
    if (c->priv->irq_call && pc == c->priv->irq_pc &&
        snes->cpu->sp == c->priv->irq_sp)
      irq_close(c);

    if (c->watch_filter[(pc >> 5) & 7] >> (pc & 31) & 1)
      for (int i = 0; i < c->watch_count; i++)
        if (c->watches[i].pc == pc) c->watches[i].fn(snes, c->watches[i].ctx);

    // The ROM is about to put a command on the APU's ports. Logged only inside
    // an interception, because that is the only window anything compares. Since
    // `apu_send` was registered, a data-set upload's 23,820 commands each arrive
    // inside their own interception, so each is a window of one. Under `run` the
    // ROM never reaches this instruction for a substituted routine, so there is
    // nothing to log and nothing to compare — native mode's check is lockstep,
    // as it is for everything else. An upload is the exception, and deliberately:
    // `apu_send` is `verify_only`, so under `run` the ROM does execute it, at
    // depth 0, and these writes are not logged because nothing is comparing them.
    if (pc == APU_SEND_STORE && c->priv->depth > 0)
      apu_log_add(&g_apu_rom, (uint8_t)snes->cpu->x, (uint8_t)snes->cpu->a);

    // A suspended call coming back to life. Checked before anything else: this
    // address is inside the routine's body, so nothing else should claim it.
    CosimCall* resumed = find_resume(c, pc);
    if (resumed) {
      if (c->mode == COSIM_NATIVE) {
        run_native_segment(c, resumed);
        return;  // the PC moved
      }
      resume_verify(c, resumed);
    }

    // Has an in-flight call returned? Both the PC and the stack pointer have to
    // match, which is what keeps an NMI that happens to pass through the same
    // address from ending the call early.
    while (c->priv->depth > 0) {
      CosimCall* call = &c->priv->stack[c->priv->depth - 1];
      const CosimRoutine* r = c->stats[call->index].routine;
      if (call->jump) {
        if (!exit_reached(c, call, r, pc)) break;
        c->priv->depth--;
        end_jump_verify(c, call);
        continue;
      }
      if (call->suspended) break;  // parked; it cannot be returning
      if (pc != call->ret_pc ||
          snes->cpu->sp != return_sp(call->entry_sp, r->ret_kind))
        break;
      c->priv->depth--;
      end_verify(c, call);
    }

    // A ported routine is about to suspend. Only verify mode sees this: native
    // mode never lets the ROM's instructions run, so its suspensions are the
    // ones it issues itself in run_native_segment().
    if (c->mode == COSIM_VERIFY && pc == THREAD_YIELD_ENTRY) {
      CosimCall* yielding = find_yield(c);
      if (yielding) suspend_verify(c, yielding);
    }

    for (int i = entry_at(c, pc); i >= 0; i = entry_after(c, i)) {
      const EntryOffer offer = entry_offered(c, i);
      if (offer == OFFER_MOVED) return;
      if (offer == OFFER_STOOD) break;
    }
  } else if (snes->cpu->intWanted && c->priv->depth > 0 &&
             c->mode == COSIM_VERIFY) {
    // An interrupt is about to land inside a call we are verifying. The handler
    // will change WRAM that the port, which only models the routine, cannot
    // account for — so the call has to be abandoned rather than reported as a
    // divergence that is really ours.
    //
    // A *suspended* call is the one case where an interrupt is not a problem
    // but the entire point: being parked across an NMI is what yielding is for,
    // and the state the routine resumes with is re-snapshotted anyway. So the
    // walk stops at the first suspended call and leaves it alone.
    //
    // A resumable routine caught mid-segment is not abandoned either, because
    // dropping it would strand its context a segment behind the ROM's and make
    // every later comparison meaningless. The segment is marked spoiled instead:
    // the port is still run, to keep the two in step, but the result is counted
    // as interrupted rather than diffed.
    //
    // A routine that runs through interrupts is not abandoned either. Its
    // interrupt is set aside, and one that lands while that is going on is
    // part of it. See `CosimRoutine::through_interrupts`.
    while (c->priv->depth > 0) {
      CosimCall* call = &c->priv->stack[c->priv->depth - 1];
      if (call->suspended) break;
      if (call == c->priv->irq_call) break;
      if (c->stats[call->index].routine->run_yield) {
        call->segment_spoiled = true;
        break;
      }
      if (c->stats[call->index].routine->through_interrupts) {
        irq_open(c, call);
        // The calls it is inside take the same interrupt. One that runs
        // through them shares the set-aside; any other cannot be checked, as
        // before, and is counted as interrupted when it ends.
        for (CosimCall* outer = call - 1; outer >= c->priv->stack; outer--) {
          if (outer->suspended) break;
          if (!c->stats[outer->index].routine->through_interrupts)
            outer->segment_spoiled = true;
        }
        break;
      }
      c->priv->depth--;
      c->stats[call->index].interrupted++;
    }
  }

  c->priv->core_ran = true;
  core_step(c);
}

// The opcode about to execute, straight out of the cartridge image.
//
// Read from `c->rom` rather than through the core's bus, deliberately: a bus
// read of an I/O address has side effects, and instrumentation that changes the
// machine it is measuring is worse than no instrumentation. Every instruction
// this game executes is in the `$80-$BF` FastROM mirror, so `rom_ptr` answers
// for all of them and returns NULL for anything that is not cartridge — which
// is then simply not counted, rather than guessed at.
static int opcode_at(const Cosim* c, uint32_t pc) {
  uint32_t avail = 0;
  const uint8_t* p = rom_ptr(&c->rom, pc, &avail);
  return p ? *p : -1;
}

// One instruction, with the accounting around it.
//
// `snes_runCpuCycle` is one whole opcode, not one clock, so the cycles the core
// advances across a step are exactly that instruction's cost and the PC at the
// top is exactly the instruction being paid for. That is what makes this
// measurement cheap enough to leave switched on in a build people play: one
// range check and one cartridge byte per instruction.
//
// Substitution is the one case where a step spends cycles without executing an
// instruction — `run_native` burns the budget and returns before
// `snes_runCpuCycle`. Those cycles are attributed by `cycles_burn`, and they
// cannot land in `cycles_idle` or `cycles_wait` as well, because the PC at the
// top of such a step is a registry entry: never a wait site, never halted.
void cosim_step(Cosim* c) {
  Snes* snes = c->snes;
  const uint64_t before = snes->cycles;

  // Nothing is executing at all: the CPU is halted on the scheduler's `WAI`
  // (or a `STP`), waiting for the NMI that starts the next frame. `waiting` is
  // also what makes `at_instruction` false, so this is the same test the engine
  // below already trusts, asked one line earlier.
  const bool halted = snes->cpu->waiting || snes->cpu->stopped;

  // ...and if something is, which instruction, and is it a call or a spin.
  uint32_t pc = 0;
  bool on_call = false;
  bool spinning = false;
  // A parked burn is excluded: the CPU is sitting on a substituted routine's
  // entry instruction without executing it.
  // Where the CPU is about to go without being called: an interrupt vector or
  // reset. Only the profile wants to know, as an entry for attribution.
  const bool vectoring = !halted && (snes->cpu->intWanted || snes->cpu->resetWanted);
  const uint64_t native_before = c->work.cycles_native;
  int opcode = -1;
  bool mf = false, xf = false;
  if (!halted && !burn_parked(c) && at_instruction(snes)) {
    pc = cpu_pc24(snes);
    spinning = cosim_is_wait_site(pc);
    opcode = opcode_at(c, pc);
    mf = snes->cpu->mf;
    xf = snes->cpu->xf;
    switch (opcode) {
      case 0x20:  // JSR abs
      case 0x22:  // JSL long
      case 0xFC:  // JSR (abs,X)
        on_call = true;
        break;
      default:
        break;
    }
  }

  const uint16_t sp_before = snes->cpu->sp;
  c->priv->core_ran = false;
  cosim_step_inner(c);

  // Being on a `JSR` is not making one. A port may have taken the entry the
  // CPU was on, and then the core executed nothing: 40 registered entries
  // begin with a call, and counting those was most of what this used to
  // report.
  const bool ran = c->priv->core_ran;
  const bool counted_call = on_call && ran;

  const uint64_t spent = snes->cycles - before;
  c->work.cycles_total += spent;
  if (halted) c->work.cycles_idle += spent;
  // A wait a port took is counted where its budget is spent (`burn_spend`).
  else if (spinning && ran) c->work.cycles_wait += spent;
  // Every call the game made, including the ones the port went on to serve:
  // substitution happens at the *callee's* entry PC, so the caller's `JSR` has
  // already executed by then and is counted here either way. `calls_native` is
  // a subset of this, not a second bucket to add to it.
  //
  // The denominator shrinks as the port grows, which is the property that makes
  // the ratio mean anything: calls made *inside* a substituted routine never
  // execute at all, so a routine that used to contribute its own call plus six
  // of its callees' now contributes one — and that one is served.
  //
  // Any other instruction the core executed ends the wait for a call's entry
  // to be served: the ROM is running that entry itself.
  if (ran) {
    if (opcode >= 0) {
      call_made(c, counted_call ? cpu_pc24(snes) : 0);
      if (opcode == 0x40) call_resumed(c);
    } else if (vectoring) {
      call_interrupted(c, sp_before);
    }
  }

  // The residue, for `--profile`: an instruction the core really executed, and
  // not the step that burned a substituted routine's budget at its entry, which
  // is the one case where the PC was at an instruction and none of it ran.
  if (c->profile) {
    const bool burned = c->work.cycles_native != native_before;
    if (opcode >= 0 && ran && !burned) {
      uint32_t avail = 0;
      const uint8_t* p = rom_ptr(&c->rom, pc, &avail);
      if (p) {
        cosim_profile_exec(c->profile, (uint32_t)(p - c->rom.data), pc,
                           w65816_len((uint8_t)opcode, mf, xf));
        if (counted_call) cosim_profile_call(c->profile, pc, cpu_pc24(snes));
      }
    } else if (vectoring) {
      cosim_profile_entry(c->profile, cpu_pc24(snes));
    }
  }
}

bool cosim_watch(Cosim* c, uint32_t pc, CosimWatchFn fn, void* ctx) {
  if (c->watch_count == COSIM_MAX_WATCHES) return false;
  c->watches[c->watch_count++] = (CosimWatch){pc, fn, ctx};
  c->watch_filter[(pc >> 5) & 7] |= 1u << (pc & 31);
  return true;
}

void cosim_frame(Cosim* c) {
  Snes* snes = c->snes;
  while (snes->inVblank) cosim_step(c);
  uint32_t frame = snes->frames;
  while (!snes->inVblank && frame == snes->frames) cosim_step(c);
  snes_readBBus(snes, 0x40);  // keep the APU fed, as the other tools do
  c->frames++;
}

// Nothing of the harness's own is in flight: no call being verified and no
// substituted routine's budget part spent. Then the whole of the machine is
// in the core, and the core's save state is a save state of this too.
bool cosim_idle(const Cosim* c) {
  return c->priv->depth == 0 && c->priv->burn_depth == 0;
}

// The machine has been replaced under the harness (a state was loaded): what
// was in flight belonged to the machine that is gone.
void cosim_forget_calls(Cosim* c) {
  c->priv->depth = 0;
  c->priv->burn_depth = 0;
  c->priv->irq_call = NULL;
  c->priv->called_pc = 0;
  c->priv->called_held = 0;
  c->priv->core_running = false;
  c->priv->core_held = false;
}

bool cosim_failed(const Cosim* c) {
  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i) && c->stats[i].failed) return true;
  return false;
}

const CosimRoutine* cosim_find(const char* name) {
  int count = 0;
  const CosimRoutine* all = cosim_routines(&count);
  for (int i = 0; i < count; i++)
    if (!strcmp(all[i].name, name)) return &all[i];
  return NULL;
}

// What the routines that priced themselves got right, and by how much they were
// wrong. Silent unless something reported — see `cosim_cost`.
//
// The column that matters is `refresh-exact`. A cost model is the routine's own
// instruction cycles and nothing else, so its error is what the *machine* added
// on top: 40 cycles per scanline the call crossed, and never zero. What makes a
// model right is that every one of those errors is a whole number of refreshes.
// One call whose error is not says the model has an instruction wrong, and no
// amount of averaging hides it here.
//
// The denominator is calls made while the PPU was not also stealing cycles. An
// armed HDMA channel transfers at every scanline start and those cycles land
// inside the measurement, in amounts that depend on what is being drawn — so
// calls made under HDMA are counted separately and held only to the direction:
// the model must never claim more than the ROM took. See `CosimStat::model_hdma`.
static void cost_model_report(const Cosim* c) {
  int any = 0;
  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i) && c->stats[i].modelled > 0) any++;
  if (!any) return;

  printf("\ncost models (error is what the ROM took, less what the port said it\n"
         "would; a correct model is short by one 40-cycle DRAM refresh per\n"
         "scanline the call crossed, and by more wherever HDMA was running)\n\n");
  printf("  %-20s %10s %10s  %-24s %14s %s\n", "routine", "priced", "of",
         "error", "refresh-exact", "under HDMA");
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    const CosimStat* s = &c->stats[i];
    if (s->modelled == 0) continue;

    char err[32], exact[32];
    snprintf(err, sizeof err, "%+ld..%+ld, mean %+.0f", s->model_err_min,
             s->model_err_max, s->model_err_mean);
    const long quiet = s->modelled - s->model_hdma;
    snprintf(exact, sizeof exact, "%ld/%ld", s->model_refresh_exact, quiet);
    // `model_bad` and not `exact != quiet`: a call made under HDMA is not held
    // to refresh-exactness, but it is still held to the direction, and a model
    // that over-claimed there would slip past a comparison of those two counts.
    printf("  %-20s %10ld %10ld  %-24s %14s %10ld%s\n", s->routine->name,
           s->modelled, s->checked, err, exact, s->model_hdma,
           s->model_bad ? "  <-- MODEL WRONG" : "");
    if (s->model_bad)
      printf("  %-20s   first wrong: model %ld, ROM %ld, out by %ld — D=$%04X, DB=$%02X\n",
             "", s->model_bad_model, s->model_bad_actual,
             s->model_bad_actual - s->model_bad_model, s->model_bad_d,
             s->model_bad_db);
  }
}

// Who is responsible for the drift, and by how much.
//
// `cost_model_report` above says whether each model is *right*. This says what
// being slightly wrong is worth: the signed total a substituted run would have
// over- or under-paid for the calls this movie made, biggest first. The two
// disagree about what matters on purpose — six cycles a call is not a wrong
// model, and on `thread_tick_waits` it is 14,000 cycles a movie.
//
// It is printed under `verify`, because `verify` is where both numbers exist:
// the ROM really executes the routine and the budget is computed alongside it.
// A `run` never sees what it did not spend.
#define COSIM_DRIFT_ROWS 12

static void drift_report(const Cosim* c) {
  int order[COSIM_MAX_ROUTINES];
  int n = 0;
  long long total = 0;
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    const CosimStat* s = &c->stats[i];
    if (s->budget_calls == 0) continue;
    // A `verify_only` routine is checked here and never substituted there, so
    // its budget is never spent and its residual is not part of anyone's drift.
    // It is still worth a row — `apu_send`'s is the largest number in the table
    // and reads as the biggest problem in the port until you notice the tag.
    if (!s->routine->verify_only) total += s->budget_residual;
    if (s->budget_residual == 0) continue;
    order[n++] = i;
  }
  if (n == 0) return;

  // Insertion sort by size of debt: a dozen rows out of a hundred-odd entries,
  // and the array is already nearly ordered by how often routines are called.
  for (int i = 1; i < n; i++) {
    const int v = order[i];
    long long key = llabs(c->stats[v].budget_residual);
    int j = i - 1;
    while (j >= 0 && llabs(c->stats[order[j]].budget_residual) < key) {
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = v;
  }

  printf("\nbudget drift — what a substituted run would have paid for these\n"
         "calls, less what the ROM spent on them. Positive is over-payment: a\n"
         "native core reaching the same point in the game later than a stock\n"
         "one, which is what makes two timelines part. Refresh is taken off a\n"
         "reported cost first, so an exact model scores zero — see\n"
         "record_budget().\n\n");
  printf("  %-20s %14s %10s %12s\n", "routine", "cycles", "calls", "per call");
  for (int i = 0; i < n && i < COSIM_DRIFT_ROWS; i++) {
    const CosimStat* s = &c->stats[order[i]];
    printf("  %-20s %+14lld %10ld %+12.1f%s\n", s->routine->name,
           s->budget_residual, s->budget_calls,
           (double)s->budget_residual / (double)s->budget_calls,
           s->routine->verify_only ? "   (verify only: never paid)" : "");
  }
  int run_only = 0;
  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i) && c->stats[i].routine->run_only) run_only++;

  printf("  %-20s %+14lld %10s %12s\n", "--- substituted", total, "", "");
  printf("\n  %+.2f frames over the movie, over the routines a `run` really\n"
         "  pays for. %d `run_only` routine%s missing from it and cannot be\n"
         "  added: `verify` never checks one, so there is no `actual` to\n"
         "  subtract. Their models are exact by direct measurement instead.\n",
         (double)total / COSIM_FRAME_CYCLES, run_only,
         run_only == 1 ? " is" : "s are");
}

// The register writes: how many were compared, for the routines that make
// them, and how many the ROM made where no port was asked to.
static void hw_report(const Cosim* c) {
  bool any = false;
  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i) &&
        (c->stats[i].hw_writes > 0 || c->stats[i].hw_unmodelled > 0 ||
         c->stats[i].hw_waits > 0))
      any = true;
  if (!any) return;
  printf("\nregister writes (compared: address, value and cycle; unmodelled: the\n"
         "ROM wrote them inside a call whose port writes none; waits: the SPC700\n"
         "handshakes compared read by read, and the extra times round them)\n\n");
  printf("  %-20s %12s %12s %12s %12s\n", "routine", "compared", "unmodelled",
         "waits", "extra");
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    const CosimStat* s = &c->stats[i];
    if (s->hw_writes == 0 && s->hw_unmodelled == 0 && s->hw_waits == 0)
      continue;
    printf("  %-20s %12ld %12ld %12ld %12ld\n", s->routine->name, s->hw_writes,
           s->hw_unmodelled, s->hw_waits, s->hw_spins);
  }

  any = false;
  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i) && c->stats[i].irq_windows > 0)
      any = true;
  if (!any) return;
  printf("\ninterrupts set aside inside calls that run through them (waived: WRAM\n"
         "bytes that differed and an interrupt had changed; ours: of those, bytes\n"
         "the port wrote too, which nothing checked)\n\n");
  printf("  %-20s %12s %12s %12s\n", "routine", "interrupts", "waived", "ours");
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    const CosimStat* s = &c->stats[i];
    if (s->irq_windows == 0) continue;
    printf("  %-20s %12ld %12ld %12ld\n", s->routine->name, s->irq_windows,
           s->irq_waived, s->irq_waived_ours);
  }
}

int cosim_report(const Cosim* c) {
  printf("\n%-20s %8s %7s %8s %8s %6s %6s %6s  %-20s %s\n", "routine", "calls",
         "yields", "checked", "passed", "int.", "decl.", "stack", "ROM cycles",
         "result");
  printf("%-20s %8s %7s %8s %8s %6s %6s %6s  %-20s %s\n", "--------------------",
         "--------", "-------", "--------", "--------", "------", "------",
         "------", "--------------------", "------");

  int failures = 0;
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    const CosimStat* s = &c->stats[i];
    char cycles[32] = "-";
    if (s->checked > 0 && c->mode == COSIM_VERIFY)
      snprintf(cycles, sizeof cycles, "%ld..%ld, mean %.0f", s->cycles_min,
               s->cycles_max, s->cycles_mean);

    const char* verdict;
    if (s->failed) { verdict = "FAIL"; failures++; }
    else if (c->mode == COSIM_NATIVE && s->routine->verify_only)
      verdict = "verify only";
    else if (c->mode == COSIM_VERIFY && s->routine->run_only)
      verdict = "run only";
    else if (s->routine->link) verdict = s->calls > 0 ? "a link" : "not reached";
    else if (s->checked > 0) verdict = "OK";
    else if (s->declined > 0) verdict = "all declined";
    else verdict = "not reached";

    char yields[16] = "-";
    if (s->routine->run_yield) snprintf(yields, sizeof yields, "%ld", s->yields);

    printf("%-20s %8ld %7s %8ld %8ld %6ld %6ld %6d  %-20s %s\n",
           s->routine->name, s->calls, yields, s->checked, s->passed,
           s->interrupted, s->declined, s->stack_waived, cycles, verdict);
    if (s->failed) printf("%22s%s\n", "", s->detail);
  }

  cost_model_report(c);
  if (c->mode == COSIM_VERIFY) hw_report(c);
  if (c->mode == COSIM_VERIFY) drift_report(c);
  return failures;
}

// ---------------------------------------------------------------------------
// How much of the run was native
// ---------------------------------------------------------------------------

// `12345678` -> `"12,345,678"`. These numbers run to nine digits and the report
// is meant to be read at a glance, which an undifferentiated run of digits is
// not. Four rotating buffers so several can appear in one `printf`; nothing
// here prints more than three, and the fourth is the margin that stops a future
// fourth argument silently overwriting the first.
static const char* fmt_u64(uint64_t v) {
  static char buf[4][32];
  static int slot;
  char* out = buf[slot = (slot + 1) & 3];

  char digits[24];
  int n = 0;
  do { digits[n++] = (char)('0' + (v % 10)); v /= 10; } while (v);

  int w = 0;
  for (int i = n - 1; i >= 0; i--) {
    out[w++] = digits[i];
    if (i && i % 3 == 0) out[w++] = ',';
  }
  out[w] = '\0';
  return out;
}

void cosim_share(const Cosim* c, CosimShare* out) {
  const CosimWork* w = &c->work;
  memset(out, 0, sizeof *out);

  // The denominator is the cycles a CPU was actually doing something. `idle` is
  // a halted processor and `wait` is a spinning one; neither is work, and
  // neither is work the port could take — see `src/cosim/waits.h`. Clamped
  // rather than trusted: the three buckets are measured independently and a
  // negative denominator should read as zero, not as an enormous share.
  uint64_t not_work = w->cycles_idle + w->cycles_wait;
  out->cycles_work = w->cycles_total > not_work ? w->cycles_total - not_work : 0;
  out->cycles_native = w->cycles_native;
  out->calls_total = w->calls_total;
  out->calls_native = w->calls_native;

  for (int i = 0; i < c->stat_count; i++)
    if (cosim_mask_get(&c->enabled, i))
      out->calls_declined += (uint64_t)c->stats[i].declined;

  if (out->cycles_work)
    out->work_share = (double)out->cycles_native / (double)out->cycles_work;
  if (out->calls_total)
    out->call_share = (double)out->calls_native / (double)out->calls_total;
}

void cosim_share_report(const Cosim* c) {
  CosimShare s;
  cosim_share(c, &s);

  if (c->mode != COSIM_NATIVE) {
    // Under `verify` the ROM executes every instruction of every routine and
    // the port is replayed alongside it, so nothing was substituted and the
    // honest answer is not "0%" — it is that the question was not asked.
    printf("\nNative share: not measured under verify — the ROM ran every\n"
           "instruction here by design, and the port was checked against it\n"
           "rather than standing in for it. Use `run`, or the game itself.\n");
    return;
  }

  printf("\nNative share — how much of this session the port ran, not the 65816\n");
  printf("\n  %-8s %14s of %-14s %6.1f%%\n", "work",
         fmt_u64(s.cycles_native), fmt_u64(s.cycles_work), 100.0 * s.work_share);
  printf("  %-8s %14s of %-14s %6.1f%%\n", "calls",
         fmt_u64(s.calls_native), fmt_u64(s.calls_total), 100.0 * s.call_share);

  // What each row means, and what it is not, because a percentage with no
  // denominator stated is the thing this whole report exists to replace.
  printf("\n  work  is SNES cycles: the budget every substituted routine burns\n"
         "        in place of the instructions the ROM no longer executes,\n"
         "        over the cycles the CPU spent working. %s more were\n"
         "        spent halted on the scheduler's WAI and %s going round\n"
         "        the %d busy-wait loops in src/cosim/waits.h; porting a spin\n"
         "        gives a spin, so neither is in the denominator.\n",
         fmt_u64(c->work.cycles_idle), fmt_u64(c->work.cycles_wait),
         COSIM_WAIT_SITE_COUNT);
  printf("  calls is JSR/JSL: every subroutine call the game made, against the\n"
         "        ones the port served at the callee's entry. Calls made inside\n"
         "        a substituted routine never execute, so they leave the\n"
         "        denominator as the port grows");
  if (s.calls_declined)
    printf("; %s were offered to the port\n        and handed back by a guard — the census below says to what.\n",
           fmt_u64(s.calls_declined));
  else
    printf(". Nothing was declined.\n");
  if (c->work.cycles_native_dma && s.cycles_work)
    printf("\n  %s of the work cycles are DMA that ported vblank jobs started,\n"
           "  which the core runs inside their budgets. Under the ROM they are\n"
           "  work the port did not do, so counted that way the share is %.1f%%.\n",
           fmt_u64(c->work.cycles_native_dma),
           100.0 * (double)(s.cycles_native - c->work.cycles_native_dma) /
               (double)s.cycles_work);
  if (c->work.burns_parked)
    printf("\n  %s substituted call%s had an interrupt fall due part-way through\n"
           "  the cycle budget. Each was stopped there, the core took it from the\n"
           "  routine's own entry instruction and ran the handler, and the rest of\n"
           "  the budget was spent after the RTI — so a call longer than a frame\n"
           "  owes the game every NMI it spans, not one. See `CosimBurn`.\n",
           fmt_u64(c->work.burns_parked), c->work.burns_parked == 1 ? "" : "s");
  if (c->work.leaves)
    printf("\n  %s times a port left by a return, a call or a jump of the routine's\n"
           "  own, and the harness made it. Those cycles are in the numerator.\n",
           fmt_u64(c->work.leaves));
  printf("\n  Neither counts a thread body or a vblank job as a call: the\n"
         "  scheduler and the vblank dispatcher reach those by RTL, so there is\n"
         "  no call to intercept and none to count. Their cycles are in the work\n"
         "  denominator, where they belong.\n");
  // How strong the work figure is, stated rather than left to be assumed, and
  // it is a good deal stronger than it was. A routine whose shim calls
  // `cosim_cost` is priced per call from what that call actually did, so its
  // contribution to the numerator is not an estimate at all; only the rest fall
  // back to `CosimRoutine::cycles`, a mean standing in for a distribution.
  //
  // The size of what is left is measurable, by running the same movie with
  // `-r none` and comparing the work denominators — the control substitutes
  // nothing, so its denominator is what the game costs when nothing is
  // displaced. On `boot.zmv`, which is the honest one to use because it never
  // parts and so both sides play the same game all the way through, that is
  // 298,930,120 against 300,723,564: the budgets over-pay by 1.79M, which is
  // **0.99% of the numerator** and 98 cycles on each of the 18,285 substituted
  // calls. On `level1.zmv` it is 461,037,142 against 461,307,102, or 0.10%.
  //
  // This paragraph used to say 16%, measured when almost nothing priced itself.
  //
  // Note that `zamn.exe --frames N` and `zamn_cosim run -f N` do not measure
  // the same stretch of game — N PPU frames against N scheduler passes after
  // boot — so their percentages differ for that reason before any other, and
  // only runs of the same kind are worth putting side by side.
  printf("\n  The work numerator is what each call's cost model reported, and a\n"
         "  per-routine mean only where a shim reported nothing. Run the same\n"
         "  input with -r none and compare the two denominators to see what the\n"
         "  remaining slack is: on boot.zmv it is 0.99%%, and it was 16%% when\n"
         "  the means were all there was.\n");
  printf("\n  `tools/native_share.py` measures the same quantity offline from a\n"
         "  traced profile — instructions and a call-graph closure rather than\n"
         "  cycles at the seam, independent all the way down. Its\n"
         "  `...substituted only, likewise` line is the one to compare against\n"
         "  this row, over the same input and the same number of frames. Do not\n"
         "  compare it against the line above that, which counts routines that\n"
         "  are written and deliberately never substituted.\n");
}

// ---------------------------------------------------------------------------
// Where the 65816 took over
// ---------------------------------------------------------------------------

const CosimTakeover* cosim_takeovers(const Cosim* c, int* count) {
  *count = c->priv->took_n;
  return c->priv->took;
}

static const char* took_how(uint8_t how) {
  switch (how) {
    case COSIM_TOOK_RESET: return "reset";
    case COSIM_TOOK_DECLINED: return "declined";
    case COSIM_TOOK_UNSERVED: return "not served";
    case COSIM_TOOK_RETURN: return "returned to";
    case COSIM_TOOK_CALL: return "called";
    default: return "left standing";
  }
}

static int took_by_times(const void* a, const void* b) {
  const CosimTakeover* x = *(const CosimTakeover* const*)a;
  const CosimTakeover* y = *(const CosimTakeover* const*)b;
  if (x->times != y->times) return x->times < y->times ? 1 : -1;
  return x->pc < y->pc ? -1 : x->pc > y->pc;
}

int cosim_takeover_report(const Cosim* c, int most) {
  const CosimPriv* p = c->priv;
  if (c->mode != COSIM_NATIVE) return 0;
  if (p->took_n == 0) {
    printf("\nThe 65816 executed nothing.\n");
    return 0;
  }
  const CosimTakeover** row =
      (const CosimTakeover**)malloc((size_t)p->took_n * sizeof *row);
  uint64_t times = 0;
  for (int i = 0; i < p->took_n; i++) {
    row[i] = &p->took[i];
    times += p->took[i].times;
  }
  qsort(row, (size_t)p->took_n, sizeof *row, took_by_times);

  printf("\nWhere the 65816 took over -- %d places, %s times, %s instructions\n",
         p->took_n, fmt_u64(times), fmt_u64(c->work.core_instructions));
  printf("\n  %-10s %-13s %12s %14s %8s  %s\n", "address", "how", "times",
         "instructions", "frame", "routine");
  for (int i = 0; i < p->took_n && i < most; i++) {
    const CosimTakeover* t = row[i];
    printf("  $%02X:%04X   %-13s %12s %14s %8ld  %s\n", (unsigned)(t->pc >> 16),
           (unsigned)(t->pc & 0xffff), took_how(t->how), fmt_u64(t->times),
           fmt_u64(t->instructions), t->first_frame,
           t->routine ? t->routine->name : "");
  }
  if (p->took_n > most) printf("  ...and %d more.\n", p->took_n - most);
  printf("\n  `how` is how the program counter got there. `routine` is the one\n"
         "  that turned the call down or is never served, or else the port that\n"
         "  handed over. `frame` is the first time. An instruction is counted\n"
         "  against the takeover it followed, until a port next ran.\n");
  free(row);
  return p->took_n;
}

bool cosim_takeover_save(const Cosim* c, const char* path) {
  const CosimPriv* p = c->priv;
  FILE* f = fopen(path, "w");
  if (!f) {
    fprintf(stderr, "error: cannot write '%s'\n", path);
    return false;
  }
  fprintf(f, "pc,how,routine,times,instructions,first_frame\n");
  for (int i = 0; i < p->took_n; i++) {
    const CosimTakeover* t = &p->took[i];
    fprintf(f, "$%02X:%04X,%s,%s,%llu,%llu,%ld\n", (unsigned)(t->pc >> 16),
            (unsigned)(t->pc & 0xffff), took_how(t->how),
            t->routine ? t->routine->name : "", (unsigned long long)t->times,
            (unsigned long long)t->instructions, t->first_frame);
  }
  fclose(f);
  return true;
}

// ---------------------------------------------------------------------------
// Branch coverage
// ---------------------------------------------------------------------------

// What the per-call diff cannot tell you: whether this movie ever made a call
// that *reaches* a given branch. See `src/port/coverage.h` for the argument;
// the short version is that a branch no input takes is agreed on by the ROM and
// the port for the same reason — neither of them runs it.
//
// This does not fail a run. An untaken branch is not a defect, it is a movie
// that has not been written yet, and saying so is the whole job.
int cosim_coverage_report(bool full) {
  int taken = 0;
  for (int i = 0; i < PORT_COVER_COUNT; i++)
    if (port_cover_hits[i] > 0) taken++;

  printf("\nBranch coverage: %d of %d marked sites taken.\n", taken,
         PORT_COVER_COUNT);
  // Worth saying once, where the numbers are: under `verify` the harness runs
  // the port once per *interception*, so a routine reached both directly and
  // through a ported caller has its sites counted once for each. The hit counts
  // are therefore call-weighted rather than event-weighted. Whether a site was
  // reached at all — the only thing this report claims — is unaffected.

  if (full) {
    printf("\n%-20s %-20s %10s  %s\n", "routine", "site", "hits", "what it means");
    printf("%-20s %-20s %10s  %s\n", "--------------------",
           "--------------------", "----------", "-------------");
    for (int i = 0; i < PORT_COVER_COUNT; i++)
      printf("%-20s %-20s %10lu  %s\n", port_cover_routine(i),
             port_cover_name(i), port_cover_hits[i], port_cover_what(i));
  }

  int missed = PORT_COVER_COUNT - taken;
  if (missed == 0) {
    printf("Every marked branch was reached — nothing here is unexercised.\n");
    return 0;
  }
  printf("%d never reached, so the port's code for %s unchecked by this run:\n",
         missed, missed == 1 ? "it is" : "them is");
  for (int i = 0; i < PORT_COVER_COUNT; i++) {
    if (port_cover_hits[i] > 0) continue;
    printf("    %-20s %-20s %s\n", port_cover_routine(i), port_cover_name(i),
           port_cover_what(i));
  }
  printf("These are not failures. They are the movie's gaps, and the fix for\n"
         "every one of them is an input that makes the game do it.\n");
  return missed;
}

// ---------------------------------------------------------------------------
// The decline census
// ---------------------------------------------------------------------------

// Where the ROM went when the port stepped aside. See `cosim_census_note`.
//
// Fixed capacity on purpose: the whole value of this is that the list is short
// enough to read and work through. If it ever overflows, that is the report
// saying the port is further from covering a path than a list can express, and
// the overflow line says so rather than silently truncating.
#define CENSUS_MAX 64

typedef struct {
  const char* kind;
  uint32_t addr;
  long count;
} CensusEntry;

static CensusEntry census[CENSUS_MAX];
static int census_count;
static long census_overflow;

void cosim_census_note(const char* kind, uint32_t addr) {
  for (int i = 0; i < census_count; i++) {
    if (census[i].addr == addr && !strcmp(census[i].kind, kind)) {
      census[i].count++;
      return;
    }
  }
  if (census_count == CENSUS_MAX) { census_overflow++; return; }
  census[census_count].kind = kind;
  census[census_count].addr = addr;
  census[census_count].count = 1;
  census_count++;
}

int cosim_census_report(void) {
  if (census_count == 0) return 0;

  printf("\nDeclined to, by address — where the ROM went when the port stepped\n"
         "aside. Each line is one unported routine, and the count is how much\n"
         "of this run porting it would have bought:\n");
  printf("\n%-16s %-10s %10s\n", "reached from", "address", "declines");
  printf("%-16s %-10s %10s\n", "----------------", "----------", "----------");

  // Selection sort, descending. 64 entries at most and it runs once.
  bool done[CENSUS_MAX] = {false};
  for (int n = 0; n < census_count; n++) {
    int best = -1;
    for (int i = 0; i < census_count; i++)
      if (!done[i] && (best < 0 || census[i].count > census[best].count)) best = i;
    done[best] = true;
    printf("%-16s $%02X:%04X   %10ld\n", census[best].kind,
           (census[best].addr >> 16) & 0xff, census[best].addr & 0xffff,
           census[best].count);
  }
  if (census_overflow)
    printf("...and %ld more declines at addresses past the %d this can hold.\n",
           census_overflow, CENSUS_MAX);
  return census_count;
}

// ---------------------------------------------------------------------------
// Lockstep
// ---------------------------------------------------------------------------

typedef struct {
  Snes* snes;
  Cosim cosim;
  Movie movie;
  bool have_movie;
  uint32_t last_frame;  // the PPU frame this side last fed input for
} Side;

// The `WAI` inside `scheduler_idle` — the point the *game* considers a frame
// over, as opposed to the point the PPU does. `docs/frame-skeleton.md` called
// this one in advance, and it is not a detail: comparing at the PPU's vblank
// instead catches the two cores mid-way through whatever bulk WRAM work happens
// to straddle it, and reports a transient as a divergence. At the `WAI` every
// thread is parked and the game's state is quiescent.
#define SCHEDULER_IDLE_WAI 0x808371

// True when this core is sitting halted on that `WAI`.
//
// It costs nothing to wait for: once the scheduler is running, the idle state
// between frames *is* this instruction, so a core that has just run up to the
// start of vblank is normally already here — with `WAI` executed, the program
// counter one past it, and the CPU stopped until NMI. A frame whose work
// overran and left the CPU somewhere else simply does not get compared, which
// is reported rather than papered over.
//
// **In either bank.** A thread body's final `RTL` returns through `$00:833E`,
// because `thread_spawn` builds that return address with a bank of zero, and
// the scheduler then runs on in the slow mirror: when no thread after it is
// ready this tick, the `WAI` it reaches is `$00:8371`. Matching only `$80`
// counted every such frame as one where "a side never came back to the WAI".
static bool at_sync_point(const Cosim* c) {
  const Cpu* cpu = c->snes->cpu;
  return cpu->waiting && cpu->pc == (uint16_t)(SCHEDULER_IDLE_WAI + 1) &&
         (cpu->k == 0x80 || cpu->k == 0x00);
}


// Can this byte's difference be explained without appealing to a bug?
//
// Four things can, and they are not equally strong — which is the point of
// separating them:
//
//   * a scratch byte the routine's descriptor declares the port does not write;
//   * a byte a substituted call is *known* to have left stale, because the
//     ROM's version would have pushed there. Native mode marks these as it
//     goes, from the push footprint `verify` measured, so the set is exactly
//     the bytes some real substitution skipped;
//   * `nmi_saved_sp`, which is not state at all — see below;
//   * any byte in the stack area at all.
//
// That last rule is a region, not a derivation, and it is deliberately the
// weakest thing here. Stack residue compounds: the port pushes nothing, so a
// substituted call leaves two bytes stale, and every later push and pop at a
// different depth reshuffles which *other* dead bytes the two machines disagree
// about. Tracking that exactly would mean modelling each of the 24 thread
// stacks' live extents, which buys nothing — no code reads below its own stack
// pointer.
//
// What it costs is real and worth stating plainly: inside the stack area this
// run proves nothing. Everything outside it — 126 KB of actual game state — is
// compared byte for byte, and `verify` covers the routines' behaviour exactly,
// stack included.
//
// `nmi_saved_sp` is the narrow one, and it is exempt for a reason no other
// address in WRAM has: **its whole lifetime is one interrupt.** `$80:819C`
// writes it with `TSC : STA $04` and `$80:81EB` reads it back with
// `LDA $04 : TCS` seventy-nine bytes later, and nothing else in the game reads
// it — so at a sync point, between two NMIs, it is not live state, it is a
// fossil of *where the last NMI happened to land*. A substituted routine
// returns on a cycle budget rather than by executing the original instructions,
// so the two cores reach any given point a few cycles apart and NMI catches one
// of them a call deeper than the other. That is real drift and it is worth
// counting — `run` reports how many passes it showed up on — but it is a
// difference in timing, not in what the game computed, and no instruction can
// observe it.
static bool accounted_for(const Cosim* c, uint32_t off) {
  if (off >= c->priv->stack_lo && off < STACK_AREA_HI) return true;
  if (off == W_NMI_SAVED_SP || off == W_NMI_SAVED_SP + 1) return true;
  if (c->priv->stale && c->priv->stale[off]) return true;
  for (int i = 0; i < c->stat_count; i++) {
    if (!cosim_mask_get(&c->enabled, i)) continue;
    if (excluded(c->stats[i].routine, off)) return true;
  }
  return false;
}

// Is an HDMA channel writing this B-bus register, on either core? Then what
// it holds at the `WAI` is the last line the table reached before the CPU got
// there, which is where the beam was and not what the game computed.
static bool hdma_writes(const Snes* s, uint8_t reg) {
  for (int i = 0; i < 8; i++) {
    const DmaChannel* ch = &s->dma->channel[i];
    if (ch->hdmaActive && !ch->fromB && reg >= ch->bAdr && reg <= ch->bAdr + 3)
      return true;
  }
  return false;
}

// What a register write leaves in the PPU: VRAM, CGRAM, OAM and the four
// layers' scroll. WRAM is the game's state and the PPU's is the picture's, and
// a port that writes registers can get the second wrong with the first right.
// False when the two agree; otherwise the first difference, in `buf`.
static bool video_differs(const Snes* ref, const Snes* nat, char* buf,
                          int size) {
  const Ppu* a = ref->ppu;
  const Ppu* b = nat->ppu;
  for (int i = 0; i < 0x8000; i++)
    if (a->vram[i] != b->vram[i]) {
      snprintf(buf, size, "VRAM word $%04X: stock $%04X, native $%04X", i,
               a->vram[i], b->vram[i]);
      return true;
    }
  for (int i = 0; i < 0x100; i++)
    if (a->cgram[i] != b->cgram[i]) {
      snprintf(buf, size, "CGRAM word $%02X: stock $%04X, native $%04X", i,
               a->cgram[i], b->cgram[i]);
      return true;
    }
  for (int i = 0; i < 0x100; i++)
    if (a->oam[i] != b->oam[i]) {
      snprintf(buf, size, "OAM word $%02X: stock $%04X, native $%04X", i,
               a->oam[i], b->oam[i]);
      return true;
    }
  for (int i = 0; i < 0x20; i++)
    if (a->highOam[i] != b->highOam[i]) {
      snprintf(buf, size, "OAM high byte $%02X: stock $%02X, native $%02X", i,
               a->highOam[i], b->highOam[i]);
      return true;
    }
  for (int l = 0; l < 4; l++) {
    const uint8_t hreg = (uint8_t)(0x0d + 2 * l), vreg = (uint8_t)(hreg + 1);
    const bool h = !hdma_writes(ref, hreg) && !hdma_writes(nat, hreg);
    const bool v = !hdma_writes(ref, vreg) && !hdma_writes(nat, vreg);
    if ((h && a->bgLayer[l].hScroll != b->bgLayer[l].hScroll) ||
        (v && a->bgLayer[l].vScroll != b->bgLayer[l].vScroll)) {
      snprintf(buf, size, "BG%d scroll: stock %u,%u, native %u,%u", l + 1,
               a->bgLayer[l].hScroll, a->bgLayer[l].vScroll,
               b->bgLayer[l].hScroll, b->bgLayer[l].vScroll);
      return true;
    }
  }
  return false;
}

static bool side_start(Side* s, Snes* snes, const uint8_t* rom_data, int rom_len,
                       CosimMode mode, const char* movie_path) {
  memset(s, 0, sizeof *s);
  s->snes = snes;
  if (!snes_loadRom(s->snes, rom_data, rom_len)) return false;
  // The comparison reads the PPU's memory and scroll, never its picture.
  s->snes->ppu->noPixels = true;
  cosim_init(&s->cosim, s->snes, mode);
  // Each side replays the movie against its own frame counter. That is the
  // point of driving by scheduler pass rather than by PPU frame: the two cores
  // no longer have to agree on wall-clock timing, only on game state.
  if (movie_path && !movie_load(&s->movie, movie_path)) return false;
  s->have_movie = movie_path != NULL;
  snes_reset(s->snes, true);
  return true;
}

// Advance one side by one scheduler pass: run until it is parked on the `WAI`
// again, having first left the one it was on. False if it never gets there —
// which is normal only during boot, before the scheduler exists.
// The game's own idea of what frame it is on. `$80:8186  INC $16` runs once per
// NMI and nothing else writes it, which makes it the only clock both cores
// agree to keep — see the resync in cosim_lockstep().
static uint16_t side_frame(const Side* s) {
  return (uint16_t)(s->snes->ram[W_NMI_FRAME_COUNTER] |
                    s->snes->ram[W_NMI_FRAME_COUNTER + 1] << 8);
}

// The budget is the machine's clock, not a count of steps. A step is one
// instruction on the stock side and a whole call on the native one, so a pass
// through a level load was 4,000,000 steps too long for stock and well inside
// it for native once the sound uploads were substituted: native came back to
// the `WAI` and stock did not, the two fell a pass apart, and every level movie
// read as parted at its first load, on cores that had reached every `WAI` on
// the same cycle. The longest pass in the corpus is a level load of about 500
// frames, so a pass may run for 1,000.
#define LOCKSTEP_PASS_CYCLES ((uint64_t)COSIM_FRAME_CYCLES * 1000)
static bool side_pass(Side* s, uint64_t budget) {
  bool left = !at_sync_point(&s->cosim);
  const uint64_t start = s->snes->cycles;
  while (s->snes->cycles - start < budget) {
    if (s->have_movie && s->snes->frames != s->last_frame) {
      s->last_frame = s->snes->frames;
      movie_apply(&s->movie, s->snes, (int)s->last_frame);
    }
    if (at_sync_point(&s->cosim)) {
      if (left) {
        // The APU is fed once per pass, as the other tools feed it once per
        // frame; a pass and a frame are the same thing here.
        snes_readBBus(s->snes, 0x40);
        return true;
      }
    } else {
      left = true;
    }
    cosim_step(&s->cosim);
  }
  return false;
}

int cosim_lockstep(Snes* stock, Snes* native, const uint8_t* rom_data, int rom_len,
                   const char* movie_path, int frames, const char* const* names,
                   int name_count, bool verbose) {
  // Only the native side gets a harness; the reference side runs stock. Both
  // are driven by the same movie, so any difference between their WRAM is
  // caused by the substitution and nothing else.
  //
  // The native side is built *second* on purpose: `cosim_init` claims the
  // port's one APU hook, so whichever harness is constructed last owns it, and
  // the one that should own it is the one that runs port code.
  Side ref, nat;
  if (!side_start(&ref, stock, rom_data, rom_len, COSIM_VERIFY, movie_path)) return 1;
  if (!side_start(&nat, native, rom_data, rom_len, COSIM_NATIVE, movie_path)) return 1;
  cosim_mask_none(&ref.cosim.enabled);

  if (name_count == 0) {
    cosim_enable_all(&nat.cosim);
  } else {
    for (int i = 0; i < name_count; i++) {
      // `-r none` substitutes nothing. It is the control: two stock cores on
      // the same movie must stay identical for the whole run, or a divergence
      // anywhere else means nothing.
      if (!strcmp(names[i], "none")) continue;
      if (!cosim_enable(&nat.cosim, names[i])) {
        fprintf(stderr, "error: no ported routine named '%s'\n", names[i]);
        return 2;
      }
    }
  }

  printf("Running %d frames twice — stock, and with the port substituted —\n"
         "and comparing all %d KB of WRAM, and VRAM, CGRAM, OAM and the\n"
         "scroll, once per scheduler pass.\n\n",
         frames, WRAM_SIZE / 1024);

  // Boot happens before there is a scheduler to synchronise on, so the two
  // sides are run by PPU frame until both reach their first `WAI`. Nothing is
  // substituted that early, so there is nothing to compare yet either.
  long booted = 0;
  while (booted < frames &&
         (!at_sync_point(&ref.cosim) || !at_sync_point(&nat.cosim))) {
    side_pass(&ref, LOCKSTEP_PASS_CYCLES);
    side_pass(&nat, LOCKSTEP_PASS_CYCLES);
    booted++;
  }

  int rc = 0;
  bool reported = false, reported_bad = false;
  long compared = 0, unsynced = 0, diverged_frames = 0, explained_only = 0;
  // Where a pass first failed to come back to the `WAI`, which ends the run,
  // and where each core was when it gave up.
  long unsynced_at = -1;
  uint32_t unsynced_pc_ref = 0, unsynced_pc_nat = 0;
  bool unsynced_one_side = false, unsynced_stock = false;
  // How often the two cores' last NMI landed at different call depths. Waived
  // by accounted_for() and counted here rather than either failed on or hidden:
  // it is the only visible symptom of the cycle budget being an estimate.
  long nmi_drift = 0;
  uint32_t nmi_drift_worst = 0;
  // The pass at which the two cores stopped being on the same frame, after
  // which nothing is comparable. See the loop.
  long parted_at = -1;
  // ...and how far apart their clocks had drifted when it happened.
  //
  // The parting is what this number does once it is large enough, so measuring
  // it turns the end of the comparison from an event into a quantity: a run that
  // stops at pass 328 with 300,000 cycles of drift has a cost model that is off
  // by most of a frame, and one that stops there with 900 has a pass that landed
  // on a boundary. Those want opposite work, and until now the report could not
  // tell them apart.
  long long drift = 0, drift_prev = 0, drift_at_parting = 0, drift_worst = 0;
  long long drift_jump = 0;
  long drift_jump_pass = -1;
  long long drift_sum = 0;
  long drift_n = 0;
  // What each side spent on this pass and on the one before it. A parting
  // is one side overrunning vblank, and there are two ways that happens: a
  // pass that already nearly fills a frame, where a few hundred cycles
  // decide it, and a pass that is genuinely long on both sides. Those want
  // different work and the drift figure alone cannot tell them apart --
  // both look like a step of about a frame.
  long long ref_at = 0, nat_at = 0;
  long long ref_len = 0, nat_len = 0, ref_len_prev = 0, nat_len_prev = 0;
  // ...and the same figures with the parting pass left out, which is the
  // distinction the paragraph above asked for and did not get. Both of the
  // two above are updated before the parting is detected, so on the pass
  // that parts they absorb the whole of the lost frame: a peak of +395,332
  // that is 394,696 of one pass and 636 of the other three hundred says the
  // opposite of what it looks like, and that is the reading this report has
  // been giving. These lag one pass behind, so at the parting they hold the
  // port's steady state -- what the budgets were worth over every pass the
  // two timelines actually shared.
  struct {
    long long drift, jump, sum;
    long jump_pass, n;
  } steady = {0, 0, 0, -1, 0};
  uint32_t worst = 0, last_differ = 0, worst_unexplained = 0;
  // Passes on which the PPU's memory or scroll differed, and the first one.
  long video_passes = 0, video_first = -1;
  char video_what[96] = "";
  uint32_t worst_unexplained_at[8];
  // The values as they stood *at that pass*. Reading them back out of the cores
  // when the run ends prints whatever the game has since written there, which
  // for a while had this report showing bytes that were identical on both sides
  // under a heading saying they differed.
  uint8_t worst_unexplained_ref[8], worst_unexplained_nat[8];
  int worst_unexplained_n = 0;
  long worst_unexplained_pass = -1;
  for (long pass = booted; pass < frames; pass++) {
    // One pass each. Timing may have drifted between the two cores, but they
    // are now at the same point in the *game*, which is what the diff is about.
    bool ref_ok = side_pass(&ref, LOCKSTEP_PASS_CYCLES);
    bool nat_ok = side_pass(&nat, LOCKSTEP_PASS_CYCLES);
    // A pass that does not come back to the `WAI` within 1,000 frames ends
    // the run. The game has left the scheduler, and every further pass would
    // cost another 1,000 frames on each core to find that out again.
    //
    // `level21-exit.zmv` is why. After its level ends, the game sits in
    // `$80:89D3`'s loop polling both pads for Start, which the movie never
    // presses. Both cores stayed there, and the run used to spend 2,900
    // passes of 2,000 frames each in it, which is the hang every write-up
    // since 2026-09-24 reported.
    //
    // Both sides stuck is the game waiting for something. One side stuck
    // while the other came back, on timelines still together, is the port
    // having taken the game somewhere the ROM did not, and that fails.
    if (!ref_ok || !nat_ok) {
      unsynced++;
      unsynced_at = pass;
      unsynced_pc_ref = (uint32_t)ref.snes->cpu->k << 16 | ref.snes->cpu->pc;
      unsynced_pc_nat = (uint32_t)nat.snes->cpu->k << 16 | nat.snes->cpu->pc;
      unsynced_one_side = ref_ok != nat_ok && parted_at < 0;
      unsynced_stock = !ref_ok;
      if (unsynced_one_side) rc = 1;
      break;
    }

    // Positive means the substituted core has spent more time reaching the same
    // point in the game — the budgets over-paying — and negative means the
    // opposite. Sampled at the `WAI`, so both sides are at the same instruction
    // of the same pass and the difference is the clocks alone.
    drift = (long long)nat.snes->cycles - (long long)ref.snes->cycles;
    if (parted_at < 0) {
      ref_len_prev = ref_len;
      nat_len_prev = nat_len;
      ref_len = (long long)ref.snes->cycles - ref_at;
      nat_len = (long long)nat.snes->cycles - nat_at;
    }
    ref_at = (long long)ref.snes->cycles;
    nat_at = (long long)nat.snes->cycles;
    if (parted_at < 0) {
      const long long step = drift - drift_prev;
      // Kept as they stood without this pass. On every pass but one that is
      // a reading nobody asks for; on the pass that parts it is the only one
      // worth having, and by then this pass cannot be taken back out.
      steady.drift = drift_worst;
      steady.jump = drift_jump;
      steady.jump_pass = drift_jump_pass;
      steady.sum = drift_sum;
      steady.n = drift_n;
      if (step > drift_jump) {
        drift_jump = step;
        drift_jump_pass = pass;
      }
      if (llabs(drift) > llabs(drift_worst)) drift_worst = drift;
      drift_sum += llabs(step);
      drift_n++;
    }
    drift_prev = drift;

    // Where this run stops being able to prove anything, and why it is a
    // property of the method rather than a bug in the port.
    //
    // Most scheduler passes are a frame — 357,368 cycles, to the cycle, over
    // hundreds of them in a row. The exception is a pass that leaves the WAI
    // loop altogether, which is a level load, and those are enormous. On
    // `level53.zmv` the pass that parts took 176,883,258 cycles stock and
    // 177,280,750 native: 495 frames, against 357,368 for the pass before it.
    // That is where the comparison ends on every movie in this corpus, and the
    // report above prints both lengths so it no longer has to be guessed at.
    //
    // **Two routines end thirty-nine of the forty-three.** Substituting
    // `lzss_decompress` alone reproduces 393,026 of level 53's 397,492 cycles
    // of drift — 98.9%, all of it inside that one pass — while over the other
    // 1,173 passes it is 32 cycles out in total. `camera_follow` alone does the
    // same to the six `level21` movies, which `-x lzss_decompress` does not move
    // at all. Exclude both and 39 of the 43 run their movie to the end; across
    // the corpus, compared scheduler passes go from 42,980 to 172,647.
    //
    // The four that are left are `level25`, `-2p`, `-heavy` and `-lane`, and
    // they are a different thing entirely — the only ones in the corpus that
    // part the way this comment used to say they all did. `level25` parts at
    // pass 1,972 on a pass of 491,628 cycles stock against 461,972 native, 1.38
    // frames and 1.29, with the accumulated drift at -69,790. That is a busy
    // gameplay pass genuinely sitting on the boundary, tipped by the models
    // being tens of thousands of cycles cheap — and it is the one case here
    // where a better model is the fix.
    //
    // **It is not decided by tens of cycles**, which is what this comment used
    // to say. Take 200,000 off the five budgets and the drift moves by two, from
    // 393,026 to 393,028, and the pass overruns exactly as before. Somewhere
    // between 350,000 and 400,000 — about a frame — it stops overrunning, and
    // the parting then moves to a different pass rather than going away. So what
    // the load contains is a wait that quantises in frames, and the cost model
    // does not decide the drift: it decides which side of one boundary a
    // 55-million-cycle decompression finishes on.
    //
    // (The five calls on level 1 took 1,692,780 / 6,476,638 / 10,031,990 /
    // 13,661,234 / 26,981,846 cycles against the ROM's own 1,692,786 /
    // 6,476,668 / 10,032,038 / 13,661,174 / 26,981,744 — six cycles out on the
    // first and a hundred and two on the last. That is still the model's error
    // and it is still that small. It is simply not what ends the run.)
    //
    // So for the level loads — which is 39 of the 43 — the window is not a
    // cost-model problem and no achievable model accuracy buys it back. That is
    // the conclusion this comment reached before, now for a measured reason
    // instead of a supposed one, and narrowed: it holds for the loads and not
    // for the four gameplay partings above, which is the distinction it was
    // missing. `-x` is the switch that separates them.
    //
    // Nothing can be realigned. Aligning on `$16` costs the lagging side an
    // extra scheduler pass, which puts `sched_tick` out by one instead: the two
    // clocks genuinely disagree, because one core really did run a pass in two
    // frames and the other in one. They are not computing different answers,
    // they are running different timelines of the same game — the difference
    // between a console that dropped a frame and one that did not.
    //
    // So the comparison stops here and says so. Everything before this point is
    // a real result; everything after would be frame N against frame N+1. Both
    // cores keep running, because the call counts, coverage and census below are
    // still worth having.
    //
    // Comparing anyway, once, to see what it looks like now that the models are
    // what they are: 162 bytes at the parting and up to 255 later, against 16
    // before it. Not thousands, and recognisably a frame rather than a fault —
    // `$16` off by one, and the counters downstream of it off by one with it.
    // But it is a real divergence, not an artefact: an extra NMI means an extra
    // `thread_tick_waits`, so a sleeping thread wakes a tick early and the game
    // goes on differing from there. There is no filter that keeps the frame out
    // and lets a wrong answer through, which is what would be needed.
    // Once parted, permanently: the counters can come back level later if the
    // other side overruns too, and comparing then would be worse than not
    // comparing at all — the frame numbers would agree while the game states
    // behind them had spent a hundred frames apart.
    uint16_t frame_ref = side_frame(&ref), frame_nat = side_frame(&nat);
    if (parted_at >= 0 || frame_ref != frame_nat) {
      if (parted_at < 0) {
        parted_at = pass;
        drift_at_parting = drift;
        printf("\nThe two timelines part at pass %ld: stock is on frame %u and\n"
               "native on frame %u, so one of them overran vblank on a pass the\n"
               "other did not. Nothing past here is comparable — see the note in\n"
               "cosim_lockstep(). %ld passes were compared before it.\n",
               pass, frame_ref, frame_nat, compared);
        printf("The two clocks were %+lld cycles apart there — %.2f of a frame —\n"
               "having reached %+lld at their furthest, and the largest single\n"
               "pass added %lld at pass %ld.\n",
               drift_at_parting, (double)drift_at_parting / COSIM_FRAME_CYCLES, drift_worst,
               drift_jump, drift_jump_pass);
        if (steady.n > 0)
          printf("Without that pass — over the %ld the two timelines shared — the\n"
                 "clocks reached %+lld apart, no single pass moved them by more\n"
                 "than %lld (pass %ld), and the mean pass moved them %.1f.\n"
                 "That is the port's steady state. The rest of the figure above\n"
                 "is the frame one side waited for, arriving all at once.\n",
                 steady.n, steady.drift, steady.jump, steady.jump_pass,
                 (double)steady.sum / (double)steady.n);
        printf("That pass took %lld cycles stock and %lld native, %.2f\n"
               "and %.2f frames, against %lld and %lld on the pass before.\n",
               ref_len, nat_len, (double)ref_len / COSIM_FRAME_CYCLES,
               (double)nat_len / COSIM_FRAME_CYCLES, ref_len_prev,
               nat_len_prev);
      }
      continue;
    }
    compared++;

    uint32_t differ = 0, unexplained = 0;
    for (uint32_t i = 0; i < WRAM_SIZE; i++) {
      if (ref.snes->ram[i] == nat.snes->ram[i]) {
        // Agreed again: whatever went stale here has been overwritten by both
        // sides, so it stops being excusable. Keeping the set tight matters —
        // a byte marked stale forever would mask a genuine divergence later.
        nat.cosim.priv->stale[i] = 0;
        continue;
      }
      differ++;
      if (!accounted_for(&nat.cosim, i)) unexplained++;
    }
    explained_only += (differ > 0 && unexplained == 0) ? 1 : 0;

    char vbuf[96];
    if (video_differs(ref.snes, nat.snes, vbuf, sizeof vbuf)) {
      if (video_first < 0) {
        video_first = pass;
        memcpy(video_what, vbuf, sizeof video_what);
        printf("First video difference at pass %ld: %s\n", pass, vbuf);
      }
      video_passes++;
      rc = 1;
    }

    uint32_t ref_sp = ref.snes->ram[W_NMI_SAVED_SP] |
                      (uint32_t)ref.snes->ram[W_NMI_SAVED_SP + 1] << 8;
    uint32_t nat_sp = nat.snes->ram[W_NMI_SAVED_SP] |
                      (uint32_t)nat.snes->ram[W_NMI_SAVED_SP + 1] << 8;
    if (ref_sp != nat_sp) {
      uint32_t gap = ref_sp > nat_sp ? ref_sp - nat_sp : nat_sp - ref_sp;
      nmi_drift++;
      if (gap > nmi_drift_worst) nmi_drift_worst = gap;
    }

    if (differ == 0) continue;

    // The first divergence gets described in full, and then the run *keeps
    // going*. Whether a difference is inert or fatal is the whole question, and
    // stopping at the first byte answers it by assumption: dead stack a routine
    // pushed and abandoned stays a fixed handful of bytes forever, while a
    // wrong answer feeds back into the game and spreads within a frame or two.
    if (!reported) {
      char buf[32];
      printf("First difference at pass %ld — %u byte%s:\n", pass, differ,
             differ == 1 ? "" : "s");
      uint32_t shown = 0;
      for (uint32_t i = 0; i < WRAM_SIZE && shown < 16; i++) {
        if (ref.snes->ram[i] == nat.snes->ram[i]) continue;
        printf("    %s  stock $%02X, native $%02X   %s\n",
               wram_str(i, buf, sizeof buf), ref.snes->ram[i], nat.snes->ram[i],
               accounted_for(&nat.cosim, i)
                   ? "(dead: a push the port never made, or declared scratch)"
                   : "*** unexplained ***");
        shown++;
      }
      reported = true;
    }
    // ...and separately, the first pass carrying a difference nothing accounts
    // for. That is a different event from the first difference and the one that
    // matters: dead stack shows up early and stays inert, so a run that ends
    // badly did something *between* the two, and the gap is where to look.
    if (unexplained > 0 && !reported_bad) {
      char buf[32];
      printf("\nFirst *unaccounted* difference at pass %ld — %u of %u byte%s:\n",
             pass, unexplained, differ, differ == 1 ? "" : "s");
      uint32_t shown = 0;
      for (uint32_t i = 0; i < WRAM_SIZE && shown < 16; i++) {
        if (ref.snes->ram[i] == nat.snes->ram[i]) continue;
        if (accounted_for(&nat.cosim, i)) continue;
        printf("    %s  stock $%02X, native $%02X\n", wram_str(i, buf, sizeof buf),
               ref.snes->ram[i], nat.snes->ram[i]);
        shown++;
      }
      reported_bad = true;
    }
    if (unexplained > 0 && unexplained >= worst_unexplained) {
      // Keep the worst offender's addresses; a summary that says "5 bytes were
      // unexplained" without saying which is not a finding, it is a rumour.
      worst_unexplained_pass = pass;
      worst_unexplained_n = 0;
      for (uint32_t i = 0; i < WRAM_SIZE && worst_unexplained_n < 8; i++) {
        if (ref.snes->ram[i] == nat.snes->ram[i]) continue;
        if (accounted_for(&nat.cosim, i)) continue;
        worst_unexplained_ref[worst_unexplained_n] = ref.snes->ram[i];
        worst_unexplained_nat[worst_unexplained_n] = nat.snes->ram[i];
        worst_unexplained_at[worst_unexplained_n++] = i;
      }
    }
    if (unexplained > 0) rc = 1;
    if (differ > worst) worst = differ;
    if (unexplained > worst_unexplained) worst_unexplained = unexplained;
    diverged_frames++;
    last_differ = differ;
  }

  if (diverged_frames == 0) {
    printf("Identical at all %ld compared scheduler passes.\n", compared);
  } else {
    printf("\n%ld of %ld compared passes differed; at most %u byte%s at once,\n"
           "%u at the end of the run.\n",
           diverged_frames, compared, worst, worst == 1 ? "" : "s", last_differ);
    if (rc == 0)
      printf("Every one, on all %ld passes, was inside the stacks "
             "($7E:%04X-$7E:%04X)\n"
             "or a declared scratch byte. No byte of live game state ever differed.\n",
             explained_only, nat.cosim.priv->stack_lo, STACK_AREA_HI - 1);
    else {
      char buf[32];
      printf("Up to %u byte%s could not be accounted for — worst at pass %ld:\n",
             worst_unexplained, worst_unexplained == 1 ? "" : "s",
             worst_unexplained_pass);
      for (int i = 0; i < worst_unexplained_n; i++)
        printf("    %s  stock $%02X, native $%02X\n",
               wram_str(worst_unexplained_at[i], buf, sizeof buf),
               worst_unexplained_ref[i], worst_unexplained_nat[i]);
    }
  }
  if (video_passes == 0)
    printf("VRAM, CGRAM, OAM and the scroll agreed on every compared pass.\n");
  else
    printf("VRAM, CGRAM, OAM or the scroll differed on %ld of %ld compared\n"
           "passes, first at pass %ld: %s\n",
           video_passes, compared, video_first, video_what);
  if (parted_at >= 0)
    printf("Comparison stopped at pass %ld of %d, where the timelines parted.\n",
           parted_at, frames);
  else if (drift_n > 0)
    printf("The timelines never parted. Over %ld passes the clocks reached\n"
           "%+lld cycles apart, no single pass moved them by more than %lld\n"
           "(pass %ld), and the mean pass moved them %.1f.\n",
           drift_n, drift_worst, drift_jump, drift_jump_pass,
           (double)drift_sum / (double)drift_n);
  if (nmi_drift > 0)
    printf("NMI landed at a different call depth on %ld of %ld passes, by at\n"
           "most %u bytes of stack — the cycle budget being an estimate, made\n"
           "visible. Nothing reads nmi_saved_sp outside the NMI that wrote it.\n",
           nmi_drift, compared, nmi_drift_worst);
  if (booted > 0)
    printf("%ld pass%s spent booting, before there was a scheduler to sync on.\n",
           booted, booted == 1 ? "" : "es");
  if (unsynced_at >= 0 && unsynced_one_side)
    printf("Run stopped at pass %ld of %d: the %s core never came back to the\n"
           "WAI within 1,000 frames, and the other did. It was at $%02X:%04X.\n"
           "The port took the game somewhere the ROM did not.\n",
           unsynced_at, frames, unsynced_stock ? "stock" : "native",
           (unsigned)((unsynced_stock ? unsynced_pc_ref : unsynced_pc_nat) >> 16),
           (unsigned)((unsynced_stock ? unsynced_pc_ref : unsynced_pc_nat) &
                      0xffff));
  else if (unsynced_at >= 0)
    printf("Run stopped at pass %ld of %d: neither core came back to the WAI\n"
           "within 1,000 frames. The game had left the scheduler, stock at\n"
           "$%02X:%04X and native at $%02X:%04X, most likely waiting for input\n"
           "the movie never gives.\n",
           unsynced_at, frames, (unsigned)(unsynced_pc_ref >> 16),
           (unsigned)(unsynced_pc_ref & 0xffff),
           (unsigned)(unsynced_pc_nat >> 16),
           (unsigned)(unsynced_pc_nat & 0xffff));
  cosim_report(&nat.cosim);
  // ...and what fraction of the run that table represents. The native side is
  // the one to ask: the reference side has an empty mask by construction, so
  // its share is zero and saying so would be a fact about the control, not
  // about the port.
  cosim_share_report(&nat.cosim);
  cosim_takeover_report(&nat.cosim, 40);

  movie_free(&ref.movie);
  movie_free(&nat.movie);
  cosim_free(&nat.cosim);
  cosim_free(&ref.cosim);
  snes_free(nat.snes);
  snes_free(ref.snes);
  return rc;
}
