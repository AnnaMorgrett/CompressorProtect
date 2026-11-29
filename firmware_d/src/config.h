/* [#01] config.h - Hardware pin map, ADC/clock constants, feature switches, register bits, and defaults.
 * Target MCU: WCH CH32V003A4M6 (SOP16 package, 48 MHz RISC-V core, 16 KB Flash, 2 KB SRAM).
 * Board Revision: EasyEDA V1.0 SOP16 schematic. */
#ifndef CONFIG_H
#define CONFIG_H

#if defined(__has_include) && __has_include("ch32fun.h")
#include "ch32fun.h"
#else
#include "ch32v003fun.h"
#endif
#include <stdint.h>
#include <stdbool.h>

/* A "feature switch" is a number you can change: 1 = ON, 0 = OFF. The code listens to these at build time. */
/* ---- Feature Switches --------------------------------------------------- */
#define ENABLE_CT 1       /* 1 = Enable ZHT103 current transformer sensing on PA1 */
#define ENABLE_NTC 0      /* 0 = Disabled: NTC1/NTC2 headers sit on PC2/PC1 (no ADC hardware) */
#define ENABLE_SWIO_LOG 0 /* 1 = Print live telemetry over SWIO debug printf (500 ms interval) */

#if ENABLE_NTC
#error "NTC pins PC1/PC2 have no ADC channel on the CH32V003A4M6. Rewire first."
#endif

/* PIN MAP: every PIN_xxx below is a nickname for one physical leg of the chip, matching your PCB.
 * If you ever move a wire on the board, change the nickname here and nowhere else.
 * (Names like PC3, PD4 mean "Port C pin 3", "Port D pin 4" - the chip's own naming.) */
/* ---- EasyEDA V1.0 SOP16 Pin Map ----------------------------------------- */
#define PIN_BUZZER PC0 /* Active-high NPN driver (Q1 S8050) for piezo buzzer         */
#define PIN_TM_DIO PC3 /* TM1637 4-digit LED display Data I/O line (push-pull)       */
#define PIN_TM_CLK PC4 /* TM1637 4-digit LED display Clock line (push-pull)          */
#define PIN_CAL PC6    /* Calibration header H1 pin 3: pull to GND at boot = CAL mode*/
#define PIN_RELAY PD4  /* Active-high NPN driver (Q2 S8050) for compressor relay     */
#define PIN_LED PD5    /* Front-panel status indicator LED1 (active high)            */
#define PIN_KEY PD6    /* Analog ADC6: 3-button resistor ladder ('-', 'OK', '+')     */
#define PIN_VAC PA2    /* Analog ADC0: AC mains voltage sense from ZMPT101B          */
#define PIN_CT PA1     /* Analog ADC1: Compressor current sense from ZHT103 CT       */
/* Note: Unused header pins PC1, PC2, and PC7 are configured as internal pull-up inputs.   */

/* The ADC (Analog-to-Digital Converter) turns a voltage on a pin into a number 0..1023.
 * The chip has several ADC "channels"; each pin has a fixed channel (see the datasheet pin table). */
/* ---- ADC Channel Numbers (CH32V003 Hardware Mapping) -------------------- */
#define ADC_CH_VAC 0  /* PA2 -> ADC Channel 0 */
#define ADC_CH_CT 1   /* PA1 -> ADC Channel 1 */
#define ADC_CH_KEY 6  /* PD6 -> ADC Channel 6 */
#define ADC_CH_VREF 8 /* Internal 1.20 V bandgap reference -> ADC Channel 8 */

#if ENABLE_CT
#define ADC_NCH 2 /* Regular DMA scan converts 2 channels per trigger: VAC, then CT */
#else
#define ADC_NCH 1 /* Regular DMA scan converts 1 channel per trigger: VAC only      */
#endif

/* ---- System Clock, Sampling & Watchdog Timing --------------------------- */
#define SYSCLK_HZ ((uint32_t)FUNCONF_SYSTEM_CORE_CLOCK) /* Taken from funconfig.h so code and clock can never disagree */
/* WHY 6400? The mains swings up/down 50 times per second. 6400 / 50 = 128 snapshots per wave.
 * 128 is a power of two, which makes the math fast for a small chip with no divide instruction. */
#define SAMPLE_RATE_HZ 6400UL                  /* 6400 Hz per channel = 128 samples per 50 Hz AC cycle */
#define SAMPLES_PER_BLOCK 128U                 /* 128 samples @ 6400 Hz = exactly 20 ms (1 AC cycle)   */
#define WIN_BLOCKS 4U                          /* Accuracy window: 4 cycles (80 ms) - cuts HSI/mains-frequency leakage ~4x */
#define BLOCK_MS 20U                           /* Duration of one DMA half-buffer block in milliseconds*/
#define ADC_SAMPLE_TIME_CODE 4U                /* 4 = 43 ADC clock cycles @ 12 MHz (safe for <= 6k imp)*/
#define ADC_WARMUP_BLOCKS 5U                   /* Ignore first 5 blocks (100 ms) while DC-bias caps settle */
#define SYSTICK_TICKS_1MS (SYSCLK_HZ / 1000UL) /* 48,000 clock ticks per 1 ms SysTick interrupt        */
#define IWDG_PRESCALER_CODE 4U                 /* Independent Watchdog clock: 128 kHz LSI / 64 = 2 kHz */
#define IWDG_RELOAD_TICKS 2000U                /* 2000 ticks @ 2 kHz = 1.0 second watchdog reset timeout */

_Static_assert(FUNCONF_SYSTEM_CORE_CLOCK == 48000000UL, "funconfig.h must select 48 MHz (HSI + PLL x2)");
_Static_assert((FUNCONF_SYSTEM_CORE_CLOCK % SAMPLE_RATE_HZ) == 0UL, "TIM1 period must be an integer");
_Static_assert(SAMPLES_PER_BLOCK == 128U && WIN_BLOCKS == 4U, "adc_dsp.c shifts assume 128 samples x 4 blocks");

/* "Front end" = the small circuit between the dangerous mains and the chip pin.
 * It shrinks 220 V down to a few millivolts. The code needs to know HOW MUCH it shrinks, so these
 * resistor values must match what is physically soldered on your board. */
/* ---- Analog Front-End Hardware Values (Sets Nominal Uncalibrated Gain) --
 * VAC divider (EasyEDA V1.0 BOM): Mains -> R14 (820 kOhm) -> ZMPT101B (1:1) -> Burden R8 (100 Ohm) -> PA2.
 * Note (REQ-06): Do NOT change FE_R14_OHM / FE_R8_OHM until physical PCB resistors are reworked
 *                (e.g., R14 = 220 kOhm 1/2W, R8 = 680 Ohm) and recalibrated via Mode 3 (C-0 / C-V).
 * CT sensor:   Load current -> ZHT103 (2000:1) -> Burden R2 (100 Ohm) -> PA1. */
#define FE_R14_OHM 820000UL /* ZMPT101B primary series resistor (Ohms) */
#define FE_R8_OHM 100UL     /* ZMPT101B secondary burden resistor (Ohms) */
#define FE_CT_RATIO 2000UL  /* ZHT103 current transformer turns ratio (2000:1) */
#define FE_R2_OHM 100UL     /* ZHT103 secondary burden resistor (Ohms) */
#define RMS_AVG_BLOCKS 4U   /* Number of 20 ms AC cycles averaged during C-0 zero-floor capture */

/* "Q8 fixed point" in plain words: the chip is slow with decimals (1.5), so we store 1.5 as 1.5 x 256 = 384
 * and remember to divide by 256 later. Same trick: "Q12" = x4096, "Q6" = x64. */
/* Nominal conversion gains in Q8 fixed-point (multiply by 256 for integer precision):
 * - DEF_GAIN_V_Q8 converts pin mV RMS -> 0.1 V units (decivolts, dV)
 * - DEF_GAIN_A_Q8 converts pin mV RMS -> 0.01 A units (centiamps, cA) */
#define DEF_GAIN_V_Q8 ((256UL * FE_R14_OHM) / (FE_R8_OHM * 100UL))
#define DEF_GAIN_A_Q8 ((256UL * FE_CT_RATIO) / (FE_R2_OHM * 10UL))

/* The 3 buttons share ONE pin. Each button puts a different resistor in the circuit, so the pin voltage (and the
 * ADC number) is different for each button. The code reads the number and guesses which button it is. */
/* ---- Front-Panel Keypad Thresholds (10-bit ADC on PD6 w/ 10k Pull-Up) ---
 * Expected ADC readings: No key = ~1023, '-' (4.7k) = ~327, 'OK' (2.2k) = ~184, '+' (0..1k) = ~25..93 */
#define KEY_ADC_NONE_MIN 720U     /* >= 720: No button pressed */
#define KEY_ADC_MINUS_MIN 255U    /* 255..719: Left '-' button */
#define KEY_ADC_MENU_MIN 115U     /* 115..254: Center 'OK' / Menu button */
#define KEY_SCAN_MS 5UL           /* Poll keypad every 5 ms (200 Hz scan rate) */
#define KEY_DEBOUNCE_SCANS 2U     /* Require 2 identical scans (10 ms) to accept a key press */
#define KEY_REPEAT_DELAY_MS 400UL /* Hold '-' or '+' for 400 ms before auto-repeat begins */
#define KEY_REPEAT_MS 80UL        /* Auto-repeat rate while held: 1 step every 80 ms (12.5 Hz) */
#define KEY_LONG_MS 3000UL        /* Hold 'OK' for 3.0 seconds to clear LOC3 over-current lockout */

/* The raw measurement jitters a little (220.1, 219.9, 220.2...). These numbers make the display calm:
 * small wiggles are ignored, big real changes show immediately. This only affects the DISPLAY, never the trip. */
/* ---- Running Display Filter Tuning (Mode 1 Normal Run Only) ------------- */
#define V_SNAP_DV 20          /* 2.0 V: If voltage jumps > 2.0 V, display snaps immediately */
#define V_DEAD_DV 3           /* 0.3 V: Ignore tiny <= 0.3 V fluctuations to prevent flicker */
#define A_SNAP_CA 20          /* 0.20 A: If current jumps > 0.20 A, display snaps immediately */
#define A_DEAD_CA 3           /* 0.03 A: Ignore tiny <= 0.03 A fluctuations to prevent flicker */
#define DISPLAY_BRIGHTNESS 4U /* TM1637 LED brightness level (0 = dimmest, 7 = brightest) */

/* Timing numbers for the protection logic. Times are in milliseconds (ms): 1000 ms = 1 second. */
/* ---- Protection State Machine Timers ------------------------------------ */
#define TRIP_V_BLOCKS 3U          /* UV/OV must persist 3 consecutive 20 ms blocks (60 ms) before trip; 1 = old instant trip */
#define DSP_ALIVE_MS 100UL        /* No new RMS block for 100 ms = sensing dead -> relay OFF (E-SE) */
#define WDG_DSP_STALL_MS 300UL    /* Watchdog is NOT fed if sensing has been dead this long -> forced reset */
#define TRIP_SHOW_MS 3000UL       /* Show fault code ("E-UV", "E-OV", "E-OC") for 3 seconds */
#define HEALTHY_CLEAR_MS 180000UL /* 3 minutes (180,000 ms) of fault-free run resets OC trip counter */
#define LOCKOUT_BEEP_MS 30000UL   /* Repeat warning double-beep every 30 seconds while in LOC3 */

/* ---- Uncalibrated sensor defaults (used when Flash is blank; run the CAL wizard on every new board) */
#define DEF_CAL_V_Q12 4096U /* 1.0000x voltage trim (nominal gain from FE_R14/FE_R8) */
#define DEF_CAL_A_Q12 4096U /* 1.0000x current trim */
#define DEF_ZERO_Q6 0U      /* No zero-input noise floor subtracted until C-0 is run */

/* These are the values the chip uses the very first time (or after "rSt" reset in the Settings menu).
 * The user can change them later with the buttons. */
/* ---- Factory Default Protection Settings (Indonesia 220 V / 50 Hz) ------ */
#define DEF_OV_V 245U    /* P01: Over-voltage trip threshold = 245 V */
#define DEF_UV_V 180U    /* P02: Under-voltage trip threshold = 180 V */
#define DEF_HYS_V 10U    /* P03: Recovery hysteresis = 10 V (must reach 190..235 V to start) */
#define DEF_OC_CA 140U   /* P04: Running over-current limit = 1.40 A (140 x 0.01 A) */
#define DEF_INR_X10 25U  /* P05: Startup inrush multiplier = 2.5x (2.5 x 1.40 A = 3.50 A) */
#define DEF_TIN_DS 15U   /* P06: Startup inrush window = 1.5 s (15 x 0.1 s) */
#define DEF_TOC_DS 5U    /* P07: Running over-current trip delay = 0.5 s (5 x 0.1 s) */
#define DEF_DELAY_MIN 5U /* P08: Compressor anti-short-cycle startup delay = 5 minutes */
#define DEF_RET_CNT 3U   /* P09: Consecutive OC trips allowed before permanent LOC3 lockout */

/* ============================================================================
 * HARDWARE REGISTER BIT DEFINITIONS & CPU HELPERS (CH32V003 Datasheet)
 * Rule: no unexplained "1UL << 15" or "0x804" anywhere else in the codebase.
 * Names are prefixed REG_ so they never clash with ch32fun.
 * ============================================================================ */

/* ---- CPU: interrupt system control ---------------------------------------- */
/* INTSYSCR is CSR 0x804. Value 0 = HPE (hardware stacking) and hardware nesting OFF, so GCC's normal
 * interrupt prologue saves every register (ch32fun notes: HPE does not preserve s0/s1). */
static inline void cpu_hpe_off(void)
{
    __asm__ volatile("csrw 0x804, %0" : : "r"(0));
}

/* ---- AFIO ------------------------------------------------------------------ */
#define REG_AFIO_PA12_REMAP (1UL << 15) /* PCFR1: 1 = PA1/PA2 become crystal pins; 0 = normal GPIO/ADC */

/* ---- SysTick (CTLR bits) --------------------------------------------------- */
#define REG_SYSTICK_ENABLE (1UL << 0)     /* Counter enable                          */
#define REG_SYSTICK_IRQ_ENABLE (1UL << 1) /* Interrupt on compare match              */
#define REG_SYSTICK_CLK_HCLK (1UL << 2)   /* 1 = count at HCLK (48 MHz), 0 = HCLK/8  */

/* ---- Independent watchdog -------------------------------------------------- */
#define REG_IWDG_KEY_UNLOCK 0x5555U /* Allow writing PSCR / RLDR               */
#define REG_IWDG_KEY_RELOAD 0xAAAAU /* "Kick": reload the counter              */
#define REG_IWDG_KEY_START 0xCCCCU  /* Start counting                          */
#define REG_IWDG_BUSY_MASK 0x3U     /* STATR bits PVU | RVU: register update still running */

/* ---- Flash controller (FLASH->CTLR / STATR) -------------------------------- */
#define REG_FLASH_KEY1 0x45670123UL        /* Unlock key 1 (KEYR and MODEKEYR)       */
#define REG_FLASH_KEY2 0xCDEF89ABUL        /* Unlock key 2                           */
#define REG_FLASH_CTLR_START (1UL << 6)    /* Start erase / program                  */
#define REG_FLASH_CTLR_LOCK (1UL << 7)     /* Normal flash lock                      */
#define REG_FLASH_CTLR_FLOCK (1UL << 15)   /* Fast-mode lock                         */
#define REG_FLASH_CTLR_FTPG (1UL << 16)    /* Fast page program (64 bytes)           */
#define REG_FLASH_CTLR_FTER (1UL << 17)    /* Fast page erase (64 bytes)             */
#define REG_FLASH_CTLR_BUFLOAD (1UL << 18) /* Latch one word into the page buffer    */
#define REG_FLASH_CTLR_BUFRST (1UL << 19)  /* Clear the page buffer                  */
#define REG_FLASH_STATR_BUSY (1UL << 0)    /* Operation in progress                  */

/* ---- ADC ------------------------------------------------------------------- */
#define REG_ADC_CTLR1_SCAN (1UL << 8)        /* Scan mode over the regular sequence      */
#define REG_ADC_CTLR2_JEXTSEL_SW (7UL << 12) /* Injected group trigger = software        */
#define REG_ADC_CTLR2_JEXTTRIG (1UL << 15)   /* Enable injected trigger                  */
#define REG_ADC_CTLR2_JSWSTART (1UL << 21)   /* Start injected conversion now            */
#define REG_ADC_STATR_JEOC (1UL << 2)        /* Injected conversion finished             */
#define REG_ADC_SAMPTR_BITS 3U               /* Bits per channel in SAMPTR2              */
#define REG_ADC_RSQR1_LEN_SHIFT 20U          /* RSQR1: sequence length - 1 field         */
#define REG_ADC_RSQR3_SLOT_SHIFT 5U          /* RSQR3: bits per sequence slot            */
#define REG_ADC_ISQR_JSQ4_SHIFT 15U          /* ISQR: channel number of a 1-step injected group */

/* ---- TIM1 ------------------------------------------------------------------ */
#define REG_TIM1_MMS_UPDATE (2U << 4) /* CTLR2 MMS = 010: update event drives TRGO (ADC trigger) */

#endif /* CONFIG_H */