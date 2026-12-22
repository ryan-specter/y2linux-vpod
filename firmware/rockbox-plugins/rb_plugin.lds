/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Linker script for Rockbox 4.0 plugins on iPod Classic (ipod6g).
 *
 * Rockbox 4.0 ipod6g loads plugins at 0x0bdfc000 (the top 2 MiB plugin buffer
 * below the codec/TTB region in 64 MiB DRAM). The 28-byte struct plugin_header
 * must sit at byte 0 of the output flat binary, and end_addr is rounded to an
 * 8-byte boundary for Rockbox's TLSF allocator. */

OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(plugin__start)

MEMORY
{
    PLUGIN_RAM : ORIGIN = 0x0bdfc000, LENGTH = 0x100000
}

SECTIONS
{
    .header 0x0bdfc000 :
    {
        plugin_start_addr = .;
        KEEP(*(.header))
        . = ALIGN(4);
    } > PLUGIN_RAM

    .text :
    {
        *(.text .text.*)
        . = ALIGN(4);
    } > PLUGIN_RAM

    .rodata :
    {
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > PLUGIN_RAM

    .data :
    {
        *(.data .data.*)
        . = ALIGN(4);
    } > PLUGIN_RAM

    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        plugin_bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        plugin_end_addr = .;
    } > PLUGIN_RAM

    /DISCARD/ :
    {
        *(.ARM.exidx* .ARM.extab* .eh_frame* .comment .note*)
    }
}
