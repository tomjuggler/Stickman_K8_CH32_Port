#ifndef K8_COLOURS_H
#define K8_COLOURS_H

/*
 * K8Colours.h - K8 colour/pattern table and WS2812 renderer.
 *
 * The table maps each K8 remote signal to a display pattern and colours,
 * adapted from the original Attiny K8 firmware (branch master).  On the
 * ESP8266 this used FastLED; FastLED does not support the CH32V003, so the
 * renderer drives a plain GRB byte buffer through the bit-banged driver in
 * ws2812b_simple.h instead.  The behaviour is otherwise unchanged.
 */

#include <stdint.h>
#include "K8Remote.h"

// Simple 8-bit RGB triple (replaces FastLED's CRGB).
typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} K8Rgb;

// A few named colours (CRGB::Red etc. equivalents).
#define K8_RED     ((K8Rgb){255, 0, 0})
#define K8_GREEN   ((K8Rgb){0, 255, 0})
#define K8_BLUE    ((K8Rgb){0, 0, 255})
#define K8_YELLOW  ((K8Rgb){255, 255, 0})
#define K8_MAGENTA ((K8Rgb){255, 0, 255})
#define K8_CYAN    ((K8Rgb){0, 255, 255})
#define K8_WHITE   ((K8Rgb){255, 255, 255})
#define K8_BLACK   ((K8Rgb){0, 0, 0})

// Display patterns (from the Attiny K8 signal list).
typedef enum {
    K8_PATTERN_SOLID,     // static single colour
    K8_PATTERN_PAIR,      // two-colour alternation (colour1 / colour2)
    K8_PATTERN_FADE,      // hue fade through the spectrum
    K8_PATTERN_RGBSTROBE, // red -> green -> blue strobe
    K8_PATTERN_RAINBOW,   // red, green, blue, cyan, yellow, magenta
    K8_PATTERN_DEMO,      // slow colour cycle (like the Attiny 'Demo')
    K8_PATTERN_OFF,       // all LEDs off
    K8_PATTERN_ACTION     // changes controller state only (speed / strobe / record)
} K8PatternType;

// One row of the K8 signal table.
typedef struct {
    K8Signal      signal;   // received K8 signal
    const char*   name;     // lowercase name (diagnostics)
    K8PatternType pattern;  // default display pattern
    K8Rgb         colour1;  // primary colour
    K8Rgb         colour2;  // secondary colour (pair strobes)
} K8ColourEntry;

// Table access.
int k8TableSize(void);
const K8ColourEntry* k8EntryAt(int index);
const K8ColourEntry* k8EntryForSignal(K8Signal signal);
const char* k8PatternName(K8PatternType type);

// Output helpers - drive the whole strip at once.
void k8ShowColour(K8Rgb colour);
void k8Clear(void);

// Step the runtime brightness one level: -1 = dimmer, +1 = brighter.
// 8 levels, minimum 20, default level 4 (121).
void k8BrightnessStep(int8_t direction);

// Render one frame of a pattern.
//   intervalMs - animation step time in milliseconds
void k8RenderPattern(K8PatternType type, K8Rgb colour1, K8Rgb colour2,
                     uint32_t intervalMs);

// Render the default pattern of a table entry.
void k8RenderEntry(const K8ColourEntry* entry, uint32_t intervalMs);

#endif // K8_COLOURS_H
