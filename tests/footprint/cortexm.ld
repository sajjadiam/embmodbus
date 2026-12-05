/* Synthetic Cortex-M link-only memory map, not a board linker script. */
ENTRY(main)
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 256K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 64K
}
SECTIONS
{
    .text : { *(.text .text.*) } > FLASH
    .rodata : { *(.rodata .rodata.*) } > FLASH
    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > FLASH
    .data : { *(.data .data.*) } > RAM AT> FLASH
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) } > RAM
}
