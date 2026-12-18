MEMORY {
  FLASH (rx) : ORIGIN = 0x10000000, LENGTH = 1M
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 256K
}
SECTIONS {
  .text : { *(.text*) } > FLASH
  .data : { *(.time_critical*) *(.data*) } > RAM AT > FLASH
}
