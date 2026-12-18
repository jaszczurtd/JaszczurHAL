#include "hal/core/hal_memory.h"

volatile uint64_t HAL_CPU_ONLY_BSS(host_buffer);
void HAL_RAM_FUNC(host_probe)(void);
void HAL_RAM_FUNC(host_probe)(void) { host_buffer = 1u; }
