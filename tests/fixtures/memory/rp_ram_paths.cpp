#define RAM(name)                                                              \
  __attribute__((section(".time_critical." #name), noinline)) name
extern "C" {
volatile unsigned sink;
__attribute__((noinline, used)) void flash_helper(void) { sink++; }
}
namespace {
void RAM(helper)(long) { flash_helper(); }
void RAM(helper)(int value) { sink = (unsigned)value; }
} // namespace
extern "C" {
// The overload that calls flash comes first, so a check that tells the two
// apart by name has already marked "helper" as checked when it gets there.
unsigned RAM(hal_micros)(void) {
  helper(1L);
  helper(1);
  return sink;
}
void RAM(hal_gpio_write)(unsigned pin) { sink = pin; }
void _start(void) { hal_gpio_write(hal_micros()); }
}
