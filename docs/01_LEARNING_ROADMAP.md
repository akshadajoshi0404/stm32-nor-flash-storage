# 01 · Learning Roadmap (about 4 weeks, 2 to 3 hours a day)

> **How to use this project.** The code is complete, but you should not just read it. Rebuild your understanding
> layer by layer, bottom-up, the way the system was designed. For each phase: learn the concepts, read
> the listed files in order, do the exercises (especially the **break-it-on-purpose** ones), and only
> move on when you can explain the checkpoint out loud without notes. If you can explain it, you can
> defend it in an interview.

A senior engineer's tip: interviewers at Qualcomm, Micron and Samsung don't care that you *used* SPI.
They probe whether you know **why each line is there** and **what breaks without it**. Every exercise
below is designed to give you a first-hand story of exactly that.

---

## Phase 0: Tools and mental model (days 1 to 2)

**Concepts:** cross-compilation, toolchain parts (compiler, assembler, linker, objcopy), ELF vs HEX vs BIN,
SWD debugging, CMake presets.

**Do**
1. Follow [02_HARDWARE_AND_TOOLS.md](02_HARDWARE_AND_TOOLS.md) to install the tools and wire the board.
2. Run `cmake --workflow --preset host-tests`. All tests must pass before you touch hardware.
3. Run `cmake --workflow --preset fw-debug` and read the size report it prints:
   `text` = flash used, `data` = initialised RAM (also stored in flash), `bss` = zeroed RAM.
4. Open `build/fw-debug/nor_storage.map`, find `Reset_Handler` and `g_kv`, and note their addresses.

**Checkpoint:** *"What is the difference between the ELF and BIN files, and why does `.data` take space in
both flash and RAM?"*

---

## Phase 1: Bare-metal bring-up (days 3 to 6)

**Concepts:** Cortex-M3 reset sequence, vector table, linker script (VMA vs LMA), `.data`/`.bss`
initialisation, clock tree (HSE → PLL → AHB/APB), flash wait states, GPIO configuration on F1,
`volatile`, memory-mapped registers.

**Read, in order**
1. [platform/stm32f103/stm32f103.h](../platform/stm32f103/stm32f103.h): how a struct overlays registers.
2. [platform/stm32f103/stm32f103c8.ld](../platform/stm32f103/stm32f103c8.ld): the memory map.
3. [platform/stm32f103/startup_stm32f103.c](../platform/stm32f103/startup_stm32f103.c): what happens before `main`.
4. [platform/stm32f103/system_clock.c](../platform/stm32f103/system_clock.c): the 72 MHz clock tree.
5. [bsp/gpio.c](../bsp/gpio.c), [bsp/systick.c](../bsp/systick.c), [bsp/uart.c](../bsp/uart.c).

**Do**
- In the debugger (F5), set a breakpoint on `Reset_Handler`, single-step the `.data` copy loop, and watch
  memory at `0x20000000`.
- Look up every register address in `stm32f103.h` in RM0008 (chapter 7 for RCC, 9 for GPIO). Find at least one
  table you could quote.
- **Break it:** in `system_clock.c`, change `FLASH_ACR_LATENCY_2WS` to `0`. Flash and run.
  *What happens and why?* (The CPU fetches instructions faster than the flash can deliver them, so you get
  random HardFaults. Restore it afterwards.)
- **Break it:** remove `volatile` from `s_ms` in `systick.c`, build with `fw-release` (-Os), and call
  `systick_delay_ms(100)`. Does it ever return? Look at the disassembly.

**Checkpoint:** explain the 4 steps from power-on to `main()`, and why flash wait states must be set
*before* switching to the PLL.

---

## Phase 2: SPI basics and talking to the chip (days 7 to 9)

**Concepts:** SPI signals and modes (CPOL/CPHA), full duplex, chip select, master/slave, NSS
management, the W25Q command format, JEDEC ID.

**Read:** [bsp/spi.c](../bsp/spi.c) (`spi_init`, `spi_set_speed`, `spi_transfer_polled`),
[drivers/w25q/w25q.c](../drivers/w25q/w25q.c) (`transact`, `w25q_read_jedec_id`, `w25q_init`).

**Do**
- Get a cheap 8-channel logic analyser (~₹600 to ₹800, a Saleae clone) and PulseView (free). Capture the `info`
  command and decode SPI: you should see `9F` then `EF 40 18`. **Save that screenshot for your resume or GitHub
  page.** It is very convincing in interviews.
- Run `spi 1000000` then `info` and compare the capture with the default 18 MHz.
- **Break it:** in `spi_set_speed()`, remove `SPI_CR1_SSI`. Observe that nothing is clocked out, and read the
  `MODF` bit in `SPI1->SR` in the debugger. Explain why.
- **Break it:** swap MOSI and MISO wires. What JEDEC ID do you read now? (0xFF FF FF, which is why
  `STATUS_ERR_NO_DEVICE` exists.)

**Checkpoint:** draw a timing diagram of the JEDEC ID transaction (CS, CLK, DI, DO) from memory.

---

## Phase 3: The full flash driver (days 10 to 13)

**Concepts:** NOR array organisation (page/sector/block), erase-before-write, 1→0 programming,
write-enable latch, BUSY polling, datasheet AC timing (typical vs maximum), page wrap, deep power-down,
SFDP (JESD216).

**Read:** all of [drivers/w25q/w25q.h](../drivers/w25q/w25q.h) and [w25q.c](../drivers/w25q/w25q.c), with the
W25Q128JV datasheet open beside it (sections 7 to 9).

**Do**
- Run `selftest` and `bench`. Record your numbers in the README table. Compare erase/program times with
  datasheet typical and maximum values.
- Run `write 0xF00000 hello`, then `read 0xF00000 16`, then `write 0xF00000 HELLO`, then `read` again.
  Explain the result (AND of the old and new bytes).
- **Break it:** in `w25q_program()`, replace the page-split logic with one big transaction. Run the host test
  `host_tests page_boundary`. The emulator catches the wrap-around corruption. Then run `selftest` on the board.
- Run `power down`, then `info` (JEDEC reads FF), then `power up`.

**Checkpoint:** *"Why must the timeout use the datasheet maximum, not the typical value?"* and *"What happens
if you send a page program while BUSY=1?"*

---

## Phase 4: Interrupts and DMA (days 14 to 16)

**Concepts:** NVIC, priorities, ISR rules (short, no blocking), `volatile` shared flags, race conditions,
DMA channels/requests, peripheral-to-memory vs memory-to-peripheral, why SPI DMA needs two channels,
cache coherence (on M7/A-class), lock-free SPSC ring buffer.

**Read:** `DMA1_Channel2_IRQHandler`, `dma_chunk()` in [bsp/spi.c](../bsp/spi.c);
[bsp/uart.c](../bsp/uart.c); [common/ring_buffer.c](../common/ring_buffer.c).

**Do**
- `bench` compares polled vs DMA read throughput. Explain the difference: the polled loop has per-byte
  overhead and waits on RXNE, while DMA streams back-to-back bytes.
- Paste a 300-character line into the terminal quickly. Does `info` show dropped UART bytes? Why not?
  (The ISR plus a 256-byte FIFO, and the CLI drains it.)
- **Break it:** in `dma_chunk()`, set the TX channel priority above RX. At 18 MHz it may still work, so
  reason about *when* it would fail (a busy bus or another DMA channel active).
- Exercise: add a `spi_transfer_dma_async()` that returns immediately and calls a callback from the ISR.

**Checkpoint:** *"Why is `s_dma_state` volatile? Is `volatile` enough to make it thread-safe? Why does the
ring buffer need no interrupt masking?"*

---

## Phase 5: Testability and host testing (days 17 to 19)

**Concepts:** dependency inversion (port interfaces), test doubles (fake, mock, emulator), unit vs
integration tests, deterministic simulation, protocol checkers.

**Read:** [drivers/w25q/w25q.h](../drivers/w25q/w25q.h) (`w25q_port_t`), [bsp/w25q_port.c](../bsp/w25q_port.c),
[tests/host/w25q_emu.c](../tests/host/w25q_emu.c), [tests/host/test_w25q.c](../tests/host/test_w25q.c).

**Do**
- Run a single test: `build/host/host_tests.exe sfdp`.
- Write a new test: "programming more than 256 bytes at a page-aligned address produces exactly N page-program
  commands".
- **Break it:** remove `write_enable()` from `w25q_erase()`. Which test fails and what does the emulator report?

**Checkpoint:** *"How did you test your driver without hardware, and what can a software model NOT catch?"*
(Timing, signal integrity, real silicon behaviour, temperature.)

---

## Phase 6: The storage engine (days 20 to 25). This is the heart of the project.

**Concepts:** log-structured storage, append-only writes, tombstones, garbage collection, write
amplification, wear levelling (dynamic and static), atomic commit, torn writes, CRC, RAM index, endianness
and serialisation.

**Read:** [storage/kvstore.h](../storage/kvstore.h) (format), then [kvstore.c](../storage/kvstore.c) top to
bottom. Draw the sector life cycle and the record layout on paper.

**Do**
- On the board: `kv set a 1`, `kv set a 2`, `kv set a 3`, then `read 0 128`. Find the three records in the hex
  dump, the commit bytes (`00`), the type bytes (`56` = 'V'), and the CRCs.
- Run `kv torture 500`, then `kv stats`. Explain every number, especially the write amplification and erase
  min/max.
- Explain to a friend (or a rubber duck) why GC **must** collect the oldest sector first.
- **Break it:** in `program_record()`, program the commit byte *before* the body. Run
  `host_tests power_loss`. Read the failure message.

**Checkpoint:** answer all of [06_INTERVIEW_PREP.md § Storage](06_INTERVIEW_PREP.md#d-storage-design-the-heart-of-the-project) without notes.

---

## Phase 7: Proving robustness (days 26 to 28)

**Concepts:** fault injection, exhaustive vs random testing, mutation testing, differential testing,
hardware-in-the-loop, power-pull testing.

**Read:** [tests/host/nor_sim.c](../tests/host/nor_sim.c), [tests/host/test_power_loss.c](../tests/host/test_power_loss.c),
[05_TESTING.md](05_TESTING.md).

**Do**
- Run `ctest --preset host-tests` and see the `mutant_no_invalidate_is_caught` entry. Understand why a test
  that is *expected to fail* is valuable.
- Real power-pull test (see 05_TESTING.md): run `kv torture`, yank USB power about 30 times, and run `kv check`
  after each boot. Keep a log. That log is interview gold.
- Run `fault div0` and decode the crash report: find the faulting PC with `arm-none-eabi-addr2line`.

---

## Phase 8: Measure, polish, present (days 29 to 30)

- Fill the benchmark table in the README with *your* numbers.
- Record a 2-minute demo video: boot counter incrementing, `kv torture`, power yank, `kv check` saying
  consistent, and the logic-analyser capture.
- Push to GitHub (install Git: `winget install Git.Git`). Write the commit history phase by phase.
- Prepare your pitch with [06_INTERVIEW_PREP.md](06_INTERVIEW_PREP.md).

---

## Stretch goals (pick 1 or 2 to stand out further)

| Idea | What you learn | Who cares |
|---|---|---|
| Run it under FreeRTOS: mutex around the KV store, DMA completion via semaphore | RTOS, priority inversion | Qualcomm |
| Quad-SPI read (0x6B/0xEB) on an MCU with QSPI, e.g. STM32F4/H7 | QE bit, dummy cycles, XIP | Qualcomm, Samsung |
| ECC (Hamming SECDED) on records instead of only CRC | Error *correction* vs detection | Micron, Samsung |
| Bad-sector retirement when erase-verify fails | NAND-style bad-block management | Micron, Samsung |
| Fail-safe bootloader: A/B firmware images in external flash, CRC + rollback | OTA, boot chain | Qualcomm |
| Port the storage layer onto the STM32's internal flash (half-word programming) | Different NOR constraints | All |
| Endurance test: hammer one sector until it fails and log the bit-error rate vs cycle count | Memory reliability physics | Micron, Samsung |
