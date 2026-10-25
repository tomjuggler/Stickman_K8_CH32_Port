#ifndef _FUNCONFIG_H
#define _FUNCONFIG_H

/*
 * funconfig.h - ch32v003fun (ch32fun) configuration for the StickMan K8 port.
 *
 * ---------------------------------------------------------------------------
 * printf transport (pick ONE)  -  see README "Getting serial output"
 * ---------------------------------------------------------------------------
 * FUNCONF_USE_UARTPRINTF = 1   (DEFAULT)
 *     "UART printf": output goes to hardware USART1 TX on PD5 at 115200 baud,
 *     exactly like the ESP8266 original.  Just needs PD5 wired to the RX of a
 *     USB-UART adapter (or to the WCH-Link's own UART RX pin - it exposes a
 *     CDC-ACM bridge, /dev/ttyACM0 on Linux), then:
 *         pio device monitor
 *     This is the default because it is robust and independent of the debug
 *     probe.  It matches the ESP8266 version's Serial @ 115200.
 *
 * FUNCONF_USE_DEBUGPRINTF = 1
 *     "SDI debug printf": output is sent over the single-wire SDI debug
 *     interface, i.e. the very same SWDIO/SWIO wire the WCH-Link already uses
 *     to program the chip, so no extra wiring is needed.  Select it with:
 *         pio run -e ch32v003f4p6_sdi -t upload
 *         pio run -e ch32v003f4p6_sdi -t sdi_printf_monitor   (minichlink -T)
 *     Caveat: on some WCH-Link/CH32V003 setups minichlink's terminal stalls in
 *     its target reboot handshake (OpenOCD is more tolerant of marginal SWIO
 *     wiring because it clocks the link more slowly).  If it stalls, retry,
 *     power-cycle, or improve the SWIO/GND wiring.
 *
 * FUNCONF_SYSTICK_USE_HCLK = 1
 *     Run SysTick from the undivided 48 MHz core clock instead of HCLK/8.
 *     Gives 1 us resolution and is *required* by the ws2812b_simple bit-bang
 *     LED driver (it uses DelaySysTick() for the WS2812 bit timing).
 */

#ifndef FUNCONF_USE_DEBUGPRINTF
#define FUNCONF_USE_DEBUGPRINTF  0
#endif

#ifndef FUNCONF_USE_UARTPRINTF
#define FUNCONF_USE_UARTPRINTF   1
#endif

/* UART printf settings. */
#ifndef FUNCONF_UART_PRINTF_BAUD
#define FUNCONF_UART_PRINTF_BAUD 115200
#endif

/* SDI printf only: if no monitor is attached, give up on a print after a short
 * wait and then fast-path later prints instead of blocking (ch32fun default). */
#ifndef FUNCONF_DEBUGPRINTF_TIMEOUT
#define FUNCONF_DEBUGPRINTF_TIMEOUT 0x100000
#endif

#ifndef FUNCONF_SYSTICK_USE_HCLK
#define FUNCONF_SYSTICK_USE_HCLK 1
#endif

/* Keep the image small - no hard-fault string dump, no USB, no HPE. */
#define FUNCONF_DEBUG_HARDFAULT  0
#define FUNCONF_ENABLE_HPE       0

#endif // _FUNCONFIG_H
