/* flat binary at 0; everything PC-relative (-mcmodel=tiny), the stack last. mkdualboot.py places it 4 KiB aligned. */
ENTRY(_entry)
SECTIONS {
  . = 0;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) }
  .stack : { *(.stack) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.ARM.*) }
}
