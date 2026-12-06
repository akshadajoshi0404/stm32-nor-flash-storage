# 06 · Interview Preparation

## 1. How to present the project

### 30-second version (resume screen / HR round)
> "I built a power-fail-safe storage stack for SPI NOR flash on an STM32 Cortex-M3, from scratch and
> without vendor libraries. It has a register-level SPI driver with DMA, a W25Q128 flash driver,
> and a log-structured key-value store with atomic commits, CRC, garbage collection and wear levelling.
> I validated it on a PC by simulating a power cut at every single flash operation of a workload, 1,196 cuts
> plus 74 half-finished erases, all recovered, and on hardware by physically pulling power during writes."

*(The simulation numbers come from the CI run. Fill `[M]`, `X` and `Y` from YOUR board: the power-pull log
and `bench` output. Never quote a number you haven't measured: interviewers ask follow-ups.)*

### 2-minute version (technical round): use this structure
1. **Problem:** devices store configuration and logs in external flash. Flash can't be overwritten in place,
   wears out after about 100k erases, and power can fail mid-write. A naive "erase and rewrite" loses data and
   wears out one sector in hours.
2. **Architecture** (draw the layer diagram from the README): platform → BSP (SPI+DMA) → portable driver
   behind a port interface → `nor_flash` partition interface → KV store → CLI.
3. **Key idea:** append-only log, commit byte written last, oldest-first GC, invalidate before erase.
4. **Proof:** host simulator with power-cut injection at every operation, a mutation test, a chip
   emulator that checks the SPI protocol, and real power-pull tests.
5. **Numbers:** erase/program times vs datasheet, polled vs DMA throughput, erase-count spread, WAF.
6. **What I'd do next:** RTOS integration, ECC, QSPI/XIP, a bootloader with A/B images.

### Live-demo script (5 minutes, if they let you share a screen or bring the board)
`info` → `kv set` / `kv get` → `reset` (boot count increments) → `kv torture` → pull USB →
power up (banner shows "recovered from torn write") → `kv check` → `bench` → show the logic-analyser
capture → run `host_tests power_loss` on the laptop.

## 2. Resume bullets (pick 3 or 4, and put in your real numbers)

- Designed a **power-fail-safe, wear-levelled key-value store** for SPI NOR flash (W25Q128JV) on
  STM32F103 in bare-metal C, using an append-only log, atomic commit markers and CRC-32; survived **1,196
  simulated power cuts at every flash operation** (plus 74 torn erases) and [M] physical power-pull tests with
  zero data loss.
- Developed a **register-level SPI + DMA driver** (no HAL) and a portable W25Q flash driver with page-boundary
  handling, datasheet-maximum timeouts, deep power-down and **JEDEC SFDP** discovery. DMA reads reach about **X
  KiB/s**, Y× faster than polled.
- Implemented **garbage collection and wear levelling** that keeps erase counts within ±1 across sectors (70 to 71
  erases on every sector after 20,000 updates),
  extending estimated flash life from ~1 day (in-place updates) to ~10 years at one write per second.
- Built a **host-based test framework** with a NOR-flash simulator, an SPI-level chip emulator that enforces
  the datasheet protocol, differential testing against a reference model, and **mutation testing**, all
  integrated with CMake/CTest.
- Wrote startup code, linker script, clock-tree setup and a **HardFault analyser** (CFSR decoding,
  stack high-water mark) for a Cortex-M3. Toolchain: VS Code, CMake, GCC, OpenOCD, Cortex-Debug.

## 3. Questions and answers

> Practise answering out loud in under 60 seconds each. If you can, point to the file and line.

### A. Embedded C fundamentals

**A1. What does `volatile` do? Where did you use it?**
It tells the compiler every access has side effects: it must not cache the value in a register, remove the
access, or merge accesses. I used it for every hardware register (`__IO`), for `s_ms` (written by the SysTick
ISR, read in main), for `s_dma_state` (set by the DMA ISR) and for the ring buffer indices.

**A2. Is `volatile` enough for thread safety?**
No. It gives visibility, not atomicity or ordering across cores. `x++` on a volatile is still
load-modify-store and can race with an ISR. You need a critical section (save PRIMASK, disable IRQs, restore),
LDREX/STREX, or C11 atomics. My ring buffer avoids locks because each index has exactly one writer and 32-bit
loads and stores are atomic on Cortex-M3.

**A3. `const volatile`: does that make sense?**
Yes. Use it for a read-only hardware register (e.g. a status register): the program must not write it, but its
value changes on its own. That is my `__I` macro.

**A4. Why `static` on most functions in kvstore.c?**
Internal linkage: the function is invisible outside the file. That encapsulates the module, avoids name
clashes, and lets the compiler inline or drop unused code.

**A5. Why serialise with shifts instead of casting the buffer to a packed struct?**
Casting a byte buffer to a struct pointer risks unaligned access (a fault on some cores), compiler padding,
endianness differences and strict-aliasing UB. Explicit `get_le32/put_le32` is portable and makes the on-flash
format independent of compiler and CPU.

**A6. Big vs little endian: how do you detect it?**
Store `uint32_t x = 1` and check whether the first byte (`*(uint8_t*)&x`) is 1 (little endian). Cortex-M runs
little endian by default. Network protocols are big endian. My flash format is explicitly little endian.

**A7. Set, clear, toggle and test bit n.**
`r |= 1u<<n; r &= ~(1u<<n); r ^= 1u<<n; (r>>n)&1u`. Use the `u` suffix: `1<<31` on a signed int is undefined
behaviour.

**A8. Why `uint32_t` instead of `int`?**
Exact width regardless of compiler, defined overflow (unsigned wraps), and it matches the 32-bit registers.

**A9. What is wrong with `if (now > start + timeout)`?**
It breaks when the counter wraps. `(uint32_t)(now - start) >= timeout` uses modular arithmetic and stays
correct across the wrap. See `systick_elapsed()`.

**A10. Stack vs heap vs static: why no malloc?**
Embedded systems avoid the heap because of fragmentation, non-deterministic timing and out-of-memory failures
far from the cause. All memory here is static, so the footprint is known at link time, and the linker script
even guarantees a minimum stack.

### B. Cortex-M and microcontrollers

**B1. Walk me through what happens from reset to main().**
The core loads MSP from address 0 and the PC from address 4 (the reset vector, in Thumb). `Reset_Handler` copies
`.data` from flash to RAM, zeroes `.bss`, paints the stack, and calls `main`. Before this, flash is aliased to
address 0 by BOOT0=0.

**B2. Why can your startup code be written in C?**
Because the Cortex-M hardware loads the stack pointer from the vector table before executing anything, so a C
function has a valid stack from the first instruction.

**B3. What is the vector table, and what is VTOR for?**
An array of handler addresses, indexed by exception number. VTOR relocates it, e.g. a bootloader at
0x08000000 jumping to an application at 0x08004000 sets VTOR to the application's table.

**B4. Interrupt priority and preemption on STM32F1?**
4 implemented bits, 16 levels; a lower number is more urgent and pre-empts a higher one. Priority grouping
can split them into preempt and sub-priority. I gave UART RX the highest priority because a lost byte
can't be recovered.

**B5. What is tail-chaining?**
When an ISR ends and another is pending, the core skips the unstacking/restacking and goes straight to the next
handler (6 cycles instead of about 24).

**B6. How do you debug a HardFault?**
Get the stacked frame: check bit 2 of EXC_RETURN to know MSP or PSP, then read the stacked PC and LR. Then read
the CFSR (MMFSR/BFSR/UFSR), HFSR, BFAR and MMFAR. My handler prints all of these and decodes the bits;
`addr2line` maps the PC to a source line. Imprecise bus faults point *after* the culprit because of the write
buffer. Temporarily disabling write buffering (ACTLR.DISDEFWBUF) makes them precise.

**B7. Why did you enable DIV_0_TRP?**
By default the Cortex-M3 returns 0 for an integer division by zero, which silently gives wrong results.
Trapping turns it into a UsageFault you can find.

**B8. How do you measure stack usage?**
Paint the stack area with a pattern at boot, then at run time find the deepest overwritten word (high-water
mark), as `info` does. Other methods are static analysis with `-fstack-usage` and an MPU guard region.

**B9. Why do flash wait states need to change before increasing the clock?**
The embedded flash has a fixed access time (~30 ns). At 72 MHz a cycle is 13.9 ns, so the CPU would read
before the data is ready and execute garbage. Raise the latency first, then the clock (lower the clock first,
then the latency, when going down).

**B10. What is the difference between `__WFI` and busy waiting?**
WFI stops the core clock until an interrupt, which saves power. My main loop and `systick_delay_ms` sleep
there; SysTick (1 ms) or UART RX wakes them.

### C. SPI, DMA and drivers

**C1. Explain SPI modes. Which did you use and why?**
CPOL is the idle clock level and CPHA the sampling edge. I used mode 0 (idle low, sample on rising), which
the W25Q supports along with mode 3.

**C2. Why software chip select instead of hardware NSS?**
STM32F1 hardware NSS stays low while SPE=1, but the flash executes program/erase on the *rising* edge of CS
and requires CS-high time between commands. A GPIO gives exact control.

**C3. What is MODF and how did you avoid it?**
Mode fault: in master mode, if NSS is seen low, the SPI assumes another master and drops to slave. With
software NSS (SSM=1), SSI must be 1.

**C4. Why does SPI DMA need two channels even for a read-only transfer?**
SPI is full duplex. Clocks are generated only when TX writes DR, so the TX channel sends dummy 0xFF bytes
(memory-increment off), and the RX channel stores the incoming data. For writes, RX drains dummy bytes to
avoid OVR.

**C5. How do you know a DMA SPI transfer has finished?**
Wait for **RX** transfer-complete; TX-complete fires while the last byte is still shifting. Then wait for
TXE=1 and BSY=0 before releasing CS (the RM0008 close-down sequence).

**C6. When is DMA worse than polling?**
For tiny transfers: setup and interrupt overhead exceed the transfer time. I use DMA from 16 bytes. Also when
the bus is congested, or when latency matters more than CPU load.

**C7. What changes on a Cortex-M7 or a Snapdragon (Cortex-A) for DMA?**
Data caches. Clean the cache before TX DMA, invalidate it after RX DMA, use cache-line-aligned buffers, or
use non-cacheable memory regions (MPU). On Linux, the DMA mapping API (`dma_map_single`) handles this.

**C8. Why use the datasheet maximum, not typical, for timeouts?**
Typical describes an average new part at 25 °C. Worn, hot or slow parts legally take up to the maximum. A
timeout below the max would flag good parts as failed; no timeout at all would hang on a dead chip.

**C9. What happens if you write more than 256 bytes in one page program?**
The address wraps inside the same page and overwrites the first bytes. My driver splits at page boundaries,
and the emulator test checks it.

**C10. How does your driver handle the MCU being reset mid-erase?**
In `w25q_init`: release power-down first (the flash may be asleep), then if BUSY, wait up to a
block-erase maximum before the software reset, because resetting during an erase can corrupt data. Then
identify.

**C11. Why read the WEL bit after Write Enable?**
To catch a broken MOSI, a busy or powered-down chip, or a bus fault immediately. Note that block protection
does *not* stop WEL: programs to protected areas are silently ignored, so verify-after-write is still needed.

**C12. What is SFDP and why does it matter?**
JEDEC JESD216 "Serial Flash Discoverable Parameters": a table inside the chip describing density, erase types,
timings and quad support. Linux's `spi-nor` framework uses it to support new chips without code changes. My
driver parses the density from it.

**C13. How would you support a 32 MiB W25Q256?**
24-bit addresses only reach 16 MiB, so use 4-byte address mode (B7h) or the 4-byte commands (13h read, 12h
program, 21h erase), and handle the extended address register on reset.

### D. Storage design (the heart of the project)

**D1. Why not just erase the sector and rewrite it on every update?**
(1) A power cut between erase and program loses the old *and* new data. (2) One sector takes every erase:
at 100k cycles and one update per second it dies in about 28 hours. (3) A 45 ms erase per write is slow.

**D2. Describe your on-flash format.**
Sector header: magic, erase count + inverse, seq + inverse. Records: commit byte, type (value/tombstone),
key length, value length, CRC-32, then key, value, and padding to 4 bytes. All little endian.

**D3. How is an update made atomic?**
Program the body (commit byte left 0xFF), read back and verify, then program the single commit byte to 0x00.
Mount accepts a record only if commit == 0x00 *and* the CRC matches. Power loss before the commit leaves the
old value; after it, the new value. It works because NOR can program 1→0 on an already-written page.

**D4. What happens on mount after a torn write?**
Replaying the log, the scanner hits a header that isn't erased but isn't committed. It counts a torn record,
stops scanning that sector, and marks the head *closed*, so nothing is ever written on top of
half-programmed cells. The next write opens a fresh sector.

**D5. How do you handle a delete?**
Append a tombstone record. Mount processes records oldest to newest, so the tombstone removes the key from the
index even though older values still exist physically.

**D6. Explain your garbage collection.**
When only the two reserve sectors are left free, take the oldest active sector, copy every record that is still the
newest version of its key (the index points at it) to the head, zero that sector's magic, erase it, verify
blank, and stamp the header with the incremented erase count.

**D7. Why must GC process the oldest sector first?**
Correctness: dropping a tombstone is only safe once no older copy of the key exists. Older copies can
only live in older sectors, so the oldest sector's tombstones can always be dropped. If GC picked a middle
sector, it could drop a tombstone while an older value still exists, and the deleted key would come back on
the next mount.

**D8. What if power fails during GC?**
Copies are written before the source is touched, so two copies may exist; the newer one wins at mount.
If power fails during the erase, the sector was already invalidated (magic zeroed), so its half-erased content
is never trusted. If GC had already used one of the two reserve sectors, mount finishes that GC first
(rule R5), using the other one.

**D8b. Why two reserve sectors and not one?** (A great "I found a bug in my own design" story.)
With one, a power cut while GC is copying into the last free sector leaves that sector "closed" (it holds a
torn record), and there's no free sector left. GC can never finish: a permanent deadlock. I found it by
walking every power-cut point of the GC sequence. The fix: start GC while two sectors are free. GC uses at
most one, so recovery always has one. I also added a header check so a torn record with an intact header is
skipped by length instead of closing the sector.

**D9. Why zero the magic before erasing? Isn't the erase enough?**
An interrupted erase leaves a random mix: the header and an old value might survive while the tombstone that
deleted it got erased. Without invalidation that sector looks valid and the deleted key comes back. My
mutation test removes this step and the targeted test fails, which proves both the bug and the test.

**D10. How do you do wear levelling? Static or dynamic?**
Effectively both: sectors are allocated in circular order and GC always recycles the oldest, so every sector
is erased in turn, and cold data gets copied forward too (static levelling). A test asserts the erase-count
spread stays within 2 after 20,000 updates. Erase counts are stored in each header (written right after erase), so
they survive power loss.

**D11. What is write amplification? How big is yours?**
Physical bytes programmed ÷ user bytes requested. Ours comes from headers, padding and GC copies, and rises as
the store fills (less garbage per reclaimed sector, so more copying). `kv stats` prints it. It's the same
reason SSDs keep 7 to 28 % over-provisioning.

**D12. How do you prevent the store from filling up so much that GC can't run?**
Two reserve sectors are always kept free, and `kv_set` refuses writes beyond a computed safe capacity:
(sectors − 3) × (payload − max record), which accounts for fragmentation. So GC always has room to copy live
data, and `NO_SPACE` is returned cleanly instead of deadlocking.

**D13. How fast is lookup? How much RAM?**
A RAM index of 12 bytes per key (hash, address, size, key length). Lookup compares hashes, then confirms the
real key with one flash read (collisions). 64 keys use 768 bytes. Mount rebuilds it by replaying the log in a
few milliseconds.

**D14. How would you scale to thousands of keys or larger partitions?**
Use an on-flash index (a B-tree or hash buckets with their own log), checkpoints to avoid replaying the whole
log at mount, larger logical blocks, and a cost-benefit GC policy.

**D15. Your store vs littlefs vs FAT?**
FAT is not power-fail safe and has no wear levelling. littlefs is power-safe, has wear levelling and
directories, and is more complex. Mine is a specialised key-value design (like Zephyr NVS / ESP-IDF NVS):
small, fast, easy to verify. In a product I'd pick based on whether files are needed.

**D16. What about data integrity over years (bit rot)?**
CRC-32 detects it. `kv_get` re-verifies the CRC on every read, and a corrupt newest record falls back to the
previous version at mount. Next steps: ECC to correct errors, and periodic scrubbing (rewriting old data) to
refresh charge before retention degrades.

### E. Flash and memory technology (Micron, Samsung)

**E1. Why can flash only change bits from 1 to 0 when programming?**
Programming injects electrons onto the floating gate (raising Vth, which reads 0). Removing them (erase)
requires Fowler-Nordheim tunnelling with high voltage across a whole block of cells sharing a well, so it
can't be done per bit.

**E2. NOR vs NAND?**
NOR: random access, byte-readable, execute-in-place, small erase sectors, no bad blocks, low density; used for
boot and config. NAND: page reads and writes, large erase blocks, high density and low cost, factory bad
blocks, mandatory ECC; used for mass storage (eMMC, UFS, SSD).

**E3. What limits endurance?**
Oxide damage and charge trapping from repeated tunnelling. The threshold window narrows until cells can't
be reliably erased or programmed. SLC ~100k cycles (NOR), MLC ~3 to 10k, TLC ~1 to 3k, QLC < 1k.

**E4. What is data retention, and what affects it?**
How long the charge stays readable. It degrades with temperature (Arrhenius acceleration), cycling wear and
cell size. The W25Q is rated 20 years. Accelerated testing uses bakes at high temperature.

**E5. Read disturb, program disturb?**
Reading or programming stresses neighbouring cells with intermediate voltages, slowly shifting their
threshold. It matters most in NAND, where controllers count reads per block and refresh blocks.

**E6. What does an SSD/eMMC controller (FTL) do that your KV store also does?**
Logical-to-physical mapping (my index), out-of-place writes (append), GC, wear levelling, power-loss
protection, metadata with sequence numbers, and write-amplification management. It *adds* bad-block
management, ECC (LDPC), TRIM, over-provisioning, and parallelism across dies and planes.

**E7. How would you add bad-block management?**
When erase-verify or program-verify fails repeatedly, mark the sector bad in a table (or with a marker in
its header) and exclude it from allocation. Reduce capacity accordingly and report it in stats.

**E8. What is ECC and which kind would fit here?**
Error-correcting codes add parity to correct bit errors. A Hamming SECDED per 32-bit word or per record would
fix single-bit rot in NOR. NAND uses BCH or LDPC, which correct tens of bits per 1 KiB.

**E9. What is SLC/MLC/TLC?**
Bits stored per cell (1, 2 or 3) by using 2, 4 or 8 threshold-voltage levels. More levels mean higher density
but smaller margins, so lower endurance and retention, and more ECC.

**E10. What JEDEC standards relate to this project?**
JESD216 (SFDP), the JEDEC manufacturer ID (JEP106: Winbond = 0xEF), and the JEDEC ID command 9Fh.

### F. Testing and debugging

**F1. How did you test power-fail safety without destroying hardware?**
A NOR simulator that tears any chosen program or erase (random partial bytes and bits, random half-erase),
then cuts power. For every operation index in a workload, I restore a snapshot, cut there, remount and check
invariants against a reference model. 1,196 cuts plus 74 torn erases run in well under a minute in CI,
even with AddressSanitizer. Then I confirmed on real hardware
with power-pull tests.

**F2. What is mutation testing, and why did you use it?**
You deliberately introduce a bug and check that the tests fail. I built a variant without the
invalidate-before-erase step; CTest expects its resurrection test to fail. This proves the test really
guards that safety property.

**F3. What is differential testing?**
You run random operations against both the real implementation and a trivial reference model and compare
results. My KV test runs 30,000 random set/delete/reboot operations against an in-RAM model.

**F4. How did you test the driver without a chip?**
With an SPI-byte-level emulator of the W25Q: it decodes commands, emulates BUSY, WEL, page wrap and power-down,
and **counts protocol violations** (a command while busy, a write without WREN, bytes without CS). Every driver
test asserts zero violations.

**F5. What can't your simulation catch?**
Signal integrity, real timing margins, silicon behaviour after brown-outs, temperature and voltage corners,
long-term retention. That's why I also run selftest, bench and power pulls on hardware and use a logic
analyser.

**F6. Hardest bug you hit?** (Prepare a real story from your own build. Typical candidates:)
- MODF because SSI wasn't set: SPI silently stopped clocking.
- A floating /HOLD pin caused random read errors.
- Page-wrap corruption found by the emulator test.
- A resurrection scenario found while reasoning about torn erases, which led to rule R4 and the mutation test.

Use the STAR format: Situation, Task, Action (how you narrowed it down), Result (what you changed so it
can't happen again).

### G. Trade-offs and "what would you improve"

**G1. What would you change for production?**
Vendor CMSIS headers, an RTOS mutex around the store, asynchronous DMA with callbacks, a watchdog (with care
around the 200 s chip erase: kick it while polling, or use a longer window), ECC, a versioned on-flash format
with migration, a CI pipeline running the host tests, and MISRA-C checks.

**G2. How would you make the KV store thread-safe?**
A single mutex around every public API (simple, and flash is slow anyway). Use priority inheritance to
avoid priority inversion. Never call it from ISRs; queue requests to a storage task instead.

**G3. Watchdog during a long erase?**
A chip erase can take 200 s. Options: feed the watchdog inside the BUSY-poll loop through a callback, use a
sector-by-sector erase with feeds, or use erase suspend/resume (75h/7Ah) to service other work.

**G4. How would you reduce mount time for big partitions?**
Periodic checkpoints (snapshot the index into a reserved area with a sequence number) and replay only the
log tail written after the checkpoint.

**G5. How would you use this for firmware updates (OTA)?**
Partition the external flash into an A/B image area plus metadata in the KV store (active slot, CRC, boot
attempts). A small bootloader verifies the image CRC or signature, copies or executes it, and rolls back after
N failed boots.

## 4. Company-specific angles

| Company | What they emphasise | Connect your project by talking about |
|---|---|---|
| **Qualcomm** | SoC bring-up, drivers, low power, Linux kernel, multicore, caches | Port interfaces like Linux `spi_controller`/MTD `spi-nor`; deep power-down; DMA and cache coherency; boot flow; fault analysis; how SFDP lets one driver support many chips |
| **Micron** | Memory physics, NOR/NAND, firmware for controllers, reliability, validation | Endurance, retention, disturb, ECC vs CRC, WAF, wear levelling, bad blocks, accelerated testing, power-loss validation methodology |
| **Samsung (Memory / S.LSI)** | eMMC/UFS/SSD firmware, FTL, power-loss protection, performance | Your log structure = a mini FTL; GC policies; over-provisioning; sequence numbers for recovery; throughput measurement; JEDEC standards |

## 5. Quick-fire coding-round practice
Common whiteboard tasks at these companies; implement each in C in under 10 minutes:
1. Set/clear/toggle a bit field `[hi:lo]` in a register value.
2. Count set bits (Kernighan: `x &= x - 1`), check power of two (`x && !(x & (x-1))`).
3. Reverse the bits of a `uint32_t`; swap endianness of a `uint32_t`.
4. Implement the SPSC ring buffer (you already have it in `common/ring_buffer.c`).
5. `memmove` with overlap handling.
6. CRC-8 bitwise implementation.
7. Parse a hex string to `uint32_t` with overflow detection (see `cli_parse_u32`).
8. Find the first free sector in a bitmap of 64 sectors.
9. Design a struct for a register map with `volatile` and reserved gaps (see `stm32f103.h`).
10. Debounce a button in an ISR plus a timer.
