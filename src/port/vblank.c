#include "port/vblank.h"

#include "port/bossbg.h"  // the clear's four words
#include "port/coverage.h"
#include "port/frontend.h"  // W_FRAME_COUNT
#include "port/thread.h"    // the box's job queues the next

// What a job leaves in A and X is dead: the dispatcher's `LDX $12` and its
// next `LDA <slot>,X` load both before reading them, and the NMI loads both
// after `vram_queue_flush`. Y is not: neither dispatcher sets it, so a job's
// Y is the next job's, and these keep it as the ROM leaves it. The status
// byte is the ROM's too, N and Z set where each job leaves.

// `SEP #$20 : LDA #$01 : STA $420B : REP #$20`, the last instruction in the
// run after it.
static void dma_go(HwTrace* t) {
  hw_run(t, VBL_GO);
  hw_w8(t, 0x420b, 0x01);
}

void vram_queue_flush(Wram* w, PortCpu* c, HwTrace* t) {
  const uint16_t flags = wram_r16(w, W_RENDER_FLAGS);
  hw_run(t, VQ_HEAD);
  bit16(c, flags);  // V from bit 14 on every path
  if (flags & 0x4000u) {
    PORT_COVER(vram_flush_held);
    hw_run(t, VQ_BUSY);
    set_c(c, true);
    return;
  }
  const uint16_t count = wram_r16(w, W_VRAM_QUEUE_COUNT);
  if (count == 0) {
    PORT_COVER(vram_flush_empty);
    hw_run(t, VQ_EMPTY);
    set_nz16(c, 0);
    set_c(c, false);
    return;
  }
  PORT_COVER(vram_flush_sent);
  hw_run(t, VQ_START);
  hw_w16(t, 0x4300, 0x1801);
  hw_run(t, VQ_FIRST);
  for (uint16_t at = 0;;) {
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x4302, wram_r16(w, W_VRAM_QUEUE_SRC + at));
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x4304, wram_r16(w, W_VRAM_QUEUE_BANK + at));
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x2116, wram_r16(w, W_VRAM_QUEUE_DEST + at));
    hw_run(t, VQ_VMAIN);
    hw_w8(t, 0x2115, wram_r8(w, W_VRAM_QUEUE_VMAIN + at));
    hw_run(t, VQ_SIZE);
    hw_w16(t, 0x4305, wram_r16(w, W_VRAM_QUEUE_SIZE + at));
    dma_go(t);
    hw_run(t, VBL_NEXT);
    at = (uint16_t)(at + 2);
    if (at == count) break;
    hw_run(t, VBL_TAKEN);
  }
  hw_run(t, VQ_DONE);
  wram_w16(w, W_RENDER_FLAGS, 0);
  wram_w16(w, W_VRAM_QUEUE_COUNT, 0);
  wram_w16(w, W_TILEMAP_ARENA_LEFT, 0x0900);
  wram_w16(w, W_TILEMAP_ARENA_NEXT, 0x4b28);
  set_nz16(c, 0x4b28);  // the last load's
  set_c(c, false);
}

void sprite_upload_flush(Wram* w, PortCpu* c, HwTrace* t) {
  const uint16_t count = wram_r16(w, W_SPRITE_UPLOAD_COUNT);
  if (count == 0) {
    PORT_COVER(upload_oam_only);
    hw_run(t, SU_EMPTY);
  } else {
    PORT_COVER(upload_frames);
    hw_run(t, SU_HEAD);
    hw_w16(t, 0x4300, 0x1801);
    hw_run(t, SU_VMAIN);
    hw_w8(t, 0x2115, 0x80);
    hw_run(t, SU_INIT);
    // A 16x16 sprite is two 64-byte rows of tiles, `$100` words apart in
    // VRAM. The row's size is in Y.
    const uint16_t row = 0x0040;
    c->y = row;
    for (uint16_t at = 0;;) {
      hw_run(t, VBL_LOAD);
      hw_w16(t, 0x4302, wram_r16(w, W_SPRITE_UPLOAD_SRC + at));
      hw_run(t, VBL_LOAD);
      hw_w16(t, 0x4304, wram_r16(w, W_SPRITE_UPLOAD_BANK + at));
      hw_run(t, VBL_STORE);
      hw_w16(t, 0x4305, row);
      hw_run(t, VBL_LOAD);
      const uint16_t dest = wram_r16(w, W_SPRITE_UPLOAD_DEST + at);
      hw_w16(t, 0x2116, dest);
      dma_go(t);
      hw_run(t, SU_VADDR2);
      hw_w16(t, 0x2116, (uint16_t)(dest | 0x0100));
      hw_run(t, VBL_STORE);
      hw_w16(t, 0x4305, row);
      dma_go(t);
      hw_run(t, VBL_NEXT);
      at = (uint16_t)(at + 2);
      if (at == count) break;
      hw_run(t, VBL_TAKEN);
    }
    hw_run(t, SU_CLEAR);
    wram_w16(w, W_SPRITE_UPLOAD_COUNT, 0);
  }
  // All of OAM, from the buffer the sprite pass built.
  hw_run(t, VBL_STORE);
  hw_w16(t, 0x2102, 0x0000);
  hw_run(t, SU_OAM_IMM);
  hw_w16(t, 0x4300, 0x0400);
  hw_run(t, SU_OAM_IMM);
  hw_w16(t, 0x4302, 0x13be);
  hw_run(t, SU_OAM_IMM);
  hw_w16(t, 0x4304, 0x0000);
  hw_run(t, SU_OAM_IMM);
  hw_w16(t, 0x4305, 0x0220);
  dma_go(t);
  hw_run(t, SU_OAM_LAST);
  hw_w16(t, 0x2102, 0x8000);
  hw_run(t, SU_TAIL);
  set_nz16(c, 0x8000);  // the last load's
  set_c(c, true);
}

// `LDY abs : TYA : XBA : SEP #$30 : STY reg : STA reg : REP #$30`, the idiom
// both scroll jobs write a scroll register's two bytes with. `SEP #$30`
// leaves Y the low byte.
static void scroll_write(PortCpu* c, HwTrace* t, uint16_t reg, uint16_t v) {
  c->y = (uint8_t)v;
  hw_w8(t, reg, (uint8_t)v);
  hw_run(t, VBL_STORE);
  hw_w8(t, reg, (uint8_t)(v >> 8));
}

void bg2_scroll_job(Wram* w, PortCpu* c, HwTrace* t) {
  hw_run(t, B2_H);
  scroll_write(c, t, 0x210f, wram_r16(w, W_CAMERA_SUB_X));
  hw_run(t, B2_V);
  scroll_write(c, t, 0x2110, wram_r16(w, W_CAMERA_SUB_Y));
  // `$2108` is BG2SC: the tilemap's word address over 256, and bit 0 for a
  // map two screens wide.
  hw_run(t, B2_BASE);
  const uint16_t tilemap = wram_r16(w, W_BG2_TILEMAP_VRAM);
  const uint16_t bg2sc = (uint16_t)((tilemap << 8 | tilemap >> 8) | 0x0001);
  hw_w8(t, 0x2108, (uint8_t)bg2sc);
  hw_run(t, B2_TAIL);
  set_nz16(c, bg2sc);
  set_c(c, true);
}

// `CMP #$0100 : BCC` and then `CMP #<from> : BCC`: whether the plane is in
// the 256 pixels either side of the picture, and so shown.
static bool plane_in_reach(HwTrace* t, uint16_t d, uint16_t from) {
  if (d < 0x0100) {
    hw_run(t, VBL_TAKEN);
    return true;
  }
  hw_run(t, CS_NEG);
  if (d < from) {
    hw_run(t, VBL_TAKEN);
    return false;
  }
  return true;
}

void camera_scroll_job(Wram* w, PortCpu* c, HwTrace* t) {
  set_c(c, true);
  const uint16_t dx = sbc16(c, wram_r16(w, W_CAMERA_X), wram_r16(w, W_BOSS_PLANE_X));
  hw_run(t, CS_DX);
  if (!plane_in_reach(t, dx, 0xff01)) {
    PORT_COVER(boss_plane_x_out);
  } else {
    hw_run(t, CS_WRITE);
    scroll_write(c, t, 0x210d, dx);
    set_c(c, true);
    const uint16_t dy =
        sbc16(c, wram_r16(w, W_CAMERA_Y), wram_r16(w, W_BOSS_PLANE_Y));
    hw_run(t, CS_DY);
    if (!plane_in_reach(t, dy, 0xff21)) {
      PORT_COVER(boss_plane_y_out);
    } else {
      PORT_COVER(boss_plane_shown);
      hw_run(t, CS_WRITE);
      scroll_write(c, t, 0x210e, dy);
      hw_run(t, CS_TAIL);
      set_nz8(c, (uint8_t)(dy >> 8));  // the `XBA`'s
      set_c(c, true);
      return;
    }
  }
  // Both scrolls to `$0100`, which puts the plane past the picture's edge.
  hw_run(t, CS_PARK);
  hw_w8(t, 0x210d, 0x00);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x210d, 0x01);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x210e, 0x00);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x210e, 0x01);
  hw_run(t, CS_TAIL);
  set_nz8(c, 0x01);  // `LDA #$01`'s
  set_c(c, true);
}

void scroll_shadow_job(Wram* w, PortCpu* c, HwTrace* t) {
  uint8_t v = 0;
  for (int i = 0; i < 12; i++) {
    hw_run(t, i == 0 ? SS_FIRST : SS_NEXT);
    v = wram_r8(w, (uint32_t)(W_SCROLL_SHADOW + i));
    hw_w8(t, (uint16_t)(0x210d + i / 2), v);
  }
  hw_run(t, SS_TAIL);
  set_nz8(c, v);  // the last load's
  set_c(c, true);
}

void boss_bg_dma(Wram* w, PortCpu* c, HwTrace* t) {
  hw_run(t, BB_HEAD);
  hw_w8(t, 0x2115, 0x80);
  hw_run(t, BB_MODE);
  hw_w16(t, 0x4300, 0x1801);
  hw_run(t, BB_COUNT);
  const uint16_t count = wram_r16(w, W_BG_DMA_CURSOR);
  if (count == 0) {
    PORT_COVER(boss_bg_dma_empty);
    hw_run(t, VBL_TAKEN);
    hw_run(t, BB_EMPTY);
    set_nz16(c, 0);  // `LDX`'s
    set_c(c, false);
    return;
  }
  PORT_COVER(boss_bg_dma_sent);
  hw_run(t, BB_FIRST);
  // Last entry first, down to the first: `DEX : DEX : BPL`.
  uint16_t at = (uint16_t)(count - 2);
  for (;;) {
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x4302, wram_r16(w, W_BG_DMA_SRC + at));
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x4304, wram_r16(w, W_BG_DMA_BANK + at));
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x4305, wram_r16(w, W_BG_DMA_LEN + at));
    hw_run(t, VBL_LOAD);
    hw_w16(t, 0x2116, wram_r16(w, W_BG_DMA_DEST + at));
    dma_go(t);
    hw_run(t, BB_NEXT);
    at = (uint16_t)(at - 2);
    if (at & 0x8000u) break;
    hw_run(t, VBL_TAKEN);
  }
  hw_run(t, BB_DONE);
  wram_w16(w, W_BG_DMA_CURSOR, 0);
  set_nz16(c, at);  // the last `DEX`'s
  set_c(c, false);
}

void bg1_vscroll_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(bg1_vscroll_job);
  // `scroll_shadow_job`'s instructions on two of its twelve bytes, and so
  // its runs. The tail is `CLC : REP #$20 : RTL`, which costs what that
  // one's does.
  uint8_t v = 0;
  for (int i = 0; i < 2; i++) {
    hw_run(t, i == 0 ? SS_FIRST : SS_NEXT);
    v = wram_r8(w, (uint32_t)(W_SCROLL_SHADOW + 2 + i));
    hw_w8(t, 0x210e, v);
  }
  hw_run(t, SS_TAIL);
  set_nz8(c, v);
  set_c(c, false);
}

void vram_send_job(Wram* w, PortCpu* c, HwTrace* t) {
  hw_run(t, VS_MODE);
  hw_w16(t, 0x4300, 0x1801);
  hw_run(t, VS_VMAIN);
  hw_w8(t, 0x2115, 0x80);
  const uint16_t source = wram_r16(w, W_VRAM_SEND_SOURCE);
  hw_run(t, VS_SOURCE);
  hw_w16(t, 0x4302, source);
  // A word to `$4304`, so the byte above the bank goes to `$4305`, which
  // the length then overwrites.
  hw_run(t, VS_LOAD);
  hw_w16(t, 0x4304, wram_r16(w, W_VRAM_SEND_BANK));
  const uint16_t at = wram_r16(w, W_VRAM_SEND_AT);
  hw_run(t, VS_LOAD);
  c->y = at;  // `LDY $C8 : STY $2116`
  hw_w16(t, 0x2116, at);

  const uint16_t left = wram_r16(w, W_VRAM_SEND_LEFT);
  hw_run(t, VS_TEST);
  if (left <= VRAM_SEND_BYTES) {
    PORT_COVER(vram_send_last);
    if (left == VRAM_SEND_BYTES) hw_run(t, VS_BEQ);
    hw_run(t, VBL_TAKEN);
    hw_run(t, VBL_STORE);
    hw_w16(t, 0x4305, left);
    dma_go(t);
    wram_w16(w, W_VRAM_SEND_LEFT, 0);
    hw_run(t, VS_DONE);
    set_nz8(c, 0x01);  // `LDA #$01`'s
    set_c(c, false);
    return;
  }

  PORT_COVER(vram_send_more);
  hw_run(t, VS_BEQ);
  set_c(c, true);  // the compare's: more than a kilobyte left
  wram_w16(w, W_VRAM_SEND_LEFT, sbc16(c, left, VRAM_SEND_BYTES));
  hw_run(t, VS_MORE);
  hw_w16(t, 0x4305, VRAM_SEND_BYTES);
  // The subtraction left carry set, so `ADC #$03FF` is a kilobyte on. VRAM's
  // address is in words, and takes that sum's carry. V is the second sum's.
  wram_w16(w, W_VRAM_SEND_SOURCE, adc16(c, source, VRAM_SEND_BYTES - 1));
  wram_w16(w, W_VRAM_SEND_AT, adc16(c, at, VRAM_SEND_BYTES / 2));
  hw_run(t, VS_STEP);
  hw_w8(t, 0x420b, 0x01);
  hw_run(t, VS_MORE_TAIL);
  set_nz8(c, 0x01);  // `LDA #$01`'s
  set_c(c, true);
}

// `AND #$1E : ASL : ASL : ASL : ORA #$01`, a byte wide, of the word at `at`:
// the size is the register's top nibble, and bit 0 puts it on BG1. The tail
// is the scroll shadow's again.
static void mosaic_from(Wram* w, PortCpu* c, HwTrace* t, uint16_t at,
                        int head) {
  const uint8_t mosaic = (uint8_t)(((wram_r16(w, at) & 0x1eu) << 3) | 0x01u);
  hw_run(t, head);
  hw_w8(t, 0x2106, mosaic);
  hw_run(t, SS_TAIL);
  set_nz8(c, mosaic);
  set_c(c, false);
}

void mosaic_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(mosaic_job);
  mosaic_from(w, c, t, W_MOSAIC_SIZE, MZ_HEAD);
}

void boss_mosaic_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(boss_mosaic_job);
  mosaic_from(w, c, t, W_SCHED_TICK, MT_HEAD);
}

void saucer_mosaic_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(saucer_mosaic_job);
  mosaic_from(w, c, t, W_SCHED_TICK, MT_HEAD);
}

void mosaic_off_job(Wram* w, PortCpu* c, HwTrace* t) {
  (void)w;
  PORT_COVER(mosaic_off_job);
  // The tail is `REP #$20 : CLC : RTL`, which costs what the scroll
  // shadow's does.
  hw_run(t, MO_HEAD);
  hw_w8(t, 0x2106, 0);
  hw_run(t, SS_TAIL);
  set_c(c, false);
}

// --- the box's colours -------------------------------------------------------

void box_colours_set(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(box_colours_set);
  hw_run(t, BX_SET_A);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2130, 0x00);
  hw_run(t, BX_IMM8);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2131, 0x3f);
  hw_run(t, BX_SET_C);
  wram_w8(w, W_BOX_COLOUR, 0xe0);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2132, 0xe0);
  hw_run(t, BX_SET_TAIL);
  // `LDA #$EC7A : LDY #$0080`, for the `JSL vbl_queue_a_add` it stops at.
  c->a = (uint16_t)(BOX_UP_JOB_PC & 0xffffu);
  c->y = 0x0080;
  set_nz16(c, c->y);
  c->pc = BOX_COLOURS_QUEUE_PC;
}

// The level's colour back, two a frame: the compare's flags but for carry,
// which the job's `SEC` sets to stay queued.
static void box_step_shown(PortCpu* c, HwTrace* t, uint8_t v, uint16_t than) {
  cmp16(c, v, than);
  hw_run(t, BX_SEP);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2132, v);
  hw_run(t, BX_KEEP);
  set_c(c, true);
}

void box_up_job(Wram* w, PortCpu* c, HwTrace* t) {
  const uint16_t now = (uint16_t)(wram_r16(w, W_BOX_COLOUR) + 2);
  wram_w16(w, W_BOX_COLOUR, now);
  const uint8_t v = (uint8_t)now;
  hw_run(t, BX_STEP);
  if (v < 0xef) {
    PORT_COVER(box_brighter);
    box_step_shown(c, t, v, 0x00ef);
    return;
  }
  // `LDA #$ECA0 : LDY #$0080 : JSL vbl_queue_a_add : CLC : RTL`.
  PORT_COVER(box_brightest);
  hw_run(t, VBL_TAKEN);
  hw_run(t, BX_QUEUE);
  hw_run(t, BX_QA_HEAD);
  const uint16_t job = (uint16_t)(BOX_DOWN_JOB_PC & 0xffffu);
  const int slot = vbl_queue_a_add(w, job, 0x0080);
  VblQueueFlags f;
  vbl_queue_flags(w, W_VBL_QUEUE_A_COUNT, 0x0080, slot >= 0, &f);
  if (slot < 0) {
    hw_run(t, VBL_TAKEN);
    hw_run(t, BX_QA_FULL);
    c->y = 0x0080;
  } else {
    const int busy = (0x38 - slot) / 4;
    hw_run(t, BX_QA_FIRST);
    hw_run_n(t, BX_QA_TEST, (uint16_t)busy);
    hw_run_n(t, BX_QA_NEXT, (uint16_t)busy);
    if (slot != 0) {
      hw_run_n(t, VBL_TAKEN, (uint16_t)busy);
      hw_run(t, BX_QA_TEST);
      hw_run(t, VBL_TAKEN);
    } else if (busy > 1) {
      hw_run_n(t, VBL_TAKEN, (uint16_t)(busy - 1));
    }
    hw_run(t, BX_QA_STORE);
    c->y = (uint16_t)(job - 1);
  }
  c->p = (uint8_t)(c->p & ~(PORT_P_N | PORT_P_Z));
  if (f.n) c->p |= PORT_P_N;
  if (f.z) c->p |= PORT_P_Z;
  hw_run(t, BX_DROP);
  set_c(c, false);
}

void box_down_job(Wram* w, PortCpu* c, HwTrace* t) {
  const uint16_t now = (uint16_t)(wram_r16(w, W_BOX_COLOUR) - 2);
  wram_w16(w, W_BOX_COLOUR, now);
  const uint8_t v = (uint8_t)now;
  hw_run(t, BX_STEP);
  if (v != 0xe0) {
    PORT_COVER(box_dimmer);
    box_step_shown(c, t, v, 0x00e0);
    return;
  }
  PORT_COVER(box_dimmed);
  hw_run(t, VBL_TAKEN);
  hw_run(t, BX_RESET_A);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2125, 0xa0);
  hw_run(t, BX_IMM8);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2130, 0x10);
  hw_run(t, BX_IMM8);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2131, 0xa2);
  hw_run(t, BX_IMM8);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x2132, 0xe5);
  hw_run(t, BX_DONE);
  set_nz8(c, 0xe5);  // `LDA #$E5`'s
  set_c(c, false);
}

// --- the PPU's multiplier -----------------------------------------------------

void ppu_multiply(Wram* w, PortCpu* c, HwTrace* t) {
  (void)w;
  PORT_COVER(ppu_multiply);
  const uint16_t a = c->a;
  const uint8_t x = (uint8_t)c->x;
  hw_run(t, PM_FIRST);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x211b, (uint8_t)a);
  hw_run(t, PM_XBA);
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x211b, (uint8_t)(a >> 8));
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x211c, (uint8_t)(a >> 8));
  hw_run(t, VBL_STORE);
  hw_w8(t, 0x211c, x);
  // The product's reads are not events the harness keeps: their cycles are in
  // the runs.
  hw_run(t, PM_READ);
  hw_run(t, PM_LDX);
  hw_run(t, PM_TAIL);
  const int32_t product = (int32_t)(int16_t)a * (int32_t)(int8_t)x;
  c->a = (uint16_t)product;
  c->x = (uint16_t)(((uint32_t)product >> 16) & 0xffu);
  // `LDX $2136` with X eight bits wide sets the flags; `REP #$10` keeps them.
  set_nz8(c, (uint8_t)c->x);
}

void boss_shake_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(boss_shake_job);
  const uint16_t down =
      adc16(c, wram_r16(w, W_FRAME_COUNT) & BOSS_SHAKE_LINES,
            wram_r16(w, W_CAMERA_SUB_Y));
  hw_run(t, SK_FIRST);
  hw_w8(t, 0x2110, (uint8_t)down);
  hw_run(t, SK_SECOND);
  hw_w8(t, 0x2110, (uint8_t)(down >> 8));
  // The tail is `REP #$30 : CLC : RTL`, which costs what the scroll
  // shadow's does.
  hw_run(t, SS_TAIL);
  set_nz8(c, (uint8_t)(down >> 8));  // the `XBA`'s
  set_c(c, false);
}

void snakeoid_shake_job(Wram* w, PortCpu* c, HwTrace* t) {
  PORT_COVER(snakeoid_shake_job);
  const uint8_t p = c->p;
  const uint16_t lines = wram_r16(w, W_FRAME_COUNT) & BOSS_SHAKE_LINES;
  const uint16_t ground = adc16(c, lines, wram_r16(w, W_CAMERA_SUB_Y));
  hw_run(t, SN_FIRST);
  hw_w8(t, 0x2110, (uint8_t)ground);
  hw_run(t, SK_SECOND);
  hw_w8(t, 0x2110, (uint8_t)(ground >> 8));
  // `$1E70` is where its plane is drawn: `W_BOSS_PLANE_Y`.
  const uint16_t plane = adc16(c, lines, wram_r16(w, W_BOSS_PLANE_Y));
  hw_run(t, SN_THIRD);
  hw_w8(t, 0x210e, (uint8_t)plane);
  hw_run(t, SK_SECOND);
  hw_w8(t, 0x210e, (uint8_t)(plane >> 8));
  hw_run(t, SN_TAIL);
  // `PLP` puts the flags back.
  c->p = p;
  set_c(c, true);
}

// The boss's background, a kilobyte a frame: `boss_bg_clear_job` fills VRAM
// from one word (`$1809`, the source fixed), `boss_bg_tiles_job` copies it
// (`$1801`, the source moved on).
static void boss_bg_step(Wram* w, PortCpu* c, HwTrace* t, bool tiles) {
  hw_run(t, VS_VMAIN);
  hw_w8(t, 0x2115, 0x80);
  hw_run(t, CL_MODE);
  hw_w16(t, 0x4300, tiles ? 0x1801 : 0x1809);
  const uint16_t from = wram_r16(w, W_BOSS_BG_ONE_SRC);
  hw_run(t, CL_LOAD);
  hw_w16(t, 0x4302, from);
  hw_run(t, CL_LOAD);
  hw_w16(t, 0x4304, wram_r16(w, W_BOSS_BG_ONE_BANK));

  const uint16_t left = wram_r16(w, W_BOSS_BG_ONE_BYTES);
  hw_run(t, CL_TEST);
  uint16_t sent = BOSS_BG_CLEAR_STEP;
  if (left > BOSS_BG_CLEAR_STEP) {
    hw_run(t, VBL_TAKEN);
  } else {
    hw_run(t, CL_LEFT);
    sent = left;
  }
  wram_w16(w, W_BOSS_BG_CLEAR_SENT, sent);
  hw_run(t, CL_SIZE);
  hw_w16(t, 0x4305, sent);
  const uint16_t at = wram_r16(w, W_BOSS_BG_ONE_VRAM);
  hw_run(t, CL_LOAD);
  hw_w16(t, 0x2116, at);
  dma_go(t);

  // The source in bytes and VRAM's address in words. No carry goes
  // anywhere: each `ADC` has a `CLC` before it, and `CLC` follows the `LSR`.
  if (tiles) wram_w16(w, W_BOSS_BG_ONE_SRC, (uint16_t)(from + sent));
  wram_w16(w, W_BOSS_BG_ONE_VRAM, (uint16_t)(at + (sent >> 1)));
  set_c(c, true);
  const uint16_t rest = sbc16(c, left, sent);
  wram_w16(w, W_BOSS_BG_ONE_BYTES, rest);
  hw_run(t, tiles ? UP_STEP : CL_STEP);
  if (rest == 0) {
    if (tiles) {
      PORT_COVER(boss_bg_tiles_sent);
    } else {
      PORT_COVER(boss_bg_cleared);
    }
    hw_run(t, VBL_TAKEN);
  } else if (tiles) {
    PORT_COVER(boss_bg_tiles_sending);
  } else {
    PORT_COVER(boss_bg_clearing);
  }
  hw_run(t, CL_TAIL);
  set_nz16(c, rest);
  set_c(c, rest != 0);  // stays queued until it is all sent
}

void boss_bg_clear_job(Wram* w, PortCpu* c, HwTrace* t) {
  boss_bg_step(w, c, t, false);
}

void boss_bg_tiles_job(Wram* w, PortCpu* c, HwTrace* t) {
  boss_bg_step(w, c, t, true);
}

bool brightness_up_job(Wram* w, PortCpu* c) {
  const uint16_t now = (uint16_t)(wram_r16(w, W_BRIGHTNESS_SHADOW) + 1);
  wram_w16(w, W_BRIGHTNESS_SHADOW, now);
  cmp16(c, now, BRIGHTNESS_FULL);
  const bool more = now != BRIGHTNESS_FULL;
  if (more) {
    PORT_COVER(brightness_up);
  } else {
    PORT_COVER(brightness_full);
  }
  set_c(c, more);
  return more;
}

bool brightness_down_job(Wram* w, PortCpu* c) {
  const uint16_t now = (uint16_t)(wram_r16(w, W_BRIGHTNESS_SHADOW) - 1);
  wram_w16(w, W_BRIGHTNESS_SHADOW, now);
  if (!(now & 0x8000u)) {
    PORT_COVER(brightness_down);
    set_nz16(c, now);
    set_c(c, true);
    return true;
  }
  PORT_COVER(brightness_blanked);
  wram_w16(w, W_BRIGHTNESS_SHADOW, BRIGHTNESS_BLANKED);
  set_nz16(c, BRIGHTNESS_BLANKED);
  set_c(c, false);
  return false;
}
