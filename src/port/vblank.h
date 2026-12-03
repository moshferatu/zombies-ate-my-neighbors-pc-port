// Vblank jobs: the routines that write the PPU while the picture is not being
// drawn.
//
// Their work is register writes, so they are ported as traces (`port/hw.h`):
// each records the runs of its own instructions and every byte it stores to a
// register, and the harness prices the runs and makes the writes on the ROM's
// cycles. Everything else about them is ordinary: they read WRAM, write a word
// or two of it, and return with Y and the status byte as the ROM leaves them
// (A and X too, where the code after reads them).
//
// Three are queue A jobs, reached by the dispatcher's `RTL` and returning to
// `$80:8401` with carry set to stay queued. `vram_queue_flush` is called by the
// NMI itself.
//
// Port code: libc only.

#ifndef PORT_VBLANK_H
#define PORT_VBLANK_H

#include <stdint.h>

#include "port/cpu.h"
#include "port/hw.h"
#include "port/wram.h"

// The runs, for the harness to price. Each ends where a store's write begins,
// so a store's own opcode and operand fetches are in the run before its write.
enum {
  // Shared by both queue walks.
  VBL_STORE,    // one absolute store's three fetches
  VBL_TAKEN,    // a taken branch's extra cycle
  VBL_LOAD,     // LDA table,X : STA reg
  VBL_GO,       // SEP #$20 : LDA #$01 : STA $420B
  VBL_NEXT,     // REP #$20 : INX : INX : CPX dp : BNE

  // $80:9E7B vram_queue_flush
  VQ_HEAD,      // BIT $26 : BVS, not taken
  VQ_BUSY,      // ...taken, SEC : RTL
  VQ_EMPTY,     // LDA $CE : BEQ taken, SEC : CLC : RTL
  VQ_START,     // LDA $CE : BEQ : LDA #$1801 : STA $4300
  VQ_FIRST,     // LDX #$0000
  VQ_VMAIN,     // SEP #$20 : LDA $1C14,X : STA $2115
  VQ_SIZE,      // REP #$20 : LDA $1C44,X : STA $4305
  VQ_DONE,      // STZ $26 ... SEC : CLC : RTL

  // $80:B947 sprite_upload_flush
  SU_HEAD,      // LDA $7C : BEQ : LDA #$1801 : STA $4300
  SU_EMPTY,     // LDA $7C : BEQ taken
  SU_VMAIN,     // SEP #$20 : LDA #$80 : STA $2115
  SU_INIT,      // REP #$20 : LDY #$0040 : LDX #$0000
  SU_VADDR2,    // REP #$20 : LDA $16DE,X : ORA #$0100 : STA $2116
  SU_CLEAR,     // STZ $7C
  SU_OAM_IMM,   // LDA #imm : STA reg, four of them
  SU_OAM_LAST,  // REP #$20 : LDA #$8000 : STA $2102
  SU_TAIL,      // SEC : RTL

  // $80:EC59 box_colours_set, and its two jobs
  BX_SET_A,     // SEP #$20 : LDA #$00, before its store
  BX_IMM8,      // LDA #imm, 8 bits, before its store
  BX_SET_C,     // LDA #$E0 : STA $1370, before the next store
  BX_SET_TAIL,  // REP #$20 : LDA # : LDY #, to the `JSL`
  BX_STEP,      // INC or DEC $1370 twice : LDA : AND : CMP : BCS or BEQ
  BX_SEP,       // SEP #$20, before its store
  BX_KEEP,      // REP #$20 : SEC : RTL
  BX_QUEUE,     // LDA #$ECA0 : LDY #$0080 : JSL
  BX_QA_HEAD,   // $80:83AE-$83B6, the queue add
  BX_QA_FIRST,  // LDX #$0038
  BX_QA_TEST,   // LDY $12A0,X : BEQ
  BX_QA_NEXT,   // DEX x4 : BNE
  BX_QA_STORE,  // $80:83C5-$83D2
  BX_QA_FULL,   // PLY : RTL
  BX_DROP,      // CLC : RTL
  BX_RESET_A,   // SEP #$20 : LDA #$A0, before its store
  BX_DONE,      // REP #$20 : CLC : RTL
  // $80:C8DC ppu_multiply
  PM_FIRST,     // SEP #$30, before the first store
  PM_XBA,       // XBA, before the second
  PM_READ,      // REP #$20 : LDA $2134
  PM_LDX,       // LDX $2136
  PM_TAIL,      // REP #$10 : RTL
  // $80:9E3E bg2_scroll_job
  B2_H,         // LDY $1B66 : TYA : XBA : SEP #$30 : STY $210F
  B2_V,         // REP #$30 : LDY $1B68 : TYA : XBA : SEP #$30 : STY $2110
  B2_BASE,      // REP #$30 : LDA $1B7E : XBA : ORA #1 : SEP : SEP : STA $2108
  B2_TAIL,      // REP #$30 : RTL

  // $82:8209 camera_scroll_job
  CS_DX,        // LDA $1B6A : SEC : SBC $1E6E : CMP #$0100 : BCC
  CS_NEG,       // CMP #$FF01 (or #$FF21) : BCC
  CS_WRITE,     // TAY : XBA : SEP #$30 : STY $210D
  CS_DY,        // REP #$30 : LDA $1B6C : SEC : SBC $1E70 : CMP #$0100 : BCC
  CS_PARK,      // SEP #$20 : LDA #$01 : STZ $210D
  CS_TAIL,      // REP #$30 : SEC : RTL

  // $80:9BFC scroll_shadow_job
  SS_FIRST,     // SEP #$20 : LDA $1360 : STA $210D
  SS_NEXT,      // LDA $1361.. : STA $210D..
  SS_TAIL,      // REP #$20 : SEC : RTL

  // $82:81C9 boss_bg_dma
  BB_HEAD,      // SEP #$20 : LDA #$80 : STA $2115
  BB_MODE,      // REP #$30 : LDA #$1801 : STA $4300
  BB_COUNT,     // LDX $1D54 : BEQ
  BB_EMPTY,     // ...taken, CLC : RTL
  BB_FIRST,     // DEX : DEX
  BB_NEXT,      // REP #$20 : DEX : DEX : BPL
  BB_DONE,      // STZ $1D54 : CLC : RTL

  // $80:9ED0 vram_send_job
  VS_MODE,      // LDA #$1801 : STA $4300
  VS_VMAIN,     // SEP #$20 : LDA #$80 : STA $2115
  VS_SOURCE,    // REP #$30 : LDX $C2 : STX $4302
  VS_LOAD,      // LDA $C4 : STA $4304, and LDY $C8 : STY $2116
  VS_TEST,      // LDA $C6 : CMP #$0400 : BCC
  VS_BEQ,       // BEQ
  VS_MORE,      // SBC #$0400 : STA $C6 : LDA #$0400 : STA $4305
  VS_STEP,      // $9F02-$9F12: both addresses moved on, and STA $420B
  VS_MORE_TAIL, // REP #$20 : SEC : RTL
  VS_DONE,      // REP #$20 : STZ $C6 : CLC : RTL

  // $82:882C mosaic_off_job
  MO_HEAD,      // SEP #$20 : STZ $2106

  // $82:8425 mosaic_job
  MZ_HEAD,      // LDA $7E:6DB2 to the `STA $2106`, less the store

  // $82:9644 boss_mosaic_job
  MT_HEAD,      // LDA $0020 to the `STA $2106`, less the store

  // $82:8C49 boss_shake_job
  SK_FIRST,     // LDA $0020 : AND #$0003 : ADC $1B68 : SEP #$20 : STA $2110
  SK_SECOND,    // XBA : STA $2110, and the same to `$210E`

  // $82:9CA6 and $82:9D4D snakeoid_shake_job
  SN_FIRST,     // PHP : REP #$30 : LDA $0020 : AND : ADC $1B68 : SEP : STA $2110
  SN_THIRD,     // REP #$30 : LDA $0020 : AND : ADC $1E70 : SEP : STA $210E
  SN_TAIL,      // REP #$30 : PLP : SEC : RTL

  // $82:82B5 boss_bg_clear_job
  CL_MODE,      // REP #$30 : LDA #$1809 : STA $4300
  CL_LOAD,      // LDA $1E58 : STA $4302, and the same for `$4304` and `$2116`
  CL_TEST,      // LDA #$0400 : CMP $1E56 : BCC
  CL_LEFT,      // LDA $1E56
  CL_SIZE,      // STA $5C : STA $4305
  CL_STEP,      // REP #$20 to `STA $1E56 : BEQ`: both moved on
  CL_TAIL,      // SEC : RTL, or CLC : RTL

  // $82:8259 boss_bg_tiles_job: `boss_bg_clear_job`'s blocks but this
  UP_STEP,      // REP #$20 to `STA $1E56 : BEQ`: the source moved on too

  VBL_BLOCK_COUNT
};

// --- $80:9E7B vram_queue_flush ----------------------------------------------
//
// The VRAM transfer queue, `W_VRAM_QUEUE_*`, sent by DMA channel 0 one entry
// at a time. `$26` bit 14 holds it off for a frame, with carry set; an empty
// queue returns with carry clear. A queue sent is emptied and the tilemap
// arena starts over at `$4B28`, `$0900` long.
void vram_queue_flush(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:B947 sprite_upload_flush -------------------------------------------
//
// The sprite frames `sprite_frame_tile` queued, each 16x16 frame sent as two
// rows of 64 bytes, then all of OAM from `$7E:13BE`, `$220` bytes. Stays
// queued.
void sprite_upload_flush(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:9E3E bg2_scroll_job --------------------------------------------------
//
// BG2's scroll from the camera's sub-tile remainder, `$1B66`/`$1B68`, and its
// tilemap's address from `$1B7E`, 32x32 at `$7800`. Stays queued.
#define W_BG2_TILEMAP_VRAM W_TILEMAP_VRAM_BASE
void bg2_scroll_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:8209 camera_scroll_job ----------------------------------------------
//
// BG1's scroll, for the big figure drawn on it: the camera less the plane's
// origin in the world, `$1E6E`/`$1E70`. An offset the tilemap would show
// wrapped round, x outside -255..255 or y outside -223..255, parks both
// scrolls at `$0100`, off the picture. The x scroll is written before y is
// looked at, so a y out of range parks x a second time. Stays queued.
#define W_BOSS_PLANE_X 0x1e6e
#define W_BOSS_PLANE_Y 0x1e70
void camera_scroll_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:9BFC scroll_shadow_job -----------------------------------------------
//
// The scroll shadow, `$7E:1360-$136B`, into BG1-BG3's scroll registers, each
// written twice as the hardware takes it. Stays queued.
#define W_SCROLL_SHADOW 0x1360
void scroll_shadow_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:81C9 boss_bg_dma -------------------------------------------------------
//
// The tilemap rows `port/bossbg.h` queues, `W_BG_DMA_*`, sent last entry first,
// and the queue emptied. A one-shot: it returns with carry clear.
void boss_bg_dma(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:AEB4 bg1_vscroll_job -------------------------------------------------
//
// BG1's scroll down, from its two bytes of the scroll shadow. It is queued
// every frame while a level's name comes down, and runs once: carry clear.
#define BG1_VSCROLL_JOB_PC 0x82aeb4u
#define BG1_VSCROLL_JOB_RTL_PC 0x82aec5u
void bg1_vscroll_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:9ED0 vram_send_job ---------------------------------------------------
//
// Bytes to VRAM, a kilobyte a vblank: `$C6` of them from `$C4:$C2`, to the
// word address at `$C8`. It moves all three on and stays queued, carry set,
// while more than a kilobyte is left. What is left then it sends, and runs
// no more.
#define VRAM_SEND_JOB_PC 0x809ed0u
#define VRAM_SEND_JOB_RTL_PC 0x809f18u  // of two: the other is at `$9F28`
#define W_VRAM_SEND_SOURCE 0x00c2u
#define W_VRAM_SEND_BANK 0x00c4u
#define W_VRAM_SEND_LEFT 0x00c6u
#define W_VRAM_SEND_AT 0x00c8u
#define VRAM_SEND_BYTES 0x0400u
void vram_send_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:8425 mosaic_job -------------------------------------------------------
//
// The saucer's flash, coarse by how hurt it is: the mosaic on the first layer
// only, its size from bits 1-4 of `$7E:6DB2`, which the saucer sets as it is
// hit (`port/saucer.h`). It runs once: carry clear.
#define MOSAIC_JOB_PC 0x828425u
#define MOSAIC_JOB_RTL_PC 0x828438u
#define W_MOSAIC_SIZE 0x6db2u
void mosaic_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:9644 boss_mosaic_job --------------------------------------------------
//
// The same, as the big figure dies (`port/boss_thread.h`), with its size from
// bits 1-4 of the tick instead: it is queued fifteen times two frames apart,
// so the size steps up by one each time and wraps. `$82:9657` after it is
// `mosaic_off_job` to the byte.
#define BOSS_MOSAIC_JOB_PC 0x829644u
#define BOSS_MOSAIC_JOB_RTL_PC 0x829656u
#define BOSS_MOSAIC_OFF_JOB_PC 0x829657u
#define BOSS_MOSAIC_OFF_JOB_RTL_PC 0x82965fu
void boss_mosaic_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:88F0 saucer_mosaic_job ------------------------------------------------
//
// `boss_mosaic_job` to the byte, as the saucer dies
// (`port/thread_stretches.h`): fifteen times, two frames apart. `$82:8903`
// after it is `mosaic_off_job` to the byte.
#define SAUCER_MOSAIC_JOB_PC 0x8288f0u
#define SAUCER_MOSAIC_JOB_RTL_PC 0x828902u
#define SAUCER_MOSAIC_OFF_JOB_PC 0x828903u
#define SAUCER_MOSAIC_OFF_JOB_RTL_PC 0x82890bu
void saucer_mosaic_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:882C mosaic_off_job ---------------------------------------------------
//
// The mosaic off, for every layer. `$82:8821` queues it, and it runs once:
// carry clear.
#define MOSAIC_OFF_JOB_PC 0x82882cu
#define MOSAIC_OFF_JOB_RTL_PC 0x828834u
void mosaic_off_job(Wram* w, PortCpu* c, HwTrace* t);

// The Snakeoid's death has a copy of each, byte for byte, which the same two
// functions run (`port/snakeoid.h`).
#define SNAKEOID_MOSAIC_JOB_PC 0x82a9d1u
#define SNAKEOID_MOSAIC_JOB_RTL_PC 0x82a9e4u
#define SNAKEOID_MOSAIC_OFF_JOB_PC 0x82a9e5u
#define SNAKEOID_MOSAIC_OFF_JOB_RTL_PC 0x82a9edu

// --- $82:8C49 boss_shake_job ---------------------------------------------------
//
// The screen shaking under the big figure of level 25 while it stamps. BG2,
// the ground everything stands on there, is scrolled down by 0 to 3 lines
// more than the camera has it, by the frame counter. The stamp queues it
// every frame, and it runs once: carry clear.
//
// The sum has no `CLC`, so it takes the carry the queue's walk left, and
// sometimes that is one line more.
#define BOSS_SHAKE_JOB_PC 0x828c49u
#define BOSS_SHAKE_JOB_RTL_PC 0x828c5eu
#define BOSS_SHAKE_LINES 0x0003u
void boss_shake_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:9CA6 and $82:9D4D snakeoid_shake_job -----------------------------------
//
// The ground shaking while the Snakeoid comes up and goes under
// (`port/snakeoid.h`). Two copies of one job, byte for byte, one queued for
// each. BG2 is scrolled down 0 to 3 lines more than the camera has it, as
// the big figure's shake does, and BG1, the layer the Snakeoid is drawn on,
// by the same 0 to 3 more than its plane's place.
//
// Neither sum has a `CLC`. The first takes the carry the queue's walk left,
// and the second the first's. It is wrapped in `PHP : PLP`, so the flags
// are the caller's but for carry, which is set: it stays queued until the
// Snakeoid takes it out.
#define SNAKEOID_SHAKE_JOB_PC 0x829ca6u
#define SNAKEOID_SHAKE_JOB_RTL_PC 0x829cd3u
#define SNAKEOID_SINK_JOB_PC 0x829d4du
#define SNAKEOID_SINK_JOB_RTL_PC 0x829d7au
void snakeoid_shake_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:82B5 boss_bg_clear_job -------------------------------------------------
//
// The big figures' layer blanked: `$82:8113` queues it with a word of nought
// at `$82:8136`, `$2000` bytes of it to the tilemap at `$6800`, and this
// fills VRAM from that one word, by DMA that does not move along the
// source. A kilobyte a vblank, the four words of `boss_bg_queue_one`
// (`port/bossbg.h`) moved on as it goes. It stays queued, carry set, until
// nothing is left.
#define BOSS_BG_CLEAR_JOB_PC 0x8282b5u
#define BOSS_BG_CLEAR_JOB_RTL_PC 0x828305u  // of two: the other is at `$8307`
#define BOSS_BG_CLEAR_STEP 0x0400u
#define W_BOSS_BG_CLEAR_SENT 0x005cu
void boss_bg_clear_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $82:8259 boss_bg_tiles_job -------------------------------------------------
//
// The same with a source that moves: a big figure's tiles sent from the
// cartridge, a kilobyte a vblank, by DMA mode 1. The giant spider queues it for
// its tiles, `$2800` bytes from `$92:A800` to VRAM `$5000`
// (`port/giant_spider.h`), and its spider form after it does the same.
#define BOSS_BG_TILES_JOB_PC 0x828259u
#define BOSS_BG_TILES_JOB_RTL_PC 0x8282b2u  // of two: the other is at `$82B4`
void boss_bg_tiles_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:9C63 and $80:9C7D: the screen's brightness, a step a vblank ----------
//
// Two jobs that write no register. They step the shadow the NMI puts in
// `INIDISP`. `$80:9C52` zeroes it and queues the first, which takes it up
// one a vblank and runs no more at fifteen. `$80:9C72` queues the second,
// which takes it down one a vblank, and below nothing leaves it at `$80`:
// the screen blanked.
#define BRIGHTNESS_UP_JOB_PC 0x809c63u
#define BRIGHTNESS_UP_JOB_RTL_PC 0x809c6fu
#define BRIGHTNESS_DOWN_JOB_PC 0x809c7du
#define BRIGHTNESS_DOWN_JOB_RTL_PC 0x809c83u
#define BRIGHTNESS_FULL 0x000f
#define BRIGHTNESS_BLANKED 0x0080
// Each is true while its job stays queued.
bool brightness_up_job(Wram* w, PortCpu* c);
bool brightness_down_job(Wram* w, PortCpu* c);

// --- $80:EC59 box_colours_set ---------------------------------------------
//
// The box opened (`port/thread_stretches.h`): colour maths on every layer,
// added, `$2130` nought and `$2131` `$3F`, from a fixed colour of `$E0`
// (`$2132`, kept at `$1370`), and `$80:EC7A` queued to brighten it two a
// frame. At `$EF` that job queues `$80:ECA0`, which takes it down two a frame
// to `$E0` and then puts back the level's colour maths: `$2125` `$A0`,
// `$2130` `$10`, `$2131` `$A2`, `$2132` `$E5`. Each job stays queued (carry
// set) until it hands on.
#define BOX_COLOURS_PC 0x80ec59u
#define BOX_COLOURS_QUEUE_PC 0x80ec75u  // `JSL vbl_queue_a_add`
#define BOX_UP_JOB_PC 0x80ec7au
#define BOX_UP_JOB_RTL_PC 0x80ec93u
#define BOX_DOWN_JOB_PC 0x80eca0u
#define BOX_DOWN_JOB_RTL_PC 0x80ecb9u
#define W_BOX_COLOUR 0x1370u
void box_colours_set(Wram* w, PortCpu* c, HwTrace* t);
void box_up_job(Wram* w, PortCpu* c, HwTrace* t);
void box_down_job(Wram* w, PortCpu* c, HwTrace* t);

// --- $80:C8DC ppu_multiply ---------------------------------------------------
//
// A by X through the PPU's multiplier: A's two bytes to `$211B`, A's high byte
// and then X's low one to `$211C`, so the product is A (signed) by X's low
// byte (signed), read back at `$2134`: A has its low sixteen bits and X its
// top eight. The box's spirits use it to pick a record to begin looking at.
#define PPU_MULTIPLY_PC 0x80c8dcu
#define PPU_MULTIPLY_RTL_PC 0x80c8f5u
void ppu_multiply(Wram* w, PortCpu* c, HwTrace* t);

#endif
