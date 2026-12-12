#pragma once

/* Simulated RP2040 DMA register block. Every register is an object whose
 * reads and writes pass through the fake, so a test can move the simulated
 * DMA between any two accesses of the code under test. Registers hold a
 * whole host pointer where the chip holds a 32-bit address. */

#include "pico/platform.h"

#include <stdint.h>

#define NUM_DMA_CHANNELS 12u
#define DMA_CH0_CTRL_TRIG_EN_BITS 0x00000001u
#define DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB 11u
#define DMA_CH0_CTRL_TRIG_CHAIN_TO_BITS 0x00007800u
#define DMA_CH0_CTRL_TRIG_BUSY_BITS 0x01000000u

struct jh_fake_dma_reg {
  uintptr_t value;
  operator uintptr_t() const;
  jh_fake_dma_reg &operator=(uintptr_t next);
};

typedef struct {
  jh_fake_dma_reg read_addr;
  jh_fake_dma_reg write_addr;
  jh_fake_dma_reg transfer_count;
  jh_fake_dma_reg ctrl_trig;
  jh_fake_dma_reg al1_ctrl;
  jh_fake_dma_reg al1_read_addr;
  jh_fake_dma_reg al1_write_addr;
  jh_fake_dma_reg al1_transfer_count_trig;
  jh_fake_dma_reg al2_ctrl;
  jh_fake_dma_reg al2_transfer_count;
  jh_fake_dma_reg al2_read_addr;
  jh_fake_dma_reg al2_write_addr_trig;
  jh_fake_dma_reg al3_ctrl;
  jh_fake_dma_reg al3_write_addr;
  jh_fake_dma_reg al3_transfer_count;
  jh_fake_dma_reg al3_read_addr_trig;
} dma_channel_hw_t;

/* al1_ctrl reads back the enable bit and the chain target of the channel;
 * a write sets both without triggering it. A write to abort stops every
 * channel of its mask at once. */
typedef struct {
  dma_channel_hw_t ch[NUM_DMA_CHANNELS];
  jh_fake_dma_reg inte0;
  jh_fake_dma_reg ints0;
  jh_fake_dma_reg abort;
} dma_hw_t;

extern dma_hw_t jh_fake_dma_hw;
#define dma_hw (&jh_fake_dma_hw)

/* Read-modify-write of the bits in write_mask, as the SDK does through the
 * atomic XOR alias. */
static inline void hw_write_masked(jh_fake_dma_reg *addr, uint32_t values,
                                   uint32_t write_mask) {
  const uintptr_t current = *addr;
  *addr = (current & ~(uintptr_t)write_mask) | ((uintptr_t)values & write_mask);
}
