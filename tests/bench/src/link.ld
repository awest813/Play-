/* Benchmark programs load at 1 MB, where PS2 executables usually start. */
ENTRY(_start)
/* Two segments, so the gap between code and data takes no room in the file */
PHDRS
{
	text PT_LOAD;
	data PT_LOAD;
}
SECTIONS
{
	. = 0x00100000;
	.text : { *(.text.start) *(.text*) } :text
	.rodata : { *(.rodata*) }
	/* Keep writable data off the code's pages: the EE recompiler write-protects
	   pages that hold compiled code, and every store to such a page is a fault and
	   a flush of the compiled code, as for self-modifying code. 64 KB covers the
	   largest host page size. */
	. = ALIGN(0x10000);
	.data : { *(.data*) } :data
	_gp = ALIGN(16) + 0x7FF0;
	.sdata : { *(.sdata*) }
	. = ALIGN(16);
	_bss_start = .;
	.sbss : { *(.sbss*) }
	.bss : { *(.bss*) *(COMMON) }
	. = ALIGN(16);
	_bss_end = .;
	/DISCARD/ : { *(.comment) *(.note*) *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.gnu.attributes) }
}
