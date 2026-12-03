// See `save.h`.
#include "machine/save.h"

#include <string.h>

#include "cart.h"
#include "cpu.h"
#include "dma.h"
#include "input.h"
#include "statehandler.h"

enum {
  STATE_ID = 0x534d415a,  // "ZAMS"
  STATE_VERSION = 1,
  STATE_HEAD = 12,  // the id, the version and the length
};

static void console_fields(Snes* snes, StateHandler* sh) {
  sh_handleByteArray(sh, snes->ram, (int)sizeof snes->ram);

  // The clock.
  sh_handleWords(sh, &snes->hPos, &snes->vPos, NULL);
  sh_handleInts(sh, &snes->frames, NULL);
  sh_handleLongLongs(sh, &snes->cycles, &snes->syncCycle, NULL);
  sh_handleDoubles(sh, &snes->apuCatchupCycles, NULL);

  // The NMI and the vblank.
  sh_handleBools(sh, &snes->nmiEnabled, &snes->inNmi, &snes->inVblank, NULL);

  // The pads.
  sh_handleBools(sh, &snes->autoJoyRead, NULL);
  sh_handleWords(sh, &snes->autoJoyTimer, &snes->portAutoRead[0], &snes->portAutoRead[1],
                 &snes->input1->currentState, &snes->input2->currentState, NULL);

  // The rest of the console's registers.
  sh_handleBools(sh, &snes->ppuLatch, &snes->fastMem, NULL);
  sh_handleBytes(sh, &snes->multiplyA, &snes->openBus, NULL);
  sh_handleWords(sh, &snes->multiplyResult, &snes->divideA, &snes->divideResult, NULL);
}

static void cpu_fields(Cpu* cpu, StateHandler* sh) {
  sh_handleWords(sh, &cpu->a, &cpu->x, &cpu->y, &cpu->sp, &cpu->pc, &cpu->dp, NULL);
  sh_handleBytes(sh, &cpu->k, &cpu->db, NULL);
  sh_handleBools(sh, &cpu->c, &cpu->z, &cpu->v, &cpu->n, &cpu->i, &cpu->d, &cpu->xf, &cpu->mf,
                 &cpu->e, &cpu->waiting, &cpu->stopped, &cpu->nmiWanted, &cpu->intWanted,
                 &cpu->resetWanted, NULL);
}

static void dma_fields(Dma* dma, StateHandler* sh) {
  sh_handleBools(sh, &dma->hdmaInitRequested, &dma->hdmaRunRequested, NULL);
  sh_handleBytes(sh, &dma->dmaState, NULL);
  for (int i = 0; i < 8; i++) {
    DmaChannel* ch = &dma->channel[i];
    sh_handleBools(sh, &ch->dmaActive, &ch->hdmaActive, &ch->fixed, &ch->decrement,
                   &ch->indirect, &ch->fromB, &ch->unusedBit, &ch->doTransfer, &ch->terminated,
                   NULL);
    sh_handleBytes(sh, &ch->bAdr, &ch->aBank, &ch->indBank, &ch->repCount, &ch->unusedByte,
                   &ch->mode, NULL);
    sh_handleWords(sh, &ch->aAdr, &ch->size, &ch->tableAdr, NULL);
  }
}

static void all_fields(Snes* snes, StateHandler* sh) {
  console_fields(snes, sh);
  cpu_fields(snes->cpu, sh);
  dma_fields(snes->dma, sh);
  if (snes->cart->ram != NULL) sh_handleByteArray(sh, snes->cart->ram, (int)snes->cart->ramSize);
  snes->video.handleState(snes->video.user, sh);
  snes->sound.handleState(snes->sound.user, sh);
}

int machine_state_save(Snes* snes, uint8_t* data) {
  if (snes->sound.handleState == NULL) return 0;
  StateHandler* sh = sh_init(true, NULL, 0);
  uint32_t id = STATE_ID, version = STATE_VERSION, length = 0;
  sh_handleInts(sh, &id, &version, &length, NULL);
  all_fields(snes, sh);
  sh_placeInt(sh, 8, (uint32_t)sh->offset);
  const int size = sh->offset;
  if (data != NULL) memcpy(data, sh->data, (size_t)size);
  sh_free(sh);
  return size;
}

bool machine_state_load(Snes* snes, const uint8_t* data, int size) {
  if (snes->sound.handleState == NULL || size < STATE_HEAD) return false;
  StateHandler* sh = sh_init(false, data, size);
  uint32_t id = 0, version = 0, length = 0;
  sh_handleInts(sh, &id, &version, &length, NULL);
  const bool ok = id == STATE_ID && version == STATE_VERSION && length == (uint32_t)size;
  if (ok) all_fields(snes, sh);
  sh_free(sh);
  return ok;
}
