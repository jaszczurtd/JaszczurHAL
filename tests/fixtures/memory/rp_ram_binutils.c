/* Stand in for nm and objdump on branch forms hard to elicit from a compiler.
 * The "image" holds listing lines. All cases share the same symbol table. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void symbols(bool demangle) {
  const char *extra =
      getenv(demangle ? "JH_TEST_NM_DEMANGLED" : "JH_TEST_NM_RAW");
  if (extra)
    puts(extra);
  puts("         U undefined");
  puts("20000010 T no_size");
  puts("20000000 00000010 T hal_gpio_write");
  puts("20000100 00000020 T hal_micros");
  puts("20000200 00000010 t __flash_helper_veneer");
  puts("20000300 00000010 t ram_helper");
  puts("20000400 00000010 t __mystery_veneer");
  puts("10000020 00000010 T flash_helper");

  /* Two translation units, two overloads and two local timer functions. */
  const char *helper = demangle ? "(anonymous namespace)::helper()"
                                : "_ZN12_GLOBAL__N_16helperEv";
  printf("20000500 00000010 t %s\n", helper);
  printf("20000600 00000010 t %s\n", helper);
  printf("20000700 00000010 t %s\n",
         demangle ? "overload(int)" : "_Z8overloadi");
  printf("20000800 00000010 t %s\n",
         demangle ? "overload(long)" : "_Z8overloadl");
  puts("20000900 00000010 t timer_alarm_owned");
  puts("20000a00 00000010 t timer_alarm_owned");
}

int main(int argc, char **argv) {
  bool nm = false, demangle = false;
  unsigned long start = 0, stop = 0;
  for (int i = 1; i < argc - 1; ++i) {
    if (!strcmp(argv[i], "-S"))
      nm = true;
    else if (!strcmp(argv[i], "-C"))
      demangle = true;
    else {
      sscanf(argv[i], "--start-address=%lx", &start);
      sscanf(argv[i], "--stop-address=%lx", &stop);
    }
  }
  if (nm) {
    symbols(demangle);
    return 0;
  }
  if (!start || start >= stop)
    return 1;
  FILE *listing = fopen(argv[argc - 1], "r");
  if (!listing)
    return 1;
  char line[256];
  int result = 0;
  while (fgets(line, sizeof(line), listing)) {
    unsigned long address;
    if (!strchr(line, '\n') || sscanf(line, "%lx", &address) != 1) {
      result = 1;
      break;
    }
    if (address >= start && address < stop)
      fputs(line, stdout);
  }
  if (ferror(listing))
    result = 1;
  return fclose(listing) ? 1 : result;
}
