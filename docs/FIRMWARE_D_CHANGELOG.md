# Engineering Changelog: Firmware_D Architecture & Specifications

**Document:** `docs/FIRMWARE_D_CHANGELOG.md`  
**Target:** `firmware_D` (WCH CH32V003A4M6)  

---

## [1.2.0] — 2026-12-09: Boot-Locked Single-Mode & 4-Layer Real-Time Timing Refactor
### Changed
- **Boot-Locked Single-Mode Architecture (`system.h`, `main.c`, `menu_cal.c`):** Added `extern volatile AppMode_t g_mode` initialized to `MODE_PROTECT` and locked once after the 200 ms boot warmup. Marked `mode_settings()`, `mode_cal()`, `mode_scan()`, and `mode_keys()` as `noreturn` so execution can never fall through into `fsm_init()`/`fsm_step()`, requiring a power cycle to switch modes.
- **Boot Button Mapping & Pin Cleanup (`config.h`, `hal_sys.c`, `input_alerts.c`, `main.c`):** Removed `PIN_CAL` (`PC6`) and moved `PC6` into `pullup_pins[]` (`{ PC1, PC2, PC6, PC7 }`). Replaced `input_cal_active()` with `input_scan_held_at_boot()` (`K_CHORD` `- + OK`), and updated `detect_boot_mode()` priority to: `- + OK` (`MODE_SCAN`) -> `-` (`MODE_CAL`) -> `OK` (`MODE_SETTINGS`) -> `+` (`MODE_KEYS`) -> `MODE_PROTECT`.
- **Protection Isolation & Relay Bypass (`fsm_protect.c`, `menu_cal.c`):** Guarded `fsm_on_block()`, `fsm_step()`, and `fsm_init()` with `if (g_mode != MODE_PROTECT) return;`. `mode_settings()` now energizes the relay while editing until `SAVE` halts in `donE`; `mode_cal()` `C-A` removes `fsm_refresh_limits()`, `fsm_voltage_ok_to_start()`, `fsm_fault()`, and `fsm_relay_on()`, energizing the relay unconditionally via `hal_relay_set(true)` until `OK`/`+` completes `C-A`.
- **SWIO Serial Logging Gating (`hal_sys.c`, `menu_cal.c`):** Silenced `hal_log()` when `g_mode == MODE_PROTECT` and invoked `hal_log()` inside `ui_idle()` across all service modes.
- **Unified DSP Pipeline & 4-Layer Timing (`adc_dsp.c`, `input_alerts.c`, `display_tm1637.c`, `nvm_flash.c`, `main.c`, `menu_cal.c`):**
  - Slimmed DMA ISR `process_block()` to single-cycle RMS (`vac_raw_dv`, `i_raw_ca`), ring push, `fsm_on_block()`, `g_sens.blocks++`, and `g_block_ready = true`; moved 16-cycle window RMS, `scan_record_peaks()`, and `filter_update()` to main-loop `adc_process_pending()`.
  - Removed `CalView_t` in `menu_cal.c`; `C-V`/`C-A` now display `g_sens.vac_disp_dv`/`i_disp_ca` directly and call `adc_filter_reset()` on `+`/`-` trim adjustments.
  - Added `adc_resync()` (`warmup = 2U`) in `flash_write_page()` prior to re-enabling `DMA1_Channel1_IRQn`.
  - Halved injected ADC critical sections: 4-sample trimmed mean in `read_key_adc()` and 6-sample trimmed mean in `adc_service()`.
  - Reduced TM1637 `tm_set()` delay from `5 us` to `3 us` and staggered the three 500 ms tasks (`adc_service()` @ `1UL`, `display_flush()` @ `170UL`, `hal_log()` @ `340UL`).
  - Added boot NVM plausibility guard in `nvm_load()` validating `cal_v_q12 > 0`, `cal_a_q12 > 0`, and `ov_v > uv_v + 2*hys_v`.

### Verified
- **PlatformIO Clean Build (`-O2`, `rv32ec`, `ldscript_nvm.ld`):** `0` compiler warnings, `14,976` bytes Flash (`1,280` bytes below `16,256`-byte limit), `1,628` bytes RAM (`420` bytes free for stack). `pio check` (`cppcheck`) reported `0` defects.

---

## [1.1.0] — 2026-11-24: Verbatim Original Master Flowchart Integration
### Added
- Integrated the original, unabridged 4-part Master System Flowchart and 10-File Balanced Module Architecture verbatim into [`docs/FIRMWARE_D_ORIGINAL_BASELINE.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_ORIGINAL_BASELINE.md).
- Added Section 6 to [`docs/FIRMWARE_D_ORIGINAL_BASELINE.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_ORIGINAL_BASELINE.md) providing an explicit, comparative domain audit contrasting early draft assumptions (PD0 relay, PD4 buzzer, PD7 NRST remapping, 2-step RC key scan on PC1, two-pass SRAM RMS) with physical EasyEDA V1.0 hardware.
- Expanded [`docs/FIRMWARE_D_REQUIREMENTS_TRACEABILITY.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_REQUIREMENTS_TRACEABILITY.md) to 19 formal requirements, tracking REQ-18 (PD7 NRST unlock) and REQ-19 (PC1 RC decay timing) as OBSOLETE.
- Synced all documentation files across both `C:\Users\AVS\Documents\CompressorProtect\docs` and `C:\Users\AVS\Documents\PlatformIO\Projects\CompressorProtector\docs`.

---

## [1.0.0] — 2026-11-24: Baseline Establishment & Specification Harmonization
### Added
- Created permanent workspace instruction rule `AGENTS.md` enforcing 15 mandatory engineering invariants for future development sessions.
- Authored canonical living specification [`docs/FIRMWARE_D_MASTER_SPEC.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_MASTER_SPEC.md) documenting verified EasyEDA V1.0 hardware, 10-module architecture, true-RMS mathematics, FSM rules, and memory budgets.
- Authored historical reference [`docs/FIRMWARE_D_ORIGINAL_BASELINE.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_ORIGINAL_BASELINE.md) preserving original design intent and documenting superseded assumptions.
- Authored formal traceability matrix [`docs/FIRMWARE_D_REQUIREMENTS_TRACEABILITY.md`](file:///c:/Users/AVS/Documents/CompressorProtect/docs/FIRMWARE_D_REQUIREMENTS_TRACEABILITY.md) classifying system requirements across VALID, DEFECT, OBSOLETE, MISMATCH, PARTIAL, and UNVERIFIED states.
- Authored rigorous audit of the proposed DSP redesign specification (`firmware_D_dsp_redesign_spec.md`), analyzing 14 critical mathematical and physical claims.

### Audited / Verified
- **Commit `d98e879` Verified:** Inspected all 10 source files (`config.h`, `system.h`, `hal_sys.c`, `nvm_flash.c`, `adc_dsp.c`, `display_tm1637.c`, `input_alerts.c`, `fsm_protect.c`, `menu_cal.c`, `main.c`).
- **PlatformIO Compilation:** Verified clean compilation on `ch32v003fun` toolchain (8,928 B Flash / 54.5%, 1,308 B SRAM / 63.9%, 740 B free SRAM).
- **Physical Pin Mapping Confirmed:** Confirmed EasyEDA V1.0 routing: Buzzer on PC0, TM1637 DIO on PC3, TM1637 CLK on PC4, CAL on PC6, Relay on PD4, LED on PD5, KEY on PD6, VAC on PA2, CT on PA1. Historical pin assignments (PC1 Buzzer, PC4 DIO, PC6 CLK) marked OBSOLETE.

### Defect Identified (Pre-existing in Current Source)
- **Pre-Smoothing Protection Delay (`src/adc_dsp.c:120-135`):** `vac_raw_dv` and `i_raw_ca` are generated from a 4-block moving power average (`RMS_AVG_BLOCKS = 4`, 80 ms lag) before being evaluated by `fsm_on_block()`. A step voltage drop from 220V to 140V requires 3 blocks (60 ms) before crossing the 180V threshold, delaying fault clearing.
- **Analog Voltage Under-Gain (`src/config.h:60-64`):** Voltage divider ($820\text{ k}\Omega / 100\ \Omega$) delivers only $\approx 5.5\text{ ADC counts RMS}$ at 220V, with only $1.0\text{ count}$ separating 220V from the 180V undervoltage limit. BOM retuning ($R_{14} \to 220\text{ k}\Omega, R_8 \to 680\ \Omega$) specified to increase resolution by 2500% (25 counts delta).

---

## [Historical Evolution: Pre-Firmware_D]
### firmware_a
- Initial Arduino-core prototype with basic threshold comparisons and delay loops.
### firmware_b
- Introduction of 3-button ladder decoding, EEPROM emulation attempt via Option Bytes.
### firmware_c
- State machine structuring, initial peak-to-peak estimation, floating-point math removal.
### firmware_d (Initial Bare-Metal Release — Commit `1866d11` to `d98e879`)
- Complete migration from Arduino framework to bare-metal `ch32v003fun` on PlatformIO.
- TIM1 TRGO hardware-timed ADC scanning at 6.4 kS/s per channel into DMA1 circular ping-pong buffer.
- Single-pass DC-offset-compensated variance calculation in Q12 fixed-point.
- Fast-Page programming on top 64-byte Flash page with CRC16 data validation.
- 4-digit TM1637 bit-bang driver, keypad debouncing, SysTick non-blocking alert scheduling.
