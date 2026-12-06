# 03 · Concepts You Must Own

Each section ends with **"In this project"**, which points to the exact code, so theory and code stay linked.

---

## 1. Cortex-M3 boot and memory map

```
0xFFFFFFFF ┌──────────────────────┐
           │ System (NVIC, SysTick,│  0xE000E000  core peripherals: same on every Cortex-M3
           │ SCB, DWT, debug)      │
0x60000000 ├──────────────────────┤
           │ Peripherals           │  0x40000000  APB1, APB2 (0x40010000), AHB (0x40020000)
0x40000000 ├──────────────────────┤
           │ SRAM (20 KiB)         │  0x20000000  .data .bss stack
0x20000000 ├──────────────────────┤
           │ Flash (64 KiB)        │  0x08000000  vector table, code, constants
0x00000000 └──────────────────────┘  aliased to flash when BOOT0 = 0
```

**Reset sequence**
1. The core reads address `0x00000000` (flash alias) and loads that word into **MSP** (the stack pointer).
2. It reads `0x00000004` and jumps to that address: the **reset vector**. Bit 0 must be 1 (Thumb state).
3. `Reset_Handler` copies `.data` initial values flash → RAM, zeroes `.bss`, and calls `main()`.

Because the hardware loads SP before the first instruction runs, Cortex-M startup code can be plain C. Older
ARM7 parts needed assembly for this.

**In this project:** [startup_stm32f103.c](../platform/stm32f103/startup_stm32f103.c), [stm32f103c8.ld](../platform/stm32f103/stm32f103c8.ld).

## 2. Sections and the linker script

| Section | Contains | Lives in (VMA) | Loaded from (LMA) |
|---|---|---|---|
| `.isr_vector` | vector table | flash | flash |
| `.text` | code | flash | flash |
| `.rodata` | `const` data, strings | flash | flash |
| `.data` | initialised globals (`int x = 5;`) | **RAM** | **flash** (copied at boot) |
| `.bss` | zero-initialised globals | RAM | nowhere (just zeroed) |
| stack | locals, return addresses | top of RAM, grows down | — |

`> RAM AT> FLASH` is how the linker script says "run in RAM, store in flash". The `_sidata`, `_sdata`, ...
symbols are *addresses* exported to C. That is why the code uses `&_sdata`.

**Stack sizing:** our script reserves at least 2 KiB, so if globals grow too much **the link fails** instead
of the stack silently overwriting `.bss` at run time. At run time, the stack is pre-filled with
`0xA5A5A5A5`; `info` reports how much was never touched (the high-water mark). This is how stack size is
validated in industry.

## 3. Clock tree

```
HSE 8 MHz ──► PLL ×9 ──► SYSCLK 72 MHz ──► AHB ÷1 (72) ──► core, DMA, SysTick
                                              ├──► APB2 ÷1 (72) ──► SPI1, USART1, GPIO
                                              └──► APB1 ÷2 (36) ──► SPI2, USART2/3 (36 MHz max!)
```

- **Flash wait states:** the embedded flash can only be read in about 24 to 30 ns. Above 48 MHz it needs 2 wait
  states, and they **must be configured before** switching to the faster clock.
- **Fallback:** if the crystal does not start (bad solder, wrong load caps), we run the PLL from HSI/2 ×16 =
  64 MHz. The firmware still works, just slightly slower. That is graceful degradation.

**In this project:** [system_clock.c](../platform/stm32f103/system_clock.c).

## 4. GPIO and atomicity

On STM32F1 each pin has a 4-bit config field (MODE + CNF) in CRL/CRH. Output changes should use
**BSRR/BRR**: a single write that sets or resets only the chosen pins. `GPIOA->ODR |= bit` is a
read-modify-write. If an interrupt changes another pin of the same port between the read and the write,
that change is lost.

Two small details that show hardware awareness:
- Set the CS pin's output latch **high before** switching it to output mode, to avoid a glitch that selects the chip.
- PC13 to PC15 are weak pins (2 MHz, 3 mA max) per the datasheet, so the LED is configured as 2 MHz.

## 5. Interrupts, NVIC and shared data

- **Priority:** STM32F1 has 4 priority bits (16 levels). Lower number = more urgent. A higher-priority IRQ can
  **pre-empt** a lower one (nesting).
- **Our priorities:** UART RX = 1 (must not lose bytes) · DMA = 2 · SysTick = 3.
- **ISR rules:** keep them short, never block, never call printf, clear the flag early, and share data through
  `volatile` variables or lock-free structures.
- **`volatile`** stops the compiler from caching a value in a register or deleting "useless" reads. It does
  **not** make a read-modify-write atomic. `count++` on a shared variable is still a race and needs a critical
  section (`__disable_irq()` / PRIMASK save/restore) or an atomic instruction (LDREX/STREX).
- **Atomic for free:** aligned 32-bit loads/stores on Cortex-M3. That is why `systick_ms()` needs no masking.
- **Phantom interrupt:** clearing a peripheral flag as the last instruction of an ISR can let the ISR return
  before the write reaches the peripheral (write buffer + bus bridge), so the IRQ fires again. Clear early or
  read back.

**SPSC ring buffer** ([ring_buffer.c](../common/ring_buffer.c)): the ISR writes data then advances `head`; main
reads data then advances `tail`. Each index has a single writer, so no locks are needed. A compiler barrier keeps
the "data before index" order. On multi-core systems you would need memory barriers (DMB) or C11 atomics.

## 6. SPI

```
Mode 0 (CPOL=0, CPHA=0): clock idles low, data sampled on the rising edge
 /CS  ‾‾‾\_________________________________________/‾‾‾
 CLK  ____/‾\_/‾\_/‾\_/‾\_/‾\_/‾\_/‾\_/‾\__________
 DI   ===X b7 X b6 X b5 X b4 X b3 X b2 X b1 X b0 X====   (master → flash, MSB first)
 DO   ===X b7 X b6 X ...                          X====   (flash → master, simultaneously)
```

| Mode | CPOL | CPHA | Idle clock | Sample edge |
|---|---|---|---|---|
| 0 | 0 | 0 | low | rising |
| 1 | 0 | 1 | low | falling |
| 2 | 1 | 0 | high | falling |
| 3 | 1 | 1 | high | rising |

The W25Q supports modes 0 and 3. **SPI is always full duplex:** to read N bytes you must send N (dummy) bytes.

**Chip select timing** (W25Q128JV AC table): tSLCH ≥ 5 ns (CS low → first clock), tCHSH ≥ 5 ns,
tSHSL ≥ 10 to 50 ns (CS high time between commands). At 72 MHz one CPU cycle is 13.9 ns, so back-to-back GPIO
writes could violate tSHSL. That is why `spi_cs_release()` adds 4 NOPs.

**Speed:** the STM32F103 SPI master is specified up to **18 MHz**; the W25Q allows 50 MHz for 03h reads and
133 MHz for fast reads. The slower side sets the limit. On jumper wires, ringing can corrupt bits at
18 MHz. Lowering the clock (`spi 2000000`) is the first debugging step.

**Software NSS gotcha:** with `SSM=1` you must also set `SSI=1`. Otherwise the SPI thinks another master
pulled NSS low, raises **MODF**, and leaves master mode.

## 7. DMA

DMA copies data between peripherals and memory without the CPU. On STM32F1 each peripheral request is wired
to a fixed channel: **SPI1_RX → DMA1 Ch2, SPI1_TX → DMA1 Ch3**.

```
 memory ──(Ch3, mem→periph)──► SPI1->DR ──► MOSI
 memory ◄──(Ch2, periph→mem)── SPI1->DR ◄── MISO      completion = Ch2 transfer-complete IRQ
```

Why two channels even for a pure read? Clocks are only generated when the TX side writes DR, so the TX
channel sends a constant 0xFF from one byte with memory-increment off. For a pure write, the RX channel
drains DR into a dummy byte; otherwise the overrun flag (OVR) is set.

Why wait for **RX** complete, not TX? TX-complete fires when the last byte has been *handed to* the SPI, but
it is still shifting out. RX-complete means the last byte has fully arrived.

**Cache coherency (not on M3, but interviewers ask):** on Cortex-M7 or Cortex-A (Snapdragon), the CPU
reads and writes through a data cache while DMA accesses RAM directly.
- Before a TX DMA: **clean** (flush) the cache lines so RAM has the CPU's data.
- After an RX DMA: **invalidate** the lines so the CPU re-reads RAM.
- Buffers must be cache-line aligned (32 or 64 bytes), or you corrupt neighbouring variables.

**Polled vs DMA trade-off:** for 1 to 5 command bytes, DMA setup costs more than it saves, so the driver uses
DMA only from 16 bytes (`SPI_DMA_THRESHOLD`).

## 8. NOR flash physics (Micron and Samsung will go deep here)

```
        control gate
        ────────────            A floating-gate transistor stores charge on an
   ┌────────────────────┐       insulated gate. Charge shifts the threshold voltage:
   │ ▓▓ floating gate ▓▓ │  ◄── electrons trapped here
   └────────────────────┘          no charge  -> conducts -> reads 1 (erased)
   ═══ tunnel oxide ═══            charged    -> blocked  -> reads 0 (programmed)
  source ─────────── drain
```

- **Program (1→0):** channel hot-electron injection pushes electrons onto the floating gate. It works per bit,
  so any byte can be programmed, but only toward 0.
- **Erase (0→1):** Fowler-Nordheim tunnelling pulls electrons off. It needs high voltage applied to a whole
  block of cells sharing a well, so erase is **per sector (4 KiB) and slow** (45 ms typ vs 0.4 ms for a page
  program).
- **Why "erase before write":** you cannot program a 0 back to 1. Writing `0x0F` over `0xF0` gives `0x00`.
- **Endurance:** every program/erase cycle damages the tunnel oxide a little (trapped charge). The W25Q128JV
  is rated for **100,000 cycles per sector**, then cells may fail to erase or to hold charge.
- **Retention:** charge leaks slowly. The W25Q is rated **20 years**, and retention gets worse with wear and
  temperature.
- **Read/program disturb:** operating on one cell slightly stresses its neighbours. This matters much more in
  NAND.
- **Interrupted operations:** a power cut mid-program leaves cells *partially* charged. They can read as either
  value, and may change on later reads ("unstable bits"). A power cut mid-erase leaves a sector half-erased,
  with old data partly readable.

| | NOR (W25Q) | NAND (e-MMC, SSD, UFS) |
|---|---|---|
| Read | random access, fast, byte-addressable, XIP possible | page-based (2 to 16 KiB), slower first byte |
| Write unit | byte/page (256 B) | page (4 to 16 KiB) |
| Erase unit | 4 KiB sector | 128 KiB to several MiB block |
| Density / cost | low / expensive per bit | high / cheap per bit |
| Bad blocks | none from the factory | expected; must be managed |
| ECC | usually not needed | **mandatory** (BCH/LDPC) |
| Typical use | boot code, config, firmware | mass storage |
| Cells | SLC | SLC/MLC/TLC/QLC (more bits per cell = less endurance) |

## 9. W25Q128JV specifics

- **Organisation:** 16 MiB = 256 blocks × 16 sectors × 16 pages × 256 bytes.
- **24-bit addresses** reach 16 MiB. Bigger parts (W25Q256) need 4-byte address mode.
- **Status register 1:** BUSY (bit 0), WEL (bit 1), BP0 to BP2, TB, SEC, SRP. Every program/erase needs
  `06h` (WREN) first, and WEL clears itself when the operation completes.
- **While BUSY=1**, the chip ignores everything except status reads and suspend.
- **Block protection:** BP/TB/SEC/CMP bits protect regions. A program to a protected area is **silently
  ignored** (WEL still sets). Only a read-back verify catches this.
- **Deep power-down (B9h):** ~1 µA; the chip ignores all commands until ABh. The state survives an MCU
  reset, so the driver always sends ABh first in `w25q_init()`.
- **Software reset (66h + 99h):** returns to power-on state. Issuing it during program/erase can corrupt data,
  which is why the driver waits for BUSY first.
- **SFDP (5Ah):** a JEDEC-standard table (JESD216) where the chip describes itself: density, erase sizes and
  timings. Linux's `spi-nor` framework uses it to support chips without per-chip code.
- **No program/erase-fail flag** on this part, so storage software must verify by reading back.

## 10. Power-fail safety

**What can go wrong when power drops at a random instant:**
1. *Torn write:* a record is half-programmed (header present, data garbage).
2. *Unstable bits:* partially programmed cells read differently on different reads.
3. *Half-erased sector:* a mixture of old data and 0xFF.
4. *Inconsistent metadata:* e.g. data was moved but the old copy was erased too early.

**Techniques (and what this project uses):**

| Technique | Idea | Used here |
|---|---|---|
| Atomic commit marker | write data, then flip one byte/bit that says "valid" | ✔ commit byte at offset 0 (R1) |
| CRC per record | detect garbage, torn or rotted data | ✔ CRC-32 |
| Copy-on-write / append-only | never modify live data in place | ✔ log structure |
| Ordering | the new copy must be durable before the old one is destroyed | ✔ GC copies, then invalidates, then erases (R3, R4) |
| Close on damage | never write on top of uncertain cells | ✔ torn record closes the sector (R2) |
| Verify-before-commit | read back before making it valid | ✔ `KV_VERIFY_WRITES` |
| Journaling / A-B copies | used by file systems and bootloaders | discussed in decisions |

**The five rules** are written at the top of [kvstore.c](../storage/kvstore.c), and each has a test.

## 11. Log-structured storage and garbage collection

```
 sector 0 (oldest)   sector 1             sector 2 (head)      sectors 3,4 (free: GC reserve)
 [hdr|a=1|b=7|a=2]   [hdr|c=5|a=3|DEL b]  [hdr|c=6|...free...] [hdr: prepared] x2
       ^dead ^dead        ^dead  ^live  ^tombstone   ^live
```

- **Writes** always append at the head, so a write never overwrites anything.
- **Reads** use a RAM index (key hash → address of the newest record), rebuilt at mount by replaying the
  log oldest to newest.
- **Delete** appends a *tombstone*. Older values must not come back on the next mount.
- **GC** picks the **oldest** sector, copies its still-live records to the head, then erases it. A tombstone
  can be dropped only once no older copy of its key can exist. Because the oldest sector is always the one
  collected, that is always true for tombstones inside it.
- **Write amplification (WAF)** = bytes physically programmed ÷ bytes the user asked to write. GC copies,
  headers and padding all add to it. It rises sharply as the store gets full, which is the same physics
  behind SSD over-provisioning. `kv stats` reports it.

GC policies: **FIFO/oldest-first** (ours: simple, perfectly even wear, tombstone-safe); **greedy** (pick the
sector with the most dead data: lowest WAF, uneven wear); **cost-benefit** (age × free space, as in LFS/F2FS).

## 12. Wear levelling and lifetime maths

- **Dynamic wear levelling:** spread *new* writes over free blocks.
- **Static wear levelling:** also move *cold* (rarely changing) data, so its blocks get used too.
- A circular log does both automatically, because cold records are copied forward when their sector becomes the
  oldest. The cost is some extra copying (WAF).

**Lifetime estimate (a favourite interview exercise):**
```
Partition        : 64 sectors × 100,000 cycles      = 6.4 M sector erases available
Workload         : one 40-byte value written per second
Record size      : 12 + key(8) + 40 = 60 bytes      → ~67 records per 4 KiB sector
Sector fills/day : 86,400 / 67                       ≈ 1,290
With WAF ≈ 1.3   : ≈ 1,680 erases/day
Lifetime         : 6.4 M / 1,680                     ≈ 3,800 days ≈ 10 years
```
Without wear levelling (one fixed sector rewritten for every update): 100,000 writes, so about **28 hours**.

## 13. CRC vs checksum vs ECC

- **Checksum** (sum of bytes): misses swapped bytes and many multi-bit errors.
- **CRC-32:** polynomial division; detects all single, double and odd-count bit errors, all bursts ≤ 32 bits, and
  misses a random corruption with probability 2⁻³². **It detects; it cannot fix.**
- **ECC** (Hamming SECDED, BCH, LDPC): adds redundancy to **correct** errors. NAND needs it; our NOR store
  falls back to the previous valid record instead.

## 14. Faults and crash analysis

On exception entry the CPU pushes R0 to R3, R12, LR, PC and xPSR. The **stacked PC** is the faulting
instruction. The **CFSR** tells you why: DACCVIOL, PRECISERR (BFAR holds the address), IMPRECISERR (the write
buffer delays the error, so the PC is *after* the culprit), UNDEFINSTR, INVSTATE (jumped to an even address),
DIVBYZERO (only if `DIV_0_TRP` is set; otherwise the M3 silently returns 0). Use `fault div0|undef|invstate`
to see real reports, and decode the PC with `arm-none-eabi-addr2line -e nor_storage.elf <PC>`.

## 15. Time

- **SysTick:** 24-bit down-counter, interrupt every 1 ms → `s_ms`, wraps after 49.7 days.
  Always compare with `(uint32_t)(now - start) >= timeout`, which stays correct across wrap.
- **DWT CYCCNT:** counts CPU cycles (13.9 ns at 72 MHz) and wraps every 59.6 s. Used for microsecond delays
  and benchmarks.
- **Timeout pattern in the driver:** sample time **before** reading BUSY. If the task was pre-empted after
  reading, it must not report a timeout for an operation that actually finished.
