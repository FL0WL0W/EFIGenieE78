# EFIGenie E78

Flash-resident EFIGenie application for the MPC5566/e200z6 in the E78 ECU.
The application uses PPC32 Book E instructions and hardware SPE single-precision
floating point. Double precision uses software helpers.

The firmware now executes [length-prefixed instructions](INTERPRETER.md)
directly from the tune. This format requires an updated encoder. Tunes
from the previous editor format are rejected.

## Hardware

12692201 - 4 cylinder
12668866 - 4 cylinder
...

## Build

Requirements: CMake 4.0+, GNU Make, Git, Python 3, a native C/C++17 compiler
(Clang 18 works), Bash, and GNU coreutils. Network access is needed to
fetch dependencies and refresh the LLVM fork. Each configure checks GitHub for
the [latest BootloaderMPC release](https://github.com/FL0WL0W/BootloaderMPC/releases/latest)
and prints the selected tag. CMake verifies `Bootloader-E78.bin` against the
release's SHA-256 digest and uses `BootApi.hpp` and `boot-contract.ld` from
the same tag.

```bash
cmake --preset MPC5566-Flash-Release
cmake --build --preset MPC5566-Flash-Release --parallel
```

Rerun both commands to pick up a new bootloader release. If GitHub's release
check fails, CMake warns and reuses the last cached release when available.
An initial download requires a successful check.

Normal configurations reuse FetchContent's cached dependencies. To refresh
dependencies that track a branch or migrate an existing GCC build, run:

```bash
cmake --fresh --preset MPC5566-Flash-Release
```

To share an already-built e200 compiler across projects:

```bash
cmake --preset MPC5566-Flash-Release -DE200_LLVM_ROOT=/path/to/shared-e200-cache
```

`toolchain.cmake` fetches the latest `main` from
[FL0WL0W/llvm-project](https://github.com/FL0WL0W/llvm-project) on every configure
and rebuilds native Clang, LLD, and LLVM object/archive tools as needed.
`E200_LLVM_BUILD_JOBS` controls the native build's parallelism (default 16).
Logs are `llvm-host-configure.log` and `llvm-host-build.log` under
`E200_LLVM_ROOT`, which defaults to `_deps` in the consuming build directory.
After a compiler update, clean application and target-runtime builds before
rebuilding to avoid reusing objects from the previous compiler.

`cmake/Runtime.cmake` builds Picolibc, compiler-rt, libc++, and libc++abi from
source. The release build uses full LTO across the C++ application, its
libraries, and the C++ runtimes. The application uses C++17 and
libc++ ABI v2 without exceptions, RTTI, or threads. Global C++ destructors are
generated and registered with Picolibc; the linker retains initialization and
finalization sections, constructor/destructor lists, and unwind metadata in flash.
The application's existing permanent main loop remains its normal execution path.
The release preset in `CMakePresets.json` sets `-mcpu=e200z6`, `-O3`, and
`-flto=full` for C++ compilation and linking.

`src/Runtime.cpp` supplies heap growth, terminal failure hooks, and Picolibc
stdio backed by the existing ISO-TP console. `src/MPC5xxxHeap.cpp` protects
allocation calls from interrupts. Startup enables SPE before any compiled code,
initializes SRAM ECC, copies initialized data, clears BSS, locks the interrupt
cache region, runs constructors, and installs the existing interrupt vectors.

BootloaderMPC configures the PLL and flash interface. Version1.1 enables
flash buffering and prefetch at 128 MHz. The application reads the reference
and system frequencies from the boot contract before constructing the
peripherals. Startup halts if the contract is missing or either rate is zero.
DSPI, CAN, eMIOS, eQADC, the Delphi clock output and the interrupt cache
remain under application control. During a tune burn, a small routine in
SRAM suspends prefetch and restores the inherited flash settings after
invalidating the line buffers.

After building the release preset, run `python3 tests/boot_handoff.py` with
Unicorn 2.1 and GNU nm to check the combined image, clock handoff, peripheral
initialization and tune flash control sequence in emulation.

## Analog sampling

`E78System::Initialize()` calls `MPCAnalogService.Initialize()` after scheduling
the watchdog task and before the engine configuration initializes any pins.

`InitPin()` takes one initial reading and adds the channel to a continuous
eQADC scan. Repeated initialization of the same pin is harmless. Direct and
external-mux inputs use separate scans. The driver reserves FIFO 3 for setup,
FIFOs 4 and 5 for scanning, and eDMA channels 8 through 11. `Read()` returns
the latest voltage without waiting for a conversion. Uninitialized channels
and detected scan faults return zero.

The float recorder (`Operation_Record`) takes a period in seconds. Zero samples on each
`Execute()`. A positive interval of at least one timer tick samples from the
timer callback even between main-loop iterations. Use interrupt-safe sample
operations. Late callbacks skip missed periods and keep the original phase.
The timestamp records when the timer read the value. Choose a period longer
than a complete scan of the relevant converter to avoid duplicate readings.

## Images

Outputs are written into the current build directory. For the supplied preset:

| File under `build/MPC5566-Flash-Release/` | Contents |
| --- | --- |
| `firmware.elf` | Application ELF with symbols |
| `firmware.map` | Linker map |
| `EFIGenie-E78.bin` | Application binary based at `0x10000`, including its RCHW |
| `EFIGenie-E78.hex` | Application in Intel HEX format |
| `EFIGenie-E78-Bootloader.bin` | BootloaderMPC and its programming kernel, based at `0x4000` |
| `EFIGenie-E78-Full.bin` | Complete 3 MiB flash image |

Flash the full image at address zero. It places the bootloader RCHW at
`0x4000` and the application RCHW at `0x10000`, with the application
entry at `0x80000`. The application and libraries share one flash region.
The interrupt vectors remain 64 KiB aligned and configuration starts at
`0x2E0000`. The first 128 bytes of SRAM
hold the retained boot contract. The application uses it to report
progress and request programming mode on UDS `10 02`.
