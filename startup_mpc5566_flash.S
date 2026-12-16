	.section .startup, "ax"
	.align 2
	.globl _start
	.type _start, @function
_start:
	wrteei	0

# Initialize every GPR before any value can be spilled in lock-step mode.

# Leave r1 alone until the application SRAM stack has valid ECC.
	li	0, 0
	li	2, 0
	li	3, 0
	li	4, 0
	li	5, 0
	li	6, 0
	li	7, 0
	li	8, 0
	li	9, 0
	li	10, 0
	li	11, 0
	li	12, 0
	li	13, 0
	li	14, 0
	li	15, 0
	li	16, 0
	li	17, 0
	li	18, 0
	li	19, 0
	li	20, 0
	li	21, 0
	li	22, 0
	li	23, 0
	li	24, 0
	li	25, 0
	li	26, 0
	li	27, 0
	li	28, 0
	li	29, 0
	li	30, 0
	li	31, 0

# Enable SPE before any compiled application code executes.
    mfmsr 3
    oris 3, 3, 0x0200
    mtmsr 3
    isync
    mtspr 512, 0

# Initialize application SRAM without touching the retained boot contract.
	lis	5, __boot_contract_end@h
	ori	5, 5, __boot_contract_end@l
	lis	6, __APPLICATION_SRAM_END@h
	ori	6, 6, __APPLICATION_SRAM_END@l
	bl	InitializeSramEccRange
	b	ApplicationSramEccInitialized

# MPC5566 cold SRAM requires aligned 64-bit writes before smaller accesses.
# stmw 30 writes the zeroed 30/31 pair as one aligned 64-bit operation.
InitializeSramEccRange:
	subf	9, 5, 6
	srwi	9, 9, 3
	cmpwi	9, 0
	beqlr
	mtctr	9
InitializeApplicationSramEccLoop:
	stmw	30, 0(5)
	addi	5, 5, 8
	bdnz	InitializeApplicationSramEccLoop
	blr
ApplicationSramEccInitialized:

# Install the application stack before calling compiled code.
	lis	1, __SP_INIT@h
	ori	1, 1, __SP_INIT@l
	stwu	0, -16(1)	# Initial ABI linkage area.

# Copy ordinary initialized data from its flash load address to SRAM.
	lis	4, __DATA_LOAD@h
	ori	4, 4, __DATA_LOAD@l
	lis	5, __DATA_START@h
	ori	5, 5, __DATA_START@l
	lis	9, __DATA_SIZE@h
	ori	9, 9, __DATA_SIZE@l
	bl	CopyInitializedBytes

# Clear BSS.
	lis	5, __BSS_START@h
	ori	5, 5, __BSS_START@l
	lis	9, __BSS_SIZE@h
	ori	9, 9, __BSS_SIZE@l
	cmpwi	9, 0
	beq	BssInitialized
	mtctr	9
	subi	5, 5, 1
	li	4, 0
ClearBssLoop:
	stbu	4, 1(5)
	bdnz	ClearBssLoop
BssInitialized:

	# Replace all cache state inherited from the resident bootloader with a
	# known 8-way application configuration, then lock the complete interrupt
	# vector and shared-entry region before any application code runs.
	bl	InitializeAndLockInterruptCache

	# Run constructors after memory, the stack, and the cache are ready.
	bl	RunGlobalConstructors

	# Install the e200z6 IVORs and select MPC5566 INTC hardware-vector mode.
	# This also clears all inherited INTC priorities and leaves MSR[EE] clear.
	bl	InitializeHardwareInterrupts

	bl	main
ApplicationReturned:
	b	ApplicationReturned
	.size _start, .-_start

CopyInitializedBytes:
	cmpwi	9, 0
	beqlr
	mtctr	9
	subi	4, 4, 1
	subi	5, 5, 1
CopyInitializedBytesLoop:
	lbzu	6, 1(4)
	stbu	6, 1(5)
	bdnz	CopyInitializedBytesLoop
	blr

RunGlobalConstructors:
	stwu	1, -16(1)
	mflr	0
	stw	0, 20(1)

	lis	3, __preinit_array_start@h
	ori	3, 3, __preinit_array_start@l
	lis	4, __preinit_array_end@h
	ori	4, 4, __preinit_array_end@l
	bl	CallFunctionArray

	lis	3, __init_array_start@h
	ori	3, 3, __init_array_start@l
	lis	4, __init_array_end@h
	ori	4, 4, __init_array_end@l
	bl	CallFunctionArray

	lwz	0, 20(1)
	mtlr	0
	addi	1, 1, 16
	blr

# The MPC5566 has a unified 32-KiB cache with 32-byte lines. Discard the cache
# configuration and cache-as-RAM locks inherited from the bootloader, select
# the normal 128-set x 8-way organization, then touch-and-lock every line in
# the linker's contiguous vector-table and shared-entry range.
#
# Returns 3 = 1 when every lock completed without CUL/CLO, otherwise zero.
InitializeAndLockInterruptCache:
	# Disable cache lookups and clear all configurable fields. L1CSR0 changes
	# require the ordering sequence specified by the e200z6 documentation.
	li	3, 0
	msync
	isync
	mtspr	1010, 3
	isync

	# Remove every inherited line lock. CLFC clears itself when the operation
	# completes (approximately 134 clocks).
	li	3, 0x0100		# L1CSR0[CLFC]
	msync
	isync
	mtspr	1010, 3
ClearCacheLocksWait:
	mfspr	4, 1010
	andi.	4, 4, 0x0100
	bne	ClearCacheLocksWait

	# Invalidate all inherited cache contents after their lock bits are clear.
	li	3, 0x0002		# L1CSR0[CINV]
	msync
	isync
	mtspr	1010, 3
InvalidateCacheWait:
	mfspr	4, 1010
	andi.	4, 4, 0x0002
	bne	InvalidateCacheWait

	# CE=1 with every other field clear selects normal write-through operation,
	# enabled buffering/streaming, WAM=0, and 128 sets x 8 ways (CORG=0).
	li	3, 0x0001
	msync
	isync
	mtspr	1010, 3
	isync

	lis	4, __INTERRUPT_CACHE_LOCK_START@h
	ori	4, 4, __INTERRUPT_CACHE_LOCK_START@l
	lis	5, __INTERRUPT_CACHE_LOCK_END@h
	ori	5, 5, __INTERRUPT_CACHE_LOCK_END@l
LockInterruptCacheLine:
	cmplw	4, 5
	bge	InterruptCacheLockComplete
	icbtls	0, 0, 4
	addi	4, 4, 32
	b	LockInterruptCacheLine

InterruptCacheLockComplete:
	msync
	isync
	mfspr	3, 1010
	andi.	3, 3, 0x0600	# CUL or CLO indicates lock failure
	li	3, 0
	bnelr
	li	3, 1
	blr

# Call each non-null function pointer in the half-open range [3, 4).
CallFunctionArray:
	stwu	1, -32(1)
	mflr	0
	stw	0, 36(1)
	stw	30, 16(1)
	stw	31, 20(1)
	mr	30, 3
	mr	31, 4
CallFunctionArrayLoop:
	cmplw	30, 31
	beq	CallFunctionArrayComplete
	lwz	12, 0(30)
	addi	30, 30, 4
	cmpwi	12, 0
	beq	CallFunctionArrayLoop
	mtctr	12
	bctrl
	b	CallFunctionArrayLoop
CallFunctionArrayComplete:
	lwz	30, 16(1)
	lwz	31, 20(1)
	lwz	0, 36(1)
	mtlr	0
	addi	1, 1, 32
	blr
