/* input_alerts.c - Resistor-ladder keypad scanner (PD6), CAL jumper (PC6), and
 * non-blocking SysTick-driven status LED (PD5) & piezo buzzer (PC0) sequencers. */
#include "system.h"

typedef enum { K_NONE = 0, K_MINUS, K_MENU, K_PLUS, K_CHORD } KeyCode_t;

static KeyEvent_t pending = KEY_EVT_NONE;
static KeyCode_t  stable = K_NONE;
static KeyCode_t  candidate = K_NONE;
static uint8_t    same_count = 0;
static uint32_t   last_scan_ms = 0;
static uint32_t   press_ms = 0;
static uint32_t   repeat_ms = 0;
static uint32_t   repeat_period_ms = 0;
static bool       long_fired = false;
static bool       repeating = false;
static bool       chord_latch = false;

/* 8-sample trimmed mean (drops min & max) to reject isolated EMI spikes on PD6. */
static uint16_t read_key_adc(void)
{
    uint32_t sum  = 0;
    uint16_t vmin = 1023U;
    uint16_t vmax = 0U;
    for (uint8_t i = 0; i < 8U; i++) {
        uint16_t s = adc_read_injected(ADC_CH_KEY);
        sum += s;
        if (s < vmin) vmin = s;
        if (s > vmax) vmax = s;
    }
    return (uint16_t)((sum - vmin - vmax + 3U) / 6U);
}

uint16_t input_debug_raw(void)
{
    return read_key_adc();
}

static KeyCode_t decode_key(uint16_t adc)
{
    if (g_cfg.key_ok == KEY_LEARNED_MAGIC) {
        static const uint8_t mask_to_key[8] = {
            K_NONE, K_MINUS, K_MENU, K_CHORD, K_PLUS, K_CHORD, K_CHORD, K_CHORD
        };
        uint8_t  best  = 0U;
        uint16_t bestd = 0xFFFFU;
        for (uint8_t b = 0; b < 8U; b++) {
            /* When '+' shorts PD6 to GND, '+' chords (5..7) share ~0 counts with key_adc[4];
             * skip them if indistinguishable so '+' is never masked as a chord. */
            if (b > 4U && g_cfg.key_adc[4] <= KEY_DIRECT_GND_MAX &&
                math_abs_diff_u16(g_cfg.key_adc[b], g_cfg.key_adc[4]) < KEY_LEARN_MIN_GAP) {
                continue;
            }
            uint16_t d = math_abs_diff_u16(adc, g_cfg.key_adc[b]);
            if (d < bestd) {
                bestd = d;
                best  = b;
            }
        }
        return (KeyCode_t)mask_to_key[best];
    }

    if (adc >= KEY_ADC_NONE_MIN)  return K_NONE;
    if (adc >= KEY_ADC_MINUS_MIN) return K_MINUS;
    if (adc >= KEY_ADC_MENU_MIN)  return K_MENU;
#if KEY_ADC_CHORD_MIN > 0U
    if (adc >= KEY_ADC_CHORD_MIN) return K_CHORD;
#endif
    return K_PLUS;
}

static void on_key_change(KeyCode_t now)
{
    stable    = now;
    repeating = false;

    /* Ignore multi-key chords and the remaining key until all buttons are released. */
    if (now == K_CHORD) {
        chord_latch = true;
        return;
    }
    if (chord_latch) {
        if (now == K_NONE) chord_latch = false;
        return;
    }

    if (now == K_MENU) {
        pending    = KEY_EVT_OK;
        press_ms   = g_ms;
        long_fired = false;
    } else if (now == K_MINUS || now == K_PLUS) {
        pending          = (now == K_MINUS) ? KEY_EVT_MINUS : KEY_EVT_PLUS;
        repeat_ms        = g_ms;
        repeat_period_ms = KEY_REPEAT_DELAY_MS;
    }
}

void input_init(void)
{
    pending     = KEY_EVT_NONE;
    stable      = K_NONE;
    candidate   = K_NONE;
    same_count  = 0U;
    long_fired  = false;
    repeating   = false;
    chord_latch = false;
}

void input_poll(void)
{
    if ((uint32_t)(g_ms - last_scan_ms) < KEY_SCAN_MS) return;
    last_scan_ms = g_ms;

    KeyCode_t raw = decode_key(read_key_adc());
    if (raw == stable) {
        candidate  = stable;
        same_count = 0U;
    } else if (raw == candidate) {
        if (same_count < KEY_DEBOUNCE_SCANS && ++same_count == KEY_DEBOUNCE_SCANS) {
            on_key_change(candidate);
        }
    } else {
        candidate  = raw;
        same_count = 1U;
    }

    if (stable == K_MENU && !chord_latch && !long_fired &&
        (uint32_t)(g_ms - press_ms) >= KEY_LONG_MS) {
        pending    = KEY_EVT_OK_LONG;
        long_fired = true;
    }

    if (!chord_latch && (stable == K_MINUS || stable == K_PLUS) &&
        (uint32_t)(g_ms - repeat_ms) >= repeat_period_ms) {
        pending          = (stable == K_MINUS) ? KEY_EVT_MINUS : KEY_EVT_PLUS;
        repeat_ms        = g_ms;
        repeat_period_ms = KEY_REPEAT_MS;
        repeating        = true;
    }
}

KeyEvent_t input_get_event(void)
{
    KeyEvent_t e = pending;
    pending = KEY_EVT_NONE;
    return e;
}

bool input_is_repeating(void)
{
    return repeating;
}

/* Wait until all buttons read K_NONE for two consecutive scan intervals (1.5 s bound). */
void input_wait_release(void)
{
    uint32_t t0      = g_ms;
    uint32_t last_t  = g_ms;
    uint8_t  none_ok = 0U;

    while ((uint32_t)(g_ms - t0) < 1500UL) {
        hal_wdg_kick();
        display_flush();
        if ((uint32_t)(g_ms - last_t) >= KEY_SCAN_MS) {
            last_t = g_ms;
            if (decode_key(read_key_adc()) == K_NONE) {
                if (++none_ok >= KEY_DEBOUNCE_SCANS) break;
            } else {
                none_ok = 0U;
            }
        }
    }
    input_init();
}

static bool key_held_at_boot(KeyCode_t wanted)
{
    for (uint8_t i = 0; i < 5U; i++) {
        Delay_Ms(10);
        hal_wdg_kick();
        if (decode_key(read_key_adc()) != wanted) return false;
    }
    return true;
}

bool input_menu_held_at_boot(void)  { return key_held_at_boot(K_MENU);  }
bool input_minus_held_at_boot(void) { return key_held_at_boot(K_MINUS); }
bool input_plus_held_at_boot(void)  { return key_held_at_boot(K_PLUS);  }

bool input_cal_active(void)
{
    for (uint8_t i = 0; i < 5U; i++) {
        Delay_Ms(2);
        if (funDigitalRead(PIN_CAL)) return false;
    }
    return true;
}

/* ---- Non-Blocking Status LED & Buzzer Sequencer (1 ms SysTick) ---------- */
static volatile LedMode_t led_mode = LED_OFF;
static volatile struct {
    uint8_t  count;
    uint16_t on_ms;
    uint16_t off_ms;
    uint16_t timer;
    bool     on;
} beep;

static bool     led_last = false;
static uint16_t ph1000   = 0;
static uint16_t ph250    = 0;

void alerts_set_led(LedMode_t m)
{
    led_mode = m;
}

void alerts_beep(BeepPattern_t p)
{
    static const struct { uint8_t n; uint16_t on, off; } k_pat[] = {
        [BEEP_NONE]    = { 0U,   0U,   0U },
        [BEEP_CONFIRM] = { 1U, 150U,   0U },
        [BEEP_ALERT]   = { 3U, 100U, 100U },
        [BEEP_LOCK]    = { 2U, 400U, 200U },
    };
    uint8_t idx = ((uint8_t)p <= (uint8_t)BEEP_LOCK) ? (uint8_t)p : 0U;

    uint32_t irq = cpu_irq_save();
    beep.count  = 0U;
    funDigitalWrite(PIN_BUZZER, FUN_LOW);
    beep.on_ms  = k_pat[idx].on;
    beep.off_ms = k_pat[idx].off;
    beep.on     = false;
    beep.timer  = 1U;
    beep.count  = k_pat[idx].n;
    cpu_irq_restore(irq);
}

void alerts_tick_1ms(void)
{
    if (beep.count) {
        if (beep.timer) beep.timer--;
        if (beep.timer == 0U) {
            if (beep.on) {
                funDigitalWrite(PIN_BUZZER, FUN_LOW);
                beep.on = false;
                beep.count--;
                beep.timer = beep.off_ms ? beep.off_ms : 1U;
            } else {
                funDigitalWrite(PIN_BUZZER, FUN_HIGH);
                beep.on    = true;
                beep.timer = beep.on_ms;
            }
        }
    }

    if (++ph1000 >= 1000U) ph1000 = 0U;
    if (++ph250  >= 250U)  ph250  = 0U;

    bool on = false;
    switch (led_mode) {
        case LED_ON:     on = true;                                              break;
        case LED_SLOW:   on = ph1000 < 500U;                                     break;
        case LED_FAST:   on = ph250 < 125U;                                      break;
        case LED_DOUBLE: on = (ph1000 < 100U) || (ph1000 >= 250U && ph1000 < 350U); break;
        default: break;
    }
    if (on != led_last) {
        led_last = on;
        funDigitalWrite(PIN_LED, on ? FUN_HIGH : FUN_LOW);
    }
}
