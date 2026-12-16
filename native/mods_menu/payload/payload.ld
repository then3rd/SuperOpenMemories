ENTRY(mm_set_value)
SECTIONS
{
  . = 0;
  .text : {
    *(.text .text.*)
    *(.rodata .rodata.*)
    KEEP(*(.mmctx))
  }
  /DISCARD/ : { *(.data .data.* .bss .bss.* COMMON) *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) }
}
ASSERT(SIZEOF(.data) == 0, "payload must not have writable sections")
