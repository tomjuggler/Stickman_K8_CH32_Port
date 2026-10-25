/*
 * K8Remote.c - software NEC decoder for the K8 remote (CH32V003).
 *
 * The IRremote / IRremoteESP8266 libraries used by the ESP8266 version do not
 * exist for the CH32V003, so receive is implemented directly:
 *
 *   * TIM2 runs as a free-running 1 MHz (1 tick = 1 us) counter.
 *   * The IR demodulator output is fed to an EXTI line configured for
 *     falling edges.  On the demodulator output a "mark" (the 38 kHz burst)
 *     is LOW and a "space" is HIGH, so a falling edge marks the *start* of a
 *     mark.  The time between two falling edges is therefore one full NEC
 *     (mark + space) period, which is what we measure.  (Because we measure
 *     *periods*, the polarity of the module does not matter - an
 *     active-high module gives the same intervals.)
 *
 * NEC period encoding (as seen between successive falling edges):
 *
 *   leader  : 9 ms mark + 4.5 ms space  -> ~13.5 ms
 *   repeat  : 9 ms mark + 2.25 ms space -> ~11.25 ms  (ignored, like IRremote)
 *   bit '0' : 560 us mark + 560 us space  -> ~1.12 ms
 *   bit '1' : 560 us mark + 1.69 ms space -> ~2.25 ms
 *
 * Bits arrive LSB first (address, ~address, command, ~command).  The K8
 * remote, like the Attiny firmware, is matched on the command byte only.
 *
 * ---------------------------------------------------------------------------
 * Diagnostics (no serial port required)
 * ---------------------------------------------------------------------------
 * Because the diagnostic UART / SDI printf may not be wired up, the decoder
 * keeps its raw measurements in RAM where they can be read over the debug
 * probe (OpenOCD `mdw`) - see README "Debugging the IR receiver":
 *
 *   k8Tim2CalCounts / k8Tim2CalMs / k8Tim2PerMs  TIM2 tick-rate self test
 *   k8IrEdges                                    falling edges seen
 *   k8IrFrames / k8IrLastCmd                     completed frames / last cmd
 *   k8IrBadCompl                                 frames with a bad ~command
 *   k8IrLastDt                                   last measured period
 *   k8IrDtLog[64] / k8IrDtIdx                    ring of raw periods
 */

#include "ch32fun.h"
#include <stdio.h>
#include "K8Config.h"
#include "K8Remote.h"

// ---------------------------------------------------------------------------
// 1 MHz time base
// ---------------------------------------------------------------------------
static void irTimerBegin(void)
{
    RCC->APB1PCENR |= RCC_APB1Periph_TIM2;  // TIM2 clock on

    TIM2->CTLR1  = 0;      // stop, no interrupts
    TIM2->PSC    = 47;     // 48 MHz / (47 + 1) = 1 MHz  -> 1 tick == 1 us
    TIM2->ATRLR  = 0xFFFF; // free running, wraps every 65.5 ms
    TIM2->CNT    = 0;
    TIM2->SWEVGR = TIM_UG; // reload the prescaler / reset the counter
    TIM2->CNT    = 0;
    TIM2->CTLR1  = TIM_CEN;
}

// ---------------------------------------------------------------------------
// Decoder state (written by the EXTI ISR, read by the main loop)
// ---------------------------------------------------------------------------
static volatile uint16_t irLastFall;   // TIM2 tick at the last falling edge
static volatile uint32_t irData;       // received bits, LSB first
static volatile uint8_t  irBitCount;
static volatile uint8_t  irActive;     // set once a valid leader has been seen
static volatile uint8_t  irCommand;    // last decoded NEC command byte
static volatile uint8_t  irAddr;       // second address byte: 0xFF K8, 0xEF Chinese
static volatile uint8_t  irFrameReady; // set true when irCommand is valid

// Debugger-readable diagnostics (see the file header).
#define K8_IR_DTLOG 64
volatile uint16_t k8IrDtLog[K8_IR_DTLOG];
volatile uint8_t  k8IrDtIdx;
volatile uint32_t k8IrEdges;
volatile uint32_t k8IrFrames;
volatile uint16_t k8IrLastDt;
volatile uint8_t  k8IrLastCmd;
volatile uint8_t  k8IrLastAddr;
volatile uint32_t k8IrBadCompl; // frames whose ~command byte did not match
volatile uint16_t k8Tim2CalCounts;
volatile uint32_t k8Tim2CalMs;
volatile uint32_t k8Tim2PerMs;

/* Period classification (all in 1 us TIM2 ticks):
 *
 *   >= 12.5 ms         -> leader (13.5 ms)      -> start a frame
 *   10.0 .. 12.5 ms    -> repeat (11.25 ms)     -> ignored
 *    0.6 ..  1.5 ms    -> '0' (1.12 ms)
 *    1.5 ..  2.9 ms    -> '1' (2.25 ms)
 *   < 0.6 ms           -> glitch / ringing      -> ignored (keeps alignment)
 *   anything else      -> a mark was lost       -> drop the frame
 *
 * The "< 0.6 ms -> ignore" rule used to be "drop the frame"; ignoring short
 * spurious edges makes the decoder tolerant of the ringing/noise that a
 * breadboarded IR module produces, without shifting the bit alignment.
 */
void EXTI7_0_IRQHandler(void) __attribute__((interrupt));
void EXTI7_0_IRQHandler(void)
{
    // Clear the pending flag for our line (write 1 to clear).
    EXTI->INTFR = (1u << IR_EXTI_LINE);

    uint16_t now = (uint16_t)TIM2->CNT;
    uint16_t dt  = (uint16_t)(now - irLastFall);
    irLastFall = now;

    // --- diagnostics ---
    k8IrEdges++;
    k8IrLastDt = dt;
    k8IrDtLog[k8IrDtIdx] = dt;
    if (++k8IrDtIdx >= K8_IR_DTLOG) k8IrDtIdx = 0;

    // --- decode ---
    if (dt >= 12500) {
        // Leader: start a fresh frame.
        irActive   = 1;
        irBitCount = 0;
        irData     = 0;
        return;
    }

    if (dt >= 10000) {
        // Repeat frame - carries no data, ignore (same as the original).
        irActive = 0;
        return;
    }

    if (!irActive) {
        return;
    }

    if (dt < 600) {
        // Spurious edge / demodulator ringing: ignore it and keep the
        // current bit alignment.
        return;
    }

    if (dt <= 1500) {
        // Logical 0 - nothing to OR in.
        irBitCount++;
    } else if (dt <= 2900) {
        // Logical 1 - LSB first.
        irData |= (1u << irBitCount);
        irBitCount++;
    } else {
        // A mark was missed part-way through the frame - unrecoverable.
        irActive = 0;
        return;
    }

    if (irBitCount >= 32) {
        // NEC byte order is: address, ~address, command, ~command.
        // Bits arrive LSB-first and irData accumulates received bit k at
        // bit position k, so:
        //     bits  0.. 7 = address
        //     bits  8..15 = ~address
        //     bits 16..23 = command     <-- the K8 signal
        //     bits 24..31 = ~command
        irAddr    = (uint8_t)((irData >>  8) & 0xFF);
        irCommand = (uint8_t)((irData >> 16) & 0xFF);

        // Soft sanity check only - a mismatched complement is counted but the
        // command is still accepted (the original Attiny firmware also only
        // ever looked at the command byte).
        if ((uint8_t)~irCommand != (uint8_t)((irData >> 24) & 0xFF)) {
            k8IrBadCompl++;
        }

        k8IrLastAddr = irAddr;
        k8IrLastCmd  = irCommand;
        k8IrFrames++;
        irFrameReady = 1;
        irActive     = 0;
    }
}

// ---------------------------------------------------------------------------
// Chinese 24-key remote (extended/vendor NEC address byte 0xEF)
//
// The command bytes overlap the K8 values, so dispatch on both address and
// command.  Every entry maps onto an existing K8Signal, which keeps the
// renderer and the flash recording format unchanged.
// ---------------------------------------------------------------------------
typedef struct {
    uint8_t  cmd;
    K8Signal sig;
} ChineseKey;

static const ChineseKey cnMap[] = {
    // Control block
    {0x00, SIG_NEXT},       // BRT+  (speed when animating, else brightness)
    {0x01, SIG_PREVIOUS},   // BRT-  (speed when animating, else brightness)
    {0x02, SIG_OFF},        // OFF
    {0x03, SIG_ON},         // ON
    {0x04, SIG_RED},        // R
    {0x05, SIG_GREEN},      // G
    {0x06, SIG_BLUE},       // B
    {0x07, SIG_WHITE},      // W
    {0x0B, SIG_EXTRA1},     // FLASH (toggle flashing)
    {0x0F, SIG_RGBSTROBE},  // STROBE (unspecified; RGB strobe)
    {0x13, SIG_FADE},       // FADE
    {0x17, SIG_EXTRA5},     // SMOOTH = LEDs off

    // Captured colour swatches
    {0x08, SIG_RGBSTROBE},  // 1  rgbstrobe
    {0x09, SIG_RAINBOW},    // 2  rainbow
    {0x0A, SIG_HALFSTROBE}, // 3  halfstrobe
    {0x0C, SIG_BGSTROBE},   // 4  bgstrobe
    {0x0D, SIG_GRSTROBE},   // 5  grstrobe
    {0x0E, SIG_DEMO},       // 6  demo
    {0x10, SIG_EXTRA2},     // 7  cyan - magenta strobe
    {0x11, SIG_EXTRA3},     // 8  magenta - yellow strobe
    {0x12, SIG_EXTRA4},     // 9  yellow - cyan strobe
    {0x14, SIG_YELLOW},     // 10 yellow
    {0x15, SIG_CYAN},       // 11 cyan
    {0x16, SIG_MAGENTA},    // 12 magenta
};

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
void k8RemoteBegin(void)
{
    // IR receiver data pin.
    RCC->APB2PCENR |= RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOC;
    funPinMode(IR_RECEIVE_PIN, GPIO_CNF_IN_FLOATING);

    // Route EXTI line to GPIOC (2 bits per line).
    AFIO->EXTICR &= ~(3u << (IR_EXTI_LINE << 1));
    AFIO->EXTICR |= ((uint32_t)IR_PORT_SOURCE << (IR_EXTI_LINE << 1));

    irTimerBegin();
    irLastFall = (uint16_t)TIM2->CNT;

    // Interrupt on falling edges only.
    EXTI->RTENR &= ~(1u << IR_EXTI_LINE);
    EXTI->FTENR |= (1u << IR_EXTI_LINE);
    EXTI->INTENR |= (1u << IR_EXTI_LINE);
    EXTI->INTFR = (1u << IR_EXTI_LINE); // clear any stale pending flag
    NVIC_EnableIRQ(EXTI7_0_IRQn);

    // Self test: how many TIM2 ticks are there in one millisecond?  With the
    // 1 MHz time base this must come out at ~1000.  A value in the tens of
    // thousands means the prescaler never took effect and every IR timing
    // window below is wrong.
    {
        uint16_t t0 = (uint16_t)TIM2->CNT;
        uint32_t m0 = k8Millis();
        Delay_Ms(1);
        uint32_t m1 = k8Millis();
        uint16_t t1 = (uint16_t)TIM2->CNT;

        k8Tim2CalCounts = (uint16_t)(t1 - t0);
        k8Tim2CalMs     = m1 - m0;
        k8Tim2PerMs     = k8Tim2CalMs ? (k8Tim2CalCounts / k8Tim2CalMs) : 0;
    }

    DBG_PRINT("[IR] rx on PC1 (EXTI%d), TIM2 @%lu ticks/ms (want ~1000)\n",
              IR_EXTI_LINE, (unsigned long)k8Tim2PerMs);
}

K8Signal k8RemotePoll(void)
{
    if (!irFrameReady) {
        return SIG_NONE;
    }

    uint8_t command = irCommand;
    uint8_t addr    = irAddr;
    irFrameReady = 0;

    if (addr == 0xEF) {
        // Chinese 24-key remote: dispatch on the command byte in its own map.
        for (size_t i = 0; i < sizeof(cnMap) / sizeof(cnMap[0]); i++) {
            if (cnMap[i].cmd == command) {
#if SERIAL_DEBUG
                DBG_PRINT("[IR] CN cmd=0x%02X -> %s\n",
                          (unsigned)command, k8SignalName(cnMap[i].sig));
#endif
                return cnMap[i].sig;
            }
        }
#if SERIAL_DEBUG
        DBG_PRINT("[IR] CN cmd=0x%02X (unmapped)\n", (unsigned)command);
#endif
        return SIG_NONE;
    }

    // K8 remote: match on the NEC command byte only, as before.
    // Command 0x00 is the K8 remote's "in between" code - ignore it.
    if (command == SIG_NONE) {
        return SIG_NONE;
    }

#if SERIAL_DEBUG
    DBG_PRINT("[IR] cmd=0x%02X (%s)\n", (unsigned)command,
              k8SignalName((K8Signal)command));
#endif

    return (K8Signal)command;
}

const char* k8SignalName(K8Signal signal)
{
    switch (signal) {
        case SIG_RED:        return "red";
        case SIG_GREEN:      return "green";
        case SIG_BLUE:       return "blue";
        case SIG_YELLOW:     return "yellow";
        case SIG_MAGENTA:    return "magenta";
        case SIG_CYAN:       return "cyan";
        case SIG_WHITE:      return "white";
        case SIG_FADE:       return "fade";
        case SIG_RGBSTROBE:  return "rgbstrobe";
        case SIG_STROBEPLUS: return "strobeplus";
        case SIG_RAINBOW:    return "rainbow";
        case SIG_HALFSTROBE: return "halfstrobe";
        case SIG_GRSTROBE:   return "grstrobe";
        case SIG_BGSTROBE:   return "bgstrobe";
        case SIG_DEMO:       return "demo";
        case SIG_NEXT:       return "next";
        case SIG_PREVIOUS:   return "previous";
        case SIG_ON:         return "on";
        case SIG_OFF:        return "off";
        case SIG_EXTRA1:     return "extra1";
        case SIG_EXTRA2:     return "extra2";
        case SIG_EXTRA3:     return "extra3";
        case SIG_EXTRA4:     return "extra4";
        case SIG_EXTRA5:     return "extra5";
        case SIG_NONE:
        default:             return "unknown";
    }
}
