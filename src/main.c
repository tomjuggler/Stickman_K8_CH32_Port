/*
 * StickMan K8 Compatible - firmware entry point (CH32V003F4P6 port).
 *
 * CH32V003 + IR receiver + WS2812 strip.
 * Receives K8 remote IR commands (NEC) and renders the matching colour /
 * pattern.  The behaviour is adapted from the original Attiny K8 firmware
 * (ReceiveIRLRemoteForAttiny, branch master):
 *
 *   - solid colours, fade, rgbstrobe, rainbow, demo
 *   - two-colour strobes (halfstrobe, bgstrobe, grstrobe, extra2/3/4)
 *   - strobeplus: three-way strobe, pair cycles on every press
 *   - extra1: toggle 'flashy' strobe of the current solid colour
 *   - next / previous: speed while animating, otherwise brightness (K8)
 *   - BRT+ / BRT- on the Chinese 24-key remote: same dual behaviour
 *   - on / off: record and play back a sequence (flash); playback starts with
 *     the pattern that was on screen when recording began
 *
 * No WiFi, no OTA, no web server - IR in / LED out only.
 *
 * Differences from the ESP8266 version of this project:
 *   - ch32v003fun instead of the Arduino core (no IRremote, no FastLED).
 *   - Recording is stored in the top of the 16 kB flash instead of EEPROM.
 */

#include "ch32fun.h"
#include <stdio.h>
#include <string.h>
#include "K8Config.h"
#include "K8Remote.h"
#include "K8Colours.h"

// ---------------------------------------------------------------------------
// Controller state
// ---------------------------------------------------------------------------
static K8Signal inSignal    = SIG_BLUE;   // signal currently being displayed
static K8Signal prevSignal  = SIG_BLUE;   // last display signal (diagnostics)
static K8Signal solidSignal = SIG_BLUE;   // last solid-colour signal
static K8Rgb    solidColour = {0, 0, 255};// last solid colour (for flashy)

static bool flashy        = false;  // extra1: strobe the solid colour on/off
static bool flashThreeWay = false;  // strobeplus: colour1-off-colour2-off
static K8Signal oneSignal = SIG_RED;   // three-way colour A
static K8Signal twoSignal = SIG_BLUE;  // three-way colour B
static uint8_t  plusWay     = 0;       // 0..3 step within the three-way strobe
static uint8_t  strobePlusOptions = 0;
static const uint8_t strobePlusOptionsMax = 5;

static bool          ledState       = false;
static uint32_t      previousMillis = 0;
static uint32_t      interval       = 125; // strobe speed, 5..500 ms

// True while an animated pattern is active.  Next/Previous and BRT+/BRT-
// change the animation speed in this state, otherwise they change brightness.
static bool isAnimating(void)
{
    if (flashy || flashThreeWay) return true;
    const K8ColourEntry* e = k8EntryForSignal(inSignal);
    if (!e) return false;
    switch (e->pattern) {
        case K8_PATTERN_SOLID:
        case K8_PATTERN_OFF:
        case K8_PATTERN_ACTION:
            return false;
        default:
            return true;
    }
}

// ---------------------------------------------------------------------------
// Flash-backed record / playback (on / off buttons)
//
// The CH32V003 has no EEPROM.  We use the last 320 bytes of the 16 kB flash
// (0x08003EC0..0x08003FFF); the application image must therefore stay below
// 0x08003EC0.  Layout: [count] then `count` x {t:u32, sig:u8, flash:u8}.
// ---------------------------------------------------------------------------
#if ENABLE_RECORDING

#define K8_FLASH_REC_ADDR  0x08003EC0UL
#define MAX_REC_EVENTS     50

typedef struct {
    uint32_t t;     // milliseconds since recording started
    uint8_t  sig;   // K8 signal (NEC command byte)
    uint8_t  flash; // flashy flag at the time of recording
} RecEvent;

static RecEvent recEvents[MAX_REC_EVENTS];
static uint8_t  recBlob[1 + MAX_REC_EVENTS * 6];
static uint8_t  recCount  = 0;
static bool     recording = false;
static bool     playing   = false;
static uint32_t recStart  = 0;
static uint8_t  playIndex = 0;
static uint32_t playStart = 0;

static void flashUnlock(void)
{
    FLASH->KEYR     = FLASH_KEY1;
    FLASH->KEYR     = FLASH_KEY2;
    FLASH->MODEKEYR = FLASH_KEY1;
    FLASH->MODEKEYR = FLASH_KEY2;
}

static void flashErasePage(uint32_t addr)
{
    while (FLASH->STATR & FLASH_STATR_BSY);
    FLASH->CTLR = CR_PAGE_ER;
    FLASH->ADDR = addr;
    FLASH->CTLR = CR_STRT_Set | CR_PAGE_ER;
    while (FLASH->STATR & FLASH_STATR_BSY);
    FLASH->CTLR = 0;
}

static void flashProgramPage(uint32_t addr, const uint8_t* data)
{
    while (FLASH->STATR & FLASH_STATR_BSY);
    FLASH->CTLR = CR_PAGE_PG;
    FLASH->CTLR = CR_BUF_RST | CR_PAGE_PG;
    FLASH->ADDR = addr;
    while (FLASH->STATR & FLASH_STATR_BSY);

    for (int i = 0; i < 64; i += 4) {
        uint32_t w = (uint32_t)data[i]
                   | ((uint32_t)data[i + 1] << 8)
                   | ((uint32_t)data[i + 2] << 16)
                   | ((uint32_t)data[i + 3] << 24);
        *(volatile uint32_t*)(addr + i) = w;   // goes into the page buffer
        FLASH->CTLR = CR_PAGE_PG | CR_BUF_LOAD;
        while (FLASH->STATR & FLASH_STATR_BSY);
    }

    FLASH->CTLR = CR_PAGE_PG | CR_STRT_Set;     // commit the page
    while (FLASH->STATR & FLASH_STATR_BSY);
    FLASH->CTLR = 0;
}

static void eepromSaveRecording(void)
{
    recBlob[0] = recCount;
    for (uint8_t i = 0; i < recCount; i++) {
        uint8_t* p = &recBlob[1 + (uint16_t)i * 6];
        p[0] = (uint8_t)(recEvents[i].t);
        p[1] = (uint8_t)(recEvents[i].t >> 8);
        p[2] = (uint8_t)(recEvents[i].t >> 16);
        p[3] = (uint8_t)(recEvents[i].t >> 24);
        p[4] = recEvents[i].sig;
        p[5] = recEvents[i].flash;
    }

    int total = 1 + (int)recCount * 6;
    int pages = (total + 63) / 64;
    if (pages < 1) pages = 1;

    __disable_irq();
    flashUnlock();
    for (int p = 0; p < pages; p++) {
        flashErasePage(K8_FLASH_REC_ADDR + (uint32_t)p * 64);
    }
    for (int p = 0; p < pages; p++) {
        uint8_t page[64];
        memset(page, 0xFF, sizeof(page));
        int off = p * 64;
        int n   = total - off;
        if (n > 64) n = 64;
        if (n > 0) memcpy(page, &recBlob[off], (size_t)n);
        flashProgramPage(K8_FLASH_REC_ADDR + (uint32_t)off, page);
    }
    FLASH->CTLR = FLASH_CTLR_LOCK;
    __enable_irq();

    DBG_PRINT("[REC] saved %u events\n", (unsigned)recCount);
}

static void eepromLoadRecording(void)
{
    const volatile uint8_t* base = (const volatile uint8_t*)K8_FLASH_REC_ADDR;
    uint8_t count = base[0];
    if (count > MAX_REC_EVENTS) count = 0;   // blank/unsaved flash reads 0xFF
    recCount = count;

    const volatile uint8_t* p = base + 1;
    for (uint8_t i = 0; i < recCount; i++, p += 6) {
        recEvents[i].t     = (uint32_t)p[0]
                           | ((uint32_t)p[1] << 8)
                           | ((uint32_t)p[2] << 16)
                           | ((uint32_t)p[3] << 24);
        recEvents[i].sig   = p[4];
        recEvents[i].flash = p[5];
    }

    // Discard recordings made while millis() was frozen (old SysTick bug):
    // more than one event but every timestamp zero cannot be a real recording.
    if (recCount > 1) {
        bool anyTime = false;
        for (uint8_t i = 0; i < recCount; i++) {
            if (recEvents[i].t != 0) { anyTime = true; break; }
        }
        if (!anyTime) {
            DBG_PRINTLN("[REC] discarding zero-timestamp recording");
            recCount = 0;
        }
    }
    DBG_PRINT("[REC] loaded %u events\n", (unsigned)recCount);
}

static void recordEvent(K8Signal s)
{
    if (!recording) return;
    // on / off and extra1 are transport controls - never recorded.
    if (s == SIG_ON || s == SIG_OFF || s == SIG_EXTRA1) return;
    if (recCount >= MAX_REC_EVENTS) return;
    recEvents[recCount].t     = millis() - recStart;
    recEvents[recCount].sig   = (uint8_t)s;
    recEvents[recCount].flash = flashy ? 1 : 0;
    recCount++;
}

// Map the currently selected three-way pair to an equivalent two-colour
// signal, so the pair on screen can seed a recording.
static K8Signal pairSignalForOption(uint8_t option)
{
    switch (option) {
        case 0:  return SIG_STROBEPLUS; // red - blue
        case 1:  return SIG_BGSTROBE;   // blue - green
        case 2:  return SIG_GRSTROBE;   // green - red
        case 3:  return SIG_EXTRA2;     // cyan - magenta
        case 4:  return SIG_EXTRA3;     // magenta - yellow
        default: return SIG_EXTRA4;     // yellow - cyan
    }
}

static void startRecording(void)
{
    recCount = 0;

    // Seed the recording with whatever is on screen right now at t = 0, so
    // playback starts with the current pattern instead of a dark gap.
    uint8_t  seedFlags = 0;
    K8Signal seedSig   = inSignal;

    if (flashThreeWay) {
        // strobePlusOptions points at the *next* pair; the active one is -1.
        uint8_t active = (uint8_t)((strobePlusOptions + strobePlusOptionsMax) %
                                   (strobePlusOptionsMax + 1));
        seedSig = pairSignalForOption(active);
    } else if (flashy) {
        seedSig   = solidSignal;
        seedFlags = 1;             // restore the flashing state
    }

    recEvents[recCount].t     = 0;
    recEvents[recCount].sig   = (uint8_t)seedSig;
    recEvents[recCount].flash = seedFlags;
    recCount++;

    recStart  = millis();
    recording = true;
    playing   = false;

    DBG_PRINT("[REC] start, seed=%s", k8SignalName(seedSig));
    if (seedFlags) DBG_PRINT(" (flashing)");
    DBG_PRINTLN("");
}

static void startPlayback(void)
{
    if (recording) {
        recording = false;
        eepromSaveRecording();
    }
    if (recCount == 0) {
        DBG_PRINTLN("[PLAY] nothing recorded");
        return;
    }
    playing   = true;
    playIndex = 0;
    playStart = millis();
    DBG_PRINTLN("[PLAY] start");
}

// Apply a recorded event without re-recording or stopping playback.
static void applyRecorded(const RecEvent* e)
{
    K8Signal s = (K8Signal)e->sig;
    const K8ColourEntry* entry = k8EntryForSignal(s);
    if (entry && entry->pattern != K8_PATTERN_ACTION) {
        inSignal   = s;
        prevSignal = s;
        if (entry->pattern == K8_PATTERN_SOLID) {
            solidSignal = s;
            solidColour = entry->colour1;
        }
    }
    flashy        = (e->flash != 0);
    flashThreeWay = false;
}

static void playbackStep(void)
{
    if (!playing) return;
    uint32_t now = millis() - playStart;
    while (playIndex < recCount && recEvents[playIndex].t <= now) {
        applyRecorded(&recEvents[playIndex]);
        playIndex++;
    }
    if (playIndex >= recCount) {
        playing = false;
        DBG_PRINTLN("[PLAY] done");
    }
}

#else
#define eepromSaveRecording() do {} while (0)
#define eepromLoadRecording() do {} while (0)
static void recordEvent(K8Signal s) { (void)s; }
static void startRecording(void) {}
static void startPlayback(void) {}
static void playbackStep(void) {}
#endif // ENABLE_RECORDING

// ---------------------------------------------------------------------------
// Strobe helpers (replicating the Attiny behaviour)
// ---------------------------------------------------------------------------

// strobeplus: pick the next colour pair and start the three-way strobe.
static void strobePlus(void)
{
    switch (strobePlusOptions) {
        case 0: oneSignal = SIG_RED;     twoSignal = SIG_BLUE;    break;
        case 1: oneSignal = SIG_BLUE;    twoSignal = SIG_GREEN;   break;
        case 2: oneSignal = SIG_GREEN;   twoSignal = SIG_RED;     break;
        case 3: oneSignal = SIG_CYAN;    twoSignal = SIG_MAGENTA; break;
        case 4: oneSignal = SIG_MAGENTA; twoSignal = SIG_YELLOW;  break;
        case 5: oneSignal = SIG_YELLOW;  twoSignal = SIG_CYAN;    break;
        default: break;
    }
    strobePlusOptions++;
    if (strobePlusOptions > strobePlusOptionsMax) strobePlusOptions = 0;

    flashy         = false;
    flashThreeWay  = true;
    plusWay        = 0;
    previousMillis = millis();
    DBG_PRINTLN("[STROBE+] pair selected");
}

// Three-way strobe: colour A - off - colour B - off.
static void flashThreeWayStep(void)
{
    uint32_t now = millis();
    if (now - previousMillis < interval) return;
    previousMillis = now;

    K8Rgb c = {0, 0, 0};
    if (plusWay == 0 || plusWay == 2) {
        const K8ColourEntry* e = k8EntryForSignal(plusWay == 0 ? oneSignal : twoSignal);
        if (e) c = e->colour1;
    }
    k8ShowColour(c);
    plusWay = (plusWay + 1) & 3;
}

// flashy: alternate the current solid colour with off.
static void flashStep(void)
{
    uint32_t now = millis();
    if (now - previousMillis < interval) return;
    previousMillis = now;

    if (!ledState) {
        k8Clear();
    } else {
        k8ShowColour(solidColour);
    }
    ledState = !ledState;
}

// Render the currently selected signal's pattern.
static void renderCurrent(void)
{
    const K8ColourEntry* entry = k8EntryForSignal(inSignal);
    if (!entry) {
        k8Clear();
        return;
    }
    k8RenderEntry(entry, interval);
}

// ---------------------------------------------------------------------------
// Signal handling
// ---------------------------------------------------------------------------
static void applySignal(K8Signal s)
{
    recordEvent(s);               // no-op unless recording
    if (playing) playing = false; // any new command stops playback

    switch (s) {
        // Display patterns - select and (re)start.
        case SIG_RED: case SIG_GREEN: case SIG_BLUE: case SIG_YELLOW:
        case SIG_MAGENTA: case SIG_CYAN: case SIG_WHITE:
        case SIG_FADE: case SIG_RGBSTROBE: case SIG_RAINBOW:
        case SIG_HALFSTROBE: case SIG_BGSTROBE: case SIG_GRSTROBE:
        case SIG_DEMO:
        case SIG_EXTRA2: case SIG_EXTRA3: case SIG_EXTRA4:
        case SIG_EXTRA5: {
            inSignal      = s;
            prevSignal    = s;
            flashy        = false;
            flashThreeWay = false;
            const K8ColourEntry* e = k8EntryForSignal(s);
            if (e && e->pattern == K8_PATTERN_SOLID) {
                solidSignal = s;
                solidColour = e->colour1;
            }
            break;
        }

        case SIG_STROBEPLUS:
            strobePlus();
            break;

        case SIG_EXTRA1: // toggle strobing of the current solid colour
            if (flashThreeWay) flashThreeWay = false;
            flashy   = !flashy;
            inSignal = solidSignal;
            ledState = false;
            previousMillis = millis();
            break;

        case SIG_NEXT: // BRT+ / speed +
            if (isAnimating()) {
                if (interval > 5 + 20) interval -= 20; else interval = 5;
                DBG_PRINT("[SPEED] interval=%lu\n", (unsigned long)interval);
            } else {
                k8BrightnessStep(+1);
            }
            break;

        case SIG_PREVIOUS: // BRT- / speed -
            if (isAnimating()) {
                if (interval < 500 - 20) interval += 20; else interval = 500;
                DBG_PRINT("[SPEED] interval=%lu\n", (unsigned long)interval);
            } else {
                k8BrightnessStep(-1);
            }
            break;

        case SIG_ON: // start recording
            startRecording();
            break;

        case SIG_OFF: // stop recording / start playback
            startPlayback();
            // If playback started, the t=0 seed event is applied by
            // playbackStep() in this same loop.  Do not blank the strip first.
            if (!playing) {
                inSignal      = SIG_EXTRA5;
                flashy        = false;
                flashThreeWay = false;
                k8Clear();
            }
            break;

        case SIG_NONE:
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Entry point (ch32v003fun uses main(); setup()/loop() inlined)
// ---------------------------------------------------------------------------
int main(void)
{
    SystemInit();
    Delay_Ms(50);

    DBG_PRINTLN("");
    DBG_PRINTLN("StickMan K8 Compatible (CH32V003) - starting");

    // Millisecond time base (SysTick).
    k8TimeBegin();

    // IR receiver.
    k8RemoteBegin();

#if ENABLE_RECORDING
    eepromLoadRecording();
#endif

    // Start on blue, exactly like the Attiny firmware.
    inSignal    = SIG_BLUE;
    prevSignal  = SIG_BLUE;
    solidSignal = SIG_BLUE;
    solidColour = (K8Rgb){0, 0, 255};
    k8ShowColour(solidColour);

    DBG_PRINTLN("Ready");

    while (1) {
        // New IR command?
        K8Signal s = k8RemotePoll();
        if (s != SIG_NONE) {
            applySignal(s);
        }

        // Replay a recorded sequence (may update inSignal / flashy).
        playbackStep();

        // Render the active mode.
        if (flashThreeWay) {
            flashThreeWayStep();
        } else if (flashy) {
            flashStep();
        } else {
            renderCurrent();
        }
    }
}
