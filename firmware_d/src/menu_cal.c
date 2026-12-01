/* menu_cal.c - Service modes: Settings ("Sett"), Calibration ("C-0"/"C-V"/"C-A"),
 * Bench ADC Scan ("SCAn"), and Keypad Learning Wizard ("KEYS"). */
#include "system.h"
#include <stddef.h>

#define CAL_ZERO_MAX_Q6 300U    /* Reject C-0 if live AC mains (~>4.7 counts) is connected */
#define SCAN_LABEL_MS   800UL
#define SCAN_VALUE_MS   2200UL

typedef enum { FMT_UINT = 0, FMT_MINUTES, FMT_AMPS } ParamFmt_t;

typedef struct {
    uint8_t  idx;   /* Index into contiguous P01..P09 uint16_t fields of g_cfg */
    uint8_t  step;
    uint8_t  fmt;
    uint16_t min;
    uint16_t max;
} Param_t;

#define CFG_IDX(field) ((uint8_t)(offsetof(SystemConfig_t, field) / sizeof(uint16_t)))
_Static_assert(offsetof(SystemConfig_t, ret_cnt) - offsetof(SystemConfig_t, ov_v) == 8U * sizeof(uint16_t),
               "P01..P09 must remain contiguous uint16_t fields in SystemConfig_t");

static const Param_t k_params[] = {
    { CFG_IDX(ov_v),      1U, FMT_UINT,    230U, 270U }, /* P01: Over-voltage trip (V) */
    { CFG_IDX(uv_v),      1U, FMT_UINT,    140U, 210U }, /* P02: Under-voltage trip (V) */
    { CFG_IDX(hys_v),     1U, FMT_UINT,      2U,  20U }, /* P03: Voltage hysteresis (V) */
    { CFG_IDX(oc_ca),     5U, FMT_AMPS,     50U, 999U }, /* P04: Running over-current (0.01 A) */
    { CFG_IDX(inr_x10),   1U, FMT_UINT,     15U,  50U }, /* P05: Inrush multiplier (0.1x) */
    { CFG_IDX(tin_ds),    1U, FMT_UINT,      5U,  50U }, /* P06: Inrush window (0.1 s) */
    { CFG_IDX(toc_ds),    1U, FMT_UINT,      1U,  50U }, /* P07: Running OC delay (0.1 s) */
    { CFG_IDX(delay_min), 1U, FMT_MINUTES,   1U,  10U }, /* P08: Restart delay (minutes) */
    { CFG_IDX(ret_cnt),   1U, FMT_UINT,      1U,   5U }, /* P09: OC trips before LOC3 */
};

#define N_PARAMS   ((uint8_t)(sizeof(k_params) / sizeof(k_params[0])))
#define ITEM_SAVE  N_PARAMS
#define ITEM_RST   (N_PARAMS + 1U)
#define ITEM_TOTAL (N_PARAMS + 2U)

__attribute__((noinline)) static void ui_idle(void)
{
    hal_wdg_kick();
    adc_service();
    input_poll();
    display_flush();
}

static void wait_ms(uint32_t ms)
{
    uint32_t t0 = g_ms;
    while ((uint32_t)(g_ms - t0) < ms) {
        ui_idle();
    }
}

static void flash_message(const char *s, uint32_t ms)
{
    display_text(s);
    wait_ms(ms);
}

static void wait_ok(const char *label)
{
    display_text(label);
    input_wait_release();
    while (input_get_event() != KEY_EVT_OK) {
        ui_idle();
    }
}

static __attribute__((noreturn)) void halt_with(const char *msg, LedMode_t led)
{
    hal_relay_set(false);
    alerts_set_led(led);
    display_text(msg);
    for (;;) {
        ui_idle();
        hal_relay_set(false);
    }
}

/* ---- Mode 2: Settings Menu ("Sett") ------------------------------------- */
static uint16_t *param_ptr(const Param_t *p)
{
    return &((uint16_t *)&g_cfg)[p->idx];
}

static void show_param_code(uint8_t step)
{
    const char code[4] = { 'P', '0', (char)('1' + step), '\0' };
    display_text(code);
}

static void show_param_value(const Param_t *p)
{
    uint16_t val = *param_ptr(p);
    switch (p->fmt) {
        case FMT_MINUTES: display_mmss(val * 60U); break;
        case FMT_AMPS:    display_labeled('A', val); break;
        default:          display_uint(val); break;
    }
}

static bool window_ok(void)
{
    return (uint32_t)g_cfg.ov_v > ((uint32_t)g_cfg.uv_v + (2UL * g_cfg.hys_v) + 5UL);
}

void mode_settings(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_SLOW);
    wait_ok("Sett");

    uint8_t step    = 0U;
    bool    editing = false;

    for (;;) {
        ui_idle();
        KeyEvent_t e = input_get_event();

        if (!editing) {
            if (step < N_PARAMS)        show_param_code(step);
            else if (step == ITEM_SAVE) display_text("SAVE");
            else                        display_text("rSt");

            if (e == KEY_EVT_PLUS && (step + 1U) < ITEM_TOTAL) {
                step++;
            } else if (e == KEY_EVT_MINUS && step > 0U) {
                step--;
            } else if (e == KEY_EVT_OK) {
                if (step < N_PARAMS) {
                    editing = true;
                } else if (step == ITEM_SAVE) {
                    if (!window_ok()) {
                        flash_message("Err", 1500UL);
                        continue;
                    }
                    (void)nvm_save();
                    alerts_beep(BEEP_CONFIRM);
                    halt_with("donE", LED_OFF);
                } else {
                    nvm_params_defaults(&g_cfg);
                    g_cfg.oc_fail = 0U;
                    (void)nvm_save();
                    alerts_beep(BEEP_CONFIRM);
                    flash_message("donE", 800UL);
                    step = 0U;
                }
            }
        } else {
            const Param_t *p = &k_params[step];
            show_param_value(p);

            if (e == KEY_EVT_PLUS || e == KEY_EVT_MINUS) {
                uint16_t *v     = param_ptr(p);
                int32_t   delta = (e == KEY_EVT_PLUS) ? (int32_t)p->step : -(int32_t)p->step;
                *v = math_clamp_u16((int32_t)*v + delta, p->min, p->max);
            } else if (e == KEY_EVT_OK) {
                editing = false;
            }
        }
    }
}

/* ---- Mode 3: Sensor Calibration ("C-0", "C-V", "C-A") ------------------- */
typedef struct {
    uint32_t ema_q8;
    uint16_t hist[3];
    uint16_t shown;
    uint32_t last_ms;
    uint8_t  count;
} CalView_t;

static uint16_t cal_view_update(CalView_t *v, uint16_t sample)
{
    if (v->count < 3U) {
        v->hist[v->count++] = sample;
        uint16_t init_val = (v->count == 3U)
                          ? math_median3(v->hist[0], v->hist[1], v->hist[2])
                          : sample;
        v->ema_q8  = (uint32_t)init_val << 8;
        v->shown   = init_val;
        v->last_ms = g_ms;
        return v->shown;
    }

    v->hist[0] = v->hist[1];
    v->hist[1] = v->hist[2];
    v->hist[2] = sample;

    uint16_t med  = math_median3(v->hist[0], v->hist[1], v->hist[2]);
    uint32_t x_q8 = (uint32_t)med << 8;
    if (x_q8 >= v->ema_q8) v->ema_q8 += (x_q8 - v->ema_q8 + 32U) >> 6;
    else                   v->ema_q8 -= (v->ema_q8 - x_q8 + 32U) >> 6;

    if ((uint32_t)(g_ms - v->last_ms) >= 500UL) {
        v->last_ms = g_ms;
        uint16_t avg = (uint16_t)((v->ema_q8 + 128U) >> 8);
        if (math_abs_diff_u16(avg, v->shown) >= 2U) v->shown = avg;
    }
    return v->shown;
}

static uint16_t scale_u16(uint16_t val, uint16_t num, uint16_t den)
{
    uint32_t s = ((uint32_t)val * num + (den >> 1)) / den;
    return (s > 65535UL) ? 65535U : (uint16_t)s;
}

static void cal_view_rescale(CalView_t *v, uint16_t old_trim, uint16_t new_trim)
{
    if (v->count == 0U || old_trim == 0U || old_trim == new_trim) return;
    uint32_t half = (uint32_t)old_trim >> 1;

    /* Scale Q8 EMA in 32-bit arithmetic (avoids pulling in 64-bit software division). */
    uint32_t hi = v->ema_q8 >> 8;
    uint32_t lo = v->ema_q8 & 0xFFU;
    uint32_t hn = hi * new_trim;
    uint32_t q  = hn / old_trim;
    uint32_t r  = hn % old_trim;
    v->ema_q8   = (q << 8) + ((r << 8) + lo * new_trim + half) / old_trim;
    if (v->ema_q8 > 0x00FFFFFFUL) v->ema_q8 = 0x00FFFFFFUL;

    for (uint8_t i = 0; i < 3U; i++) {
        v->hist[i] = scale_u16(v->hist[i], new_trim, old_trim);
    }
    v->shown   = (uint16_t)((v->ema_q8 + 128U) >> 8);
    v->last_ms = g_ms;
}

static void cal_show_val(bool is_amps, uint16_t val)
{
    if (is_amps) display_labeled('A', val);
    else         display_uint_pad4(val);
}

static void cal_apply_trim(CalView_t *view, uint16_t *trim_q12, KeyEvent_t e, bool is_amps)
{
    uint16_t old_trim = *trim_q12;
    int32_t  step     = input_is_repeating() ? 24 : 2;
    int32_t  delta    = (e == KEY_EVT_PLUS) ? step : -step;
    *trim_q12 = math_clamp_u16((int32_t)old_trim + delta, 512U, 65535U);
    cal_view_rescale(view, old_trim, *trim_q12);
    if (view->count > 0U) cal_show_val(is_amps, view->shown);
}

void mode_cal(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_FAST);

    /* Step 1 ("C-0"): Capture zero-input ADC noise floor. */
    for (;;) {
        wait_ok("C-0");
        display_text("----");
        display_flush();
        uint16_t zv = adc_measure_noise_q6(ADC_CH_VAC);
        uint16_t za = 0U;
#if ENABLE_CT
        za = adc_measure_noise_q6(ADC_CH_CT);
#endif
        if (zv <= CAL_ZERO_MAX_Q6 && za <= CAL_ZERO_MAX_Q6) {
            g_cfg.zero_v_q6 = zv;
#if ENABLE_CT
            g_cfg.zero_a_q6 = za;
#endif
            break;
        }
        alerts_beep(BEEP_ALERT);
        flash_message("Err", 1500UL);
    }

    /* Step 2 ("C-V"): Trim voltage gain against reference multimeter (0.1 V). */
    display_text("C-V");
    input_wait_release();
    CalView_t cv      = { 0 };
    uint32_t  last_bv = g_sens.blocks;
    for (;;) {
        ui_idle();
        KeyEvent_t e = input_get_event();
        if (e == KEY_EVT_PLUS || e == KEY_EVT_MINUS) {
            cal_apply_trim(&cv, &g_cfg.cal_v_q12, e, false);
        }
        if (e == KEY_EVT_OK) break;
        if (g_sens.blocks != last_bv) {
            last_bv = g_sens.blocks;
            cal_show_val(false, cal_view_update(&cv, g_sens.vac_win_dv));
        }
    }

#if ENABLE_CT
    /* Step 3 ("C-A"): Energize relay on OK and trim current, or press '+' to skip. */
    fsm_refresh_limits();
    display_text("C-A");
    input_wait_release();
    bool      running = false;
    CalView_t ca      = { 0 };
    uint32_t  last_ba = g_sens.blocks;
    for (;;) {
        ui_idle();
        KeyEvent_t e = input_get_event();
        if (!running) {
            if (e == KEY_EVT_PLUS) break;
            if (e == KEY_EVT_OK) {
                if (fsm_voltage_ok_to_start()) {
                    fsm_relay_on();
                    running = true;
                    ca      = (CalView_t){ 0 };
                    last_ba = g_sens.blocks;
                } else {
                    bool ov = g_sens.vac_raw_dv > ((g_cfg.ov_v - g_cfg.hys_v) * 10U);
                    flash_message(ov ? "E-OV" : "E-UV", 1000UL);
                }
            }
            display_text("C-A");
            continue;
        }
        if (fsm_fault() != FAULT_NONE) {
            hal_relay_set(false);
            alerts_beep(BEEP_ALERT);
            flash_message(fsm_fault_text(fsm_fault()), 2000UL);
            running = false;
            display_text("C-A");
            input_wait_release();
            continue;
        }
        if (e == KEY_EVT_PLUS || e == KEY_EVT_MINUS) {
            cal_apply_trim(&ca, &g_cfg.cal_a_q12, e, true);
        }
        if (e == KEY_EVT_OK) {
            hal_relay_set(false);
            break;
        }
        if (g_sens.blocks != last_ba) {
            last_ba = g_sens.blocks;
            cal_show_val(true, cal_view_update(&ca, g_sens.i_win_ca));
        }
    }
#endif

    wait_ok("SAVE");
    (void)nvm_save();
    alerts_beep(BEEP_CONFIRM);
    halt_with("donE", LED_OFF);
}

/* ---- Mode 4: Bench ADC Scan ("SCAn") ------------------------------------ */
static const char k_scan_labels[][5] = {
    "Udd ",
    "dC-V", "Lo-V", "Hi-V", "rS-V",
#if ENABLE_CT
    "dC-A", "Lo-A", "Hi-A", "rS-A",
#endif
};
#define SCAN_PAGES ((uint8_t)(sizeof(k_scan_labels) / sizeof(k_scan_labels[0])))

static void scan_show_value(uint8_t page)
{
    if (page == 0U) {
        display_uint(g_sens.vdd_mv);
        return;
    }
    ScanCh_t c;
    adc_scan_read((uint8_t)((page - 1U) / 4U), &c);
    switch ((page - 1U) % 4U) {
        case 0U: display_uint(c.dc); break;
        case 1U: display_uint(c.lo); break;
        case 2U: display_uint(c.hi); break;
        default:
            if (c.rms_x100 <= 9999U) display_uint(c.rms_x100);
            else                     display_labeled('H', (uint16_t)(c.rms_x100 / 100U));
            break;
    }
}

void mode_scan(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_SLOW);
    flash_message("SCAn", 1000UL);
    input_wait_release();

    adc_scan_enable(true);
    uint8_t  page       = 0U;
    bool     show_label = true;
    uint32_t t_phase    = g_ms;
    uint32_t t_msg      = 0UL;

    for (;;) {
        ui_idle();

        KeyEvent_t e = input_get_event();
        if (e == KEY_EVT_OK || e == KEY_EVT_MINUS) {
            uint8_t delta = (e == KEY_EVT_OK) ? 1U : (uint8_t)(SCAN_PAGES - 1U);
            page       = (uint8_t)((page + delta) % SCAN_PAGES);
            show_label = true;
            t_phase    = g_ms;
        } else if (e == KEY_EVT_PLUS) {
            adc_scan_reset_peaks();
            t_msg = g_ms ? g_ms : 1UL;
        }

        if (t_msg != 0UL) {
            display_text("rSt");
            if ((uint32_t)(g_ms - t_msg) >= 500UL) {
                t_msg      = 0UL;
                show_label = true;
                t_phase    = g_ms;
            }
            continue;
        }

        uint32_t dur = show_label ? SCAN_LABEL_MS : SCAN_VALUE_MS;
        if (show_label) display_text(k_scan_labels[page]);
        else            scan_show_value(page);

        if ((uint32_t)(g_ms - t_phase) >= dur) {
            show_label = !show_label;
            t_phase    = g_ms;
        }
    }
}

/* ---- Mode 5: Keypad Learning Wizard ("KEYS") ---------------------------- */
/* Self-inverse mapping between wizard step (0..7) and key bitmask (1='-', 2=OK, 4='+'). */
static const uint8_t k_key_map[8] = { 0U, 1U, 2U, 4U, 3U, 5U, 6U, 7U };

static void key_prompt(uint8_t step, uint8_t mask)
{
    const char t[5] = {
        (char)('0' + step),
        (mask & 1U) ? '-' : ' ',
        (mask & 2U) ? 'O' : ' ',
        (mask & 4U) ? '+' : ' ',
        '\0'
    };
    display_text(t);
}

static bool key_validate(const uint16_t v[8], uint8_t *step_a, uint8_t *step_b)
{
    static const uint8_t singles[3] = { 1U, 2U, 4U };
    if (v[0] < KEY_LEARN_IDLE_MIN) {
        *step_a = 0U;
        *step_b = 0U;
        return false;
    }
    bool direct_plus = (v[4] <= KEY_DIRECT_GND_MAX);
    for (uint8_t i = 0; i < 3U; i++) {
        uint8_t s = singles[i];
        for (uint8_t o = 0; o < 8U; o++) {
            if (o == s) continue;
            /* Direct-to-GND '+' shorts PD6 to 0 in all '+' chords (5..7); skip those conflicts. */
            if (s == 4U && direct_plus && o > 4U) continue;
            if (math_abs_diff_u16(v[s], v[o]) < KEY_LEARN_MIN_GAP) {
                *step_a = k_key_map[s];
                *step_b = k_key_map[o];
                return false;
            }
        }
    }
    return true;
}

static uint16_t key_capture(uint8_t step, uint8_t mask, uint16_t idle)
{
    key_prompt(step, mask);
    alerts_set_led(LED_SLOW);

    uint16_t anchor  = 0U;
    uint32_t sum     = 0UL;
    uint32_t n       = 0UL;
    uint32_t t_start = 0UL;
    bool     holding = false;

    for (;;) {
        ui_idle();
        uint16_t v = input_debug_raw();
        bool plausible = (mask == 0U)
                       ? (v >= KEY_LEARN_IDLE_MIN)
                       : ((uint16_t)(v + KEY_LEARN_PRESS_DROP) <= idle);
        if (!plausible) {
            if (holding) {
                holding = false;
                alerts_set_led(LED_SLOW);
            }
            continue;
        }
        if (!holding || math_abs_diff_u16(v, anchor) > KEY_LEARN_STABLE) {
            holding = true;
            anchor  = v;
            sum     = 0UL;
            n       = 0UL;
            t_start = g_ms;
            alerts_set_led(LED_ON);
        }
        sum += v;
        n++;
        if ((uint32_t)(g_ms - t_start) >= KEY_LEARN_HOLD_MS) break;
    }
    return (uint16_t)((sum + (n >> 1)) / n);
}

void mode_keys(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_SLOW);
    flash_message("KEYS", 1000UL);
    input_wait_release();

    uint16_t learned[8] = { 0 };
    uint16_t idle       = 1023U;

    for (uint8_t step = 0; step < 8U; step++) {
        uint8_t  mask = k_key_map[step];
        uint16_t v    = key_capture(step, mask, idle);
        learned[mask] = v;
        if (step == 0U) idle = v;

        alerts_beep(BEEP_CONFIRM);
        alerts_set_led(LED_OFF);
        display_uint(v);
        wait_ms(1000UL);

        if (step != 0U) {
            display_text("rEL");
            while ((uint16_t)(input_debug_raw() + 15U) <= idle) {
                ui_idle();
            }
            wait_ms(300UL);
        }
    }

    uint8_t a = 0U, b = 0U;
    if (!key_validate(learned, &a, &b)) {
        const char err[5] = { 'E', 'r', (char)('0' + a), (char)('0' + b), '\0' };
        alerts_beep(BEEP_ALERT);
        halt_with(err, LED_FAST);
    }

    for (uint8_t i = 0; i < 8U; i++) g_cfg.key_adc[i] = learned[i];
    g_cfg.key_ok = KEY_LEARNED_MAGIC;
    if (!nvm_save()) {
        g_cfg.key_ok = 0U;
        halt_with("Err", LED_OFF);
    }
    alerts_beep(BEEP_CONFIRM);
    halt_with("donE", LED_OFF);
}
