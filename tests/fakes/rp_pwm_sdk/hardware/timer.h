#pragma once

#include <stdint.h>

/* Microseconds since boot, from the time of the simulated PWM slices. */
uint64_t time_us_64(void);
