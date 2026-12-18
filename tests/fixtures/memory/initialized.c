#include "hal/core/hal_memory.h"

/* Negative compile probe. A nonzero initializer in BSS must be rejected. */
int HAL_CPU_ONLY_BSS(invalid_buffer) = 42;
