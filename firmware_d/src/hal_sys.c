/* hal_sys.c - Fail-safe GPIO initialization, 1 ms SysTick timer, IWDG watchdog, and relay driver. */
#include "system.h"
#include <stdio.h>

volatile uint32_t g_ms = 0;

static volatile bool relay_on = false;
static uint32_t wd_blocks_seen = 0;
static uint32_t wd_progress_ms = 0;

/* Configure a group of pins; if init_level >= 0, latch output register before setting mode. */
static void pin_init_group(const uint8_t *pins, uint8_t count, uint8_t mode, int8_t init_level)
{
    for (uint8_t i = 0; i < count; i++) {
        if (init_level >= 0) funDigitalWrite(pins[i], (uint8_t)init_level);
        funPinMode(pins[i], mode);
    }
}

#if ENABLE_SWIO_LOG
void SetupDebugPrintf(void);
#endif

void hal_init(void)
{
    static const uint8_t out_low_pins[]  = { PIN_RELAY, PIN_BUZZER, PIN_LED };
    static const uint8_t out_high_pins[] = { PIN_TM_CLK, PIN_TM_DIO };
    static const uint8_t pullup_pins[]   = { PC1, PC2, PC6, PC7 };
    static const uint8_t analog_pins[]   = { PIN_VAC, PIN_CT, PIN_KEY };

    /* Disable HPE so GCC's standard interrupt prologue preserves all registers safely. */
    cpu_hpe_off();

    RCC->APB2PCENR |= RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC |
                      RCC_APB2Periph_GPIOD | RCC_APB2Periph_AFIO;
    AFIO->PCFR1 &= ~REG_AFIO_PA12_REMAP; /* Keep PA1/PA2 as GPIO/ADC instead of crystal */

    /* Drive critical outputs LOW before enabling push-pull drivers to avoid boot glitches. */
    relay_on = false;
    pin_init_group(out_low_pins,  sizeof(out_low_pins),  GPIO_CFGLR_OUT_10Mhz_PP, FUN_LOW);
    pin_init_group(out_high_pins, sizeof(out_high_pins), GPIO_CFGLR_OUT_10Mhz_PP, FUN_HIGH);
    pin_init_group(pullup_pins,   sizeof(pullup_pins),   GPIO_CFGLR_IN_PUPD,      FUN_HIGH);
    pin_init_group(analog_pins,   sizeof(analog_pins),   GPIO_CFGLR_IN_ANALOG,    -1);

    /* Configure 1.000 ms SysTick heartbeat at 48 MHz. */
    SysTick->CTLR = 0;
    SysTick->SR   = 0;
    SysTick->CMP  = SysTick->CNT + SYSTICK_TICKS_1MS;
    SysTick->CTLR = REG_SYSTICK_ENABLE | REG_SYSTICK_CLK_HCLK | REG_SYSTICK_IRQ_ENABLE;
    NVIC_EnableIRQ(SysTick_IRQn);

    /* Start 1.0 s Independent Watchdog (resets MCU and drops PIN_RELAY if sensing stalls). */
    wd_progress_ms = g_ms;
    IWDG->CTLR = REG_IWDG_KEY_UNLOCK;
    IWDG->PSCR = IWDG_PRESCALER_CODE;
    IWDG->RLDR = IWDG_RELOAD_TICKS;
    for (uint32_t g = 100000UL; (IWDG->STATR & REG_IWDG_BUSY_MASK) && g; g--) {}
    IWDG->CTLR = REG_IWDG_KEY_RELOAD;
    IWDG->CTLR = REG_IWDG_KEY_START;

#if ENABLE_SWIO_LOG
    SetupDebugPrintf();
#endif
}

static void dsp_track(void)
{
    uint32_t b = g_sens.blocks;
    if (b != wd_blocks_seen) {
        wd_blocks_seen = b;
        wd_progress_ms = g_ms;
    }
}

bool hal_vdd_ok(void)
{
    return g_sens.vdd_mv >= VDD_MIN_MV;
}

bool hal_dsp_alive(void)
{
    dsp_track();
    return (uint32_t)(g_ms - wd_progress_ms) < DSP_ALIVE_MS;
}

/* Feed IWDG only while the 20 ms DMA/DSP chain keeps producing blocks. */
void hal_wdg_kick(void)
{
    dsp_track();
    if ((uint32_t)(g_ms - wd_progress_ms) < WDG_DSP_STALL_MS) {
        IWDG->CTLR = REG_IWDG_KEY_RELOAD;
    }
}

void hal_relay_set(bool on)
{
    if (!on) relay_on = false;
    funDigitalWrite(PIN_RELAY, on ? FUN_HIGH : FUN_LOW);
    relay_on = on;
}

bool hal_relay_is_on(void)
{
    return relay_on;
}

void hal_log(void)
{
#if ENABLE_SWIO_LOG
    if (g_mode == MODE_PROTECT) return;
    static uint32_t last = 340UL;
    if ((int32_t)(g_ms - last) >= 500) {
        last = g_ms;
        printf("V=%u raw=%u I=%u vdd=%u rmsV=%u rmsA=%u\r\n",
               g_sens.vac_disp_dv, g_sens.vac_raw_dv, g_sens.i_disp_ca,
               g_sens.vdd_mv, (unsigned)g_sens.vac_rms_q10, (unsigned)g_sens.ct_rms_q10);
    }
#endif
}

void SysTick_Handler(void) __attribute__((interrupt));
void SysTick_Handler(void)
{
    SysTick->SR = 0;
    uint32_t next = SysTick->CMP + SYSTICK_TICKS_1MS;
    /* Recover cleanly if Flash erase/program stalls SysTick beyond one period. */
    if ((int32_t)(next - SysTick->CNT) < 1000) {
        next = SysTick->CNT + SYSTICK_TICKS_1MS;
    }
    SysTick->CMP = next;
    g_ms++;
    alerts_tick_1ms();
}
