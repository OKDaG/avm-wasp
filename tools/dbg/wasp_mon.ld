OUTPUT_ARCH(mips)
ENTRY(_start)
SECTIONS
{
	. = 0x81a00000;
	.text : { *(.text.start) *(.text*) *(.rodata*) *(.data*) *(.sdata*) }
	/DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.comment) *(.pdr) *(.gnu.attributes) }
}
