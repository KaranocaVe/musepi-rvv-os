OUTPUT_ARCH("riscv")
ENTRY(_start)

SECTIONS {
  . = 0;

  .text : {
    *(.text .text.*)
  }

  .rodata : {
    *(.rodata .rodata.*)
  }

  .data : {
    *(.sdata .sdata.*)
    *(.data .data.*)
  }

  .bss : {
    __bss_start = .;
    *(.sbss .sbss.*)
    *(.bss .bss.*)
    *(COMMON)
    __bss_end = .;
  }

  /DISCARD/ : {
    *(.comment)
    *(.riscv.attributes)
    *(.eh_frame)
    *(.note*)
    *(.interp)
    *(.dynsym)
    *(.dynstr)
    *(.hash)
    *(.gnu.hash)
    *(.dynamic)
    *(.rela*)
  }
}
