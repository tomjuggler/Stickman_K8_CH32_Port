#ifndef K8_CONFIG_H
#define K8_CONFIG_H

/*
 * K8Config.h - shared compile-time configuration for the StickMan K8 port.
 *
 * Platform: CH32V003F4P6 (QingKe V2A RISC-V, 48 MHz, 16 kB flash, 2 kB RAM).
 * Replaces the ESP8266 "Globals.h" of the original project.
 */

#include "ch32fun.h"
#include <stdbool.h>
#include "K8Time.h"

// ---------------------------------------------------------------------------
// Compile-time configuration (override with -D flags in platformio.ini)
// ---------------------------------------------------------------------------

// Number of addressable WS2812 LEDs on the strip.
// 20 LEDs = 60 bytes of frame buffer; keep well inside the 2 kB of SRAM.
#ifndef NUM_LEDS
#define NUM_LEDS 20
#endif

// Initial master brightness 0..255 (scaled in software before the frame is
// sent).  Runtime brightness is stepped at run time by BRT+ / BRT- and by the
// K8 Next / Previous buttons (8 levels, minimum 20, default level 4 = 121).
// Override only for a fixed dimmer start, e.g. -D K8_BRIGHTNESS_DEFAULT=32.
#ifndef K8_BRIGHTNESS_DEFAULT
#define K8_BRIGHTNESS_DEFAULT 121
#endif

// Enable flash-backed record/playback for the remote On/Off buttons.
// The CH32V003 has no EEPROM, so the sequence is stored in the top of the
// 16 kB flash (see K8_FLASH_REC_ADDR in src/main.c).
#ifndef ENABLE_RECORDING
#define ENABLE_RECORDING 1
#endif

// Re-send the WS2812 frame every N milliseconds even when the colour has not
// changed.  0 = off, which matches the original FastLED behaviour: for a solid
// colour the strip is programmed once and left alone.
//
// Why you might want it on: a WS2812 keeps its latched value until it is sent a
// new frame, so any single glitch (noise on a long data wire, supply dip,
// marginal 3.3 V -> 5 V logic level) leaves the strip showing corrupted
// brightness until the next colour change.  A periodic refresh overwrites that
// within N ms.  Costs ~0.5 % CPU and a little extra activity on the data line.
#ifndef K8_LED_REFRESH_MS
#define K8_LED_REFRESH_MS 100
#endif

// Serial diagnostics (0 disables, 1 enables at 115200 on PD5).
#ifndef SERIAL_DEBUG
#define SERIAL_DEBUG 1
#endif

// ---------------------------------------------------------------------------
// Hardware pins (CH32V003F4P6).  Both are ordinary GPIOs; change them here
// (or with -D flags) to match your wiring.
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Pin selection
//
// The defaults are picked automatically for the package being built:
//
//   TSSOP20 / QFN20 (CH32V003F4P6, CH32V003F4U6) - 18 I/O.
//   SOP-8 (CH32V003J4M6) - only 6 pads carrying 9 GPIO, and PC0 does NOT
//       exist on it.  Available pads:
//           1  PD6 | PA1          5  PC1
//           3  PA2                6  PC2
//           4  VDD                7  PC4
//           2  VSS                8  PD4 | PD5 | PD1 (SWIO)
//
// The SOP-8 board definition supplies -DCH32V003J4, which switches the LED
// pin to PC2.  The IR pin (PC1 -> EXTI line 1) is available on both.
// See README "Other CH32V003 packages (SOP-8 / CH32V003J4M6)".
// ---------------------------------------------------------------------------
#if defined(CH32V003J4)
#define K8_IR_PIN_DEFAULT   PC1   // SOP-8 pad 5
#define K8_LED_PIN_DEFAULT  PC2   // SOP-8 pad 6
#else
#define K8_IR_PIN_DEFAULT   PC1
#define K8_LED_PIN_DEFAULT  PC0
#endif

// IR receiver demodulator data output (VS1838B / TSOP4838).
// Must be a pin 0..7 (the CH32V003 only has EXTI7_0), and avoid PD1 (SWIO)
// and PD5/PD6 (the diagnostic UART).
#ifndef IR_RECEIVE_PIN
#define IR_RECEIVE_PIN  K8_IR_PIN_DEFAULT
#endif
#define IR_EXTI_LINE    (IR_RECEIVE_PIN & 0xf) // derived: PC1 -> EXTI line 1
#define IR_PORT_SOURCE  2   // AFIO EXTICR port select: 0=PA, 1=PB, 2=PC, 3=PD (GPIOC)

// WS2812 strip data input (DIN), bit-banged by the ws2812b_simple driver.
#ifndef LED_DATA_PIN
#define LED_DATA_PIN  K8_LED_PIN_DEFAULT
#endif
#define LED_DATA_PORT     GPIOC
#define LED_DATA_PIN_NUM  (LED_DATA_PIN & 0xf) // pin index 0..15 for the driver

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------
#if SERIAL_DEBUG
#include <stdio.h>
#define DBG_PRINT(...)    printf(__VA_ARGS__)
#define DBG_PRINTLN(...)  printf(__VA_ARGS__ "\n")
#else
#define DBG_PRINT(...)    do {} while (0)
#define DBG_PRINTLN(...)  do {} while (0)
#endif

// Runtime master brightness (0..255).  Defined in K8Colours.c and stepped by
// the BRT+ / BRT- (and K8 Next / Previous) buttons while a steady colour is
// shown.  Default is level 4 of 8 = 121.
extern uint8_t k8Brightness;

// Scale a 0..255 channel by the current master brightness (integer, no libm).
#define K8_SCALE(x) ((uint8_t)(((uint16_t)(x) * k8Brightness) >> 8))

#endif // K8_CONFIG_H
