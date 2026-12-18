#define RAM(name)                                                              \
  __attribute__((section(".time_critical." #name), noinline)) name
#define FLASH __attribute__((noinline, used))
#define STR2(x) #x
#define STR(x) STR2(x)
volatile unsigned sink;
FLASH void flash_helper(void) { sink++; }
FLASH void hal_assert_fail(void) { sink += 2u; }
#ifdef ATOMIC
/* The helper's symbol, not the compiler builtin of that name. */
void atomic_helper(void) __asm__(STR(ATOMIC));
FLASH void atomic_helper(void) { sink += 3u; }
#endif
#ifdef MICROS_VIA_RAM_HELPER
void RAM(ram_helper)(void) { flash_helper(); }
#endif
#ifndef NO_MICROS
#ifdef MICROS_IN_FLASH
FLASH unsigned hal_micros(void) { return sink; }
#else
unsigned RAM(hal_micros)(void) {
#ifdef MICROS_CALLS_FLASH
  flash_helper();
#endif
#ifdef MICROS_IT_CALL
  __asm__ volatile("cmp %0, #0\n\tit ne\n\tblne flash_helper"
                   :
                   : "r"(sink)
                   : "r0", "r1", "r2", "r3", "r12", "lr", "cc", "memory");
#endif
#ifdef MICROS_VIA_RAM_HELPER
  ram_helper();
#endif
  return sink;
}
#endif
#endif
void RAM(hal_gpio_write)(unsigned pin) {
  if (pin > 29u) {
    hal_assert_fail();
  }
  sink = pin;
}
void RAM(timer_alarm_owned)(void) {
#ifdef ATOMIC
  atomic_helper();
#endif
  sink = 0u;
}
void _start(void) {
#ifndef NO_MICROS
  sink = hal_micros();
#endif
  hal_gpio_write(sink);
  timer_alarm_owned();
}
