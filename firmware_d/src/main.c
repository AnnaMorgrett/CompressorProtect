/* main.c - Boot sequence, startup mode selection, and normal protection superloop. */
#include "system.h"

SystemConfig_t g_cfg;
SensorData_t   g_sens;

static AppMode_t detect_boot_mode(void)
{
    if (input_cal_active())         return MODE_CAL;
    if (input_menu_held_at_boot())  return MODE_SETTINGS;
    if (input_minus_held_at_boot()) return MODE_SCAN;
    if (input_plus_held_at_boot())  return MODE_KEYS;
    return MODE_PROTECT;
}

int main(void)
{
    SystemInit();
    hal_init();
    adc_init();
    adc_service();
    nvm_load();
    display_init();
    input_init();
    adc_start();

    /* Allow AC-coupling capacitors to settle and initial RMS blocks to arrive. */
    uint32_t t0 = g_ms;
    while ((uint32_t)(g_ms - t0) < 200UL) {
        hal_wdg_kick();
        display_text("----");
        display_flush();
    }

#if KEY_DEBUG
    for (;;) {
        hal_wdg_kick();
        adc_service();
        display_uint(input_debug_raw());
        display_flush();
        Delay_Ms(100);
    }
#endif

    switch (detect_boot_mode()) {
        case MODE_CAL:      mode_cal();      break;
        case MODE_SETTINGS: mode_settings(); break;
        case MODE_SCAN:     mode_scan();     break;
        case MODE_KEYS:     mode_keys();     break;
        default:            break;
    }

    fsm_init();
    for (;;) {
        hal_wdg_kick();
        adc_service();
        input_poll();
        fsm_step();
        display_flush();
        hal_log();
    }
}
