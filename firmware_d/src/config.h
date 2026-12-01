/* config.h - Hardware pin map, MCU register constants, ADC/timing settings, and factory defaults.
 * Target MCU: WCH CH32V003A4M6 (SOP16, 48 MHz RISC-V, 16 KB Flash, 2 KB SRAM). */
#ifndef CONFIG_H
#define CONFIG_H

#if defined(__has_include) && __has_include("ch32fun.h")
#include "ch32fun.h"
#else
#include "ch32v003fun.h"
#endif
#include <stdbool.h>
#include <stdint.h>

/* ---- Feature Switches --------------------------------------------------- */
#define ENABLE_CT             1   /* 1 = Enable ZHT103 current sensing on PA1 */
#define ENABLE_NTC            0   /* 0 = Disabled (PC1/PC2 lack ADC channels on SOP16) */
#define ENABLE_SWIO_LOG       1   /* 1 = Print live telemetry over SWIO every 500 ms */
#define KEY_DEBUG             0   /* 1 = Show raw KEY ADC counts on display (relay OFF) */

#if ENABLE_NTC
#error "NTC pins PC1/PC2 have no ADC channel on the CH32V003A4M6. Rewire first."
#endif

/* ---- EasyEDA V1.0 SOP16 Pin Map ----------------------------------------- */
#define PIN_BUZZER            PC0 /* Active-high NPN driver (Q1 S8050) for buzzer */
#define PIN_TM_DIO            PC3 /* TM1637 4-digit display DIO (push-pull) */
#define PIN_TM_CLK            PC4 /* TM1637 4-digit display CLK (push-pull) */
#define PIN_CAL               PC6 /* H1 pin 3: pull to GND at boot -> CAL mode */
#define PIN_RELAY             PD4 /* Active-high NPN driver (Q2 S8050) for relay */
#define PIN_LED               PD5 /* Front-panel status LED (active high) */
#define PIN_KEY               PD6 /* Analog ADC6: 3-button resistor ladder ('-', 'OK', '+') */
#define PIN_VAC               PA2 /* Analog ADC0: AC mains sense from ZMPT101B */
#define PIN_CT                PA1 /* Analog ADC1: Compressor current sense from ZHT103 */
/* Unused header pins PC1, PC2, and PC7 are initialized as internal pull-up inputs. */

/* ---- ADC Channel Mapping ------------------------------------------------ */
#define ADC_CH_VAC            0
#define ADC_CH_CT             1
#define ADC_CH_KEY            6
#define ADC_CH_VREF           8   /* Internal 1.20 V bandgap reference */

#if ENABLE_CT
#define ADC_NCH               2   /* Regular DMA scan: VAC, then CT */
#else
#define ADC_NCH               1   /* Regular DMA scan: VAC only */
#endif

/* ---- System Clock, Sampling & Watchdog Timing --------------------------- */
#define SYSCLK_HZ             ((uint32_t)FUNCONF_SYSTEM_CORE_CLOCK)
#define SAMPLE_RATE_HZ        6400UL                  /* 128 samples per 50 Hz AC cycle */
#define SAMPLES_PER_BLOCK     128U                    /* 20 ms per DMA half-buffer */
#define LOG2_SAMPLES_BLOCK    7U
#define WIN_BLOCKS            16U                     /* 16 cycles = 320 ms RMS window */
#define LOG2_WIN_BLOCKS       4U
#define BLOCK_MS              20U
#define ADC_SAMPLE_TIME_CODE  4U                      /* 43 ADC cycles @ 12 MHz */
#define ADC_WARMUP_BLOCKS     5U                      /* Skip 100 ms while DC bias settles */
#define SYSTICK_TICKS_1MS     (SYSCLK_HZ / 1000UL)    /* 48,000 ticks = 1.000 ms */
#define IWDG_PRESCALER_CODE   4U                      /* 128 kHz LSI / 64 = 2 kHz */
#define IWDG_RELOAD_TICKS     2000U                   /* 1.0 s watchdog timeout */

_Static_assert(FUNCONF_SYSTEM_CORE_CLOCK == 48000000UL, "funconfig.h must select 48 MHz");
_Static_assert((FUNCONF_SYSTEM_CORE_CLOCK % SAMPLE_RATE_HZ) == 0UL, "TIM1 period must be integer");
_Static_assert((1UL << LOG2_SAMPLES_BLOCK) == SAMPLES_PER_BLOCK, "LOG2_SAMPLES_BLOCK mismatch");
_Static_assert((1UL << LOG2_WIN_BLOCKS) == WIN_BLOCKS, "LOG2_WIN_BLOCKS mismatch");
_Static_assert(SAMPLES_PER_BLOCK * WIN_BLOCKS <= 4096U, "Window sumsq must fit in uint32_t");

/* ---- Analog Front-End Gains --------------------------------------------- */
/* VAC: Mains -> R14 (820 kOhm) -> ZMPT101B (1:1) -> R8 (100 Ohm) -> PA2
 * CT:  Load  -> ZHT103 (2000:1) -> R2 (100 Ohm) -> PA1 */
#define FE_R14_OHM            820000UL
#define FE_R8_OHM             100UL
#define FE_CT_RATIO           2000UL
#define FE_R2_OHM             100UL
#define RMS_AVG_BLOCKS        8U                      /* 8 cycles (160 ms) for C-0 noise capture */
#define LOG2_RMS_AVG_BLOCKS   3U
_Static_assert((1U << LOG2_RMS_AVG_BLOCKS) == RMS_AVG_BLOCKS, "LOG2_RMS_AVG_BLOCKS mismatch");

/* Nominal Q8 gains converting pin mV RMS to 0.1 V (dV) and 0.01 A (cA). */
#define DEF_GAIN_V_Q8         ((256UL * FE_R14_OHM) / (FE_R8_OHM * 100UL))
#define DEF_GAIN_A_Q8         ((256UL * FE_CT_RATIO) / (FE_R2_OHM * 10UL))

/* ---- Front-Panel Keypad (10-bit ADC on PD6) ----------------------------- */
/* Variant 0 (Default): Measured board raw ADC counts:
 *   IDLE = 1023, '-' = 407, 'OK' = 204, '-+OK' = 132, '+' (direct GND) = 0
 *   Midpoints: 715 / 306 / 168 / 66
 * Variant 1: 10k / 4.3k / 1k (~512 / ~308 / ~93)
 * Variant 2: 4.7k / 2.2k / direct (~327 / ~184 / ~0) */
#define KEYPAD_VARIANT        0

#if KEYPAD_VARIANT == 0
#define KEY_ADC_NONE_MIN      715U    /* 715..1023 : Idle (expected 1023) */
#define KEY_ADC_MINUS_MIN     306U    /* 306..714  : '-'  (expected 407)  */
#define KEY_ADC_MENU_MIN      168U    /* 168..305  : 'OK' (expected 204)  */
#define KEY_ADC_CHORD_MIN     66U     /*  66..167  : '-+OK' chord (expected 132) */
                                      /*   0..65   : '+'  (expected 0)    */
#elif KEYPAD_VARIANT == 1
#define KEY_ADC_NONE_MIN      768U
#define KEY_ADC_MINUS_MIN     410U
#define KEY_ADC_MENU_MIN      200U
#define KEY_ADC_CHORD_MIN     0U
#elif KEYPAD_VARIANT == 2
#define KEY_ADC_NONE_MIN      675U
#define KEY_ADC_MINUS_MIN     255U
#define KEY_ADC_MENU_MIN      100U
#define KEY_ADC_CHORD_MIN     0U
#else
#error "KEYPAD_VARIANT must be 0, 1, or 2"
#endif

/* Learned keypad ("KEYS" mode) and scanning timings */
#define KEY_LEARNED_MAGIC     0x4B31U   /* "K1" marker stored in Flash */
#define KEY_LEARN_HOLD_MS     1000UL
#define KEY_LEARN_STABLE      3U        /* Max ADC count drift while holding */
#define KEY_LEARN_MIN_GAP     5U        /* Min separation between single key and other states */
#define KEY_LEARN_IDLE_MIN    700U
#define KEY_LEARN_PRESS_DROP  20U
#define KEY_DIRECT_GND_MAX    15U       /* '+' reading <= 15 indicates direct-to-GND switch */
#define KEY_SCAN_MS           5UL       /* 200 Hz keypad poll rate */
#define KEY_DEBOUNCE_SCANS    2U        /* 10 ms debounce */
#define KEY_REPEAT_DELAY_MS   400UL
#define KEY_REPEAT_MS         80UL      /* 12.5 Hz auto-repeat */
#define KEY_LONG_MS           3000UL    /* Hold OK 3 s to clear LOC3 */

/* ---- Display Smoothing Filter (Normal Run Display Only) ----------------- */
#define V_SNAP_DV             30        /* 3.0 V step seen twice snaps immediately */
#define V_DEAD_DV             5         /* 0.5 V display hysteresis */
#define A_SNAP_CA             30        /* 0.30 A step seen twice snaps immediately */
#define A_DEAD_CA             4         /* 0.04 A display hysteresis */
#define DISPLAY_BRIGHTNESS    4U        /* TM1637 brightness (0..7) */

/* ---- Protection State Machine Timers ------------------------------------ */
#define TRIP_INRUSH_BLOCKS    2U        /* Consecutive 20 ms blocks to trip inrush OC */
#define VDD_MIN_MV            2900U     /* Below 2.9 V ADC supply is out of spec -> E-SE */
#define TRIP_V_BLOCKS         3U        /* Consecutive 20 ms blocks (60 ms) for UV/OV trip */
#define DSP_ALIVE_MS          100UL     /* Stalled sensing threshold -> E-SE */
#define WDG_DSP_STALL_MS      300UL     /* Starve watchdog if sensing stalls this long */
#define TRIP_SHOW_MS          3000UL    /* Fault display duration */
#define HEALTHY_CLEAR_MS      180000UL  /* 3 min healthy run clears OC fail counter */
#define LOCKOUT_BEEP_MS       30000UL   /* LOC3 reminder beep interval */

/* ---- Non-Volatile Flash Pages (Dual Alternating 64-Byte Pages) ---------- */
#define NVM_PAGE_A_ADDR       0x08003F80UL
#define NVM_PAGE_B_ADDR       0x08003FC0UL
#define NVM_FLASH_LIMIT       0x3F80UL

/* ---- Uncalibrated Sensor Defaults --------------------------------------- */
#define DEF_CAL_V_Q12         4096U     /* 1.0000x nominal gain trim */
#define DEF_CAL_A_Q12         4096U
#define DEF_ZERO_Q6           0U

/* ---- Factory Default Protection Parameters ------------------------------ */
#define DEF_OV_V              245U      /* P01: Over-voltage trip (V) */
#define DEF_UV_V              180U      /* P02: Under-voltage trip (V) */
#define DEF_HYS_V             10U       /* P03: Recovery hysteresis (V) */
#define DEF_OC_CA             140U      /* P04: Running over-current limit (0.01 A) */
#define DEF_INR_X10           25U       /* P05: Startup inrush multiplier (0.1x) */
#define DEF_TIN_DS            15U       /* P06: Startup inrush window (0.1 s) */
#define DEF_TOC_DS            5U        /* P07: Running OC trip delay (0.1 s) */
#define DEF_DELAY_MIN         5U        /* P08: Anti-short-cycle restart delay (min) */
#define DEF_RET_CNT           3U        /* P09: Consecutive OC trips before LOC3 */

/* ---- MCU Register Bits & RISC-V CPU Helpers ----------------------------- */
#define REG_MSTATUS_IRQ_BITS  0x88UL

/* Clear INTSYSCR (CSR 0x804) so HPE and hardware nesting stay disabled. */
static inline void cpu_hpe_off(void)
{
    __asm__ volatile(ADD_ARCH_ZICSR "csrw 0x804, %0" : : "r"(0));
}

/* Save mstatus MIE/MPIE bits, disable global IRQs, and restore exact prior state. */
static inline uint32_t cpu_irq_save(void)
{
    uint32_t m;
    __asm__ volatile(ADD_ARCH_ZICSR "csrr %0, mstatus" : "=r"(m));
    __asm__ volatile(ADD_ARCH_ZICSR "csrw mstatus, %0" : : "r"(m & ~REG_MSTATUS_IRQ_BITS));
    return m;
}

static inline void cpu_irq_restore(uint32_t saved)
{
    uint32_t m;
    __asm__ volatile(ADD_ARCH_ZICSR "csrr %0, mstatus" : "=r"(m));
    __asm__ volatile(ADD_ARCH_ZICSR "csrw mstatus, %0"
                     : : "r"((m & ~REG_MSTATUS_IRQ_BITS) | (saved & REG_MSTATUS_IRQ_BITS)));
}

/* AFIO */
#define REG_AFIO_PA12_REMAP       (1UL << 15) /* PCFR1: 0 = PA1/PA2 as GPIO/ADC */

/* SysTick */
#define REG_SYSTICK_ENABLE        (1UL << 0)
#define REG_SYSTICK_IRQ_ENABLE    (1UL << 1)
#define REG_SYSTICK_CLK_HCLK      (1UL << 2)  /* 1 = HCLK (48 MHz), 0 = HCLK/8 */

/* Independent Watchdog (IWDG) */
#define REG_IWDG_KEY_UNLOCK       0x5555U     /* Enable writes to PSCR/RLDR */
#define REG_IWDG_KEY_RELOAD       0xAAAAU     /* Reload watchdog counter */
#define REG_IWDG_KEY_START        0xCCCCU     /* Start watchdog */
#define REG_IWDG_BUSY_MASK        0x3U        /* STATR: PVU | RVU update busy */

/* Flash Controller */
#define REG_FLASH_KEY1            0x45670123UL
#define REG_FLASH_KEY2            0xCDEF89ABUL
#define REG_FLASH_CTLR_START      (1UL << 6)
#define REG_FLASH_CTLR_LOCK       (1UL << 7)
#define REG_FLASH_CTLR_FLOCK      (1UL << 15)
#define REG_FLASH_CTLR_FTPG       (1UL << 16) /* Fast 64-byte page program */
#define REG_FLASH_CTLR_FTER       (1UL << 17) /* Fast 64-byte page erase */
#define REG_FLASH_CTLR_BUFLOAD    (1UL << 18) /* Latch 32-bit word into buffer */
#define REG_FLASH_CTLR_BUFRST     (1UL << 19) /* Reset page latch buffer */
#define REG_FLASH_STATR_BUSY      (1UL << 0)

/* ADC1 */
#define REG_ADC_CTLR1_SCAN        (1UL << 8)
#define REG_ADC_CTLR2_JEXTSEL_SW  (7UL << 12) /* Injected trigger = software */
#define REG_ADC_CTLR2_JEXTTRIG    (1UL << 15)
#define REG_ADC_CTLR2_JSWSTART    (1UL << 21)
#define REG_ADC_STATR_JEOC        (1UL << 2)
#define REG_ADC_SAMPTR_BITS       3U
#define REG_ADC_RSQR1_LEN_SHIFT   20U
#define REG_ADC_RSQR3_SLOT_SHIFT  5U
#define REG_ADC_ISQR_JSQ4_SHIFT   15U

/* TIM1 */
#define REG_TIM1_MMS_UPDATE       (2U << 4)   /* Update event drives TRGO */

#endif /* CONFIG_H */
