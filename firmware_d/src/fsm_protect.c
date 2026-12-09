/* fsm_protect.c - Compressor protection finite state machine and 20 ms ISR trip logic. */
#include "system.h"

typedef enum { ST_DELAY, ST_RUN, ST_TRIP, ST_LOCKOUT } ProtState_t;

static ProtState_t st;
static volatile FaultCode_t fault_isr;
static volatile uint8_t     uv_cnt;
static volatile uint8_t     ov_cnt;

/* Pre-scaled thresholds in 0.1 V (dV), 0.01 A (cA), and ms for fast ISR comparisons. */
static uint16_t lim_ov_dv, lim_uv_dv;
static uint16_t lim_start_lo_dv, lim_start_hi_dv;

static uint16_t delay_left_s;
static uint32_t t_enter_ms, t_tick_ms;

#if ENABLE_CT
static volatile uint32_t run_ms, oc_acc_ms;
static volatile uint8_t  inr_cnt;
static uint16_t lim_oc_ca, lim_inrush_ca;
static uint32_t lim_tin_ms, lim_toc_ms;
static uint32_t t_beep_ms, run_start_ms, t_disp_ms;
static bool     show_amps;
#endif

static void delay_reset(void)
{
    delay_left_s = g_cfg.delay_min * 60U;
    t_tick_ms    = g_ms;
}

static bool voltage_in_start_window(uint16_t v_dv)
{
    return v_dv >= lim_start_lo_dv && v_dv <= lim_start_hi_dv;
}

static void isr_trip(FaultCode_t f)
{
    hal_relay_set(false);
    if (fault_isr == FAULT_NONE) fault_isr = f;
}

static void fsm_refresh_limits(void)
{
    lim_ov_dv       = g_cfg.ov_v * 10U;
    lim_uv_dv       = g_cfg.uv_v * 10U;
    lim_start_lo_dv = (g_cfg.uv_v + g_cfg.hys_v) * 10U;
    lim_start_hi_dv = (g_cfg.ov_v - g_cfg.hys_v) * 10U;
#if ENABLE_CT
    lim_oc_ca       = g_cfg.oc_ca;
    lim_inrush_ca   = (uint16_t)(((uint32_t)g_cfg.oc_ca * g_cfg.inr_x10) / 10UL);
    lim_tin_ms      = (uint32_t)g_cfg.tin_ds * 100UL;
    lim_toc_ms      = (uint32_t)g_cfg.toc_ds * 100UL;
#endif
}

static const char *fsm_fault_text(FaultCode_t f)
{
    static const char k_codes[][5] = {
        [FAULT_NONE]   = "E---",
        [FAULT_UV]     = "E-UV",
        [FAULT_OV]     = "E-OV",
        [FAULT_OC]     = "E-OC",
        [FAULT_OT]     = "E-Ot",
        [FAULT_SENSOR] = "E-SE",
    };
    uint8_t idx = ((uint8_t)f <= (uint8_t)FAULT_SENSOR) ? (uint8_t)f : 0U;
    return k_codes[idx];
}

/* Fast 20 ms ISR trip evaluation using unfiltered single-cycle RMS measurements. */
void fsm_on_block(const SensorData_t *s)
{
    if (g_mode != MODE_PROTECT) return;
    if (!hal_relay_is_on()) return;

    uint16_t v = s->vac_raw_dv;
    if (v < lim_uv_dv) { if (++uv_cnt >= TRIP_V_BLOCKS) { isr_trip(FAULT_UV); return; } } else uv_cnt = 0U;
    if (v > lim_ov_dv) { if (++ov_cnt >= TRIP_V_BLOCKS) { isr_trip(FAULT_OV); return; } } else ov_cnt = 0U;

#if ENABLE_CT
    /* Saturate run_ms so 49.7-day rollover never re-opens the startup inrush window. */
    if (run_ms < (0xFFFFFFFFUL - BLOCK_MS)) run_ms += BLOCK_MS;

    uint16_t i = s->i_raw_ca;
    if (run_ms <= lim_tin_ms) {
        if (i > lim_inrush_ca) {
            if (++inr_cnt >= TRIP_INRUSH_BLOCKS) isr_trip(FAULT_OC);
        } else {
            inr_cnt = 0U;
        }
        oc_acc_ms = 0;
    } else if (i > lim_oc_ca) {
        inr_cnt    = 0U;
        oc_acc_ms += BLOCK_MS;
        if (oc_acc_ms >= lim_toc_ms) isr_trip(FAULT_OC);
    } else {
        inr_cnt   = 0U;
        oc_acc_ms = 0;
    }
#endif
}

static void fsm_relay_on(void)
{
    uv_cnt    = 0U;
    ov_cnt    = 0U;
#if ENABLE_CT
    run_ms    = 0;
    oc_acc_ms = 0;
    inr_cnt   = 0U;
#endif
    fault_isr = FAULT_NONE;
    hal_relay_set(true);
}

static bool fsm_voltage_ok_to_start(void)
{
    return g_sens.blocks > 0UL && hal_dsp_alive() && hal_vdd_ok() &&
           voltage_in_start_window(g_sens.vac_raw_dv) &&
           voltage_in_start_window(g_sens.vac_win_dv);
}

static void enter_delay(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_SLOW);
    delay_reset();
    st = ST_DELAY;
}

static void enter_run(void)
{
    fsm_relay_on();
#if ENABLE_CT
    run_start_ms = g_ms;
    t_disp_ms    = g_ms;
    show_amps    = false;
#endif
    alerts_set_led(LED_ON);
    alerts_beep(BEEP_CONFIRM);
    st = ST_RUN;
}

#if ENABLE_CT
static void enter_lockout(void)
{
    hal_relay_set(false);
    alerts_set_led(LED_DOUBLE);
    alerts_beep(BEEP_LOCK);
    t_beep_ms = g_ms;
    display_text("LOC3");
    st = ST_LOCKOUT;
}
#endif

static void enter_trip(FaultCode_t f)
{
    hal_relay_set(false);
    fault_isr  = FAULT_NONE;
    alerts_set_led(LED_FAST);
    alerts_beep(BEEP_ALERT);
    t_enter_ms = g_ms;
    st         = ST_TRIP;
    display_text(fsm_fault_text(f));
    if (f == FAULT_OC) {
        g_cfg.oc_fail++;
        (void)nvm_save();
    }
}

void fsm_init(void)
{
    if (g_mode != MODE_PROTECT) return;
    fsm_refresh_limits();
    fault_isr = FAULT_NONE;
#if ENABLE_CT
    if (g_cfg.oc_fail >= g_cfg.ret_cnt) {
        enter_lockout();
        return;
    }
#endif
    enter_delay();
}

void fsm_step(void)
{
    if (g_mode != MODE_PROTECT) return;
    KeyEvent_t ev = input_get_event();

    switch (st) {
    case ST_DELAY: {
        if (g_sens.blocks == 0UL) {
            display_text("----");
            break;
        }
        if (!hal_dsp_alive() || !hal_vdd_ok()) {
            delay_reset();
            display_text("E-SE");
            break;
        }

        uint16_t vw  = g_sens.vac_win_dv;
        bool     bad = !voltage_in_start_window(vw);
        if (bad) {
            delay_reset();
        } else if ((uint32_t)(g_ms - t_tick_ms) >= 1000UL) {
            t_tick_ms += 1000UL;
            if (delay_left_s) delay_left_s--;
        }

        if (!bad && delay_left_s == 0U && fsm_voltage_ok_to_start()) {
            enter_run();
            break;
        }

        if (bad && ((g_ms >> 10) & 1UL)) {
            display_text((vw < lim_start_lo_dv) ? "E-UV" : "E-OV");
        } else {
            display_mmss(delay_left_s);
        }
        break;
    }

    case ST_RUN:
        if (fault_isr != FAULT_NONE) { enter_trip(fault_isr); break; }
        if (!hal_dsp_alive() || !hal_vdd_ok()) { enter_trip(FAULT_SENSOR); break; }
#if ENABLE_CT
        if (g_cfg.oc_fail && (uint32_t)(g_ms - run_start_ms) >= HEALTHY_CLEAR_MS) {
            nvm_clear_fail();
        }
        if ((uint32_t)(g_ms - t_disp_ms) >= 2000UL) {
            t_disp_ms += 2000UL;
            show_amps = !show_amps;
        }
        if (show_amps) {
            display_labeled('A', g_sens.i_disp_ca);
            break;
        }
#endif
        display_uint((g_sens.vac_disp_dv + 5U) / 10U);
        break;

    case ST_TRIP:
        if ((uint32_t)(g_ms - t_enter_ms) >= TRIP_SHOW_MS) {
#if ENABLE_CT
            if (g_cfg.oc_fail >= g_cfg.ret_cnt) { enter_lockout(); break; }
#endif
            enter_delay();
        }
        break;

    case ST_LOCKOUT:
        if ((uint32_t)(g_ms - t_beep_ms) >= LOCKOUT_BEEP_MS) {
            alerts_beep(BEEP_LOCK);
            t_beep_ms = g_ms;
        }
        if (ev == KEY_EVT_OK_LONG) {
            nvm_clear_fail();
            enter_delay();
        }
        break;
    }
}
