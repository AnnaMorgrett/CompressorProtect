/* funconfig.h - ch32fun library build configuration for CH32V003A4M6. */
#ifndef _FUNCONFIG_H
#define _FUNCONFIG_H

#define CH32V003                  1

/* Clock: 24 MHz internal HSI * PLL(2) = 48 MHz. Keep HSE off so PA1/PA2 stay free for ADC. */
#define FUNCONF_USE_HSI           1
#define FUNCONF_USE_HSE           0
#define FUNCONF_USE_PLL           1
#define FUNCONF_HSITRIM           0x10       /* Factory midpoint calibration trim */
#define FUNCONF_SYSTEM_CORE_CLOCK 48000000
#define FUNCONF_USE_CLK_SEC       0
#define FUNCONF_HSE_BYPASS        0

/* Interrupt & timing stability (must match hal_sys.c SysTick configuration) */
#define FUNCONF_SYSTICK_USE_HCLK  1          /* Run SysTick at HCLK (48 MHz) for exact Delay_Us/Ms */
#define FUNCONF_ENABLE_HPE        0          /* Standard GCC ISR ABI (HPE skips saving s0/s1) */
#define FUNCONF_TINYVECTOR        0          /* Full NVIC vector table for DMA1_Ch1 & SysTick */
#define FUNCONF_CUSTOM_MTVEC      0
#define FUNCONF_DEBUG_HARDFAULT   0          /* Let IWDG reset the MCU instead of halting on fault */

/* Debug printing over SWIO (UART TX shares PD5 with Status LED, so UART printf stays off) */
#define FUNCONF_USE_DEBUGPRINTF   1
#define FUNCONF_USE_UARTPRINTF    0
#define FUNCONF_NULL_PRINTF       0

#endif /* _FUNCONFIG_H */
