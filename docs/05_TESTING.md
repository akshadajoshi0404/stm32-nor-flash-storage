# 05 · Testing Strategy

> "If it isn't tested, it doesn't work." Storage code especially: a bug may show up only once in
> 10,000 power cuts, in the field, after the data is already lost.

## The test pyramid used here

```
                 ┌───────────────────────────┐
                 │  Manual power-pull test   │  real silicon, real brown-outs   (hours)
                 ├───────────────────────────┤
                 │  On-target: selftest,     │  timing, signal integrity, DMA   (seconds)
                 │  bench, kv torture/check  │
           ┌─────┴───────────────────────────┴─────┐
           │  Host integration: KV → driver → SPI  │  whole stack, chip model       (ms)
           │  emulator, protocol checker            │
     ┌─────┴───────────────────────────────────────┴─────┐
     │  Host fault injection: power cut at EVERY flash op │  deterministic, seconds    (s)
     │  + mutation test                                   │
 ┌───┴────────────────────────────────────────────────────┴───┐
 │  Host unit tests: CRC, ring buffer, printf, driver rules,   │  fast, run on every build
 │  KV functional + randomised differential test               │
 └─────────────────────────────────────────────────────────────┘
```

## 1. Host tests (no hardware)

```powershell
cmake --workflow --preset host-tests
```
Run one group: `build\host\host_tests.exe power_loss` (substring filter on test names).

| Suite | What it proves | Key technique |
|---|---|---|
| `test_crc32.c` | standard check value 0xCBF43926, incremental = one-shot, every single-bit flip detected | known-answer test |
| `test_ring_buffer.c` | FIFO order, full/empty, **index wrap at 2³²** | boundary values |
| `test_tiny_printf.c` | formats, padding, 64-bit, C99 truncation semantics | table of cases |
| `test_w25q.c` | driver obeys the datasheet: WREN before every write, never talks while BUSY, splits pages, wakes from power-down, waits for an in-flight erase at init, times out on a stuck chip, rejects bad parameters | **SPI-level chip emulator with protocol checker** |
| `test_kvstore.c` | CRUD, persistence across remount, limits, skip-identical, GC, **wear spread ≤ 2 erases**, full-store behaviour, bit-flip detection, 30,000 random ops vs a reference model | **differential testing** |
| `test_power_loss.c` | atomicity under power loss at *every* flash operation; no resurrection after a torn erase | **exhaustive fault injection** |

### How the power-cut test works
1. Build a store with history (400 random ops, so GC is active) and snapshot the flash image.
2. For cut point N = 1, 2, 3, ...: restore the snapshot, arm the simulator to tear the N-th program/erase
   (the torn program writes a random number of bytes, then a random subset of bits of the next byte; the torn
   erase sets a random subset of bytes to 0xFF), and run a 150-op workload until power "dies".
3. Remount on the damaged image and check: every untouched key holds its committed value; the interrupted
   key holds old **or** new; no deleted key reappears; no unknown keys appear; the store keeps working
   afterwards; no byte was ever programmed 0→1.
4. Stop when the workload completes before reaching N. **Every flash operation has then been interrupted once.**
   Repeat with 4 seeds, plus 50 seeds of erase-only cuts.

### Measured results (GitHub Actions, Ubuntu 24.04, GCC 13, ASan + UBSan)

| Metric | Result |
|---|---|
| Power cuts injected at every flash operation (4 seeds) | **1,196, all recovered** |
| Torn erases injected (50 seeds) | **74, all recovered** |
| Wear spread after 20,000 updates on 8 sectors | **70 to 71 erases per sector** |
| Mutation test (R4 removed) | **caught**: the deleted key came back, so the test failed as designed |
| Host suite runtime with sanitizers | under a minute |
| Firmware size (release, -Os, GCC 13) | 23,608 B flash (36 %), 8,432 B RAM (41 %, incl. 2 KiB stack) |

The live numbers are on every CI run's summary page.

### Mutation testing: testing the tests
A test suite that never fails proves nothing. CTest builds `host_tests_mutant` with
`KV_UNSAFE_NO_INVALIDATE` (rule R4 removed) and runs the resurrection test against it with
`WILL_FAIL TRUE`. If the safety step is ever weakened and the test still passes, CI goes red.

### Coverage
```powershell
cmake --preset host-coverage
cmake --build --preset host-coverage
ctest --preset host-coverage
```
Then (with Python: `pip install gcovr`) run `gcovr -r . build/host-coverage --html-details coverage.html`.
Aim for > 90 % line coverage of `storage/` and `drivers/`.

### Static analysis (recommended additions)
- `-fanalyzer` (GCC 10+): add it to the host build to find leaks and NULL dereferences.
- `cppcheck --enable=all --project=build/host/compile_commands.json`
- Sanitizers on Linux/WSL: `-DENABLE_SANITIZERS=ON` (ASan + UBSan; not supported by MinGW).

## 2. On-target tests

| Command | Checks |
|---|---|
| `info` | clock source, reset cause, stack high-water mark, JEDEC ID, status registers, driver statistics |
| `sfdp` | reads the JEDEC SFDP table and cross-checks the density with the JEDEC ID |
| `selftest` | erase → blank check → 4 KiB pattern → read back via **DMA and polled** → page-boundary write → NOR AND-semantics → final erase |
| `bench` | sector erase time, page program time, polled vs DMA read throughput, compared with the datasheet |
| `kv torture [n]` | sustained random-length updates of 8 keys + round counter; prints GC and wear progress |
| `kv check` | verifies the torture invariants (prefix property) and reports torn/corrupt records seen at mount |
| `fault ...` | proves the crash handler and that decoding the CFSR works |

Record your numbers (example layout; fill with **your** measurements):

| Metric | Datasheet | Measured |
|---|---|---|
| 4 KiB sector erase | typ 45 ms, max 400 ms | |
| 256 B page program | typ 0.4 ms, max 3 ms | |
| 4 KiB read, polled | — | |
| 4 KiB read, DMA | SPI limit 2,197 KiB/s at 18 MHz | |
| KV mount (256 KiB) | — | |
| Stack high-water mark | 2 KiB reserved | |

## 3. Real power-pull test (the most convincing demo)

1. Run `kv torture` (runs until a key is pressed).
2. Pull the USB/3.3 V supply at a random moment. Use the ST-Link's 3.3 V *or* the USB, not both, so the board
   really loses power.
3. Power up. The boot banner prints `recovered from N torn write(s)` if a write was interrupted.
4. Run `kv check`. It must print `consistent`.
5. Repeat at least 30 times. Log: cycle #, torn count, result.

**Automate it (stretch):** drive the board's supply through a relay or MOSFET from a second MCU/Arduino with
random on-times of 50 to 2,000 ms, and capture the console with a Python script (`pyserial`). 1,000 unattended
cycles overnight gives a reliability report that impresses memory companies.

## 4. Signal-level verification with a logic analyser
- Decode SPI in PulseView: confirm mode 0, MSB first, CS framing, and **no clocks while CS is high**.
- Measure tSHSL (CS high time) between a page program and the next status read: it must be ≥ 50 ns.
- Measure the BUSY-polling gap and the time from the `02h` command to BUSY clearing (≈ tPP).
- At 18 MHz look for ringing on CLK; compare 50 MHz vs 2 MHz GPIO speed settings.

## 5. What simulation cannot catch (be honest about this in interviews)
- Real timing margins, ringing, crosstalk, ground bounce.
- Silicon behaviour beyond the datasheet (e.g. weakly programmed cells after a brown-out).
- Temperature and voltage corners. Industry validates across −40 to +85 °C in a thermal chamber.
- Long-term retention, and endurance near 100 k cycles (needs accelerated life testing).
