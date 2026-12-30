"""Exercise the E78 release image with Unicorn 2.1 and simulated peripheral registers."""
import hashlib
import json
from pathlib import Path
from struct import pack, unpack
from subprocess import check_output

from unicorn import Uc, UC_ARCH_PPC, UC_MODE_BIG_ENDIAN, UC_MODE_PPC32, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ
from unicorn.ppc_const import UC_CPU_PPC32_E500V2_V30, UC_PPC_REG_3, UC_PPC_REG_PC, UC_PPC_REG_LR

BUILD = Path(__file__).resolve().parents[1] / 'build/MPC5566-Flash-Release'
SRAM = 0x40000000
FLASH = 0xc3f88000
BIUCR = FLASH + 0x1c
CAN = 0xfffc0000
ETPU = 0xc3fc0000
symbols = check_output(['nm', '-C', BUILD / 'firmware.elf'], text=True).splitlines()


def address(name):
    return next(int(line.split()[0], 16) for line in symbols if name in line)


def full_image():
    release = json.loads((BUILD / '_deps/bootloadermpc-release.json').read_text())
    boot = (BUILD / 'EFIGenie-E78-Bootloader.bin').read_bytes()
    app = (BUILD / 'EFIGenie-E78.bin').read_bytes()
    image = (BUILD / 'EFIGenie-E78-Full.bin').read_bytes()
    asset = next(a for a in release['assets'] if a['name'] == 'Bootloader-E78.bin')
    assert 'sha256:' + hashlib.sha256(boot).hexdigest() == asset['digest']
    assert image[0x4000:0x4000 + len(boot)] == boot
    assert image[0x10000:0x10000 + len(app)] == app
    assert image[0x2e0000:] == b'\xff' * 0x20000
    return image


def check():
    cpu = Uc(UC_ARCH_PPC, UC_MODE_PPC32 | UC_MODE_BIG_ENDIAN)
    cpu.ctl_set_cpu_model(UC_CPU_PPC32_E500V2_V30)
    for base, length in [(0, 0x300000), (SRAM, 0x20000), (0xc3f80000, 0x40000), (0xfff00000, 0x100000)]:
        cpu.mem_map(base, length)
    image = full_image()
    cpu.mem_write(0, image)

    def store(a, value):
        cpu.mem_write(a, pack('>I', value))

    def read(a):
        return unpack('>I', cpu.mem_read(a, 4))[0]

    def run(start, end):
        cpu.emu_start(start, end, count=1000000)
        assert cpu.reg_read(UC_PPC_REG_PC) == end

    def call(name, *args):
        for i, value in enumerate(args):
            cpu.reg_write(UC_PPC_REG_3 + i, value)
        cpu.reg_write(UC_PPC_REG_LR, 0x80000000)
        run(address(name), 0x80000000)
        return cpu.reg_read(UC_PPC_REG_3)

    store(0xc3f80004, 0xc8)  # PLL locked
    store(BIUCR, 0xff00)
    run(read(0x4004), read(0x10004))
    timing = read(BIUCR)
    assert timing == 0x14bfd
    writes = []
    peripherals = set()

    def trace(cpu, access, reg, size, value, ctx):
        assert reg >= FLASH, 'Application wrote to the PLL'
        if reg == BIUCR:
            assert SRAM <= cpu.reg_read(UC_PPC_REG_PC) < SRAM + 0x20000 and size == 4
            writes.append(value)
        if 0xfff90000 <= reg < 0xfffc4000:
            peripherals.add(reg & ~0x3fff)

    def acknowledge_freeze(cpu, access, reg, size, value, ctx):
        mcr = read(CAN)
        store(CAN, (mcr & ~0x01000000) | ((mcr & 0x10000000) >> 4))

    cpu.hook_add(UC_HOOK_MEM_WRITE, trace, begin=0xc3f80000, end=0xfffc3fff)
    cpu.hook_add(UC_HOOK_MEM_READ, acknowledge_freeze, begin=CAN, end=CAN + 3)
    run(read(0x10004), address('InitializeAndLockInterruptCache'))
    # Skip e200z6 cache locking and INTC setup, which Unicorn does not model.
    call('RunGlobalConstructors')
    # Reject a missing signature or an unknown clock before touching peripherals.
    context = cpu.context_save()
    for offset in (0, 24, 28):
        saved = read(SRAM + offset)
        store(SRAM + offset, 0)
        # Full LTO folds abort into main. Verify Halt disables interrupts and spins.
        cpu.emu_start(address(' T main'), 0, count=10000)
        pc = cpu.reg_read(UC_PPC_REG_PC)
        assert read(pc - 4) == 0x7c000146 and read(pc) == 0x48000000  # wrteei 0, b .
        assert not peripherals and not writes
        store(SRAM + offset, saved)
        cpu.context_restore(context)
    # Stop at main's explicit interrupt enable just before system.Initialize().
    main = address(' T main')
    run(main, image.index(pack('>II', 0x7c008146, 0x4c00012c), main))  # wrteei 1, isync
    assert {0xfff90000, 0xfff94000, 0xfff98000, 0xfff9c000, CAN} <= peripherals
    assert not writes
    clocks = read(address('MPC5xxxSystemClockService::_instance'))
    assert SRAM <= clocks < SRAM + 0x20000
    for method, hz in [('GetExternalCrystalFrequency', 8000000), ('SystemClockHz', 128000000),
                       ('PeripheralClockHz', 128000000)]:
        assert call('BootClockService::' + method + 'Implementation()', clocks) == hz

    # MPC5566 RM 18.4.3 and 18.4.4. Channel accesses and time base writes
    # fault with MDIS set. Model a short delay before STF follows MDIS.
    engines = (ETPU + 0x14, ETPU + 0x18)
    stopped = dict.fromkeys(engines, False)
    mdis = 1 << 30
    stf = 1 << 28

    def engine_status(cpu, access, reg, size, value, ctx):
        if reg in engines:
            ecr = read(reg)
            store(reg, (ecr & ~stf) | (stf if stopped[reg] else 0))
            stopped[reg] = bool(ecr & mdis)

    def check_etpu_write(cpu, access, reg, size, value, ctx):
        offset = reg - ETPU
        if 0x400 <= offset < 0x600 or 0x20 <= offset < 0x30:
            engine = engines[0]
        elif 0x800 <= offset < 0xa00 or 0x40 <= offset < 0x50:
            engine = engines[1]
        else:
            return
        assert not stopped[engine] and not (read(engine) & (mdis | stf)), f'eTPU stopped during write to {reg:#x}'

    cpu.mem_map(ETPU, 0x14000)
    store(ETPU, 7 << 16)  # 16 KiB shared code memory
    cpu.hook_add(UC_HOOK_MEM_READ, engine_status, begin=engines[0], end=engines[1] + 3)
    cpu.hook_add(UC_HOOK_MEM_WRITE, check_etpu_write, begin=ETPU, end=ETPU + 0xfff)
    assert call('MPC5xxxETPUService::Initialize()') == 1
    assert read(ETPU) & 1  # global time bases running

    # Verify the loaded Set 1 GPIO transition entries on the actual target
    # image. Both edges save Capture1 before the original thread raises IRQ.
    def instruction(word):
        return read(ETPU + 0x10000 + word * 4)

    assert instruction(4) == 0x41014100  # GPIO outputs unchanged
    assert instruction(2) == 0x41064104  # either-edge init unchanged
    capture = instruction(6) & 0x3fff
    for word in (6, 7, 14):
        assert instruction(word) == (0x4000 | capture) * 0x10001
    assert instruction(capture) == 0x7ffe7fff      # P = ERT_A
    assert instruction(capture + 1) == 0xcffffa84  # frame[4] = P
    assert instruction(capture + 2) == 0xf7c0245f  # jump to GPIO transition at 0x122
    assert instruction(0x122) == 0xf7e0235f
    assert instruction(0x123) == 0x7fefffff       # clear transition latch

    # Simulate completion with and without PEG for doubleword writes and erases.
    for success in (True, False):
        for data in (SRAM + 0x4000, 0):
            writes.clear()
            store(FLASH, 0x600 if success else 0x400)
            cpu.mem_write(SRAM + 0x4000, b'ABCDEFGH')
            assert call('::ConfigFlashOperation(', 0x2e0000, data) == int(success)
            assert writes == [0x14b0d, 0x14b0c, 0x14b0d, timing]


if __name__ == '__main__':
    check()
    print('E78 boot handoff, peripheral setup and flash control checks passed')
