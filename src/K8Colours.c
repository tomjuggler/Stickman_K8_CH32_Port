/*
 * K8Colours.c - K8 colour table + WS2812 renderer (CH32V003).
 *
 * Signal codes are the NEC command bytes received from the K8 remote (see
 * K8Remote.h).  Colours and pattern behaviours are taken from the Attiny K8
 * firmware (ReceiveIRLRemoteForAttiny, branch master):
 *
 *   Red / Green / Blue / Yellow / Cyan / Magenta / White  -> solid colour
 *   Fade        -> colour fade
 *   Strobeplus  -> red-blue / blue-green / green-red / cyan-magenta /
 *                  magenta-yellow / yellow-cyan (pair cycles on each press)
 *   RGBStrobe   -> red-green-blue strobe
 *   Rainbow     -> red-green-blue-cyan-yellow-magenta cycle
 *   Halfstrobe  -> blue-red strobe
 *   BGStrobe    -> blue-green strobe
 *   GRStrobe    -> green-red strobe
 *   Demo        -> slow colour cycle
 *   Extra2/3/4  -> cyan-magenta / magenta-yellow / yellow-cyan strobes
 *   Extra5      -> off
 */

#include "ch32fun.h"
#include <stdio.h>
#include "K8Config.h"
#include "K8Colours.h"

// The WS2812 bit-bang driver (ch32v003fun).  We disable its per-bit IRQ
// tweaking and take care of the whole frame ourselves in k8SendFrame().
#define WS2812BSIMPLE_NO_IRQ_TWEAKING
#define WS2812BSIMPLE_IMPLEMENTATION
#include "ws2812b_simple.h"

static const K8ColourEntry k8Table[] = {
    // --- Solid colours ---
    {SIG_RED,     "red",     K8_PATTERN_SOLID, {255, 0, 0},     {0, 0, 0}},
    {SIG_GREEN,   "green",   K8_PATTERN_SOLID, {0, 255, 0},     {0, 0, 0}},
    {SIG_BLUE,    "blue",    K8_PATTERN_SOLID, {0, 0, 255},     {0, 0, 0}},
    {SIG_YELLOW,  "yellow",  K8_PATTERN_SOLID, {255, 255, 0},   {0, 0, 0}},
    {SIG_MAGENTA, "magenta", K8_PATTERN_SOLID, {255, 0, 255},   {0, 0, 0}},
    {SIG_CYAN,    "cyan",    K8_PATTERN_SOLID, {0, 255, 255},   {0, 0, 0}},
    {SIG_WHITE,   "white",   K8_PATTERN_SOLID, {255, 255, 255}, {0, 0, 0}},

    // --- Effects ---
    {SIG_FADE,       "fade",       K8_PATTERN_FADE,       {0, 0, 0}, {0, 0, 0}},
    {SIG_RGBSTROBE,  "rgbstrobe",  K8_PATTERN_RGBSTROBE,  {0, 0, 0}, {0, 0, 0}},
    {SIG_STROBEPLUS, "strobeplus", K8_PATTERN_PAIR,       {255, 0, 0}, {0, 0, 255}},
    {SIG_RAINBOW,    "rainbow",    K8_PATTERN_RAINBOW,    {0, 0, 0}, {0, 0, 0}},
    {SIG_HALFSTROBE, "halfstrobe", K8_PATTERN_PAIR,       {0, 0, 255}, {255, 0, 0}},
    {SIG_GRSTROBE,   "grstrobe",   K8_PATTERN_PAIR,       {0, 255, 0}, {255, 0, 0}},
    {SIG_BGSTROBE,   "bgstrobe",   K8_PATTERN_PAIR,       {0, 0, 255}, {0, 255, 0}},
    {SIG_DEMO,       "demo",       K8_PATTERN_DEMO,       {0, 0, 0}, {0, 0, 0}},

    // --- Actions (no direct display change) ---
    {SIG_NEXT,     "next",     K8_PATTERN_ACTION, {0, 0, 0}, {0, 0, 0}},
    {SIG_PREVIOUS, "previous", K8_PATTERN_ACTION, {0, 0, 0}, {0, 0, 0}},
    {SIG_ON,       "on",       K8_PATTERN_ACTION, {0, 0, 0}, {0, 0, 0}},
    {SIG_OFF,      "off",      K8_PATTERN_ACTION, {0, 0, 0}, {0, 0, 0}},

    // --- Extra buttons ---
    {SIG_EXTRA1, "extra1", K8_PATTERN_ACTION, {0, 0, 0},     {0, 0, 0}},
    {SIG_EXTRA2, "extra2", K8_PATTERN_PAIR,   {0, 255, 255}, {255, 0, 255}},
    {SIG_EXTRA3, "extra3", K8_PATTERN_PAIR,   {255, 0, 255}, {255, 255, 0}},
    {SIG_EXTRA4, "extra4", K8_PATTERN_PAIR,   {255, 255, 0}, {0, 255, 255}},
    {SIG_EXTRA5, "extra5", K8_PATTERN_OFF,    {0, 0, 0},     {0, 0, 0}},
};

int k8TableSize(void)
{
    return sizeof(k8Table) / sizeof(k8Table[0]);
}

const K8ColourEntry* k8EntryAt(int index)
{
    if (index < 0 || index >= k8TableSize()) return 0;
    return &k8Table[index];
}

const K8ColourEntry* k8EntryForSignal(K8Signal signal)
{
    for (int i = 0; i < k8TableSize(); i++) {
        if (k8Table[i].signal == signal) return &k8Table[i];
    }
    return 0;
}

const char* k8PatternName(K8PatternType type)
{
    switch (type) {
        case K8_PATTERN_SOLID:     return "solid";
        case K8_PATTERN_PAIR:      return "pair";
        case K8_PATTERN_FADE:      return "fade";
        case K8_PATTERN_RGBSTROBE: return "rgbstrobe";
        case K8_PATTERN_RAINBOW:   return "rainbow";
        case K8_PATTERN_DEMO:      return "demo";
        case K8_PATTERN_OFF:       return "off";
        case K8_PATTERN_ACTION:
        default:                   return "action";
    }
}

// ============================================================================
// Output
// ============================================================================

// Diagnostics: how many WS2812 frames we have pushed out since reset.
// Readable over the debug probe (see README "Debugging the IR receiver").
volatile uint32_t k8FramesSent;

static bool k8ColourEqual(K8Rgb a, K8Rgb b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

// Send one already-brightness-scaled GRB frame to the strip.
// Interrupts are held off for the whole transfer: the WS2812 bit periods are
// only a few hundred nanoseconds and an ISR in the middle of a bit would
// corrupt the frame.  A 20-LED frame takes < 1 ms.
static void k8SendFrame(const uint8_t* grb, int len)
{
    __disable_irq();
    WS2812BSimpleSend(LED_DATA_PORT, LED_DATA_PIN_NUM, (uint8_t*)grb, len);
    __enable_irq();
    k8FramesSent++;
}

// ---------------------------------------------------------------------------
// Runtime brightness
//
// 8 levels, default level 4 (half), minimum 20.  Shared with K8_SCALE() via
// the extern in K8Config.h.
// ---------------------------------------------------------------------------
uint8_t k8Brightness = K8_BRIGHTNESS_DEFAULT;

static const uint8_t k8BrightnessLevels[8] = {20, 54, 87, 121, 154, 188, 221, 255};
static uint8_t k8BrightnessIndex = 3;

static K8Rgb   k8FrameColour   = {0, 0, 0};
static bool    k8FrameValid    = false;
static uint32_t k8FrameLastSend = 0;

void k8BrightnessStep(int8_t direction)
{
    int next = (int)k8BrightnessIndex + direction;
    if (next < 0) next = 0;
    if (next > 7) next = 7;
    if (next == (int)k8BrightnessIndex) return;

    k8BrightnessIndex = (uint8_t)next;
    k8Brightness      = k8BrightnessLevels[k8BrightnessIndex];

    // Force the next k8ShowColour() to re-send the frame at the new level.
    k8FrameValid = false;

    DBG_PRINT("[BRI] level=%u value=%u\n",
              (unsigned)(k8BrightnessIndex + 1), (unsigned)k8Brightness);
}

// Fill and send a whole-strip frame of `colour`.
// FastLED.show() was only called when the colour actually changed, which keeps
// the strip from being re-latched every loop; the same check is kept here.
void k8ShowColour(K8Rgb colour)
{
    static uint8_t frame[3 * NUM_LEDS];

    // Optionally refresh even an unchanged frame, so that a glitch which
    // corrupted the strip is corrected rather than persisting (K8_LED_REFRESH_MS).
    bool stale = false;
#if K8_LED_REFRESH_MS > 0
    stale = k8FrameValid &&
            ((uint32_t)(millis() - k8FrameLastSend) >= (uint32_t)K8_LED_REFRESH_MS);
#endif

    if (k8FrameValid && !stale && k8ColourEqual(k8FrameColour, colour)) {
        return; // nothing to do
    }
    k8FrameColour   = colour;
    k8FrameValid    = true;
    k8FrameLastSend = millis();

    uint8_t r = K8_SCALE(colour.r);
    uint8_t g = K8_SCALE(colour.g);
    uint8_t b = K8_SCALE(colour.b);

    // WS2812B expects GRB order.
    for (int i = 0; i < NUM_LEDS; i++) {
        frame[i * 3 + 0] = g;
        frame[i * 3 + 1] = r;
        frame[i * 3 + 2] = b;
    }
    k8SendFrame(frame, sizeof(frame));
}

void k8Clear(void)
{
    k8ShowColour(K8_BLACK);
}

// ============================================================================
// Pattern renderer
// ============================================================================

// Compact HSV -> RGB for the hue fade (S = V = 255).
static K8Rgb k8HueToRgb(uint8_t h)
{
    uint8_t region    = (uint8_t)(h / 43);            // 0..5
    uint8_t remainder = (uint8_t)((h - region * 43) * 6); // 0..~252

    switch (region) {
        case 0:  return (K8Rgb){255, remainder, 0};
        case 1:  return (K8Rgb){(uint8_t)(255 - remainder), 255, 0};
        case 2:  return (K8Rgb){0, 255, remainder};
        case 3:  return (K8Rgb){0, (uint8_t)(255 - remainder), 255};
        case 4:  return (K8Rgb){remainder, 0, 255};
        default: return (K8Rgb){255, 0, (uint8_t)(255 - remainder)};
    }
}

void k8RenderPattern(K8PatternType type, K8Rgb colour1, K8Rgb colour2,
                     uint32_t intervalMs)
{
    // Animation state, reset whenever the requested pattern changes.
    static K8PatternType lastType = K8_PATTERN_OFF;
    static K8Rgb lastC1 = {0, 0, 0};
    static K8Rgb lastC2 = {0, 0, 0};
    static uint8_t step = 0;
    static uint32_t lastAnim = 0;

    const bool changed = (type != lastType) ||
                         !k8ColourEqual(colour1, lastC1) ||
                         !k8ColourEqual(colour2, lastC2);
    if (changed) {
        lastType = type;
        lastC1 = colour1;
        lastC2 = colour2;
        step = 0;
        lastAnim = millis();
    }

    uint32_t now = millis();

    switch (type) {
        case K8_PATTERN_SOLID:
            k8ShowColour(colour1);
            break;

        case K8_PATTERN_OFF:
            k8Clear();
            break;

        case K8_PATTERN_PAIR:
            if (now - lastAnim >= intervalMs) {
                lastAnim = now;
                step ^= 1;
            }
            k8ShowColour(step ? colour2 : colour1);
            break;

        case K8_PATTERN_RGBSTROBE: {
            static const K8Rgb rgb[3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
            if (now - lastAnim >= intervalMs) {
                lastAnim = now;
                step = (uint8_t)((step + 1) % 3);
            }
            k8ShowColour(rgb[step]);
            break;
        }

        case K8_PATTERN_RAINBOW: {
            // RGBCYM, matching the Attiny 'Rainbow' pattern.
            static const K8Rgb rainbow[6] = {{255, 0, 0},   {0, 255, 0}, {0, 0, 255},
                                             {0, 255, 255}, {255, 255, 0}, {255, 0, 255}};
            if (now - lastAnim >= intervalMs) {
                lastAnim = now;
                step = (uint8_t)((step + 1) % 6);
            }
            k8ShowColour(rainbow[step]);
            break;
        }

        case K8_PATTERN_DEMO: {
            // Slow colour cycle.  The Attiny used a fixed 10 s step; we use a
            // faster, user-friendly step of 8 x interval (~1 s at 125 ms).
            static const K8Rgb demo[6] = {{255, 0, 0},   {0, 255, 0}, {0, 0, 255},
                                          {0, 255, 255}, {255, 255, 0}, {255, 0, 255}};
            uint32_t demoStep = intervalMs * 8;
            if (demoStep < 250) demoStep = 250;
            if (now - lastAnim >= demoStep) {
                lastAnim = now;
                step = (uint8_t)((step + 1) % 6);
            }
            k8ShowColour(demo[step]);
            break;
        }

        case K8_PATTERN_FADE: {
            // Hue fade through the spectrum.  Step size is scaled so that a
            // shorter interval (Next) fades faster.
            static uint8_t hue = 0;
            if (now - lastAnim >= intervalMs) {
                lastAnim = now;
                hue = (uint8_t)(hue + 4);
            }
            k8ShowColour(k8HueToRgb(hue));
            break;
        }

        case K8_PATTERN_ACTION:
        default:
            // No display change - handled by the controller.
            break;
    }
}

void k8RenderEntry(const K8ColourEntry* entry, uint32_t intervalMs)
{
    if (!entry) return;
    k8RenderPattern(entry->pattern, entry->colour1, entry->colour2, intervalMs);
}
