#ifndef K8_TIME_H
#define K8_TIME_H

/*
 * K8Time.h - millisecond time base for the StickMan K8 port.
 *
 * ch32v003fun gives us SysTick and accurate delays but no Arduino-style
 * millis().  This wraps a 1 ms SysTick interrupt and exposes millis() so the
 * controller/renderer code can stay very close to the ESP8266 original.
 */

#include <stdint.h>

// Set up SysTick to tick once per millisecond and enable its interrupt.
void k8TimeBegin(void);

// Milliseconds since k8TimeBegin() (wraps after ~49.7 days).
uint32_t k8Millis(void);

// Arduino-style convenience.
#define millis() k8Millis()

#endif // K8_TIME_H
