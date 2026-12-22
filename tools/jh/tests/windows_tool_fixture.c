/* The component test puts this executable under each tool's normal name.
 * The C++ probe succeeds only with the RP2040 multilib arguments. */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

static int compile_probe(int argc, wchar_t **argv) {
  if (GetEnvironmentVariableW(L"JH_TEST_FAIL_CSTDLIB", NULL, 0))
    return 1;
  if (argc != 8 || wcscmp(argv[1], L"-mcpu=cortex-m0plus") ||
      wcscmp(argv[2], L"-mthumb") || wcscmp(argv[3], L"-mfloat-abi=soft") ||
      wcscmp(argv[4], L"-c") || wcscmp(argv[6], L"-o"))
    return 2;
  FILE *input = NULL, *object = NULL;
  if (_wfopen_s(&input, argv[5], L"rb"))
    return 3;
  char line[64] = {0};
  const int probe = fgets(line, sizeof line, input) != NULL &&
                    !strcmp(line, "#include <cstdlib>\n");
  if (fclose(input) || !probe || _wfopen_s(&object, argv[7], L"wb"))
    return 4;
  return fclose(object);
}

int wmain(int argc, wchar_t **argv) {
  if (argc < 2)
    return 2;
  const wchar_t *base = wcsrchr(argv[0], L'\\');
  if (!base)
    base = wcsrchr(argv[0], L'/');
  const wchar_t *name = base ? base + 1 : argv[0];
  if (!wcscmp(name, L"arm-none-eabi-g++.exe"))
    return compile_probe(argc, argv);
  if (!wcscmp(name, L"picotool.exe")) {
    if (!wcscmp(argv[1], L"version"))
      puts("picotool v2.3.1");
    else if (!wcscmp(argv[1], L"help"))
      fputs("LOAD VERIFY REBOOT SEAL\n", stderr);
    else
      return 2;
    return 0;
  }
  if (wcscmp(argv[1], L"--version"))
    return 2;
  if (!wcscmp(name, L"cmake.exe"))
    puts("cmake version 3.28.3");
  else if (!wcscmp(name, L"ninja.exe"))
    puts("1.11.1");
  else if (!wcscmp(name, L"openocd.exe"))
    puts("Open On-chip Debugger 0.12.0");
  else if (!wcscmp(name, L"arm-none-eabi-gcc.exe"))
    puts("ARM-NONE-EABI-GCC (x64) 13.2.0");
  else if (!wcscmp(name, L"riscv32-unknown-elf-gcc.exe"))
    puts("riscv32-unknown-elf-gcc 14.2.0");
  else
    return 2;
  return 0;
}
