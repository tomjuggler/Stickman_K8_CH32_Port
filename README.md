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
6. [Configuration](#configuration)
7. [K8 remote signal → pattern map](#k8-remote-signal--pattern-map)
8. [How the two custom drivers work](#how-the-two-custom-drivers-work)
9. [Recording and playback (flash)](#recording-and-playback-flash)
10. [Memory budget](#memory-budget)
11. [Source layout](#source-layout)
12. [Testing checklist](#testing-checklist)
13. [Troubleshooting](#troubleshooting)
14. [Tuning knobs](#tuning-knobs)
15. [Differences from the ESP8266 version](#differences-from-the-esp8266-version)
16. [References](#references)

---

## Status

* **Code complete, compiles cleanly** (`pio run -e ch32v003f4p6`, no warnings).
* Memory: **flash ≈ 5.9 kB / 16 kB (36 %)**, **RAM ≈ 860 B / 2 kB (42 %)**.
* **Flashed and running.** Programmed over a WCH-LinkE (OpenOCD reported
  `WCH-LinkE mode:RV version 2.10`, `** Verified OK **`), and the core was
  observed executing the `main()` loop (`pc` sampling landed inside `main`, not
  in a fault handler).
* **Not yet bench-tested on hardware.** LED/IR behaviour still needs a visual
  check — see [Testing checklist](#testing-checklist). (The serial monitor only
  works if `PD5` is wired to a USB-UART / the WCH-Link's UART RX.)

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

> **Power.** 20 × WS2812 at full white draws ≈ 1.2 A. `LED_BRIGHTNESS` defaults
> to 128 (50 %) to stay within what a small 5 V supply can deliver. Raise it
> only with a supply that can take the current.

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

> **Serial monitor.** The diagnostics UART is on `PD5`, which is *not* wired to
the WCH-Link's USB serial by default. `pio device monitor` only shows output if
you connect the target's `PD5` to a USB-UART RX (or the WCH-Link's UART RX pin).
If you see nothing, that is the reason — the firmware is still running.

---

## Configuration

Everything is compile-time; adjust in `platformio.ini` (`build_flags`) or in
`include/K8Config.h`. The defaults:

```ini
-D NUM_LEDS=20          ; LEDs on the strip (frame buffer = 3 x NUM_LEDS bytes)
-D LED_BRIGHTNESS=128   ; master brightness 0..255 (software scaled)
-D ENABLE_RECORDING=1   ; On/Off record+playback (uses the top of the flash)
-D SERIAL_DEBUG=1       ; verbose diagnostics @115200 on PD5
```

| Macro (in `include/K8Config.h`) | Default | Meaning |
|---------------------------------|---------|---------|
| `NUM_LEDS` | 20 | number of WS2812 pixels |
| `LED_BRIGHTNESS` | 128 | master brightness 0…255 |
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
| Next | `0x04` | strobe speed ++ (interval −20 ms, min 5 ms) |
| Previous | `0x05` | strobe speed −− (interval +20 ms, max 500 ms) |
| On | `0x06` | start recording a sequence |
| Off | `0x07` | stop recording / start playback, then LEDs off |
| Extra1 | `0x1B` | toggle 'flashy' strobe of the current solid colour |
| Extra2 | `0x11` | cyan - magenta strobe |
| Extra3 | `0x10` | magenta - yellow strobe |
| Extra4 | `0x12` | yellow - cyan strobe |
| Extra5 | `0x13` | off |

Startup colour is **blue**, matching `Blue()` in the Attiny `setup()`.
The default strobe interval is 125 ms, start-up modes are blue/solid.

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
  | 0.8 – 1.4 ms | data **0** (~1.12 ms) |
  | 1.7 – 2.7 ms | data **1** (~2.25 ms) |
  | anything else | framing error → drop the frame |

* Bits arrive **LSB first** (`address, ~address, command, ~command`). After 32
  bits the **command byte** is extracted (`(data >> 8) & 0xFF`) and published
  through `k8RemotePoll()`.
* Command `0x00` (the remote's "in between" code) is ignored, exactly as in
  the Attiny firmware.
* The ISR is small: read the timer, classify the period, clear the EXTI flag.

### WS2812 output — `src/K8Colours.c` + `include/ws2812b_simple.h`

* `k8ShowColour()` keeps a 60-byte (`3 × NUM_LEDS`) **GRB** frame buffer, fills
  it with the requested colour scaled by `LED_BRIGHTNESS`, and hands it to the
  bit-bang driver.
* The driver produces the WS2812 waveform by cycle-counting `SysTick`; that is
  why `FUNCONF_SYSTICK_USE_HCLK = 1` in `include/funconfig.h` (the driver
  `#error`s otherwise).
* Interrupts are held off for the whole (sub-millisecond) frame transfer so the
  IR interrupt can never stretch a WS2812 bit. The driver's own per-bit IRQ
  poking is disabled with `WS2812BSIMPLE_NO_IRQ_TWEAKING`, and the port defines
  its own single `__disable_irq()`/`__enable_irq()` window instead.
* As with the original FastLED code, the strip is only re-latched **when the
  colour actually changes**, which further shrinks the interrupt-off window.

---

## Recording and playback (flash)

Pressing **On** starts recording; each subsequent colour/effect button is
stored with its timestamp, signal and strobe state (up to 50 events). Pressing
**Off** stops recording, saves it and immediately plays the sequence back in
real time (the LEDs go dark first, as on the Attiny). Any new button press
during playback stops it.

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
| Flash | 5900 B (36 %) | 16384 B |
| RAM | 860 B (42 %) | 2048 B |

The RAM figure includes the frame buffer (60 B), the recording events array
(50 × 8 B = 400 B) and the flash staging blob (301 B). If you snapshot every
build, `pio run -t size` or the PlatformIO Home *Project Inspect* view gives a
breakdown.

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
3. **Colours.** Red / green / blue / yellow / magenta / cyan / white should be
   solid and correct (if red and green look swapped, your strip is RGBW-order —
   see [Tuning knobs](#tuning-knobs)).
4. **Effects.** Fade, RGBStrobe, Rainbow, Halfstrobe, GRStrobe, BGStrobe, Demo,
   Strobeplus (pair cycles on every press), Extra1 (flashy toggle), Extra2/3/4.
5. **Speed.** Next/Previous change the strobe interval — `[SPEED] interval=…`
   lines should step by 20 ms between 5 and 500 ms.
6. **Recording.** Press On, press a few colours with pauses, press Off. The
   sequence should replay with the same timing, then go dark. Power-cycle and
   press Off again to confirm it was persisted in flash.
7. **Robustness.** Hold a button down (NEC repeats) — you should get exactly
   one action, not a stream of repeats.

---

## Troubleshooting

| Symptom | Likely cause / fix |
|---------|--------------------|
| Strip shows nothing / random flicker | Wrong `LED_DATA_PIN`, no common ground, or a 5 V data level needed. Check `LED_DATA_PORT`/`LED_DATA_PIN_NUM`. |
| Colours wrong (R/G swapped) | Strip is RGB instead of GRB. Change the byte order in `k8ShowColour()` (`src/K8Colours.c`). |
| Strip dim or jittery | Power supply sag — lower `LED_BRIGHTNESS`, add a bulk capacitor, inject 5 V near the strip. |
| No `[IR]` prints | Wrong IR pin/EXTI line, missing pull-up on a bare photodiode, or the demodulator is not 38 kHz. Verify `IR_RECEIVE_PIN` is `Px0…Px7` and matches `IR_EXTI_LINE`. |
| IR works but buttons map wrong | The K8 remote's NEC command byte differs from the table — check the `[IR] cmd=0x..` print and adjust `K8Remote.h` / the table in `K8Colours.c`. |
| Every button fires twice | Repeat frames are being accepted — the 10.0–12.5 ms reject window in `EXTI7_0_IRQHandler()` needs widening/narrowing. |
| Serial is garbage | `monitor_speed` must be 115200 and the ch32fun UART printf pin is `PD5`. |
| Flash error `error writing to flash` | WCH-Link(E) firmware too old — update it (WCH-LinkUtility / MounRiver). |
| Link error about `0x08003EC0` / flash overflow | Code has grown past the recording region — see [Recording](#recording-and-playback-flash). |

---

## Tuning knobs

* **WS2812 timing** — `GPIO_Speed_2MHz` in `include/ws2812b_simple.h`. If a
  particular strip is marginal, try `GPIO_Speed_10MHz`.
* **Colour order** — the GRB ordering in `k8ShowColour()`
  (`src/K8Colours.c`) for RGB / RGBW strips.
* **IR timing windows** — the period thresholds in `EXTI7_0_IRQHandler()`
  (`src/K8Remote.c`) if a different remote/demodulator is used.
* **Brightness / LED count** — `LED_BRIGHTNESS`, `NUM_LEDS`.
* **Recording size** — `MAX_REC_EVENTS` (and the matching reserved flash
  region).

---

## Differences from the ESP8266 version

* `ch32v003fun` instead of the Arduino core; no IRremote, no FastLED.
* Recording is stored in the top of the flash rather than EEPROM; still capped
  at 50 events and written once when recording stops.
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
