# 04 · Design Decisions (why this, not that)

Each decision follows the **ADR** (Architecture Decision Record) format used in industry:
*options → decision → reasoning → when I would choose differently.* That last line matters most in an
interview. It shows you understand trade-offs rather than one "right answer".

---

### D1. Bare-metal registers vs STM32 HAL vs an RTOS
- **Options:** ST HAL/LL, register-level bare metal, FreeRTOS/Zephyr.
- **Decision:** register-level bare metal with a super-loop.
- **Why:** to show I understand what the HAL hides (clock enables, SSI/MODF, DMA flag clearing, close-down
  order). The storage logic is single-threaded, so an RTOS would add nothing yet.
- **Choose differently:** in a product with multiple concurrent tasks (networking + storage + UI), use an
  RTOS and wrap the KV store in a mutex. For fast time-to-market, the HAL/LL is fine. The portable layers are
  already independent of this choice.

### D2. Hand-written register header vs vendor CMSIS header
- **Decision:** a minimal hand-written `stm32f103.h` with CMSIS-compatible names.
- **Why:** it's a learning exercise and every address traces back to RM0008. The CMSIS-style names mean a
  one-line switch to `stm32f1xx.h`.
- **Choose differently:** in production, always use the vendor header. It is reviewed, complete, and matches
  the SVD file used by debuggers.

### D3. CMake + Ninja + presets vs Makefile vs STM32CubeIDE
- **Decision:** CMake with a toolchain file and presets; the same CMakeLists builds the firmware *and* the host
  tests.
- **Why:** IDE-independent (VS Code, CLion, CI), reproducible (`cmake --workflow --preset ...`), and the
  industry standard (Zephyr, Pico SDK and ESP-IDF all use CMake). Cross and native builds share one list of
  portable sources.
- **Choose differently:** a tiny one-off project could use a Makefile. CubeIDE is good for exploring pin
  configurations.

### D4. Layering with a port interface (dependency inversion)
- **Decision:** `w25q.c` depends only on `w25q_port_t` (function pointers for CS, transfer, time).
  `kvstore.c` depends only on `nor_flash_t`.
- **Why:** (1) the same driver and storage code is tested on a PC, (2) porting to another MCU means rewriting
  one ~50-line port file, (3) the KV store could run on internal flash or another NOR chip unchanged.
- **Cost:** an indirect call per transaction, which is negligible next to SPI time.
- **Same idea elsewhere:** Linux `spi_controller`/`spi_device`, Zephyr device drivers, and the MTD layer.

### D5. SPI mode 0, 18 MHz
- **Decision:** mode 0, MSB first, SCK = PCLK2/4 = 18 MHz.
- **Why:** the W25Q supports modes 0 and 3; mode 0 is the common default. 18 MHz is the STM32F103 datasheet
  maximum for an SPI master. The flash could go faster, but the MCU limits us.
- **Choose differently:** use a lower speed for long wires or in noisy environments (runtime `spi <hz>`
  command). A QSPI-capable MCU gives 4× bandwidth.

### D6. Software chip select (GPIO) vs hardware NSS
- **Decision:** GPIO-controlled /CS with `SSM=1, SSI=1`.
- **Why:** on STM32F1, hardware NSS output (`SSOE`) stays low as long as SPE=1. It does not toggle between
  transactions, yet the W25Q latches program/erase commands on the **rising edge of /CS**. Software CS gives
  exact control, including multi-phase transactions (header, then data).
- **Cost:** slightly slower CS edges, and the tSHSL timing has to be checked manually (4 NOPs).

### D7. Polled vs interrupt vs DMA transfers: a hybrid
- **Decision:** polled for transfers under 16 bytes, DMA at 16 bytes and above. Completion is signalled by the
  DMA RX transfer-complete interrupt.
- **Why:** a 4-byte command header takes ~2 µs at 18 MHz, and setting up two DMA channels takes about the same,
  so polled wins. For a 4 KiB read, DMA streams back-to-back bytes and frees the CPU.
- **Rejected:** interrupt-per-byte SPI. At 18 MHz a byte arrives every 0.44 µs (32 CPU cycles), less than the
  interrupt entry/exit overhead.
- **Current limitation:** the API waits for DMA completion (spinning). The ISR-based completion makes an
  async/callback or RTOS-semaphore version a small change.

### D8. Read command 03h vs Fast Read 0Bh vs Quad
- **Decision:** 03h (no dummy byte).
- **Why:** 03h is valid up to 50 MHz; we run at 18 MHz, so the dummy byte of 0Bh would only add overhead. Quad
  I/O needs 4 data lines (QSPI peripheral), which the F103 lacks.

### D9. BUSY polling strategy and timeouts
- **Decision:** poll SR1 with timeout = datasheet **maximum** + margin. Program polls continuously; erase polls
  every 500 µs; chip erase every 10 ms.
- **Why:** a fixed `delay(typical)` breaks on worn or hot parts, and `delay(max)` wastes ~7× the time.
  Polling finishes as soon as the chip does. Timeouts on every loop mean a dead or unplugged chip can never
  hang the firmware.
- **Subtle bit:** time is sampled *before* the status read, so pre-emption can't cause a false timeout.

### D10. Page splitting inside the driver
- **Decision:** `w25q_program()` accepts any address and length and splits at 256-byte page boundaries.
- **Why:** the chip silently *wraps* within a page. Making every caller handle that would spread a subtle
  bug everywhere. One place to get it right, plus a test with the emulator.

### D11. Storage design: log-structured KV vs in-place update vs a file system
| Option | Verdict |
|---|---|
| In-place: erase + rewrite the sector on every update | ✘ a power cut between erase and write loses everything; one sector wears out in hours |
| Double buffer (A/B sectors) per setting | ✔ safe and simple for a few settings, wastes 2 sectors per item |
| **Log-structured KV (chosen)** | ✔ atomic updates, wear levelling, compact, about 1,000 lines |
| littlefs / FatFs | littlefs: excellent and power-safe, but bigger, and the point here was to build and understand it; FAT: **not** power-fail safe |

- **Choose differently:** use littlefs if you need files/directories; Zephyr NVS or ESP-IDF NVS (the same idea
  as ours) on those platforms.

### D12. Atomic commit: commit byte written last, at offset 0
- **Decision:** the record body is programmed and verified first; then one byte at offset 0 is programmed
  0xFF→0x00.
- **Why:** NOR lets you program an already-written page again as long as bits only go 1→0, so a single
  byte can be the "valid" switch. If power fails before it, the record is ignored. Putting it at offset 0
  means a header that is not all 0xFF but has commit ≠ 0x00 is clearly "torn", not "free".
- **Alternative:** rely on CRC only (littlefs-style). The commit byte additionally separates "torn" from
  "corrupt" for diagnostics and gives a stable decision point.

### D13. CRC-32 in software (nibble table) vs hardware CRC unit vs CRC-16
- **Decision:** software CRC-32 (IEEE), 16-entry table (64 bytes of flash).
- **Why:** the F1 hardware CRC unit computes CRC-32/MPEG-2 (non-reflected, words only), so it is
  incompatible with standard tools and unavailable in host tests. CRC-16 misses 1 in 65,536 random corruptions,
  CRC-32 only 1 in 4 billion. A 256-entry table is ~4× faster but costs 1 KiB, and CRC time is tiny compared
  with flash time.

### D14. Sector header with erase count; invalidate before erase
- **Decision:** the header stores magic + erase count (+ inverse) right after erase ("PREPARED"), and seq (+
  inverse) when activated. Before GC erases a sector it zeroes the magic.
- **Why:** (1) the wear history survives power loss; (2) **an interrupted erase can leave old records readable**.
  If a value record survives while its tombstone (later in the sector) was erased, the deleted key would come
  back. Zeroing the magic first makes a half-erased sector never look valid. The mutation test proves the suite
  catches this.

### D15. RAM index vs scanning flash on every read
- **Decision:** a RAM index of (hash, address, size, key length): 12 bytes × 64 keys = 768 bytes.
- **Why:** O(keys) lookup in RAM plus a single key verification read, instead of scanning up to 256 KiB per
  read. Hash collisions are handled by comparing the real key in flash.
- **Cost:** mount must replay the log (milliseconds for 256 KiB), and RAM limits the key count.
- **Choose differently:** with very little RAM, scan on read. With many keys, use a sorted/hashed on-flash index.

### D16. GC policy: oldest-first
- **Decision:** always collect the oldest active sector.
- **Why:** (1) *correctness:* tombstones in the oldest sector can be dropped safely; (2) perfectly even wear;
  (3) simple. **Cost:** it may move a sector full of live data when another sector has more garbage (higher
  WAF than greedy).

### D17. Two reserve sectors + capacity limit
- **Decision:** GC starts while 2 sectors are still free (it consumes at most 1), and `kv_set` refuses data
  beyond a computed safe capacity: (N−3) × (sector payload − max record).
- **Why the second sector:** with only one reserve, a power cut while GC is copying into that last free
  sector closes it (rule R2). After reboot there is no free sector, the head is closed, and GC can never
  finish: a permanent deadlock. I found this by walking through every power-cut point in the GC sequence,
  which is exactly what the exhaustive test automates. With two, any single power cut during GC leaves one
  free sector to finish with, and mount-time recovery (R5) does that before new writes can take the space.
- **Remaining limit (be honest about it):** two *consecutive* power cuts, both landing on a record header
  during GC copies, could still exhaust the reserve. The store then stays readable and `kv_set` returns
  `NO_SPACE` until `kv format`. A product could close this window by also skipping torn *headers*
  (e.g. resuming at the next page boundary).
- **Related:** the 16-bit header check (record bytes 6..7) lets mount trust a torn record's length and skip
  it, instead of abandoning the rest of the sector. That greatly reduces how often a sector gets closed.

### D18. Skip identical writes
- **Why:** applications often save settings that did not change (e.g. on every boot). Skipping costs one read,
  and saves a write, future GC work and wear. Self-healing bonus: a corrupt stored copy compares unequal and
  gets rewritten.

### D19. Error handling: status codes, no asserts in production paths, no malloc
- **Why:** an embedded device must keep running and report errors, not abort. Static allocation means no heap
  fragmentation and a memory footprint known at link time (MISRA-C and safety standards discourage
  dynamic allocation). Every loop is bounded (timeouts / spin limits).

### D20. Own tiny printf vs newlib printf
- **Why:** newlib printf costs 20+ KiB and may call malloc; newlib-nano is still several KiB. Ours is ~1 KiB,
  reentrant, and has host unit tests. `format(gnu_printf)` keeps GCC's type checking.

### D21. UART: RX interrupt + ring buffer, TX polled
- **Why:** input can arrive while the CPU is busy erasing (up to 400 ms), and an ISR + FIFO never loses it.
  Polled TX is simple and keeps working inside the HardFault handler. **Choose differently:** use TX DMA if the
  firmware logged heavily during time-critical work.

### D22. Host-side testing with simulators, plus on-target self-test
- **Why:** hardware tests can't inject a power cut at "byte 137 of program #4,211", and a simulator can,
  thousands of times per second, deterministically. The on-target `selftest`/`bench`/`kv torture` then validate
  what simulation can't (timing, signal integrity, real silicon).
