#pragma once

/* Simulated DMA debug registers: per channel, the transfer requests the
 * channel has counted but not served yet (dbg_ctdreq). Writing zero clears
 * the count, as on the chip. */

#include "hardware/structs/dma.h"

#include <stdint.h>

typedef struct {
  uint32_t dbg_ctdreq;
  uint32_t dbg_tcr;
} dma_debug_channel_hw_t;

typedef struct {
  dma_debug_channel_hw_t ch[NUM_DMA_CHANNELS];
} dma_debug_hw_t;

extern dma_debug_hw_t jh_fake_dma_debug_hw;
#define dma_debug_hw (&jh_fake_dma_debug_hw)
