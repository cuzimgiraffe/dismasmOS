ENTRY(_start)

SECTIONS
{
    /* Kernel load address */
    . = 1M;

    _kernel_start = .;

    /* Multiboot header and code */
    .text : ALIGN(4K)
    {
        KEEP(*(.multiboot))
        *(.text*)
    }

    _text_end = .;

    /* Read-only data section */
    .rodata : ALIGN(4K)
    {
        *(.rodata*)
    }

    _rodata_end = .;

    /* Initialized mutable data */
    .data : ALIGN(4K)
    {
        *(.data*)
    }

    _data_end = .;

    /* Zero-initialized BSS data */
    .bss : ALIGN(4K)
    {
        *(COMMON)
        *(.bss*)
    }

    _kernel_end = .;
}
