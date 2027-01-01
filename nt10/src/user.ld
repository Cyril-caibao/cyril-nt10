ENTRY(_start)
SECTIONS {
  . = 0x40000000;
  .text : { *(.text*) *(.rodata*) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
