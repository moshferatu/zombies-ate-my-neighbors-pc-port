#include "port/apu.h"

#include <stddef.h>

#include "port/coverage.h"

// The one APU. See the header for why this is a file-scope pointer and not a
// parameter.
static const ApuPorts* g_apu;

void apu_attach(const ApuPorts* ports) { g_apu = ports; }

// ---------------------------------------------------------------------------
// $80:CCC8  apu_send
// ---------------------------------------------------------------------------

void apu_send(Wram* w, uint16_t a, uint16_t x, ApuSendRegs* out) {
  // `SEP #$30 : LDY $1E`. Eight bits wide for the whole routine, so the counter
  // is one byte and it wraps at 256 — which is the whole protocol: the SPC
  // acknowledges by copying it back, and a byte is plenty because the CPU never
  // has more than one command outstanding. It is also the instruction that makes
  // the two callers' register widths stop mattering; see the header.
  uint8_t seq = wram_r8(w, W_APU_SEQ);
  uint8_t cmd = (uint8_t)x, param = (uint8_t)a;

  // `CPY $2143 : BNE` — the wait — then `STX $2142 : STA $2141 : INY : STY
  // $2143`. All four instructions are on the host's side of the line, in that
  // order, and a port with no APU attached simply skips them.
  if (g_apu && g_apu->send) g_apu->send(g_apu->ctx, seq, cmd, param);

  // `STY $1E`. The counter advances whether or not anybody was listening,
  // because it is game state and not hardware state — the ROM would have
  // written it too.
  uint8_t next = (uint8_t)(seq + 1);
  wram_w8(w, W_APU_SEQ, next);

  if (!out) return;
  // A is read by `STA $2141` and never written, so the whole 16-bit register
  // comes back exactly as it went in — high byte included, whatever it happens
  // to hold. On the uploader's path that is the high half of a pointer word left
  // over from `$80:CC84  LDA $80CCE0,X`; it is junk, and it is *preserved* junk.
  out->a = a;
  // X likewise, except that `SEP #$30` clears the high byte of an index register
  // on the way in. A caller that arrived 8 bits wide had it cleared already.
  //
  // **This mask is transcribed, not diffed, and nothing can check it.** Deleting
  // it passes all 23,632 calls on every movie, because the six call sites in the
  // ROM are `LDX #$0001`, `#$0002`, `#$0006`, `#$0008`, `#$000A` and `#$0013` —
  // every one of them a small constant whose high byte is already zero. So the
  // one place register width could still have shown through is a place no caller
  // ever puts anything. Same shape as the doubled-id index in
  // `src/port/collide.c`: not a branch, so no coverage mark can express it, and
  // the only defence is to write it down. Found by perturbation.
  out->x = x & 0xff;
  // Y is the post-increment counter, one byte wide, wrapping at 256 — and the
  // wrap is real rather than theoretical. Returning a 16-bit `seq + 1` instead
  // passes 251 calls and fails on **call 256** with `Y: ROM $0000, port $0100`,
  // which no sound effect would ever have shown: it takes an uploader sending
  // 23,820 commands in a row to go round the counter, and it goes round 93 times.
  out->y = next;
  // `INY` is genuinely the last flag-setting instruction here — unlike in
  // `apu_play_sfx`, where a `PLD` follows and takes them over — so N and Z
  // describe the new sequence counter.
  out->n = (next & 0x80) != 0;
  out->z = next == 0;
  // Carry is the wait's: `CPY $2143 : BNE` only falls through when the two are
  // equal, and equal sets carry. Set on every exit, because the SPC answered.
  out->c = true;
}

// ---------------------------------------------------------------------------
// $80:CC3B  apu_play_sfx
// ---------------------------------------------------------------------------

void apu_play_sfx(Wram* w, uint16_t id, uint16_t caller_dp, ApuSfxRegs* out) {
  // `PHD : PEA $0000 : PLD`. `apu_send` reads `$1E` on direct page zero no
  // matter who called it, which is why `W_APU_SEQ` is an address in
  // `port/wram.h` rather than an offset in `port/collide.h`: it is a global,
  // not a field of whichever thread happens to be making the noise.
  apu_send(w, id, APU_CMD_PLAY_SFX, NULL);

  // `REP #$30 : PLD : RTL`, and every one of these comes out of that.
  //
  // A survives untouched — `SEP #$30` hides its high byte rather than clearing
  // it, and the low byte is only ever read by the `STA $2141`.
  out->a = id;
  // X was `LDX #$0001` sixteen bits wide, then narrowed to 8 and widened back.
  // Narrowing an index register *clears* its high byte, so what returns is the
  // command, zero-extended — which happens to be the same word that went in.
  out->x = APU_CMD_PLAY_SFX;
  // Y is the post-increment counter, and it came back through the same
  // narrowing, so it is the byte and not a word.
  out->y = wram_r8(w, W_APU_SEQ);

  // N and Z are the `PLD`'s, not the `INY`'s. That is easy to get wrong from
  // the listing — `INY` is visibly the last arithmetic in the routine — but
  // `PLD` sets both from the 16-bit value it pulls, and it runs two
  // instructions later. So the flags a caller sees describe *its own direct
  // page*.
  out->n = (caller_dp & 0x8000) != 0;
  out->z = caller_dp == 0;
  // Carry is the wait's. `CPY $2143` leaves the loop only when the two are
  // equal, and equal sets carry; nothing after it touches C. So this is set on
  // every exit, and it is set because the SPC answered.
  out->c = true;
}

// ---------------------------------------------------------------------------
// $80:CC13, $80:CC27  a command with its argument built in
// ---------------------------------------------------------------------------

void apu_fixed_command(Wram* w, uint8_t cmd, uint16_t caller_dp,
                       ApuSfxRegs* out) {
  if (cmd == APU_CMD_PLAY_SFX) {
    PORT_COVER(apu_fixed_1);
  } else {
    PORT_COVER(apu_fixed_2);
  }
  apu_send(w, APU_FIXED_PARAM, cmd, NULL);
  // As `apu_play_sfx` leaves them: the registers narrowed and widened again,
  // N and Z from the `PLD`, carry from the wait.
  out->a = APU_FIXED_PARAM;
  out->x = cmd;
  out->y = wram_r8(w, W_APU_SEQ);
  out->n = (caller_dp & 0x8000) != 0;
  out->z = caller_dp == 0;
  out->c = true;
}

// ---------------------------------------------------------------------------
// $80:CCBF  apu_next_byte
// ---------------------------------------------------------------------------

void apu_next_byte(Wram* w, const Rom* rom, uint16_t in_a, ApuNextRegs* out) {
  // `LDA [$18]`. Three bytes on direct page zero, and the bank is the third —
  // read but never written, which is what makes the wrap below a wrap.
  uint16_t lo = wram_r8(w, W_APU_SRC);
  uint16_t hi = wram_r8(w, W_APU_SRC + 1);
  uint8_t bank = (uint8_t)wram_r8(w, W_APU_SRC_BANK);
  uint32_t at = ((uint32_t)bank << 16) | (uint32_t)((hi << 8) | lo);

  uint32_t avail = 0;
  const uint8_t* p = rom_ptr(rom, at, &avail);
  // Every set the uploader walks lives in ROM, so this is the only reading
  // this routine can do. A pointer the host could not resolve reads as zero
  // rather than trapping, which is what `rom_word` does two files over.
  uint8_t byte = (p && avail) ? *p : 0;

  // `INC $18 : BNE +2 : INC $19` — eight bits at a time, so the carry is a
  // branch and the bank is out of reach. Whether the second `INC` runs is the
  // only decision in the routine and it decides the flags, so it is a site.
  lo = (uint16_t)((lo + 1) & 0xffu);
  wram_w8(w, W_APU_SRC, (uint8_t)lo);
  uint16_t last = lo;
  if (lo == 0) {
    PORT_COVER(apu_src_wrap);
    hi = (uint16_t)((hi + 1) & 0xffu);
    wram_w8(w, W_APU_SRC + 1, (uint8_t)hi);
    last = hi;
  } else {
    PORT_COVER(apu_src_step);
  }

  if (!out) return;
  // The high byte is the caller's, untouched: `SEP #$30` hid it and the 8-bit
  // `LDA` could not have written it. Same shape as `apu_send`'s A.
  out->a = (uint16_t)((in_a & 0xff00u) | byte);
  // ...and N and Z are the surviving `INC`'s, which is the cursor rather than
  // the byte. On the wrapping call `INC $18` set Z, and then `INC $19` took the
  // flags straight back off it.
  out->n = (last & 0x80u) != 0;
  out->z = last == 0;
}

// ---------------------------------------------------------------------------
// The uploads, traced
// ---------------------------------------------------------------------------
//
// Written against the whole CPU (`port/cpu.h`), because they push onto the
// stack and leave the status byte as the ROM does. Their registers are dead
// afterwards, though, so the bytes they move are named here rather than
// carried through A:
//
//   * a set returns to `$80:CBE4`, which pulls A back, or to `$80:CBF1` or
//     `$80:CC07`, which send a command (`LDX`, and `$80:CCC8` loads Y). Only
//     A goes on: its low byte as that command's argument, and the whole of
//     it out of the `RTL` after. So `apu_load_set` hands over A;
//   * the boot's caller, at `$80:815F`, loads A and Y before it reads them and
//     calls a routine that loads X. So `apu_boot` hands over nothing.

static void sep(PortCpu* c, uint8_t bits) { set_p(c, (uint8_t)(c->p | bits)); }

// Where `[$18]` points: three bytes on direct page zero.
static uint32_t apu_src(const Wram* w) {
  return (uint32_t)wram_r8(w, W_APU_SRC) |
         (uint32_t)wram_r8(w, W_APU_SRC + 1) << 8 |
         (uint32_t)wram_r8(w, W_APU_SRC_BANK) << 16;
}

static void jsr(Wram* w, PortCpu* c, HwTrace* t, uint16_t ret) {
  hw_run(t, APU_JSR);
  push16(w, c, ret);
  hw_stack(t, c->s);
}

static void rts(const Wram* w, PortCpu* c, HwTrace* t) {
  hw_run(t, APU_RTS);
  (void)pull16(w, c);
  hw_stack(t, c->s);
}

// `$80:CCC8` from its first instruction to its `RTS`, not included: `cmd` to
// the command port and `param` to the argument's, once the SPC has echoed the
// count, and the count one on. Returns the new count, which the ROM leaves in
// Y. The registers are 8 bits wide from here, carry is the wait's and N and Z
// are the count's.
static uint8_t send_body(Wram* w, PortCpu* c, HwTrace* t, uint8_t cmd,
                         uint8_t param) {
  hw_run(t, AS_HEAD);
  sep(c, PORT_P_M | PORT_P_X);
  const uint8_t seq = wram_r8(w, W_APU_SEQ);
  hw_wait8(t, APU_PORT_SEQ, seq);
  hw_run(t, AS_STORE);
  hw_w8(t, APU_PORT_CMD, cmd);
  hw_run(t, AS_STORE);
  hw_w8(t, APU_PORT_PARAM, param);
  hw_run(t, AS_INY);
  const uint8_t next = (uint8_t)(seq + 1);
  hw_w8(t, APU_PORT_SEQ, next);
  hw_run(t, AS_TAIL);
  wram_w8(w, W_APU_SEQ, next);
  set_c(c, true);
  set_nz8(c, next);
  return next;
}

void apu_send_traced(Wram* w, PortCpu* c, HwTrace* t) {
  // `SEP #$30` clears X's high byte before the command is taken from it.
  sep(c, PORT_P_M | PORT_P_X);
  c->y = send_body(w, c, t, (uint8_t)c->x, (uint8_t)c->a);
  c->pc = APU_SEND_EXIT;
}

// `JSR $CCBF`: the next byte of the set, the same as `apu_next_byte`, with the
// byte's price depending on where it is.
static uint8_t next_byte(Wram* w, const Rom* rom, PortCpu* c, HwTrace* t,
                         uint16_t ret) {
  jsr(w, c, t, ret);
  const uint32_t at = apu_src(w);
  hw_run(t, bus_fast(at) ? NB_READ_FAST : NB_READ_SLOW);
  const uint8_t v = bus_r8(w, rom, at);
  const uint8_t lo = (uint8_t)(wram_r8(w, W_APU_SRC) + 1u);
  wram_w8(w, W_APU_SRC, lo);
  if (lo != 0) {
    hw_run(t, NB_STEP);
  } else {
    hw_run(t, NB_CARRY);
    wram_w8(w, W_APU_SRC + 1, (uint8_t)(wram_r8(w, W_APU_SRC + 1) + 1u));
  }
  rts(w, c, t);
  return v;
}

// `JSR $CCC8`.
static void send(Wram* w, PortCpu* c, HwTrace* t, uint16_t ret, uint8_t cmd,
                 uint8_t param) {
  jsr(w, c, t, ret);
  (void)send_body(w, c, t, cmd, param);
  rts(w, c, t);
}

// `LDA $1C : BNE +2 : DEC $1D : + DEC $1C : LDA $1C : ORA $1D`: the block's
// count taken down one. Whether any is left.
static bool count_down(Wram* w, HwTrace* t) {
  if (wram_r8(w, W_APU_BLOCK_LEFT) != 0) {
    PORT_COVER(apu_set_count);
    hw_run(t, LS_COUNT);
  } else {
    PORT_COVER(apu_set_borrow);
    hw_run(t, LS_BORROW);
    wram_w8(w, W_APU_BLOCK_LEFT + 1,
            (uint8_t)(wram_r8(w, W_APU_BLOCK_LEFT + 1) - 1u));
  }
  hw_run(t, LS_DEC);
  wram_w8(w, W_APU_BLOCK_LEFT, (uint8_t)(wram_r8(w, W_APU_BLOCK_LEFT) - 1u));
  const bool more =
      (wram_r8(w, W_APU_BLOCK_LEFT) | wram_r8(w, W_APU_BLOCK_LEFT + 1)) != 0;
  if (more) hw_run(t, LS_MORE);
  return more;
}

void apu_load_set_traced(Wram* w, const Rom* rom, PortCpu* c, HwTrace* t) {
  // The set's entry in the table, four bytes a set: where it is, and its bank
  // in the byte after. Both `ASL`s shift a byte, so carry comes out clear.
  hw_run(t, LS_HEAD);
  const uint16_t entry = (uint16_t)((c->a & 0x00ffu) * 4u);
  wram_w16(w, W_APU_SRC_BANK, rom_word(rom, APU_SET_TABLE + 2u + entry));
  const uint16_t from = rom_word(rom, APU_SET_TABLE + entry);
  wram_w16(w, W_APU_SRC, from);
  sep(c, PORT_P_M | PORT_P_X);
  set_c(c, false);

  for (;;) {
    // `$80:CC92`: the block's count, low byte then high.
    const uint8_t lo = next_byte(w, rom, c, t, 0xcc94);
    hw_run(t, LS_LO);
    wram_w8(w, W_APU_BLOCK_LEFT, lo);
    const uint8_t hi = next_byte(w, rom, c, t, 0xcc99);
    hw_run(t, LS_HI);
    wram_w8(w, W_APU_BLOCK_LEFT + 1, hi);
    const uint8_t any = (uint8_t)(hi | wram_r8(w, W_APU_BLOCK_LEFT));
    // The `$0000` that ends the set, and the only way this routine leaves.
    // A still has the high byte of where the set was: every load since was
    // 8 bits wide.
    if (any == 0) {
      PORT_COVER(apu_set_end);
      hw_run(t, LS_END);
      c->a = (uint16_t)(from & 0xff00u);
      set_nz8(c, 0);
      c->pc = APU_LOAD_SET_EXIT;
      return;
    }
    // Command $0A, with the two halves of the count `ORA`ed together.
    PORT_COVER(apu_set_block);
    hw_run(t, LS_BLOCK);
    send(w, c, t, 0xcca5, APU_CMD_BLOCK, any);
    // `$80:CCA6`: each byte under command $06.
    do {
      const uint8_t v = next_byte(w, rom, c, t, 0xcca8);
      hw_run(t, LS_BYTE);
      send(w, c, t, 0xccad, APU_CMD_BYTE, v);
    } while (count_down(w, t));
    hw_run(t, LS_NEXT);
  }
}

// `MVN $7F,bank`: `n` bytes from `bank:from` to `$7F:to`.
static void mvn(Wram* w, const Rom* rom, HwTrace* t, uint8_t bank,
                uint16_t from, uint16_t to, uint32_t n) {
  if (n > 0xffffu) hw_run_n(t, AB_MVN, 0xffffu);
  hw_run_n(t, AB_MVN, (uint16_t)(n > 0xffffu ? n - 0xffffu : n));
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t v = bus_r8(w, rom, (uint32_t)bank << 16 | (uint16_t)(from + i));
    wram_w8(w, 0x10000u | (uint16_t)(to + i), v);
  }
}

// A byte of the driver's image, which `$18` points at.
static uint8_t image_byte(const Wram* w, const Rom* rom, uint32_t src,
                          uint16_t at) {
  return bus_r8(w, rom, (src + at) & 0xffffffu);
}

static uint16_t image_word(const Wram* w, const Rom* rom, uint32_t src,
                           uint16_t at) {
  return bus_r16(w, rom, (src + at) & 0xffffffu);
}

// `$80:CB61`, from its first instruction to its `RTS`, which it executes: the
// caller's `JSR` has pushed the return address already. The SPC700's boot ROM
// takes each block as its size and destination, with a kick byte on `$2140`,
// and then its bytes one at a time, each under a counter it echoes back. The
// status byte is pushed on the way in and pulled on the way out.
static void ipl_upload(Wram* w, const Rom* rom, PortCpu* c, HwTrace* t) {
  hw_run(t, IP_HEAD);
  push8(w, c, c->p);
  hw_stack(t, c->s);
  // The boot ROM says it is ready with `$BBAA` on the first two ports.
  hw_wait16(t, 0x2140, 0xbbaau);
  hw_run(t, IP_START);

  const uint32_t src = apu_src(w);
  uint16_t at = 0;
  uint8_t kick = 0xcc;
  for (;;) {
    // `$80:CB9D`: the kick kept on the stack, then a block's size and
    // destination. `$2141` is 1 for a block to write and 0 for the jump that
    // ends it all.
    hw_run(t, IP_HDR);
    push8(w, c, kick);
    hw_stack(t, c->s);
    const uint16_t size = image_word(w, rom, src, at);
    const uint16_t dest = image_word(w, rom, src, (uint16_t)(at + 2u));
    at = (uint16_t)(at + 4u);
    hw_w16(t, 0x2142, dest);
    hw_run(t, IP_FLAG);
    const bool block = size != 0;
    hw_w8(t, 0x2141, block ? 1 : 0);
    hw_run(t, IP_KICK);
    kick = pull8(w, c);
    hw_stack(t, c->s);
    hw_w8(t, 0x2140, kick);
    hw_wait8(t, 0x2140, kick);
    if (!block) break;

    // `$80:CB77`: the first byte goes with a counter of zero, and each after
    // it with the next, once the SPC has echoed the last.
    PORT_COVER(ipl_block);
    hw_run(t, IP_FIRST);
    uint8_t n = 0;
    hw_w16(t, 0x2140, (uint16_t)(image_byte(w, rom, src, at) << 8 | n));
    at = (uint16_t)(at + 1u);
    for (uint16_t left = (uint16_t)(size - 1u); left != 0; left--) {
      hw_run(t, IP_NEXT);
      const uint8_t v = image_byte(w, rom, src, at);
      at = (uint16_t)(at + 1u);
      hw_wait8(t, 0x2140, n);
      hw_run(t, IP_SEND);
      n++;
      hw_w16(t, 0x2140, (uint16_t)(v << 8 | n));
    }
    // `$80:CB94`: the last byte's echo, then the next kick is the counter
    // plus four (the wait leaves carry set for the `ADC #$03`), and never
    // zero. No site on the second go: it runs only when a block's last
    // counter is `$FC`, and the driver's two blocks end on `$B6` and `$C2`,
    // so no input reaches it.
    hw_run(t, IP_ENDB);
    hw_wait8(t, 0x2140, n);
    hw_run(t, IP_ADC);
    kick = (uint8_t)(n + 4u);
    if (kick == 0) {
      hw_run(t, IP_BEQ_T);
      hw_run(t, IP_ADC);
      kick = 4;
    }
    hw_run(t, IP_BEQ_N);
  }
  PORT_COVER(ipl_done);
  hw_run(t, IP_DONE);
  set_p(c, pull8(w, c));
  (void)pull16(w, c);
  hw_stack(t, c->s);
}

// A byte of the set table, or zero where the host has no ROM.
static uint8_t table_byte(const Rom* rom, uint32_t at) {
  uint32_t avail = 0;
  const uint8_t* p = rom_ptr(rom, at, &avail);
  return p && avail ? *p : 0;
}

void apu_boot_traced(Wram* w, const Rom* rom, PortCpu* c, HwTrace* t) {
  // `REP #$30 : PHB`, and the driver copied to `$7F:0000` in two pieces.
  hw_run(t, AB_HEAD);
  push8(w, c, c->db);
  hw_stack(t, c->s);
  mvn(w, rom, t, 0x91, 0x8000, 0x0000, 0x8000);
  hw_run(t, AB_MID);
  mvn(w, rom, t, 0x95, 0xba3d, 0x8000, 0x1a86);

  // `PLB`, the count back to zero, `$18` pointed at the copy from the first
  // entry of the set table, and `JSR $CB61`. The status byte the upload
  // pushes is the accumulator 8 bits wide and the index 16, with N and Z
  // from the entry's bank byte.
  hw_run(t, AB_POINT);
  c->db = pull8(w, c);
  wram_w8(w, W_APU_SEQ, 0);
  for (uint32_t i = 0; i < 3; i++)
    wram_w8(w, W_APU_SRC + i, table_byte(rom, APU_SET_TABLE + i));
  set_p(c, (uint8_t)((c->p | PORT_P_M) & ~PORT_P_X));
  set_nz8(c, table_byte(rom, APU_SET_TABLE + 2u));
  push16(w, c, 0xcb4f);
  hw_stack(t, c->s);
  ipl_upload(w, rom, c, t);

  // `LDA #$00` into all four ports, and `REP #$30 : RTL`.
  hw_run(t, AB_ZERO);
  for (uint16_t port = 0x2140; port < 0x2144; port++) {
    if (port != 0x2140) hw_run(t, AS_STORE);
    hw_w8(t, port, 0);
  }
  hw_run(t, AB_REP);
  c->p = (uint8_t)(c->p & ~(PORT_P_M | PORT_P_X));
  set_nz8(c, 0);
  c->pc = APU_BOOT_EXIT;
}

// --- Between the uploads -----------------------------------------------------

static void wide_registers(PortCpu* c) {
  c->p = (uint8_t)(c->p & ~(PORT_P_M | PORT_P_X));
}

// `REP #$30 : PHD : PEA $0000 : PLD`, which every call into the sound begins
// with: the caller's page kept, and page zero put on.
static void page_zero(Wram* w, PortCpu* c) {
  wide_registers(c);
  push16(w, c, c->d);
  push16(w, c, 0);
  c->d = pull16(w, c);
  set_nz16(c, c->d);
}

// `REP #$30 : PLD`.
static void page_back(Wram* w, PortCpu* c) {
  wide_registers(c);
  c->d = pull16(w, c);
  set_nz16(c, c->d);
}

static void load_x(PortCpu* c, uint16_t v) {
  wide_registers(c);
  c->x = v;
  set_nz16(c, v);
}

void apu_song_begin(Wram* w, PortCpu* c) {
  PORT_COVER(apu_song_begin);
  page_zero(w, c);
  push16(w, c, c->x);
  c->pc = 0x80cbe1u;
}

void apu_song_sounds(Wram* w, PortCpu* c) {
  PORT_COVER(apu_song_sounds);
  wide_registers(c);
  const uint16_t sounds = pull16(w, c);
  wram_w16(w, W_APU_SOUNDS, sounds);
  set_c(c, false);
  c->a = adc16(c, sounds, APU_SOUND_SETS_FROM);
  c->pc = 0x80cbeeu;
}

void apu_song_play(Wram* w, PortCpu* c) {
  (void)w;
  PORT_COVER(apu_song_play);
  load_x(c, APU_CMD_SONG);
  c->pc = 0x80cbf6u;
}

void apu_song_end(Wram* w, PortCpu* c) {
  PORT_COVER(apu_song_end);
  page_back(w, c);
  c->pc = 0x80cbfcu;
}

void apu_sfx_bank_begin(Wram* w, PortCpu* c) {
  PORT_COVER(apu_sfx_bank_begin);
  page_zero(w, c);
  c->pc = 0x80cc04u;
}

void apu_sfx_bank_play(Wram* w, PortCpu* c) {
  (void)w;
  PORT_COVER(apu_sfx_bank_play);
  load_x(c, APU_CMD_SFX_BANK);
  c->pc = 0x80cc0cu;
}

void apu_sfx_bank_end(Wram* w, PortCpu* c) {
  PORT_COVER(apu_sfx_bank_end);
  page_back(w, c);
  c->pc = 0x80cc12u;
}

// `REP #$30 : PHD : PEA $0000 : PLD : SEP #$30 : LDX #$13`, to the send.
void apu_command_13(Wram* w, PortCpu* c) {
  PORT_COVER(apu_command_13);
  page_zero(w, c);
  set_p(c, (uint8_t)(c->p | PORT_P_M | PORT_P_X));
  c->x = APU_CMD_VOLUME;
  set_nz8(c, APU_CMD_VOLUME);
  c->pc = 0x80cc68u;
}

void apu_command_13_end(Wram* w, PortCpu* c) {
  PORT_COVER(apu_command_13_end);
  page_back(w, c);
  c->pc = 0x80cc6eu;
}

// `REP #$30 : PHA : SEP #$30 : LDX #$08`. The set's number is kept for the
// upload, and the command goes with its low byte.
void apu_set_announce(Wram* w, PortCpu* c) {
  PORT_COVER(apu_set_announce);
  wide_registers(c);
  push16(w, c, c->a);
  set_p(c, (uint8_t)(c->p | PORT_P_M | PORT_P_X));
  c->x = APU_CMD_SET;
  set_nz8(c, APU_CMD_SET);
  c->pc = 0x80cc76u;
}

void apu_set_announced(Wram* w, PortCpu* c) {
  PORT_COVER(apu_set_announced);
  wide_registers(c);
  c->a = pull16(w, c);
  set_nz16(c, c->a);
  c->pc = 0x80cc7cu;
}
