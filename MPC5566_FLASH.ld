/* E78 flash application image for BootloaderMPC. */
ENTRY(_start)

__HEAP_SIZE  = 32000;
__STACK_SIZE = 32000;
_config = 0x2E0000;

MEMORY
{
	APP_HEADER (rx) : ORIGIN = 0x00010000, LENGTH = 8
	FLASH (rx)  : ORIGIN = 0x00080000, LENGTH = 0x00260000
	SRAM (rwx) : ORIGIN = 0x40000000, LENGTH = 0x00020000
}

__APPLICATION_SRAM_END = ORIGIN(SRAM) + LENGTH(SRAM);
__STACK_REGION_START = __APPLICATION_SRAM_END - __STACK_SIZE;

SECTIONS
{
	INCLUDE boot-contract.ld
	.application_rchw ORIGIN(APP_HEADER) :
	{
		LONG(0x045A0000) /* Book E, core watchdog enabled. */
		LONG(_start)
	} > APP_HEADER

	.startup ORIGIN(FLASH) : ALIGN(4)
	{
		KEEP(*(.startup))
	} > FLASH

	.text_booke : ALIGN(4)
	{
		*(EXCLUDE_FILE(
			*libEFIGenie.a:*
			*libReluctorOperations.a:*
			*libEmbeddedIOOperations.a:*
			*libOperationArchitecture.a:*
			*libEmbeddedIOServices.a:*
			*EmbeddedIOServices/HardwareAbstractions/MPC5xxx/src/*.obj) .text*)
	} > FLASH

	.init : ALIGN(4)
	{
		KEEP(*(.init .init.*))
	} > FLASH

	.fini : ALIGN(4)
	{
		KEEP(*(.fini .fini.*))
	} > FLASH

	/*
	 * MPC5566 hardware-vector mode forms each external-interrupt address from
	 * IVPR plus vector_number * 0x10. The core IVOR trampolines share this
	 * region immediately after the 332 INTC slots.
	 */
	.intc_vector_table : ALIGN(0x10000)
	{
		__INTERRUPT_VECTOR_BASE = .;
		__INTERRUPT_CACHE_LOCK_START = .;
		KEEP(*(.intc_vector_table))
		__INTERRUPT_VECTOR_END = .;
		. = ALIGN(32);
		__INTERRUPT_HOT_START = .;
		KEEP(*(.interrupt_hot))
		__INTERRUPT_HOT_END = .;
		. = ALIGN(32);
		__INTERRUPT_CACHE_LOCK_END = .;
	} > FLASH

	/*
	 * Keep each static library in its own physical 128-KiB flash block. This
	 * deliberately leaves erased 0xFF space after each library so block-hash
	 * based updates can skip every library whose contents did not change.
	 */
	.library_efigenie 0x000E0000 : ALIGN(4)
	{
		__EFIGENIE_LIBRARY_START = .;
		*libEFIGenie.a:*(.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__EFIGENIE_LIBRARY_END = .;
	} > FLASH

	.library_reluctor_operations 0x00100000 : ALIGN(4)
	{
		__RELUCTOR_OPERATIONS_LIBRARY_START = .;
		*libReluctorOperations.a:*(.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__RELUCTOR_OPERATIONS_LIBRARY_END = .;
	} > FLASH

	.library_embedded_io_operations 0x00120000 : ALIGN(4)
	{
		__EMBEDDED_IO_OPERATIONS_LIBRARY_START = .;
		*libEmbeddedIOOperations.a:*(.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__EMBEDDED_IO_OPERATIONS_LIBRARY_END = .;
	} > FLASH

	.library_operation_architecture 0x00140000 : ALIGN(4)
	{
		__OPERATION_ARCHITECTURE_LIBRARY_START = .;
		*libOperationArchitecture.a:*(.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__OPERATION_ARCHITECTURE_LIBRARY_END = .;
	} > FLASH

	.library_embedded_io_services 0x00160000 : ALIGN(4)
	{
		__EMBEDDED_IO_SERVICES_LIBRARY_START = .;
		*libEmbeddedIOServices.a:*(.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__EMBEDDED_IO_SERVICES_LIBRARY_END = .;
	} > FLASH

	/*
	 * The MPC5xxx hardware layer is compiled directly into the executable,
	 * rather than into libEmbeddedIOServices.a. Keep it independently aligned
	 * as well. Its used FlexCAN and SPI code currently needs slightly more than
	 * one block, so reserve two physical flash blocks for it.
	 */
	.platform_mpc5xxx 0x00180000 : ALIGN(4)
	{
		__MPC5XXX_PLATFORM_START = .;
		*EmbeddedIOServices/HardwareAbstractions/MPC5xxx/src/*.obj(
			.text* .rodata* .gnu.linkonce.t.* .gnu.linkonce.r.*)
		__MPC5XXX_PLATFORM_END = .;
	} > FLASH

	/* Shared application metadata and initialized-data load images use the next block. */
	.ctors 0x001C0000 : ALIGN(4)
	{
		__CTOR_LIST__ = .;
		KEEP(*(SORT(.ctors.*)))
		KEEP(*(.ctors))
		__CTOR_END__ = .;
	} > FLASH

	.dtors : ALIGN(4)
	{
		__DTOR_LIST__ = .;
		KEEP(*(SORT(.dtors.*)))
		KEEP(*(.dtors))
		__DTOR_END__ = .;
	} > FLASH

	.preinit_array : ALIGN(4)
	{
		__preinit_array_start = .;
		KEEP(*(.preinit_array .preinit_array.*))
		__preinit_array_end = .;
	} > FLASH

	.init_array : ALIGN(4)
	{
		__init_array_start = .;
		KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
		KEEP(*(.init_array))
		__init_array_end = .;
	} > FLASH

	.fini_array : ALIGN(4)
	{
		__fini_array_start = .;
		KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
		KEEP(*(.fini_array))
		__fini_array_end = .;
	} > FLASH

	.rodata : ALIGN(8)
	{
		*(.rodata)
		*(.rodata.*)
		/* This static image resolves read-only pointer tables at link time. */
		*(.data.rel.ro .data.rel.ro.*)
		*(.sdata2 .sdata2.*)
	} > FLASH

	.eh_frame_hdr : ALIGN(4)
	{
		KEEP(*(.eh_frame_hdr))
	} > FLASH

	.eh_frame : ALIGN(4)
	{
		KEEP(*(.eh_frame .eh_frame.*))
	} > FLASH

	/* Copy the BIUCR writer and initialized data together during startup. */
	.ramfunc : ALIGN(8)
	{
		__DATA_START = .;
		*(.ramfunc)
		. = ALIGN(8);
	} > SRAM AT> FLASH

	.data : ALIGN(8)
	{
		*(.data)
		*(.data.*)
		*(.got2)
		*(.got2.*)
		*(.sdata .sdata.*)
		__DATA_END = .;
	} > SRAM AT> FLASH
	__DATA_LOAD = LOADADDR(.ramfunc);
	__DATA_SIZE = __DATA_END - __DATA_START;
	ASSERT(LOADADDR(.data) - __DATA_LOAD == ADDR(.data) - __DATA_START,
	       "SRAM code and data must share one startup copy")

	__APPLICATION_IMAGE_END = LOADADDR(.data) + SIZEOF(.data);

	.bss (NOLOAD) : ALIGN(8)
	{
		__BSS_START = .;
		*(.sbss)
		*(.sbss.*)
		*(.sbss2 .sbss2.*)
		*(.bss)
		*(.bss.*)
		*(COMMON)
		__BSS_END = .;
	} > SRAM
	__BSS_SIZE = SIZEOF(.bss);
	__APPLICATION_DATA_SRAM_END = ALIGN(__BSS_END, 8);

	.heap (NOLOAD) : ALIGN(16)
	{
		__HEAP = .;
		PROVIDE(_end = .);
		PROVIDE(end = .);
		. += __HEAP_SIZE;
		__HEAP_END = .;
	} > SRAM

	/* Give the tune all SRAM left between the fixed heap and stack. */
	.state_arena (NOLOAD) : ALIGN(16)
	{
		__STATE_START = .;
		. = __STACK_REGION_START;
		__STATE_END = .;
	} > SRAM

	.stack __STACK_REGION_START (NOLOAD) : ALIGN(16)
	{
		__STACK_BOTTOM = .;
		. += __STACK_SIZE;
		__SP_INIT = .;
	} > SRAM

	/DISCARD/ :
	{
		*(.comment .note.GNU-stack)
	}

	ASSERT(__APPLICATION_DATA_SRAM_END <= __HEAP, "application data overlaps the heap")
	ASSERT(__HEAP_END <= __STATE_START, "heap overlaps tune state")
	ASSERT(__STATE_START < __STATE_END && __STATE_END <= __STACK_BOTTOM, "no room for tune state")
	ASSERT(__SP_INIT == __APPLICATION_SRAM_END, "stack must end at the top of SRAM")
	ASSERT(__DATA_START >= __boot_contract_end, "application overlaps the retained boot contract")
	ASSERT(_start == ORIGIN(FLASH), "application entry must match the start of application flash")
	ASSERT(__INTERRUPT_CACHE_LOCK_END <= 0x000E0000,
	       "application/platform code overlaps the first library block")
	ASSERT(SIZEOF(.library_efigenie) <= 0x20000,
	       "EFIGenie library exceeds its 128-KiB flash block")
	ASSERT(SIZEOF(.library_reluctor_operations) <= 0x20000,
	       "ReluctorOperations library exceeds its 128-KiB flash block")
	ASSERT(SIZEOF(.library_embedded_io_operations) <= 0x20000,
	       "EmbeddedIOOperations library exceeds its 128-KiB flash block")
	ASSERT(SIZEOF(.library_operation_architecture) <= 0x20000,
	       "OperationArchitecture library exceeds its 128-KiB flash block")
	ASSERT(SIZEOF(.library_embedded_io_services) <= 0x20000,
	       "EmbeddedIOServices library exceeds its 128-KiB flash block")
	ASSERT(SIZEOF(.platform_mpc5xxx) <= 0x40000,
	       "MPC5xxx hardware layer exceeds its two 128-KiB flash blocks")
	ASSERT((ADDR(.intc_vector_table) & 0xFFFF) == 0, "interrupt vectors are not 64-KiB aligned")
	ASSERT(SIZEOF(.intc_vector_table) <= 0x10000, "interrupt vectors exceed one IVPR region")
	ASSERT((__INTERRUPT_CACHE_LOCK_START & 31) == 0, "interrupt cache-lock start is not line aligned")
	ASSERT((__INTERRUPT_CACHE_LOCK_END & 31) == 0, "interrupt cache-lock end is not line aligned")
	ASSERT((__INTERRUPT_CACHE_LOCK_END - __INTERRUPT_CACHE_LOCK_START) <= 0x2000,
	       "interrupt cache-lock region exceeds one quarter of L1 cache")
	ASSERT(SIZEOF(.application_rchw) == 8, "application RCHW and vector must be eight bytes")
	ASSERT((__APPLICATION_IMAGE_END - ORIGIN(FLASH)) <= LENGTH(FLASH), "application image exceeds flash")
	/* The last two blocks share an RWW partition; keep config writes independent of code. */
	ASSERT(__APPLICATION_IMAGE_END <= 0x002C0000, "application overlaps the config RWW partition")
	ASSERT(_config == 0x002E0000, "config must occupy the last 128-KiB flash block")
}
