#include "hal/core/hal_memory.h"
#ifdef __cplusplus
extern "C" {
#endif
volatile int result;
int HAL_RAM_FUNC(ram_probe)(int value);
int HAL_RAM_FUNC(ram_probe)(int value) { return value + 7; }
void Reset_Handler(void) { result = ram_probe(result); }
int main(void) { return ram_probe(5) != 12; }
#ifdef __cplusplus
}
#endif
