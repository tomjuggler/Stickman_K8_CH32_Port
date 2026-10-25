/*
 * K8Time.c - 1 ms SysTick time base.
 *
 * SysTick is clocked from the undivided 48 MHz core clock (see funconfig.h,
 * FUNCONF_SYSTICK_USE_HCLK = 1).  That setting is also required by the WS2812
 * driver, so the two share the counter happily: the busy-wait DelaySysTick()
 * only ever compares SysTick->CNT, while this IRQ bumps the compare register.
 */

#include "ch32fun.h"
#include "K8Time.h"

static volatile uint32_t systick_millis;

void SysTick_Handler(void) __attribute__((interrupt));
void SysTick_Handler(void)
{
    /*
     * Re-arm relative to the CURRENT counter, not relative to the previous
     * compare value.
     *
     * The WS2812 driver and the flash-record write both disable interrupts
     * for longer than one millisecond.  With `SysTick->CMP += DELAY_MS_TIME`
     * the new compare can still be behind SysTick->CNT after such a section;
     * no further compare match then occurs until the 32-bit counter wraps
     * (~89 s at 48 MHz), so millis() freezes.  That made every recording
     * timestamp 0 and stopped playback from advancing.
     *
     * Scheduling from CNT keeps millis() running; time spent with interrupts
     * disabled is simply not counted.
     */
    SysTick->CMP = SysTick->CNT + DELAY_MS_TIME;
    SysTick->SR = 0;               // clear the trigger
    systick_millis++;
}

void k8TimeBegin(void)
{
    SysTick->CTLR = 0;
    SysTick->CNT  = 0;
    SysTick->CMP  = DELAY_MS_TIME - 1;
    systick_millis = 0;

    // NOTE: STRE (auto-reload) deliberately left off so the busy-wait
    // DelaySysTick() used by the WS2812 driver keeps working.
    SysTick->CTLR |= SYSTICK_CTLR_STE |   // enable counter
                     SYSTICK_CTLR_STIE |  // enable interrupt
                     SYSTICK_CTLR_STCLK;  // clock = HCLK (48 MHz)

    NVIC_EnableIRQ(SysTick_IRQn);
}

uint32_t k8Millis(void)
{
    return systick_millis;
}
