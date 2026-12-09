# FIRMWARE_D MASTER ENGINEERING SPECIFICATION
## Authoritative Architecture, Physical Hardware, Real-Time Math & Protection Rules

**Document:** `docs/FIRMWARE_D_MASTER_SPEC.md`  
**Status:** Living Engineering Standard  
**Target:** WCH CH32V003A4M6 (SOP16 Package, QingKe 32-bit RISC-V2A @ 48 MHz)  
**Memory:** 16 KB Flash, 2 KB SRAM  
**Framework:** Bare-Metal `ch32v003fun` on PlatformIO  
**Version:** 1.2.0 (December 2026)  

---

## 1. System Overview & Physical Hardware Map

`CompressorProtect firmware_D` is a safety-critical real-time embedded supervisor designed to protect single-phase inductive refrigeration compressor motors against destructive electrical conditions (severe undervoltage sags, overvoltage swells, startup locked-rotor stalls, sustained overload, and anti-short-cycle restart transients).

### 1.1 Verified Physical Pin Mapping (EasyEDA V1.0 SOP16 Schematic)

| MCU Port | SOP16 Pin | Peripheral Mode | Circuit Function | Electrical Connection & External Components |
|:---|:---:|:---|:---|:---|
| **`PA1`** | Pin 12 | `GPIO_CFGLR_IN_ANALOG` (ADC CH1) | Current Sense | ZHT103 Current Transformer (2000:1) with $100\ \Omega$ burden $R_2$ & $2.5\text{V}$ mid-rail bias |
| **`PA2`** | Pin 13 | `GPIO_CFGLR_IN_ANALOG` (ADC CH0) | Voltage Sense | ZMPT101B Voltage Transformer (1:1) with $820\text{ k}\Omega$ primary $R_{14}$, $100\ \Omega$ burden $R_8$ & $2.5\text{V}$ bias |
| **`PC0`** | Pin 16 | `GPIO_CFGLR_OUT_10Mhz_PP` | Buzzer Driver | Active-HIGH base drive for Q1 (S8050 NPN) driving 5V piezo buzzer |
| **`PC3`** | Pin 3 | `GPIO_CFGLR_OUT_10Mhz_PP` | TM1637 DIO | Bidirectional serial data line for TM1637 4-digit display |
| **`PC4`** | Pin 4 | `GPIO_CFGLR_OUT_10Mhz_PP` | TM1637 CLK | Push-pull serial clock line for TM1637 4-digit display |
| **`PD1`** | Pin 7 | Alternate Function (SWIO) | Debug / SWIO | WCH single-wire debug interface / SWIO debug printf (active in service modes only) |
| **`PD4`** | Pin 8 | `GPIO_CFGLR_OUT_10Mhz_PP` | Relay Driver | Active-HIGH base drive for Q2 (S8050 NPN) with $10\text{ k}\Omega$ pulldown driving 12V relay coil |
| **`PD5`** | Pin 9 | `GPIO_CFGLR_OUT_10Mhz_PP` | Status LED | Active-HIGH drive for front-panel yellow LED1 via $4.7\text{ k}\Omega$ series resistor |
| **`PD6`** | Pin 10 | `GPIO_CFGLR_IN_ANALOG` (ADC CH6) | Keypad Ladder | 3-button resistor ladder ('-', 'OK', '+') with $10\text{ k}\Omega$ pullup to $+5\text{V}$ |
| **`PC1, PC2, PC6, PC7`** | Pins 1, 2, 5, 6 | `GPIO_CFGLR_IN_PUPD` (Pull-Up) | Unused Header | Pulled HIGH internally so inputs never float (`PIN_CAL` on `PC6` removed) |

> [!CAUTION]
> **Hardware Discrepancy Alert:** Historical documentation and early prototypes (`docs/HARDWARE_PINMAP.md`) listed Buzzer on PC1, DIO on PC4, and CLK on PC6. **Those assignments are obsolete.** The physical EasyEDA V1.0 board routes Buzzer to **PC0**, DIO to **PC3**, and CLK to **PC4**. Never restore the obsolete pin assignments.

---

## 2. 10-Module Firmware Architecture

The implementation strictly maintains a modular 10-file architecture:

```mermaid
flowchart TD
    MAIN["[#10] main.c<br/>(Boot Orchestrator & Superloop)"]
    CFG["[#01] config.h<br/>(Pins, Hardware Gains, Defaults)"]
    SYS["[#02] system.h<br/>(Data Structures & Global State)"]
    HAL["[#03] hal_sys.c<br/>(Fail-safe GPIO, SysTick, Watchdog, Relay)"]
    NVM["[#04] nvm_flash.c<br/>(Top 64-Byte Flash & CRC16)"]
    ADC["[#05] adc_dsp.c<br/>(TIM1, ADC1, DMA1, True-RMS Math)"]
    DISP["[#06] display_tm1637.c<br/>(4-Digit 7-Segment LED Driver)"]
    INP["[#07] input_alerts.c<br/>(Keypad, LED Modes, Buzzer Patterns)"]
    FSM["[#08] fsm_protect.c<br/>(Protection FSM & 20 ms Fast Trip)"]
    MENU["[#09] menu_cal.c<br/>(Mode 2 Settings & Mode 3 Calibration)"]

    MAIN --> HAL & ADC & NVM & DISP & INP & FSM & MENU
    FSM --> HAL & NVM & INP & DISP
    ADC --> FSM
    MENU --> NVM & DISP & INP & HAL & ADC
    SYS --- CFG
```

### Module Responsibilities:
1. **`config.h`:** Master hardware definitions, pin maps, timing constants, feature switches (`ENABLE_CT`, `ENABLE_NTC`, `ENABLE_SWIO_LOG`, `KEY_DEBUG`), default thresholds (P01..P09), and nominal fixed-point gains. (`funconfig.h` supplies `ch32fun` clock/SWIO configuration.)
2. **`system.h`:** Global structs `SystemConfig_t` (64 bytes aligned), `SensorData_t` (volatile real-time telemetry), `AppMode_t` (`g_mode`), `g_block_ready`, enums (`FaultCode_t`, `AppMode_t`, `KeyEvent_t`, `LedMode_t`, `BeepPattern_t`), and extern function prototypes.
3. **`hal_sys.c`:** Initial output state clamping (Relay/Buzzer/LED forced LOW before driver enable), `PC1/PC2/PC6/PC7` pull-up initialization, 1 ms SysTick interrupt with drift protection, 1.0-second Independent Watchdog (IWDG) kick/reload, fast relay shadow state, and mode-gated `hal_log()` (silent in `MODE_PROTECT`, 340 ms phase-staggered SWIO output in service modes).
4. **`nvm_flash.c`:** Manages persistent storage across two alternating 64-byte Flash pages (`0x08003F80` and `0x08003FC0`) using monotonic sequence counters, CCITT-FALSE CRC16, boot plausibility validation (`cal_v_q12 > 0`, `cal_a_q12 > 0`, `ov_v > uv_v + 2*hys_v`), and `adc_resync()` before re-enabling DMA IRQs.
5. **`adc_dsp.c`:** Configures TIM1 TRGO @ 6400 Hz, ADC1 dual-scan sequence (PA2, PA1), and circular DMA1 ping-pong buffer. The 20 ms ISR (`process_block()`) computes single-cycle RMS (`vac_raw_dv`, `i_raw_ca`), runs `fsm_on_block()`, and sets `g_block_ready = true`; main-loop `adc_process_pending()` computes the 16-cycle window RMS (`vac_win_dv`, `i_win_ca`), scan metrics, and 4-stage display smoothing (`vac_disp_dv`, `i_disp_ca`). `adc_service()` measures `VREFINT` with 6-sample trimmed mean (phase 0 ms).
6. **`display_tm1637.c`:** Bit-banged TM1637 2-wire serial driver (`Delay_Us(3)`). Implements change-detection caching plus 500 ms periodic EMI refresh staggered at phase 170 ms.
7. **`input_alerts.c`:** Scans PD6 resistor ladder every 5 ms using a 4-sample trimmed mean (`read_key_adc()`), boot key/chord helpers (`- + OK` chord -> `MODE_SCAN`, `-` -> `MODE_CAL`, `OK` -> `MODE_SETTINGS`, `+` -> `MODE_KEYS`), 2-scan debounce, 400 ms repeat delay, 80 ms repeat cadence, and 3.0 s long-press. Drives SysTick-scheduled LED modes and non-blocking buzzer patterns.
8. **`fsm_protect.c`:** Implements the 4-state compressor protection engine (`ST_DELAY`, `ST_RUN`, `ST_TRIP`, `ST_LOCKOUT`). Evaluates UV/OV/inrush/OC inside the 20 ms DMA interrupt and guards `fsm_on_block()`, `fsm_step()`, and `fsm_init()` with `if (g_mode != MODE_PROTECT) return;`.
9. **`menu_cal.c`:** Boot-locked `noreturn` service modes (`mode_settings()`, `mode_cal()`, `mode_scan()`, `mode_keys()`). Shares `ui_idle()` (WDG kick, `adc_process_pending()`, `adc_service()`, `input_poll()`, `display_flush()`, `hal_log()`). `mode_settings()` energizes/bypasses the relay while editing until `SAVE` halts in `donE` (relay OFF). `mode_cal()` keeps relay OFF during `C-0`/`C-V`, bypasses relay unconditionally on `OK` during `C-A`, uses unified `g_sens.vac_disp_dv`/`i_disp_ca` with `adc_filter_reset()`, and halts in `donE`.
10. **`main.c`:** Hardware bring-up sequence, 200 ms settling loop (`----`), single boot-locked mode selection stored in `g_mode`, and cooperative `MODE_PROTECT` superloop.

---

## 3. Boot Sequence & Hardware Initialization

```mermaid
flowchart TD
    A[Power On / Reset] --> B[SystemInit 48 MHz HSI x PLL]
    B --> C["hal_init():<br/>• Force Relay, Buzzer, LED LOW<br/>• Init TM1637 lines HIGH<br/>• Pull-up PC1/PC2/PC6/PC7<br/>• Arm SysTick 1 ms & IWDG 1.0s"]
    C --> D["adc_init() + adc_service():<br/>• Regular Scan: VAC, CT<br/>• Measure initial VDD via VREFINT"]
    D --> E["nvm_load(): Dual-page CRC16 + plausibility guard"]
    E --> F["display_init(), input_init(), adc_start()"]
    F --> G["Wait 200 ms displaying '----' (feeding adc_process_pending)"]
    G --> H{"Boot-Locked Mode Priority (g_mode)"}
    H -- "'- + OK' Chord Held" --> S["mode_scan(): Diagnostic Loop (Relay OFF) until power cycle"]
    H -- "'-' Button Held" --> K["mode_cal(): C-0 / C-V (Relay OFF) -> C-A (Relay Bypass) -> donE"]
    H -- "'OK' Button Held" --> L["mode_settings(): Relay ON Bypass -> SAVE -> donE (Relay OFF)"]
    H -- "'+' Button Held" --> Y["mode_keys(): Keypad Learning (Relay OFF) -> donE"]
    H -- "Default" --> M["fsm_init(): Normal MODE_PROTECT"]
    M --> N["Superloop: WDG -> adc_process_pending -> adc_service -> input_poll -> fsm_step -> display_flush"]
```

---

## 4. ADC Acquisition & True-RMS DSP Architecture

### 4.1 Acquisition Parameters
- **System Clock:** $48.0\text{ MHz}$
- **ADC Clock:** $12.0\text{ MHz}$ (DIV4 prescaler)
- **Sample Rate:** $6400\text{ Hz}$ per channel triggered by TIM1 TRGO Update event
- **Sample-and-Hold Duration:** 43 ADC clock cycles ($\approx 3.58\ \mu\text{s}$)
- **Nominal Mains Frequency:** $50\text{ Hz}$ ($20.0\text{ ms}$ period)
- **Samples Per AC Cycle:** Exactly $128\text{ samples}$ per channel per $20\text{ ms}$ block

### 4.2 Circular DMA Ping-Pong Buffer
- **Array:** `static volatile uint16_t dma_buf[512]` (2 channels $\times$ 128 samples $\times$ 2 half-buffers). Total size: **1024 bytes**.
- **Interrupts:**
  - `DMA_HTIF1` (Half-Transfer): Buffer index `[0..255]` is processed while index `[256..511]` is actively filled by DMA.
  - `DMA_TCIF1` (Transfer-Complete): Buffer index `[256..511]` is processed while index `[0..255]` is actively filled by DMA.
- **Interrupt Execution Priority:** DMA1 Channel 1 ISR is assigned priority `0x00` (highest in the system), executing above SysTick (`0x80`).

### 4.3 DC-Offset-Compensated Variance Mathematics
DC bias is removed in a single pass using the algebraic identity:
$$N^2 \sigma^2 = N \sum_{i=0}^{N-1} x_i^2 - \left(\sum_{i=0}^{N-1} x_i\right)^2$$

For $N = 2^{\text{log2n}}$ (`128` for 20 ms single-cycle protection, `2048` for 16-cycle 320 ms window), shifting by `20 - 2 * log2n` (`<< 6` for $N=128$, `>> 2` for $N=2048$) yields **Mean-Square Power in Q20 format** (`var_q20()`):
```c
uint64_t num = (uint64_t)sumsq * n - (uint64_t)sum * sum;
int sh = 20 - 2 * (int)log2n;
return (sh >= 0) ? (num << sh) : (num >> (-sh));
```

### 4.4 Square Root & Physical Scaling
1. Integer square root uses a 64-bit rounded restoring bit-shift algorithm (`isqrt64()`, no division):
   $$\text{RMS}_{\text{Q10}} = \text{isqrt64}(\text{Power}_{\text{Q20}})$$
   Result is raw RMS in **Q10 format** ($1024 \times \text{ADC RMS counts}$).
2. **Quadrature Zero-Floor Subtraction:** Subtracts uncalibrated zero-input noise floor (`zero_q6 << 4` in Q10):
   $$R = \sqrt{R_{\text{raw}}^2 - \text{Zero}_{\text{noise}}^2}$$
3. **Supply Voltage Compensation:** Uses periodic measurements of the internal $1.20\text{ V}$ bandgap ($V_{\text{REFINT}}$) to calculate actual $V_{DD}$ in millivolts:
   $$\text{mV}_{\text{pin, Q10}} = \frac{R \times V_{DD}}{1024}$$
4. **Engineering Unit Scaling:** Multiplies by hardware front-end gain (Q8) and user calibration trim (Q12), rounding `(u + (1ULL << 29)) >> 30` to produce:
   - Voltage: Decivolts ($0.1\text{ V}$ units) $\implies 2200 = 220.0\text{ V}$
   - Current: Centiamps ($0.01\text{ A}$ units) $\implies 140 = 1.40\text{ A}$

---

## 5. Protection Architecture & Parameter Limits

### 5.1 Factory Default Parameters (P01..P09)

| Parameter | Code | Function | Default Value | Settable Range | Step | Description |
|:---|:---:|:---|:---:|:---:|:---:|:---|
| **P01** | `ov_v` | Over-Voltage Trip Limit | **$245\text{ V}$** | $230\text{ V} .. 270\text{ V}$ | $1\text{ V}$ | De-energizes relay if $V > \text{P01}$ |
| **P02** | `uv_v` | Under-Voltage Trip Limit | **$180\text{ V}$** | $140\text{ V} .. 210\text{ V}$ | $1\text{ V}$ | De-energizes relay if $V < \text{P02}$ |
| **P03** | `hys_v` | Voltage Hysteresis | **$10\text{ V}$** | $2\text{ V} .. 20\text{ V}$ | $1\text{ V}$ | Start window: $(\text{P02}+\text{P03}) .. (\text{P01}-\text{P03})$ |
| **P04** | `oc_ca` | Running Overcurrent Limit | **$1.40\text{ A}$** ($140\text{ cA}$) | $0.50\text{ A} .. 9.99\text{ A}$ | $0.05\text{ A}$ | Max continuous motor running current |
| **P05** | `inr_x10` | Inrush Current Multiplier | **$2.5\times$** ($25$) | $1.5\times .. 5.0\times$ | $0.1\times$ | Startup limit = $\text{P04} \times \text{P05}$ ($3.50\text{ A}$) |
| **P06** | `tin_ds` | Inrush Grace Window | **$1.5\text{ s}$** ($15\text{ ds}$) | $0.5\text{ s} .. 5.0\text{ s}$ | $0.1\text{ s}$ | Startup blanking window duration |
| **P07** | `toc_ds` | Running Overcurrent Delay | **$0.5\text{ s}$** ($5\text{ ds}$) | $0.1\text{ s} .. 5.0\text{ s}$ | $0.1\text{ s}$ | Permitted continuous overload before trip |
| **P08** | `delay_min` | Anti-Short-Cycle Restart | **$5\text{ min}$** | $1\text{ min} .. 10\text{ min}$ | $1\text{ min}$ | Pressure equalization delay after power-on/trip |
| **P09** | `ret_cnt` | Consecutive Overcurrent Trips | **$3\text{ trips}$** | $1 .. 5$ | $1$ | Trips allowed before permanent `LOC3` lockout |

### 5.2 Operating States & Transitions

```mermaid
stateDiagram-v2
    [*] --> ST_DELAY : Boot / Power-On
    ST_DELAY --> ST_RUN : Countdown 0:00 AND Voltage in (UV+HYS .. OV-HYS)
    ST_RUN --> ST_TRIP : Fault Occurred (UV, OV, OC)
    ST_TRIP --> ST_DELAY : 3-Second Fault Display Complete (oc_fail < P09)
    ST_TRIP --> ST_LOCKOUT : OC Trips >= P09 (Persistent Lockout)
    ST_LOCKOUT --> ST_DELAY : User Holds 'OK' for 3.0 Seconds
```

1. **`ST_DELAY` (Startup Countdown):** Relay OFF. LED blinks at 1 Hz (`LED_SLOW`). Display shows countdown (`05:00`). If voltage drifts outside $(\text{UV}+\text{HYS}) .. (\text{OV}-\text{HYS})$, timer holds at full 5 minutes and alternates fault code (`E-UV` / `E-OV`) with time.
2. **`ST_RUN` (Normal Protection):** Relay ON. LED solid ON (`LED_ON`). Display alternates Voltage (` 220`) and Current (`A140`) every 2 seconds. Evaluates faults every 20 ms. If healthy for 3 continuous minutes (`HEALTHY_CLEAR_MS`), clears persistent OC failure count.
3. **`ST_TRIP` (Fault Display):** Relay de-energized immediately in ISR. Buzzer sounds 3 rapid alert beeps (`BEEP_ALERT`). LED flashes rapidly at 4 Hz (`LED_FAST`). Display latches fault text (`E-UV`, `E-OV`, `E-OC`) for 3.0 seconds (`TRIP_SHOW_MS`). If OC trip, increments persistent `oc_fail` counter in Flash.
4. **`ST_LOCKOUT` (Persistent Lockout `LOC3`):** Relay locked OFF. LED double-flashes every 1 s (`LED_DOUBLE`). Display displays `LOC3`. Buzzer sounds two 400 ms lock tones (`BEEP_LOCK`) every 30 seconds. Cleared only by holding the 'OK' button continuously for 3.0 seconds.

---

## 6. Non-Volatile Storage (NVM) & Flash Layout

- **Locations:** Dual alternating CH32V003 64-byte Flash pages at **`0x08003F80`** (`NVM_PAGE_A_ADDR`) and **`0x08003FC0`** (`NVM_PAGE_B_ADDR`), protected by `ldscript_nvm.ld` (`LENGTH = 16256`).
- **Structure Size:** Exactly 64 bytes (`_Static_assert(sizeof(SystemConfig_t) == 64)`), including a 32-bit monotonic save sequence counter (`seq_lo`, `seq_hi`).
- **Integrity & Plausibility Checks:** CCITT-FALSE CRC16 ($x^{16} + x^{12} + x^5 + 1$, initial `0xFFFF`) over bytes `0..61`, followed by boot plausibility checks (`cal_v_q12 > 0`, `cal_a_q12 > 0`, `ov_v > uv_v + 2*hys_v`) falling back to factory defaults if invalid.
- **Hardware Programming & DMA Resync:** Uses CH32V003 Fast-Page Program hardware (`REG_FLASH_CTLR_FTPG`). Suspends `DMA1_Channel1_IRQn` during erase/write and calls `adc_resync()` (`warmup = 2U`) before re-enabling the IRQ.

---

## 7. Resource Budget & Compilation Metrics

### 7.1 Verified PlatformIO Build Metrics (GCC 15.2.0 RISC-V `rv32ec`, `-O2`)
- **Target:** `genericCH32V003A4M6` (`ldscript_nvm.ld` hard limit **16,256 bytes**)
- **Compiler Flags:** `-std=gnu11 -O2 -fno-strict-aliasing -fwrapv -mstrict-align -ffunction-sections -fdata-sections -Wall -Wextra -Wshadow -Wundef -Wl,--gc-sections`
- **Flash ROM Utilization:** **$14,976\text{ bytes}$ / $16,256\text{ bytes}$ ($92.1\%$)** (1,280 bytes free below NVM pages)
- **SRAM Utilization:** **$1,628\text{ bytes}$ / $2,048\text{ bytes}$ ($79.5\%$)** (420 bytes free for stack and interrupt frames)
- **Static Checks:** `0` compiler warnings; `pio check` (`cppcheck`) passed with `0` defects.

### 7.2 Static SRAM Allocation Breakdown (`firmware.map`)
- DMA Ping-Pong Buffer (`dma_buf`): $1,024\text{ bytes}$
- 16-Cycle Block Ring (`ring`): $256\text{ bytes}$
- Active RAM Config (`g_cfg`): $64\text{ bytes}$
- Real-Time Sensor Telemetry (`g_sens`): $28\text{ bytes}$
- Display, Keypad, FSM, Filter, and SysTick Globals: $256\text{ bytes}$
- **Stack Headroom:** $\mathbf{420\text{ bytes}}$ free space for call stack and interrupt frames.

---

## 8. Known Limitations & Outstanding Hardware Validation

1. **Analog Dynamic Range Deficiency:** At 220 V AC, the ZMPT101B ($820\text{ k}\Omega / 100\ \Omega$) yields only $\approx 5.5\text{ ADC counts RMS}$. The delta between nominal 220 V and the 180 V undervoltage limit is only **$1.0\text{ ADC count}$**. Hardware resistor retuning is mandatory for genuine precision.
2. **Current Transformer Verification:** The 2000:1 ratio for ZHT103 must be confirmed on bench hardware with a precision current source.
3. **Display Smoothing Decoupling (Resolved):** Fast 20 ms single-cycle RMS (`vac_raw_dv`, `i_raw_ca`) now drives `fsm_on_block()` directly in the DMA ISR, while the 16-cycle window RMS and 4-stage display smoothing (`adc_process_pending()`) execute in the cooperative main loop.
