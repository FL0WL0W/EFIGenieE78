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

## eTPU outputs

The E78 uses the existing ignition and injection IDs (40006 and 40007).
Each scheduler requires a single push-pull DigitalPinWrite child (20007).
Polarity comes from its normal-on flag. The firmware rejects unsupported
children, unmapped channels and duplicate scheduler claims during tune load.
Boards without an eTPU service retain their existing timer operations.

| Connector outputs | eTPU channels |
| --- | --- |
| X2-2 through X2-9 | A18–A25, in order |
| X2-1, 17, 33, 53, 54, 34, 18, 55 | B20–B27, in order |
| X1-27, X1-50, X3-17 | A29, B19, B9 |
| DSI bits 0–15 | A12–A15 followed by A0–A11 via DSPI-C |
| DSI bits 16–20 | B15–B11 via DSPI-A |

The [MPC5566 reference manual](https://www.nxp.com/docs/pcn_attachments/15160_MPC5566RM.pdf)
gives the serialization mapping in tables 2-4 and 2-7. The connector map in
`src/E78DigitalService.cpp` describes signal routing only. The editor must
limit each scheduler to suitable driver circuits populated on the board.
Relay and oxygen sensor heater routes are not injector drivers. X1-52 and
X1-53 remain GPIO because B12 and A0 are in use by DSI. Input interrupts
cannot take over an eTPU channel already in use as an output.

The shared loader adds single and queued pulse functions in slots 3 and 4
of the bundled Set 1 image. At 128 MHz the two TCR1 counters run at 8 MHz. Each counter is
synchronized to the main timer separately. The half-wrap scheduling
window is about 1.05 s. The scheduler retries distant targets on subsequent
loops. A late start uses a greater-or-equal match. Injection duration and
ignition dwell bounds use the captured start. Each pulse has a hardware
closing deadline, including a renewable deadline at continuous duty.
Injection still requires the CPU to schedule the next pulse after closure.
Capture times refer to eTPU edges. DSI
serialization and driver delays occur downstream. PWM readback reports
configured output timing. PWM input capture is not provided by this router.

Build the tune with the matching editor. Ignition now groups all TDC
angles on a pin under one scheduler. Each ignition submission includes the
current pulse plus the maximum number of sparks on that coil in a 360°
window. A wasted-spark pair gets two pulses and an even-fire V8 distributor
gets five. Crank-only operation counts distinct phases modulo 360°. Updates
replace the queued edges and cannot restart a dwell in progress. The eTPU
arms each subsequent pair on the preceding falling match. A stale submission
leaves the live queue intact. A disable or sync-loss command clears the tail
while allowing an active dwell to finish. Without a command the finite
queue runs out, so the CPU must still refresh it before the last dwell.

The 4 KiB parameter RAM fits 4 global words, 64 ordinary 12-word frames and
eight 30-word queue slots. Each ignition channel uses one slot for up to
five pulses or two adjacent slots for six through nine pulses. The firmware
reserves space for both sync modes and rejects an unsupported depth or an
unavailable slot during tune initialization. At low speed only the prefix
that fits the hardware half-wrap window is submitted.

Startup checks both engines with the pads disconnected on A17 and B28,
then initializes outputs low before enabling their pads or starting DSI.
The check exercises both matches and capture timing. Verify direct and
serialized waveforms, polarity, dwell limits, high duty and loss of sync on
an isolated bench with dummy loads before connecting coils or injectors.

## Analog sampling

`E78System::Initialize()` calls `MPCAnalogService.Initialize()` after scheduling
the watchdog task and before the engine configuration initializes any pins.

Each `InitPin()` adds a channel immediately, including while a scan is running.
It drains only the affected converter, seeds the new channel, then restarts
that scan and checks its first command sequence. Existing slots stay in place.
Repeated initialization of the same pin is harmless. E78 calls `ResetPins()`
when replacing a tune to drop channels belonging to the old tune. Direct and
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
