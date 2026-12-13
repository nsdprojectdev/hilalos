OUTPUT_FORMAT(binary)
ENTRY(_start)

SECTIONS
{
    . = 0x100000;

    .text : {
        *(.text._start)
        *(.text*)
        . = ALIGN(16);
    }

    .rodata : {
        *(.rodata*)
        . = ALIGN(16);
    }

    .data : {
        *(.data*)
        . = ALIGN(16);
        kernel_data_end = .;
    }

    .bss : {
        kernel_bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        kernel_bss_end = .;
    }
    kernel_bin_end = .;

    /DISCARD/ : {
        *(.eh_frame*)
        *(.comment*)
    }
}
