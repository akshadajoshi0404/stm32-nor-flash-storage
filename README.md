# Power-Fail-Safe Storage Stack for SPI NOR Flash
[![CI](https://github.com/akshadajoshi0404/stm32-nor-flash-storage/actions/workflows/ci.yml/badge.svg)](https://github.com/akshadajoshi0404/stm32-nor-flash-storage/actions/workflows/ci.yml)

### STM32F103 (Cortex-M3) + Winbond W25Q128JV · bare-metal C · DMA · wear levelling · host-tested

A complete storage stack written from scratch, from register-level drivers up to a key-value store. A sudden power cut cannot corrupt it, and it spreads wear evenly across the flash.

```
 ┌───────────────────────────────────────────────────────────────┐
 │ app/        CLI over UART: info, bench, selftest, kv ...      │
 ├───────────────────────────────────────────────────────────────┤
 │ storage/    kvstore.c   log-structured KV store               │  portable C
 │                         CRC32 · atomic commit · GC · wear lvl │  (runs on PC
 │             nor_flash.h abstract partition interface          │   in tests)
 ├───────────────────────────────────────────────────────────────┤
 │ drivers/    w25q.c      W25Q128JV driver (JEDEC, SFDP, page   │
 │                         split, BUSY/WEL handling, timeouts)   │
 │             w25q_port_t ← dependency-inversion boundary       │
 ├───────────────────────────────────────────────────────────────┤
 │ bsp/        spi.c (polled + DMA) · uart.c (IRQ ring buffer)   │  STM32-only
 │             systick · dwt · gpio · fault handler              │
 ├───────────────────────────────────────────────────────────────┤
 │ platform/   startup (vector table in C) · linker script ·     │
 │             72 MHz clock tree · hand-written register map     │
 └───────────────────────────────────────────────────────────────┘
          tests/host/  NOR simulator + W25Q SPI-protocol emulator +
                       power-cut injection at every flash operation
```

## Highlights

| Area | What was built |
|---|---|
| **Bare metal** | Startup code and vector table in C, linker script with a guaranteed minimum stack, 72 MHz PLL setup with HSI fallback, no HAL |
| **SPI + DMA** | Full-duplex SPI1 master, DMA1 ch2/ch3 with dummy-byte channels, transfers split at the 64 K-item DMA limit, timeouts on every wait |
| **Flash driver** | Splits writes at 256-byte page boundaries, verifies the WEL latch, uses datasheet-maximum timeouts, recovers after an MCU reset mid-erase, deep power-down, reads the JEDEC SFDP table |
| **Storage** | Append-only log; a 1-byte commit marker written last makes each record atomic; CRC-32 on every record; oldest-first GC; wear levelling (measured: every sector erased 70 to 71 times after 20,000 updates) |
| **Robustness** | HardFault handler decodes CFSR/HFSR, stack high-water mark, reset-cause report, UART overrun accounting |
| **Testing** | 42 host tests; **every flash operation of a workload is interrupted by a simulated power cut: 1,196 cuts + 74 torn erases, all recovered with no data loss**; differential test against a reference model (30,000 random ops); a mutation test proves the safety tests can fail; CI on GitHub Actions with ASan/UBSan |

## Hardware

| Blue Pill | W25Q128JV | Notes |
|---|---|---|
| PA4 | /CS (1) | software chip select |
| PA5 | CLK (6) | SPI1_SCK |
| PA6 | DO (2) | SPI1_MISO (internal pull-up enabled) |
| PA7 | DI (5) | SPI1_MOSI |
| 3V3 | VCC (8), /WP (3), /HOLD (7) | **/WP and /HOLD must be tied high** |
| GND | GND (4) | + 100 nF decoupling cap near the chip |

Console: USB-TTL adapter on PA9 (TX) / PA10 (RX), 115200 8N1. Debug: ST-Link V2 on SWDIO/SWCLK.

## Build, test, flash

```powershell
cmake --workflow --preset host-tests     # build + run all host tests (no hardware needed)
cmake --workflow --preset fw-debug       # build firmware -> build/fw-debug/nor_storage.elf
openocd -f openocd/stm32f103_stlink.cfg -c "program build/fw-debug/nor_storage.elf verify reset exit"
```

In VS Code: **Ctrl+Shift+B** builds the firmware, **F5** flashes it and starts debugging (Cortex-Debug), and *Tasks: Run Test Task* runs the host tests.

## Using it (serial console)

```
=== STM32F103 + W25Q128JV storage stack ===
SYSCLK 72 MHz (HSE), reset: power-on
Flash: JEDEC EF 4018, 16384 KiB, SPI 18000000 Hz
KV store mounted in 9 ms: 3 keys
Boot count: 17 (stored in external flash)
nor> kv set wifi_ssid HomeNet
nor> kv stats
nor> bench
nor> selftest
nor> kv torture        <- pull the USB power while this runs, then: kv check
```

## Documentation (read in this order)

1. [docs/01_LEARNING_ROADMAP.md](docs/01_LEARNING_ROADMAP.md): a phase-by-phase learning plan with exercises
2. [docs/02_HARDWARE_AND_TOOLS.md](docs/02_HARDWARE_AND_TOOLS.md): wiring, toolchain, flashing, debugging, troubleshooting
3. [docs/03_CONCEPTS.md](docs/03_CONCEPTS.md): Cortex-M boot, SPI, DMA, NOR flash physics, power-fail safety, wear levelling
4. [docs/04_DESIGN_DECISIONS.md](docs/04_DESIGN_DECISIONS.md): every major choice, the alternatives, and why
5. [docs/05_TESTING.md](docs/05_TESTING.md): the test strategy, from unit tests to real power-pull tests
6. [docs/06_INTERVIEW_PREP.md](docs/06_INTERVIEW_PREP.md): pitch, resume bullets, about 70 interview questions with answers

## Repository layout

```
app/        main, CLI, commands, partition map
bsp/        board.h (pins), SPI+DMA, UART, SysTick, DWT, GPIO, fault handler, W25Q port
common/     status codes, CRC-32, lock-free ring buffer, tiny printf
drivers/    w25q/ portable W25Q driver
storage/    nor_flash.h interface, W25Q adapter, kvstore
platform/   stm32f103/ startup, linker script, clock, register map
tests/host/ test framework, NOR simulator, W25Q emulator, test suites
openocd/    ST-Link + STM32F1 config (clone-chip friendly)
.vscode/    build/flash/test tasks, Cortex-Debug launch configs
```
