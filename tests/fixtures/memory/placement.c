#include "hal/core/hal_memory.h"
#include <stdint.h>
static uint64_t HAL_CPU_ONLY_BSS(cpu_buffer)[128];
static uint64_t HAL_CPU_ONLY_BSS(unused_buffer)[128] __attribute__((used));
static uint32_t ordinary_buffer;
static uint32_t fault_stack[128] __attribute__((section(".ccmram.fault")));
#ifdef WITH_TLS
static uint32_t tls_storage[5000] __attribute__((section(".ccmram.tls")));
#endif
extern char end;
volatile uintptr_t sink;
void SystemInit(void) {}
int main(void) {
  sink = (uintptr_t)cpu_buffer;
  sink = (uintptr_t)&ordinary_buffer;
  sink = (uintptr_t)fault_stack;
  sink = (uintptr_t)&end;
#ifdef WITH_TLS
  sink = (uintptr_t)tls_storage;
#endif
  return 0;
}
