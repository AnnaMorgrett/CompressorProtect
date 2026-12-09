/* system.h - Shared types, math utilities, global state, and module APIs. */
#ifndef SYSTEM_H
#define SYSTEM_H

#include "config.h"

/* Persistent settings stored across two alternating 64-byte Flash pages.
 * Binary layout is fixed to preserve saved calibrations across updates. */
typedef struct __attribute__((aligned(4))) {
    uint16_t ov_v;        /* P01: Over-voltage trip limit (V) */
    uint16_t uv_v;        /* P02: Under-voltage trip limit (V) */
    uint16_t hys_v;       /* P03: Voltage recovery hysteresis (V) */
    uint16_t oc_ca;       /* P04: Running over-current limit (0.01 A) */
    uint16_t inr_x10;     /* P05: Startup inrush multiplier (0.1x) */
    uint16_t tin_ds;      /* P06: Startup inrush window (0.1 s) */
    uint16_t toc_ds;      /* P07: Running OC trip delay (0.1 s) */
    uint16_t delay_min;   /* P08: Restart delay countdown (minutes) */
    uint16_t ret_cnt;     /* P09: Consecutive OC trips before LOC3 */
    uint16_t rsv_p10;     /* Reserved (former NTC parameter) */
    uint16_t rsv_p11;     /* Reserved (former NTC hysteresis) */
    uint16_t cal_v_q12;   /* AC voltage gain trim (Q12, 4096 = 1.0x) */
    uint16_t cal_a_q12;   /* AC current gain trim (Q12, 4096 = 1.0x) */
    uint16_t zero_v_q6;   /* Voltage zero-input noise floor (Q6 counts) */
    uint16_t zero_a_q6;   /* Current zero-input noise floor (Q6 counts) */
    uint16_t oc_fail;     /* Persistent consecutive OC trip counter */
    uint16_t version;     /* Struct version tag (NVM_VERSION) */
    uint16_t key_ok;      /* KEY_LEARNED_MAGIC when keypad is learned */
    uint16_t key_adc[8];  /* Learned ADC counts per 3-bit key mask */
    uint16_t spare[3];
    uint16_t seq_lo;      /* Monotonic save sequence counter, low 16 bits */
    uint16_t seq_hi;      /* Monotonic save sequence counter, high 16 bits */
    uint16_t crc;         /* CRC-16/CCITT-FALSE over bytes 0..61 */
} SystemConfig_t;

_Static_assert(sizeof(SystemConfig_t) == 64, "SystemConfig_t must fill one 64-byte Flash page");

/* Live sensor telemetry updated every 20 ms from the DMA1 Channel 1 ISR. */
typedef struct {
    volatile uint16_t vac_raw_dv;    /* Unfiltered 20 ms RMS voltage in 0.1 V (fast trips) */
    volatile uint16_t vac_disp_dv;   /* Smoothed voltage in 0.1 V (RUN display) */
    volatile uint16_t i_raw_ca;      /* Unfiltered 20 ms RMS current in 0.01 A (fast trips) */
    volatile uint16_t i_disp_ca;     /* Smoothed current in 0.01 A (RUN display) */
    volatile uint32_t vac_rms_q10;   /* Raw 20 ms AC RMS voltage (Q10 ADC counts) */
    volatile uint32_t ct_rms_q10;    /* Raw 20 ms AC RMS current (Q10 ADC counts) */
    volatile uint16_t vac_win_dv;    /* 16-cycle (320 ms) RMS voltage in 0.1 V */
    volatile uint16_t i_win_ca;      /* 16-cycle (320 ms) RMS current in 0.01 A */
    volatile uint16_t vdd_mv;        /* Measured VDD supply in mV (via VREFINT) */
    volatile uint32_t blocks;        /* Completed 20 ms RMS blocks since boot */
} SensorData_t;

typedef enum {
    FAULT_NONE = 0,
    FAULT_UV,
    FAULT_OV,
    FAULT_OC,
    FAULT_OT,
    FAULT_SENSOR
} FaultCode_t;

typedef enum {
    MODE_PROTECT,
    MODE_SETTINGS,
    MODE_CAL,
    MODE_SCAN,
    MODE_KEYS
} AppMode_t;

typedef enum {
    KEY_EVT_NONE = 0,
    KEY_EVT_MINUS,
    KEY_EVT_PLUS,
    KEY_EVT_OK,
    KEY_EVT_OK_LONG
} KeyEvent_t;

typedef enum {
    LED_OFF = 0,
    LED_ON,
    LED_SLOW,
    LED_FAST,
    LED_DOUBLE
} LedMode_t;

typedef enum {
    BEEP_NONE = 0,
    BEEP_CONFIRM,
    BEEP_ALERT,
    BEEP_LOCK
} BeepPattern_t;

/* Bench ADC scan snapshot for one sensor channel. */
typedef struct {
    uint16_t dc;        /* 320 ms mean sample (ideal midpoint ~512) */
    uint16_t lo;        /* Minimum raw sample since last peak reset */
    uint16_t hi;        /* Maximum raw sample since last peak reset */
    uint16_t rms_x100;  /* 320 ms AC RMS in hundredths of an ADC count */
} ScanCh_t;

extern SystemConfig_t      g_cfg;
extern SensorData_t        g_sens;
extern volatile uint32_t   g_ms;
extern volatile AppMode_t  g_mode;
extern volatile bool       g_block_ready;

/* ---- Shared Inline Math Helpers ----------------------------------------- */
static inline uint16_t math_median3(uint16_t a, uint16_t b, uint16_t c)
{
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) b = (a > c) ? a : c;
    return b;
}

static inline uint16_t math_abs_diff_u16(uint16_t a, uint16_t b)
{
    return (a > b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
}

static inline int32_t math_abs_i32(int32_t v)
{
    return (v < 0) ? -v : v;
}

static inline uint16_t math_clamp_u16(int32_t v, uint16_t lo, uint16_t hi)
{
    if (v < (int32_t)lo) return lo;
    if (v > (int32_t)hi) return hi;
    return (uint16_t)v;
}

/* ---- hal_sys.c ---------------------------------------------------------- */
void        hal_init(void);
void        hal_wdg_kick(void);
bool        hal_vdd_ok(void);
bool        hal_dsp_alive(void);
void        hal_relay_set(bool on);
bool        hal_relay_is_on(void);
void        hal_log(void);

/* ---- nvm_flash.c -------------------------------------------------------- */
void        nvm_params_defaults(SystemConfig_t *c);
void        nvm_load(void);
bool        nvm_save(void);
void        nvm_clear_fail(void);

/* ---- adc_dsp.c ---------------------------------------------------------- */
void        adc_init(void);
void        adc_start(void);
void        adc_process_pending(void);
void        adc_resync(void);
void        adc_filter_reset(void);
void        adc_service(void);
uint16_t    adc_read_injected(uint8_t channel);
void        adc_scan_enable(bool on);
void        adc_scan_reset_peaks(void);
void        adc_scan_read(uint8_t ch, ScanCh_t *out);
uint16_t    adc_measure_noise_q6(uint8_t which); /* Averages 8 cycles (160 ms) for C-0 */

/* ---- display_tm1637.c --------------------------------------------------- */
void        display_init(void);
void        display_text(const char *s);
void        display_uint(uint16_t v);
void        display_uint_pad4(uint16_t v);
void        display_labeled(char label, uint16_t v);
void        display_mmss(uint16_t seconds);
void        display_flush(void);

/* ---- input_alerts.c ----------------------------------------------------- */
void        input_init(void);
void        input_poll(void);
KeyEvent_t  input_get_event(void);
bool        input_is_repeating(void);
void        input_wait_release(void);
uint16_t    input_debug_raw(void);
bool        input_menu_held_at_boot(void);
bool        input_scan_held_at_boot(void);
bool        input_minus_held_at_boot(void);
bool        input_plus_held_at_boot(void);
void        alerts_set_led(LedMode_t m);
void        alerts_beep(BeepPattern_t p);
void        alerts_tick_1ms(void);

/* ---- fsm_protect.c ------------------------------------------------------ */
void        fsm_init(void);
void        fsm_step(void);
void        fsm_on_block(const SensorData_t *s);

/* ---- menu_cal.c --------------------------------------------------------- */
/* Boot-locked service modes: out-of-line and noreturn so they never return to main(). */
__attribute__((noinline, noreturn)) void mode_settings(void);
__attribute__((noinline, noreturn)) void mode_cal(void);
__attribute__((noinline, noreturn)) void mode_scan(void);
__attribute__((noinline, noreturn)) void mode_keys(void);

#endif /* SYSTEM_H */
