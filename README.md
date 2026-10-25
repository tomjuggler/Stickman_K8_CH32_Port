# StickMan K8 Compatible — CH32V003 port

Firmware for the **CH32V003F4P6** (WCH QingKe V2A RISC-V, 48 MHz, 16 kB flash,
2 kB SRAM) that receives **IR commands from the K8 juggling-equipment remote**
(NEC) and renders the matching colour / pattern on a **WS2812 LED strip**.

This is a port of the ESP8266 (Wemos D1 Mini) project
`StickMan_K8_Compatible`, which in turn adapted its colour/pattern behaviour
from the original Attiny85 K8 firmware (`ReceiveIRLRemoteForAttiny`,
branch `master`).

**IR in, LED out — nothing else.** No WiFi, no OTA, no web server.

---

## Contents

1. [Status](#status)
2. [Why the code looks different](#why-the-code-looks-different)
3. [Hardware and wiring](#hardware-and-wiring)
4. [Toolchain setup](#toolchain-setup)
5. [Build, flash and monitor](#build-flash-and-monitor)
6. [Getting serial output](#getting-serial-output)
7. [Configuration](#configuration)
8. [K8 remote signal → pattern map](#k8-remote-signal--pattern-map)
9. [How the two custom drivers work](#how-the-two-custom-drivers-work)
10. [Debugging the IR receiver (no serial needed)](#debugging-the-ir-receiver-no-serial-needed)
11. [Recording and playback (flash)](#recording-and-playback-flash)
12. [Memory budget](#memory-budget)
13. [Source layout](#source-layout)
14. [Testing checklist](#testing-checklist)
15. [Troubleshooting](#troubleshooting)
16. [Hardware field notes](#hardware-field-notes)
17. [Tuning knobs](#tuning-knobs)
18. [Differences from the ESP8266 version](#differences-from-the-esp8266-version)
19. [References](#references)

---

## Status

* **Working on hardware.** Programmed over a WCH-LinkE
  (`WCH-LinkE mode:RV version 2.10`, `** Verified OK **`); the WS2812 strip shows
  the start-up blue and the K8 remote changes colour / pattern.
* **IR receive verified end to end** — including the exact byte order — by
  reading the decoder's raw timing ring buffer over the debug probe (no serial
  needed), see
  [Debugging the IR receiver](#debugging-the-ir-receiver-no-serial-needed).
* A slow brightness pulse on solid colours was traced to a **sagging 5 V rail**
  and **cured by a bulk capacitor across the strip** — not a firmware issue, see
  [Hardware field notes](#hardware-field-notes).
* Memory: **flash ≈ 6.1 kB / 16 kB (37 %)**, **RAM ≈ 1.0 kB / 2 kB (50 %)**.
  About 150 B of the RAM is the IR diagnostics ring buffer, which is compiled in
  only to make field debugging possible over the probe (see
  [Memory budget](#memory-budget)).

---

## Why the code looks different

The task notes were explicit: the usual Arduino libraries do **not** work on a
CH32V003, so both ends of the signal chain had to be re-implemented directly
against the hardware — after researching what actually works on this chip.

| Concern | ESP8266 original | CH32V003 port |
|---------|------------------|---------------|
| Framework | Arduino (`espressif8266`) | `ch32v003fun` (CNLohr / Community-PIO-CH32V) |
| IR receive | `z3t0/IRremote` 4.x (Timer1 sampling) | **custom NEC decoder**: EXTI pin interrupt + TIM2 @ 1 MHz |
| LED output | `FastLED` 3.x | **custom bit-bang driver** (`ws2812b_simple.h`) |
| Time base | Arduino `millis()` | 1 ms SysTick interrupt (`src/K8Time.c`) |
| Persistence | `EEPROM` (emulated in flash) | last 320 bytes of the 16 kB flash |
| Diagnostics | `Serial` @ 115200 | `printf` over hardware UART on PD5 @ 115200 |

**Why `ch32v003fun` and not Arduino?** The Community `platform-ch32v` platform
does offer `framework = arduino` for the CH32V003 (via *arduino-wch32v003*),
but that core is deliberately minimal: no SPI, no EEPROM, `micros()` is
untested and there is no `attachInterrupt()`. With 16 kB flash / 2 kB RAM and
hard real-time requirements on both the IR receiver and the WS2812 waveform,
full register access is worth far more than the Arduino API.

**Why not FastLED?** FastLED has no RISC-V / CH32 backend, and its
interrupt-blocking refresh model fights an interrupt-driven IR receiver. The
bit-bang driver used here is the one shipped with `ch32v003fun`, which is known
good on this exact chip.

**Why not IRremote?** IRremote 4.x has no CH32V003 port either. However the K8
remote only ever needs the NEC **command byte**, so a purpose-built decoder is
small, deterministic and easier to reason about than a generic library.

---

## Hardware and wiring

Board: **CH32V003F4P6-EVT-R0** (TSSOP20). The two functional pins are ordinary
GPIOs and are configurable (see [Configuration](#configuration)).

| Signal | Default pin | Notes |
|--------|-------------|-------|
| IR receiver `OUT`  | `PC1` | 38 kHz demodulator (VS1838B / TSOP4838). `VCC` → 3V3, `GND` → GND. Uses EXTI line 1. |
| WS2812 strip `DIN` | `PC0` | Data in. `5V` → 5V, `GND` → GND. |
| Diagnostics `TX`   | `PD5` | USART1 TX, 115200 8N1 (optional; also the ch32fun "UART printf" pin). |

```
        CH32V003F4P6                     VS1838B / TSOP4838
      +--------------+                     +-----------+
      |           PC1|<------ OUT ---------|           |
      |          3V3 |--------------------| VCC       |
      |           GND|--------------------| GND       |
      |              |                     +-----------+
      |              |
      |           PC0|------ DIN ----------------------> WS2812 strip (20 LEDs)
      |              |                                     5V ---- 5V
      |           PD5|------ TX ----------------------> (optional USB-UART RX)
      |           GND|-----------------------------------> GND (common)
      +--------------+
```

Constraints / gotchas:

* The IR pin **must be a pin 0…7** — the CH32V003 only has `EXTI7_0`, i.e.
  eight EXTI lines mapped to `Px0…Px7`.
* Avoid `PD1` (SWIO / programming pin) and `PD5`/`PD6` (the diagnostic UART)
  for the IR/LED functions.
* The IR module drives its output push-pull/open-collector with its own
  pull-up, so `PC1` is configured as a **floating input** (as IRremote does).
* The WS2812 `DIN` line is 3V3 logic. Most WS2812B strips accept a 3.3 V high
  level reliably; if yours does not, add a level shifter or run the strip at
  3.3 V.

> **Power.** 20 × WS2812 at full white draws ≈ 1.2 A. Runtime brightness starts
> at level 4 of 8 (121, ~50 %) to stay within what a small 5 V supply can
> deliver. Raise it only with a supply that can take the current.

### Other CH32V003 packages (SOP-8 / CH32V003J4M6)

**Memory is identical** across the whole CH32V003 family - every variant has
**16 kB flash / 2 kB SRAM** (the PlatformIO board file for the J4M6 declares the
same limits as the F4P6).  At the current sizes (**6076 B flash / 37 %,
1024 B RAM / 50 %**) there is plenty of room on either part, so *nothing* needs
trimming to move to the 8-pin package.

Only the **pins** change.  The SOP-8 (CH32V003J4M6) brings out six pads
carrying nine GPIO, and **PC0 does not exist on it**:

| Pad | Pins | Notes |
|-----|------|-------|
| 1 | `PD6` \| `PA1` | PD6 = USART1 RX; PA1 = OSCI / T1CH2 - use only one |
| 2 | `VSS` | GND |
| 3 | `PA2` | GPIO / ADC / T1CH2N |
| 4 | `VDD` | 3.3 V or 5 V |
| 5 | `PC1` | GPIO / I2C SDA - **IR receive (EXTI line 1)** |
| 6 | `PC2` | GPIO / I2C SCL - **WS2812 data out** |
| 7 | `PC4` | GPIO / ADC / T1CH4 |
| 8 | `PD4` \| `PD5` \| `PD1` | PD5 = USART1 TX; **PD1 = SWIO (programming)** - all three share one pad |

`include/K8Config.h` picks the pins automatically from the `-DCH32V003J4` flag
that the SOP-8 board definition supplies: the IR input stays on **PC1** and the
WS2812 data pin moves from **PC0** to **PC2**.  So you only change the
environment:

```bash
pio run -e ch32v003j4m6 -t upload            # SOP-8 build
pio run -e ch32v003j4m6 -t sdi_printf_monitor
```

SOP-8 gotchas:

* **There is no SPI** in this package (WCH routes out USART, I2C, ADC and PWM
  only).  Irrelevant here - the WS2812 output is bit-banged, not SPI/DMA.
* `env:ch32v003j4m6` uses **SDI printf**, not the UART: on the SOP-8 the UART TX
  (`PD5`) shares its pad with `PD1`/SWIO - the programming line - so driving it
  would fight the WCH-Link.
* Pads 1 and 8 carry several GPIO each, and pad 8 is the SWIO pad, so leave
  `PD1`/`PD4`/`PD5` (pad 8) and `PA1` (pad 1) alone if you want to keep
  re-flashing easily.
* No crystal is needed (the port runs from the internal HSI + PLL), so `PA1` /
  `PA2` are usable as ordinary GPIO too.

---

## Toolchain setup

You need PlatformIO Core (CLI) or the VSCode PlatformIO extension. The CH32V
platform is *not* built in — install it once (this also fetches the
`framework-ch32v003fun` package and the RISC-V toolchain on first build):

```bash
pio pkg install -g -p https://github.com/Community-PIO-CH32V/platform-ch32v.git
```

### Linux udev rules (required for flashing)

Flashing uses a **WCH-Link(E)** probe over the SWIO pin. The probe's USB
interface must be writable by your user, otherwise OpenOCD stops with
`Error: libusb_open() failed with LIBUSB_ERROR_ACCESS` before it ever sees the
target.

**Quickest fix — world-writable WCH nodes, no re-login needed:**

```
# /etc/udev/rules.d/60-wch-link.rules
SUBSYSTEM=="usb", ATTR{idVendor}=="1a86", ATTR{idProduct}=="8010", MODE="0666"
SUBSYSTEM=="usb", ATTR{idVendor}=="1a86", ATTR{idProduct}=="8012", MODE="0666"
SUBSYSTEM=="usb", ATTR{idVendor}=="4348", ATTR{idProduct}=="55e0", MODE="0666"
```

```bash
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=usb
```

**Group-based alternative** (append to `/etc/udev/rules.d/99-platformio-udev.rules`
and then **log out / back in** so the new group membership applies):

```
SUBSYSTEM=="usb|tty", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="8010", GROUP:="plugdev"
SUBSYSTEM=="usb|tty", ATTRS{idVendor}=="4348", ATTRS{idProduct}=="55e0", GROUP:="plugdev"
SUBSYSTEM=="usb|tty", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="8012", GROUP:="plugdev"
```

```bash
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG plugdev "$USER"      # log out / back in
```

> The bundled OpenOCD requires the WCH-Link(E) probe firmware to be recent
> (≥ 2.10 / 2.11). If flashing fails with `error writing to flash`, update the
> probe firmware with WCH-LinkUtility (Windows) or MounRiver Studio.

---

## Build, flash and monitor

```bash
pio run -e ch32v003f4p6                  # compile
pio run -e ch32v003f4p6 -t upload        # flash over WCH-LinkE (SWIO)
pio device monitor                       # 115200 8N1 serial diagnostics
pio run -e ch32v003f4p6 -t clean         # remove build artefacts
```

Expected build tail:

```
RAM:   [====      ]  42.0% (used 860 bytes from 2048 bytes)
Flash: [====      ]  36.0% (used 5900 bytes from 16384 bytes)
========================= [SUCCESS] =========================
```

The compiled artefacts live in `.pio/build/ch32v003f4p6/`:
`firmware.elf` (ELF), `firmware.bin` (raw image for the probe/wchisp),
`firmware.map`/`firmware.lst` (symbol map and disassembly).

`upload_protocol = wch-link` is set in `platformio.ini`. There is no
bootloader, so the probe (or `wchisp` over USB-ISP on the right part) is
required.

> **Serial monitor.** Diagnostics are off by default on the SWIO wire (SDI
> printf) rather than on `PD5`.  See
> [Getting serial output](#getting-serial-output) for both routes and the exact
> wiring.

---

## Getting serial output

The firmware prints a short boot banner and one line per accepted IR command.
There is no USB on the CH32V003, so the diagnostics come out of one of two
places.  Both are supported by the same source — only the `printf` transport
differs — so pick whichever suits your wiring.

### Option A — the WCH-Link's own UART bridge (recommended, most robust)

The WCH-Link(E) contains a USB↔UART bridge: alongside its vendor-specific debug
interface it enumerates as a **CDC-ACM serial port** (`/dev/ttyACM0` on Linux).
That bridge is entirely separate from the SWIO programming link, so it is not
affected by debug-probe hiccups.

Wiring (three wires):

| Target | Connect to | Note |
|--------|-----------|------|
| `PD5` (USART1 **TX**) | bridge **RX** | this is the data direction that matters |
| `PD6` (USART1 RX, optional) | bridge **TX** | only if you ever send data *to* the target |
| `GND` | `GND` | always common |

Then build the UART variant and monitor it:

```bash
pio run -e ch32v003f4p6 -t upload        # default build = UART printf
pio device monitor                       # 115200 8N1 on /dev/ttyACM0
```

On the CH32V003 the hardware UART is USART1 = **`PD5` (TX) / `PD6` (RX)**, so a
board pin labelled `TX`/`RX` is almost certainly this pair.  If PlatformIO picks
the wrong port, add `monitor_port = /dev/ttyACM0` to the environment.

This is the **default** build (`env:ch32v003f4p6`), i.e. `include/funconfig.h`
has `FUNCONF_USE_UARTPRINTF 1` / `FUNCONF_USE_DEBUGPRINTF 0`.

### Option B — SDI "debug printf" over the SWIO wire (no extra wiring)

The `env:ch32v003f4p6_sdi` build sends `printf` over the single-wire SDI debug
interface — the *same* wire the programmer already uses.  Nothing extra needs
connecting:

```bash
pio run -e ch32v003f4p6_sdi -t upload
pio run -e ch32v003f4p6_sdi -t sdi_printf_monitor
```

It differs from the default build only by:

```ini
-D FUNCONF_USE_DEBUGPRINTF=1
-D FUNCONF_USE_UARTPRINTF=0
```

That runs ch32v003fun's `minichlink -T`, which reboots the target, so you see:

```
StickMan K8 Compatible (CH32V003) - starting
[IR] receiver started on PC1 (EXTI1), TIM2 @1MHz
[REC] loaded 0 events
Ready
```

Caveats:

* Minichlink's terminal **holds the probe** and reboots the target on attach, so
  you cannot flash at the same time.  Ctrl-C to exit.
* Its reboot handshake is less forgiving than OpenOCD's; with long or makeshift
  SWIO wiring it can stall right after `Interface Setup`.  If that happens,
  Ctrl-C and retry, or unplug/replug the probe, and check the SWIO/GND wiring
  (OpenOCD itself runs the SWIO clock at a tolerant 6 MHz and is reliable).
* Output only appears when the target prints something (at boot, or on an IR
  command), so a silent terminal is normal once it says `Ready`.

### Which WCH-Link wire is which?

For the CH32V003 the debug interface is **single-wire SDI**, so only three pins
are needed:

| WCH-Link pin | Needed? | Connects to |
|--------------|---------|-------------|
| `SWDIO` (SDIO/DIO) | **yes** | target `PD1` (SWIO) |
| `GND` | **yes** | target `GND` |
| `3V3` | only if the board is not self-powered | target 3V3 |
| `SWCLK` / `TCK` | **no** | *leave unconnected* — SWCLK is the two-wire SWD (ARM) clock and is unused in RISC-V SDI mode |
| `TX` / `RX` | only for Option A | target `PD6` / `PD5` |

So an unconnected `SWC/TCK` wire is expected and correct — it is not a fault and
not why anything fails.

---

## Configuration

Everything is compile-time; adjust in `platformio.ini` (`build_flags`) or in
`include/K8Config.h`.  Two ready-made environments are provided:

| Environment | `printf` transport | Watch it with |
|-------------|--------------------|----------------|
| `env:ch32v003f4p6` (default) | hardware UART, `PD5` @115200 | `pio device monitor` |
| `env:ch32v003f4p6_sdi` | SDI debug printf (SWIO wire) | `pio run -e ch32v003f4p6_sdi -t sdi_printf_monitor` |
| `env:ch32v003j4m6` | SDI debug printf (SWIO wire) | SOP-8 `CH32V003J4M6`; `LED_DATA_PIN` auto-moves to `PC2` |

The defaults:

```ini
-D NUM_LEDS=20          ; LEDs on the strip (frame buffer = 3 x NUM_LEDS bytes)
-D K8_BRIGHTNESS_DEFAULT=121 ; initial brightness (runtime steps 8 levels)
-D ENABLE_RECORDING=1   ; On/Off record+playback (uses the top of the flash)
-D SERIAL_DEBUG=1       ; verbose diagnostics @115200 on PD5
```

| Macro (in `include/K8Config.h`) | Default | Meaning |
|---------------------------------|---------|---------|
| `NUM_LEDS` | 20 | number of WS2812 pixels |
| `K8_BRIGHTNESS_DEFAULT` | 121 | initial master brightness; runtime steps 8 levels (a per-frame integer scale, not PWM) |
| `K8_LED_REFRESH_MS` | 100 | re-send the frame this often even if unchanged; `0` = only on change (original behaviour) |
| `ENABLE_RECORDING` | 1 | enable On/Off record & playback |
| `SERIAL_DEBUG` | 1 | enable `printf` diagnostics |
| `IR_RECEIVE_PIN` | `PC1` | IR demodulator data pin (must be `Px0…Px7`) |
| `IR_EXTI_LINE` / `IR_PORT_SOURCE` | 1 / 2 | EXTI line and AFIO port select (GPIOC) — keep in sync with the pin |
| `LED_DATA_PIN` | `PC0` | WS2812 data pin |
| `LED_DATA_PORT` / `LED_DATA_PIN_NUM` | `GPIOC` / 0 | port + index used by the bit-bang driver |

`ENABLE_RECORDING=0` removes both the flash-write code and the recording RAM
buffer. `SERIAL_DEBUG=0` removes the `printf` diagnostics (and the UART code
path is still initialised by ch32fun, so the flash saving is modest).

---

## K8 remote signal → pattern map

The K8 remote uses **NEC**. The firmware matches on the NEC **command byte**
only (the Attiny firmware ignores the address), so these are exactly the
values in `ReceiveIRLRemoteForAttiny.ino` (branch `master`).

| Button | Command | Pattern |
|--------|---------|---------|
| Red | `0x08` | solid red |
| Green | `0x09` | solid green |
| Blue | `0x0A` | solid blue |
| Yellow | `0x0B` | solid yellow |
| Magenta | `0x0C` | solid magenta |
| Cyan | `0x0D` | solid cyan |
| White | `0x0E` | solid white |
| Fade | `0x0F` | hue fade |
| RGBStrobe | `0x14` | red → green → blue strobe |
| Strobeplus | `0x15` | three-way strobe; pair cycles each press (R-B, B-G, G-R, C-M, M-Y, Y-C) |
| Rainbow | `0x16` | red, green, blue, cyan, yellow, magenta cycle |
| Halfstrobe | `0x17` | blue - red strobe |
| GRStrobe | `0x18` | green - red strobe |
| BGStrobe | `0x19` | blue - green strobe |
| Demo | `0x1A` | slow colour cycle |
| Next | `0x04` | speed ++ while animating, otherwise brightness ++ |
| Previous | `0x05` | speed −− while animating, otherwise brightness −− |
| On | `0x06` | start recording a sequence |
| Off | `0x07` | stop recording, then start playback immediately |
| Extra1 | `0x1B` | toggle 'flashy' strobe of the current solid colour |
| Extra2 | `0x11` | cyan - magenta strobe |
| Extra3 | `0x10` | magenta - yellow strobe |
| Extra4 | `0x12` | yellow - cyan strobe |
| Extra5 | `0x13` | off |

Startup colour is **blue**, matching `Blue()` in the Attiny `setup()`.
The default strobe interval is 125 ms, start-up modes are blue/solid.

### Chinese 24-key remote

Both remotes work at the same time.  The K8 remote uses NEC address byte
`0xFF`; the Chinese 24-key controller uses `0xEF`.  The decoder dispatches on
`(address, command)`, so the overlapping command bytes cannot collide.

| Key | Command | Action |
|-----|---------|--------|
| ON | `0x03` | start recording |
| OFF | `0x02` | stop recording / start playback |
| BRT+ | `0x00` | speed ++ while animating, otherwise brightness ++ |
| BRT− | `0x01` | speed −− while animating, otherwise brightness −− |
| R / G / B / W | `0x04` / `0x05` / `0x06` / `0x07` | solid colours |
| FLASH | `0x0B` | toggle flashing of the current solid colour |
| STROBE | `0x0F` | three-way strobe (same as K8 Strobe+) |
| FADE | `0x13` | hue fade |
| SMOOTH | `0x17` | LEDs off |

| # | Swatch | Command | Action |
|---|--------|---------|--------|
| 1 |  | `0x08` | RGB strobe |
| 2 |  | `0x09` | rainbow |
| 3 |  | `0x0A` | half strobe (blue/red) |
| 4 |  | `0x0C` | BG strobe |
| 5 |  | `0x0D` | GR strobe |
| 6 |  | `0x0E` | demo |
| 7 |  | `0x10` | cyan − magenta strobe |
| 8 |  | `0x11` | magenta − yellow strobe |
| 9 |  | `0x12` | yellow − cyan strobe |
| 10 |  | `0x14` | solid yellow |
| 11 |  | `0x15` | solid cyan |
| 12 |  | `0x16` | solid magenta |

Brightness has 8 runtime levels (`20, 54, 87, 121, 154, 188, 221, 255`),
starting at level 4 (121).

---

## How the two custom drivers work

### IR receive — `src/K8Remote.c`

* **TIM2** runs free at **1 MHz** (`PSC = 47`, `48 MHz / 48 = 1 MHz`), so
  `TIM2->CNT` is a microsecond counter. It is 16-bit and wraps every 65.5 ms;
  deltas are computed with wrapping `uint16_t` arithmetic, which is fine
  because every NEC period is < 14 ms.
* The demodulator output is routed to **EXTI line 1 (PC1)** on **falling
  edge**. On the receiver output a *mark* (38 kHz burst) is LOW, so a falling
  edge is the start of a mark; the time between two falling edges is one whole
  (mark + space) NEC period:

  | Measured period | Meaning |
  |-----------------|---------|
  | ≥ 12.5 ms | leader (~13.5 ms) → start a new frame |
  | 10.0 – 12.5 ms | repeat frame (~11.25 ms) → ignored |
  | 0.6 – 1.5 ms | data **0** (~1.12 ms) |
  | 1.5 – 2.9 ms | data **1** (~2.25 ms) |
  | < 0.6 ms | spurious edge / demodulator ringing → ignored, bit alignment kept |
  | anything else | a mark was lost → drop the frame |

  Ignoring short spurious periods (rather than aborting) is what makes the
  decoder survive the ringing and noise of a breadboarded IR module.

* Bits arrive **LSB first**, and the NEC byte order is
  **`address, ~address, command, ~command`**.  Accumulating received bit *k*
  into bit *k* of `irData` therefore puts the fields at:

  | `irData` bits | field | extraction |
  |---------------|-------|------------|
  | 0 – 7 | address | `irData & 0xFF` |
  | 8 – 15 | ~address | `(irData >> 8) & 0xFF` |
  | **16 – 23** | **command** (the K8 signal) | `(irData >> 16) & 0xFF` |
  | 24 – 31 | ~command | `(irData >> 24) & 0xFF` |

  > **This is the one non-obvious trap in the whole port.**  Reading the
  > command as `(irData >> 8)` silently returns **`~address`**, which for the
  > K8 remote is a constant **`0xFF`** — a value that matches no table entry,
  > so the decoder "works" (frames complete) but *nothing ever happens*.
  > `k8IrLastCmd` showing `0xFF` is the signature of this mistake.

* Command `0x00` (the remote's "in between" code) is ignored, exactly as in
  the Attiny firmware.
* The `~command` byte is checked as a sanity check and counted in
  `k8IrBadCompl` (frames are still accepted — the Attiny firmware also only
  ever looked at the command byte).
* The ISR is small: read the timer, classify the period, clear the EXTI flag.
* Raw measurements are kept in RAM so a probe can read them — see
  [Debugging the IR receiver](#debugging-the-ir-receiver-no-serial-needed).

### Debugging the IR receiver (no serial needed)

Because the diagnostic UART/SDI may not be wired up, `src/K8Remote.c` keeps its
raw measurements in RAM, readable with the debug probe (`OpenOCD mdw`) with no
firmware changes and no extra hardware:

| Symbol | Meaning |
|--------|---------|
| `k8Tim2CalCounts`, `k8Tim2CalMs`, `k8Tim2PerMs` | TIM2 tick-rate self-test run at boot — **must read ~1000 ticks/ms**; anything in the tens of thousands means the prescaler didn't take effect and every window above is wrong |
| `k8IrEdges` | falling edges seen (should increment on every remote key press) |
| `k8IrFrames` | complete 32-bit frames decoded |
| `k8FramesSent` | WS2812 frames pushed to the strip (proves whether the code is re-driving it) |
| `k8IrLastCmd` | command byte of the last frame (should be a K8 key, e.g. `0x08` = red; **`0xFF` = wrong byte extracted**) |
| `k8IrBadCompl` | frames whose `~command` did not match |
| `k8IrLastDt`, `k8IrDtLog[64]`, `k8IrDtIdx` | last / ring buffer of raw periods in µs |

```bash
# symbol addresses, then read them over the probe
riscv-wch-elf-nm .pio/build/ch32v003f4p6/firmware.elf | grep -E 'k8Ir|k8Tim2'
openocd -s ~/.platformio/packages/tool-openocd-riscv-wch/bin \
  -c "gdb_port disabled; tcl_port disabled; telnet_port disabled" \
  -f wch-riscv.cfg -c "init" -c "halt" -c "mdw 0x2000032c 32" -c "shutdown"
```

A healthy `k8IrDtLog` for a single RED press looks like:

```
13505,                                   # leader  (13.5 ms)
1081,1132,1134,1104,1134,1131,1108,1134, # 8 x '0' -> address  = 0x00
2260,2265,2239,2238,2264,2239,2238,2264, # 8 x '1' -> ~address = 0xFF
1081,1133,1134,2262,1107,1107,1132,1132, # command   = 0x08 (LSB first)
2263,2237,2264,1081,2289,2238,2238,2264, # ~command  = 0xF7
...
11243                                    # repeat frame (11.25 ms)
```

That is exactly how the byte-order bug above was found: the timings were
textbook-correct, but `k8IrLastCmd` was pinned at `0xFF` (= `~address`).

### WS2812 output — `src/K8Colours.c` + `include/ws2812b_simple.h`

* `k8ShowColour()` keeps a 60-byte (`3 × NUM_LEDS`) **GRB** frame buffer, fills
  it with the requested colour scaled by the runtime brightness (`k8Brightness`), and hands it to the
  bit-bang driver.
* The driver produces the WS2812 waveform by cycle-counting `SysTick`; that is
  why `FUNCONF_SYSTICK_USE_HCLK = 1` in `include/funconfig.h` (the driver
  `#error`s otherwise).
* Interrupts are held off for the whole (sub-millisecond) frame transfer so the
  IR interrupt can never stretch a WS2812 bit. The driver's own per-bit IRQ
  poking is disabled with `WS2812BSIMPLE_NO_IRQ_TWEAKING`, and the port defines
  its own single `__disable_irq()`/`__enable_irq()` window instead.
* Like the original FastLED code, the strip is only re-latched **when the colour
  actually changes** — unless `K8_LED_REFRESH_MS` is non-zero (default 100 ms),
  in which case an unchanged frame is re-sent periodically so that a glitch
  which corrupted the strip self-corrects instead of persisting.  Set
  `-D K8_LED_REFRESH_MS=0` for the original behaviour.

#### Why the strip cannot "pulse" from this firmware

There is no software PWM and no brightness ramping anywhere in the port:

* brightness is a per-frame integer scale (`k8Brightness` → `K8_SCALE`), baked
  into the bytes of the single frame that gets transmitted;
* for a solid colour `k8ShowColour()` caches the colour, so the strip is
  programmed **once** (`k8FramesSent` counts the frames actually pushed out);
* nothing periodic touches the LEDs: a WS2812 holds its latched value until it
  is sent a new frame.

So a *periodically changing* brightness means either the strip is being sent
different data, or it is **mis-latching** what it is sent.  The diagnostic
counters make that easy to rule out — with a solid colour, `inSignal`,
`solidColour`, `lastC1` and the `frame[]` buffer all stay constant, `flashy` and
`flashThreeWay` are `0`, and `k8FramesSent` only rises at the refresh rate.

If the pulsing tracks how much current the colour draws (**cyan/magenta = 2
channels are worst, then red/green/blue = 1 channel**), the cause is almost
certainly the **5 V supply sagging**, not the firmware:

* add a **470–1000 µF low-ESR capacitor** across the strip's 5 V/GND near the
  first LED;
* use a supply that can actually deliver the current — 20 × WS2812 at 50 %
  white is ~600 mA, and a USB port's current limit is often the whole problem;
* inject 5 V at **both ends** of longer strips;
* lower the starting brightness (e.g. `-D K8_BRIGHTNESS_DEFAULT=32`) and see if the pulsing
  stops — that is the decisive test;
* watch the **data level** too: the MCU drives 3.3 V into a strip running at
  5 V (VIH ≈ 3.5 V, i.e. out of spec), so a level shifter (74AHCT125) or running
  the strip at ~4.5 V makes it reliable.  `K8_LED_REFRESH_MS` (default 100 ms)
  re-sends the frame so any single mis-latch self-corrects within 100 ms.

---

## Recording and playback (flash)

Pressing **On** starts recording. The pattern currently on screen is stored as
the first event at `t = 0`, so playback starts with exactly what you were
looking at. Each subsequent colour/effect button is stored with its timestamp,
signal and flashing state (up to 50 events).

Pressing **Off** stops recording, saves the sequence and immediately starts
playback from that `t = 0` seed — the LEDs are not blanked first. Any new
button press during playback stops it.

> **SysTick note.** The 1 ms time base must re-arm relative to `SysTick->CNT`,
> not by adding to the previous compare value. WS2812 frames and the flash
> write disable interrupts for longer than 1 ms; with the old `CMP += 1 ms`
> the compare could fall behind the counter, freezing `millis()` until the
> 32-bit counter wrapped (~89 s). That made every recorded timestamp `0` and
> playback appeared to do nothing. Fixed in `src/K8Time.c`.

The CH32V003 has **no EEPROM**, so the sequence is stored in the **top 320
bytes of the flash**:

```
0x08003EC0  count (1 byte)
0x08003EC1  event 0 : t[4] sig[1] flash[1]      (6 bytes, little-endian t)
0x08003EC7  event 1 : ...
   ...       up to 50 events  -> ends at 0x08003FED
```

* `K8_FLASH_REC_ADDR` / `MAX_REC_EVENTS` live in `src/main.c`.
* Programming uses the CH32V003 flash controller directly (unlock `KEYR` +
  `MODEKEYR`, 64-byte page erase `CR_PAGE_ER`, 64-byte page program
  `CR_PAGE_PG` + buffer load), following ch32v003fun's `flashtest` example.
* Interrupts are masked across the erase/program, and the sequence is written
  **once when recording stops** (not per button press) to limit flash wear.
* **The application image must stay below `0x08003EC0`.** The current build
  ends at `0x0800170C`, so there is ~12 kB of headroom. If you ever add enough
  code to cross `0x08003EC0`, move `K8_FLASH_REC_ADDR` or reduce
  `MAX_REC_EVENTS`.
* Blank/never-programmed flash reads `0xFF`, which the loader rejects as an
  invalid count, so a fresh chip boots with no recording.
* Disable the whole feature with `-D ENABLE_RECORDING=0`.

---

## Memory budget

| Region | Used | Total |
|--------|------|-------|
| Flash | 6076 B (37 %) | 16384 B |
| RAM | 1024 B (50 %) | 2048 B |

The RAM figure includes the frame buffer (60 B), the recording events array
(50 × 8 B = 400 B), the flash staging blob (301 B) and the IR diagnostics
(~150 B: the 64-entry period ring buffer plus the counters). Drop the ring
buffer if you need the space back once the IR path is known good. If you
snapshot every build, `pio run -t size` or the PlatformIO Home *Project
Inspect* view gives a breakdown.

---

## Source layout

```
platformio.ini            build configuration (env:ch32v003f4p6)
include/
  funconfig.h             ch32v003fun config (SysTick @ HCLK, UART printf)
  K8Config.h              pins, NUM_LEDS, brightness, debug macros
  K8Time.h                millisecond time base API
  K8Remote.h              K8 signal constants + IR receiver API
  K8Colours.h             K8 colour/pattern table + renderer API
  ws2812b_simple.h        vendored bit-bang WS2812 driver (ch32v003fun)
src/
  K8Time.c                1 ms SysTick interrupt -> millis()
  K8Remote.c              EXTI + TIM2 NEC decoder
  K8Colours.c             colour table, patterns, WS2812 rendering
  main.c                  entry point, controller state machine, flash recording
notes.txt                 original porting notes (input to this work)
```

`include/ws2812b_simple.h` is vendored **verbatim** from
`Community-PIO-CH32V/ch32v003fun` (`extralibs/ws2812b_simple.h`, MIT/BSD), so
the project does not depend on an external library path for the LED driver.

---

## Testing checklist

Hardware bring-up, in order:

1. **Blink / serial.** Flash and open `pio device monitor` @115200. You should
   see:
   ```
   StickMan K8 Compatible (CH32V003) - starting
   [IR] receiver started on PC1 (EXTI1), TIM2 @1MHz
   [REC] loaded 0 events
   Ready
   ```
   and the strip should light solid **blue**.
2. **IR receive.** Point the K8 remote at the receiver and press a colour key.
   Each accepted frame prints `[IR] cmd=0x0A (blue)` etc. If nothing prints,
   see [Troubleshooting](#troubleshooting).
   With the Chinese 24-key remote the line is `[IR] CN cmd=0x04 -> red`; its
   swatch 1 prints `[IR] CN cmd=0x08 -> rgbstrobe`.
3. **Colours.** Red / green / blue / yellow / magenta / cyan / white should be
   solid and correct (if red and green look swapped, your strip is RGBW-order —
   see [Tuning knobs](#tuning-knobs)).
4. **Effects.** Fade, RGBStrobe, Rainbow, Halfstrobe, GRStrobe, BGStrobe, Demo,
   Strobeplus (pair cycles on every press), Extra1 (flashy toggle), Extra2/3/4.
5. **Speed / brightness.** With an animation active, Next/Previous change the
   interval — `[SPEED] interval=…` steps by 20 ms between 5 and 500 ms. On a
   solid colour they step brightness instead — `[BRI] level=… value=…`.
6. **Recording.** Press On (serial shows `[REC] start, seed=…`), press a few
   colours with pauses, press Off. Playback starts immediately with the seed
   pattern and follows the recorded timing. Power-cycle and press Off again to
   confirm it was persisted in flash.
7. **Robustness.** Hold a button down (NEC repeats) — you should get exactly
   one action, not a stream of repeats.

---

## Troubleshooting

| Symptom | Likely cause / fix |
|---------|--------------------|
| Strip shows nothing / random flicker | Wrong `LED_DATA_PIN`, no common ground, or a 5 V data level needed. Check `LED_DATA_PORT`/`LED_DATA_PIN_NUM`. |
| LEDs go brighter/dimmer **periodically** (slow, ~1 Hz or slower) | Not a firmware PWM or brightness-limit problem — see [Why the strip cannot "pulse" from this firmware](#why-the-strip-cannot-pulse-from-this-firmware). The severity order (cyan/magenta worst, then R/G/B) follows *current draw*. **Confirmed on hardware:** a 470–1000 µF bulk capacitor across the strip's 5 V/GND fixed it outright — it is 5 V supply sag. Use a supply with headroom, inject at both ends, and confirm with `-D K8_BRIGHTNESS_DEFAULT=32`. |
| Occasional wrong colours / glitches that persist | The strip latched corrupted data (noise, supply dip, marginal data level). `K8_LED_REFRESH_MS` (default 100 ms) re-sends the frame so it self-corrects; set `0` to disable. |
| Colours wrong (R/G swapped) | Strip is RGB instead of GRB. Change the byte order in `k8ShowColour()` (`src/K8Colours.c`). |
| Strip dim or jittery | Power supply sag — lower the brightness level, add a bulk capacitor, inject 5 V near the strip. |
| No `[IR]` prints | Wrong IR pin/EXTI line, missing pull-up on a bare photodiode, or the demodulator is not 38 kHz. Verify `IR_RECEIVE_PIN` is `Px0…Px7` and matches `IR_EXTI_LINE`. |
| IR frames decode but the strip never changes | The command byte is being read from the wrong bit position — read `k8IrLastCmd`: `0xFF` means you are extracting `~address` instead of `command` (`>> 16`, not `>> 8`). |
| IR works but buttons map wrong | The K8 remote's NEC command byte differs from the table — check the `[IR] cmd=0x..` print and adjust `K8Remote.h` / the table in `K8Colours.c`. |
| Every button fires twice | Repeat frames are being accepted — the 10.0–12.5 ms reject window in `EXTI7_0_IRQHandler()` needs widening/narrowing. |
| Serial is garbage or empty | `monitor_speed` must be 115200; empty means the build is using SDI printf (see [Getting serial output](#getting-serial-output)) or `PD5`/`PD6` are not wired. |
| `sdi_printf_monitor` stalls after `Interface Setup` | minichlink's target-reboot handshake is finicky on some WCH-Link/SWIO setups — Ctrl-C and retry, power-cycle the probe, or just use the UART route (Option A). |
| Flash error `error writing to flash` | WCH-Link(E) firmware too old — update it (WCH-LinkUtility / MounRiver). |
| Link error about `0x08003EC0` / flash overflow | Code has grown past the recording region — see [Recording](#recording-and-playback-flash). |
| Record then Off does nothing / all timestamps zero | `millis()` froze from the SysTick re-arm bug — fixed in `src/K8Time.c`. Re-record after flashing; old flash recordings with all-zero timestamps will still replay instantly. |

---

## Hardware field notes

Observations confirmed on real hardware, so they don't have to be re-derived.

### LED strip slowly pulses / dims and brightens (single solid colours)

**Symptom.** With a *single, solid* colour the whole strip slowly brightened and
dimmed — roughly once a second or slower. Worst on 2-channel colours
(cyan/magenta), still visible on red/green/blue.

**Diagnosis.** Not the firmware. [There is no PWM or brightness ramp in this
port](#why-the-strip-cannot-pulse-from-this-firmware): `flashy` and
`flashThreeWay` both read `0`, the `frame[]` buffer stayed constant, and
`k8FramesSent` only rose at the refresh rate. The severity order follows
**current draw**, which is the signature of a sagging 5 V rail.

**Fix — confirmed.** A **bulk capacitor across the strip's 5 V/GND** cured it
completely. It should disappear for good once the strip is fed from a proper 5 V
supply with current headroom (and 5 V injected at both ends for longer strips)
rather than from the board / USB port.

**Take-away.** Runtime brightness (level 4 = 121, ~50 % by default) sets the *current*, so the
supply headroom needed scales with it — and with how many LEDs are lit per
colour. If you raise the brightness, re-check for sag.

### IR input picks up crosstalk (harmless)

The IR input logged ~63 000 spurious edges against 61 real frames on the
breadboarded build — almost certainly coupling from the neighbouring WS2812 data
wire (on the SOP-8, `PC1` and `PC2` are adjacent pads). It is harmless: the
receiver ignores any period < 0.6 ms, so no false frames were produced
(`k8IrBadCompl` stayed at 1). Route the LED data wire away from the IR wire, and
keep the IR module's decoupling capacitor close to it, if you want it quieter.

---

## Tuning knobs

* **WS2812 timing** — `GPIO_Speed_2MHz` in `include/ws2812b_simple.h`. If a
  particular strip is marginal, try `GPIO_Speed_10MHz`.
* **Colour order** — the GRB ordering in `k8ShowColour()`
  (`src/K8Colours.c`) for RGB / RGBW strips.
* **IR timing windows** — the period thresholds in `EXTI7_0_IRQHandler()`
  (`src/K8Remote.c`) if a different remote/demodulator is used.
* **Brightness / LED count** — runtime brightness levels in
  `src/K8Colours.c`, initial value `K8_BRIGHTNESS_DEFAULT`, and `NUM_LEDS`.
* **Recording size** — `MAX_REC_EVENTS` (and the matching reserved flash
  region).

---

## Differences from the ESP8266 version

* `ch32v003fun` instead of the Arduino core; no IRremote, no FastLED.
* Recording is stored in the top of the flash rather than EEPROM; still capped
  at 50 events and written once when recording stops. Recordings are seeded
  with the current pattern at `t = 0` and playback starts without blanking.
* Also supports the Chinese 24-key remote (address byte `0xEF`) alongside the
  K8 remote (`0xFF`), with runtime 8-level brightness.
* `Serial`/`F()` are replaced by `printf` over the hardware UART (PD5).
* A 1 ms SysTick interrupt provides `millis()`.
* Everything else — the signal map, patterns, strobe timings and start-up
  colour — was kept byte-for-byte compatible with the original so the
  equipment behaves the same.

---

## References

* Original Attiny K8 firmware: `ReceiveIRLRemoteForAttiny`
  (`tomjuggler/K8_Alternative_Firmware`, branch `master`).
* ESP8266 source project: `../PlatformIO/Projects/StickMan_K8_Compatible`.
* `ch32v003fun` / `ch32fun` by CNLohr: <https://github.com/cnlohr/ch32fun>
* PlatformIO CH32V platform: <https://github.com/Community-PIO-CH32V/platform-ch32v>
* PlatformIO CH32V docs: <https://pio-ch32v.readthedocs.io/>
* CH32V003 product page / reference manual: <https://www.wch-ic.com/products/CH32V003.html>
* IRremote 4.x (protocol reference): <https://github.com/Arduino-IRremote/Arduino-IRremote>
* FastLED (original LED library): <https://fastled.io>
