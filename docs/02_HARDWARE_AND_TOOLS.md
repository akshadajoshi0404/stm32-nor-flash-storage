# 02 · Hardware Setup and Toolchain

## 1. Bill of materials

| Item | Notes |
|---|---|
| STM32F103C8T6 "Blue Pill" | Often a clone die (CKS32/APM32/GD32): works, see the OpenOCD note |
| W25Q128JV module or bare SOIC-8 | Modules usually include the decoupling cap and pull-ups |
| ST-Link V2 (clone is fine) | SWD programming and debugging |
| USB-TTL adapter (CP2102 / CH340 / FT232) | **3.3 V logic level** |
| 8-channel logic analyser (optional, recommended) | PulseView/sigrok decodes SPI for free |
| 100 nF ceramic capacitor, jumper wires | Keep SPI wires **short** (< 10 cm) at 18 MHz |

## 2. Wiring

```
        Blue Pill                      W25Q128JV (SOIC-8, top view)
     ┌─────────────┐                    ┌────────────┐
     │         PA4 ├────────────────────┤1 /CS  VCC 8├──┬── 3V3
     │         PA6 ├────────────────────┤2 DO /HOLD 7├──┤
     │             │            3V3 ────┤3 /WP  CLK 6├──┼───── PA5
     │         GND ├────────────────────┤4 GND   DI 5├──┼───── PA7
     │         3V3 ├──┐                 └────────────┘  │
     │             │  └────────────────────────────────┘
     │  PA9  (TX)  ├──────► RX  USB-TTL                 100 nF between pin 8 and pin 4
     │  PA10 (RX)  ├◄────── TX  USB-TTL
     │  GND        ├─────── GND USB-TTL
     │ SWDIO/SWCLK ├─────── ST-Link (SWDIO, SWCLK, GND, 3.3V)
     └─────────────┘
```

**Critical details (each one has cost engineers days):**
- **/WP (pin 3) and /HOLD (pin 7) must be tied to 3.3 V.** /HOLD floating low pauses the chip mid-transfer;
  /WP low with SRP set blocks status-register writes.
- **Decoupling:** a 100 nF cap directly across VCC/GND at the chip. Program/erase draws current spikes
  (up to ~25 mA); without the cap you get intermittent failures that look like software bugs.
- **3.3 V only.** The W25Q128JV's supply range is 2.7 to 3.6 V. Never connect it to 5 V.
- **Common ground** between the board, ST-Link and USB-TTL.
- Blue Pill **BOOT0 jumper at 0** (normal boot from flash).

## 3. Install the toolchain (Windows)

```powershell
winget install --id Arm.ArmGnuToolchain --exact
```
```powershell
winget install --id BrechtSanders.WinLibs.POSIX.UCRT --exact
```
```powershell
winget install --id Kitware.CMake --exact
```
```powershell
winget install --id Ninja-build.Ninja --exact
```
```powershell
winget install --id xpack-dev-tools.openocd-xpack --exact
```

Close and reopen VS Code / the terminal afterwards so the updated `PATH` is picked up. Verify:

```powershell
arm-none-eabi-gcc --version; gcc --version; cmake --version; ninja --version; openocd --version
```

If `arm-none-eabi-gcc` is not found, the CMake toolchain file still searches the default install folder.
You can also set `ARM_GCC_PATH` to the toolchain's `bin` folder.

**ST-Link USB driver:** OpenOCD talks to the ST-Link through libusb. If OpenOCD reports
`LIBUSB_ERROR_NOT_SUPPORTED` / `open failed`, either install ST's official ST-Link driver (STSW-LINK009) or
use [Zadig](https://zadig.akeo.ie) to bind the "STM32 STLink" device to **WinUSB**.

### VS Code extensions
Open the folder in VS Code and accept the recommended extensions (from `.vscode/extensions.json`):
C/C++, CMake Tools, **Cortex-Debug**, Serial Monitor.

## 4. Everyday workflow

| Action | VS Code | Terminal |
|---|---|---|
| Build firmware | `Ctrl+Shift+B` | `cmake --workflow --preset fw-debug` |
| Run host tests | *Tasks: Run Test Task* | `cmake --workflow --preset host-tests` |
| Flash | *Tasks: Run Task → Flash firmware (ST-Link)* | `openocd -f openocd/stm32f103_stlink.cfg -c "program build/fw-debug/nor_storage.elf verify reset exit"` |
| Debug | `F5` (builds, flashes, stops at `main`) | — |
| Serial console | Serial Monitor panel, 115200 baud, line ending CR | PuTTY / Tera Term |
| Coverage | — | `cmake --preset host-coverage; cmake --build --preset host-coverage; ctest --preset host-coverage` then `gcovr` |

**Debugging tips with Cortex-Debug**
- *Peripherals view:* download `STM32F103xx.svd` (from ST's or Keil's device pack) into a `tools/` folder and add
  `"svdFile": "${workspaceFolder}/tools/STM32F103xx.svd"` to `launch.json`. You can then watch SPI1->SR live.
- *Memory view:* inspect `g_kv.index` and `s_buf`.
- Put a breakpoint in `fault_report()`. Every crash stops there with the stacked registers.

## 5. Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| OpenOCD: `UNEXPECTED idcode` / `Could not find MEM-AP` | Clone MCU with a different IDCODE | Already handled by `set CPUTAPID 0` in the cfg |
| OpenOCD: `init mode failed (unable to connect to the target)` | SWD wiring, board unpowered, or SWD pins disabled by previous firmware | Check wiring; hold RESET while starting OpenOCD ("connect under reset"), or set BOOT0=1, power-cycle, flash, set BOOT0=0 |
| `W25Q init FAILED: no device`, JEDEC `FF FF FF` | MISO not connected, CS not connected, chip unpowered | Check PA6/PA4, 3.3 V on pin 8 |
| JEDEC `00 00 00` | MISO shorted to GND, /HOLD low | Check /HOLD → 3.3 V |
| JEDEC changes between reads, random bit errors | Long wires / ringing at 18 MHz, missing decoupling | `spi 2000000` and retry; shorten wires; add the 100 nF cap |
| `write enable failed` | MOSI not connected (chip never sees 06h) | Check PA7 → DI |
| `selftest` fails only at "bytes before/after untouched" | Page-wrap bug (should not happen with this driver) | — |
| Garbage on the serial console | Wrong baud, or a 5 V adapter | 115200 8N1; use 3.3 V logic |
| Console shows nothing | TX/RX swapped | PA9 → adapter **RX** |
| LED blinks fast (10 Hz) | Flash init failed | Read the boot message on the console |
| Random HardFaults right after clock setup | Flash wait states / unstable crystal | Check `system_clock.c`; `info` shows "HSI fallback" if the crystal is dead |
| `host_tests.exe`: "An Application Control policy has blocked this file" | Windows 11 **Smart App Control** blocks every unsigned program you build yourself | Run the host tests in WSL2 (`wsl --install -d Ubuntu`, then the same CMake commands) or in GitHub Actions CI (`.github/workflows/ci.yml`). Turning Smart App Control off also works, but Windows cannot turn it back on without a reinstall |
