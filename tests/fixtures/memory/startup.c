/* Run the production reset routine against synthetic linker boundaries. */
#include <stdint.h>
#include <stdlib.h>
typedef void (*init_function_t)(void);
static uint32_t source[2] = {23u, 47u};
static uint32_t data[2], bss[2], ccm[2], retained[2] = {71u, 93u};
static uint32_t code_image[2] = {61u, 67u}, code[2];
static unsigned barriers;
static unsigned stage;
#define _sidata source[0]
#define _sdata data[0]
#define _edata data[2]
#define _sbss bss[0]
#define _ebss bss[2]
#define _sccmbss ccm[0]
#define _eccmbss ccm[CCM_WORDS]
#define _siccmcode code_image[0]
#define _sccmcode code[0]
#define _eccmcode code[2]
#define JH_STARTUP_CODE_BARRIER() (++barriers)
static void verify(void) {
  if (data[0] != 23u || data[1] != 47u || bss[0] || bss[1] ||
      ccm[0] != (CCM_WORDS ? 0u : 19u) || ccm[1] != (CCM_WORDS ? 0u : 19u) ||
      code[0] != 61u || code[1] != 67u || barriers != 1u ||
      retained[0] != 71u || retained[1] != 93u)
    exit(1);
}
void SystemInit(void) {
  verify();
  if (stage++ != 0u)
    exit(2);
}
static void preinit(void) {
  verify();
  if (stage++ != 1u)
    exit(3);
}
static void constructor(void) {
  verify();
  if (stage++ != 2u)
    exit(4);
}
static init_function_t preinit_array[] = {preinit};
static init_function_t init_array[] = {constructor};
#define __preinit_array_start preinit_array
#define __preinit_array_end (preinit_array + 1)
#define __init_array_start init_array
#define __init_array_end (init_array + 1)
int probe_main(void) {
  verify();
  exit(stage == 3u ? 0 : 5);
}
#define main probe_main
#include "reset_handler.inc"
#undef main
int main(void) {
  data[0] = data[1] = bss[0] = bss[1] = ccm[0] = ccm[1] = 19u;
  Reset_Handler();
  return 6;
}
