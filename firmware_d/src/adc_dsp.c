/* adc_dsp.c - Hardware-timed 6400 Hz ADC acquisition and True-RMS DSP engine.
 * Pipeline: TIM1 TRGO (6400 Hz) -> ADC1 Scan -> Circular DMA1 Ping-Pong Buffer.
 * Fires DMA1_Channel1_IRQHandler every 20 ms (128 samples = one 50 Hz cycle) to compute
 * fast single-cycle RMS & protection trips; main-loop adc_process_pending() computes
 * the 16-cycle (320 ms) window RMS, scan metrics, and smoothed display values. */
#include "system.h"

#define BUF_HALF_WORDS  (SAMPLES_PER_BLOCK * ADC_NCH)
#define TIM1_PERIOD     (SYSCLK_HZ / SAMPLE_RATE_HZ)
#define INJ_SAFE_MIN    900U  /* Idle window start after regular scan completes */
#define INJ_SAFE_MAX    6500U /* Idle window end before next TIM1 trigger at 7500 */

typedef struct {
    int32_t  ema_q4;
    uint16_t hist[3];
    uint16_t shown;
    uint8_t  snap_cnt;
    bool     init;
} Filter_t;

typedef struct {
    uint32_t sum;
    uint32_t sumsq;
} BlkSum_t;

typedef struct {
    const uint16_t    *zero_q6;
    const uint16_t    *trim_q12;
    uint32_t           gain_q8;
    uint16_t           snap;
    uint16_t           dead;
    volatile uint32_t *rms_q10;
    volatile uint16_t *raw_u;
    volatile uint16_t *win_u;
    volatile uint16_t *disp_u;
} ChDesc_t;

static const ChDesc_t k_ch[ADC_NCH] = {
    {
        &g_cfg.zero_v_q6, &g_cfg.cal_v_q12, DEF_GAIN_V_Q8,
        V_SNAP_DV, V_DEAD_DV,
        &g_sens.vac_rms_q10, &g_sens.vac_raw_dv, &g_sens.vac_win_dv, &g_sens.vac_disp_dv
    },
#if ENABLE_CT
    {
        &g_cfg.zero_a_q6, &g_cfg.cal_a_q12, DEF_GAIN_A_Q8,
        A_SNAP_CA, A_DEAD_CA,
        &g_sens.ct_rms_q10, &g_sens.i_raw_ca, &g_sens.i_win_ca, &g_sens.i_disp_ca
    },
#endif
};

volatile bool g_block_ready = false;

static volatile uint16_t dma_buf[2U * BUF_HALF_WORDS] __attribute__((aligned(4)));
static volatile uint8_t  warmup = ADC_WARMUP_BLOCKS;
static Filter_t          filt[ADC_NCH];
static volatile BlkSum_t ring[ADC_NCH][WIN_BLOCKS];
static uint8_t           ring_idx;
static volatile uint8_t  ring_fill;
static const volatile uint16_t * volatile pending_blk;

/* Bench scan metrics collected only while scan_on is active. */
static volatile bool     scan_on;
static volatile uint16_t scan_lo[ADC_NCH];
static volatile uint16_t scan_hi[ADC_NCH];
static volatile uint16_t scan_dc[ADC_NCH];
static volatile uint16_t scan_rms100[ADC_NCH];

/* Keep a single Flash copy of 64-bit rounded integer square root. */
__attribute__((noinline)) static uint32_t isqrt64(uint64_t n)
{
    uint64_t root = 0;
    uint64_t bit  = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    if (n > root) root++;
    return (uint32_t)root;
}

static void scan_record_peaks(const volatile uint16_t *blk)
{
    for (uint32_t i = 0; i < SAMPLES_PER_BLOCK; i++) {
        for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
            uint16_t x = blk[i * ADC_NCH + ch];
            if (x < scan_lo[ch]) scan_lo[ch] = x;
            if (x > scan_hi[ch]) scan_hi[ch] = x;
        }
    }
}

static BlkSum_t block_sums(const volatile uint16_t *blk, uint8_t offset)
{
    BlkSum_t r = { 0, 0 };
    for (uint32_t i = 0; i < SAMPLES_PER_BLOCK; i++) {
        uint32_t x = blk[i * ADC_NCH + offset];
        r.sum   += x;
        r.sumsq += x * x;
    }
    return r;
}

/* Compute AC variance in Q20 from sums over 2^log2n samples (removes DC bias exactly). */
static uint64_t var_q20(uint32_t sum, uint32_t sumsq, uint8_t log2n)
{
    uint32_t n   = 1UL << log2n;
    uint64_t num = (uint64_t)sumsq * n - (uint64_t)sum * sum;
    int      sh  = 20 - 2 * (int)log2n;
    return (sh >= 0) ? (num << sh) : (num >> (-sh));
}

/* Convert raw Q10 RMS counts to physical units (0.1 V or 0.01 A):
 * subtract zero-floor in quadrature, scale by measured VDD, apply gain & trim. */
__attribute__((noinline)) static uint16_t to_units(uint8_t ch, uint32_t rms_q10)
{
    const ChDesc_t *c = &k_ch[ch];
    uint64_t r2     = (uint64_t)rms_q10 * rms_q10;
    uint32_t z_q10  = (uint32_t)(*c->zero_q6) << 4;
    uint64_t z2     = (uint64_t)z_q10 * z_q10;
    uint32_t clean  = (r2 > z2) ? isqrt64(r2 - z2) : 0U;
    uint64_t mv_q10 = ((uint64_t)clean * g_sens.vdd_mv) >> 10;
    uint64_t u      = mv_q10 * c->gain_q8 * (*c->trim_q12);
    u = (u + (1ULL << 29)) >> 30;
    return (u > 65535ULL) ? 65535U : (uint16_t)u;
}

/* 4-stage display filter: median-3 -> EMA (1/16) -> 2-block snap -> deadband. */
static uint16_t filter_update(Filter_t *f, uint16_t raw, uint16_t snap, uint16_t dead)
{
    if (!f->init) {
        f->hist[0] = f->hist[1] = f->hist[2] = raw;
        f->ema_q4   = (int32_t)raw * 16;
        f->shown    = raw;
        f->snap_cnt = 0U;
        f->init     = true;
        return raw;
    }

    f->hist[0] = f->hist[1];
    f->hist[1] = f->hist[2];
    f->hist[2] = raw;

    uint16_t med = math_median3(f->hist[0], f->hist[1], f->hist[2]);
    int32_t  x   = (int32_t)med * 16;

    if (math_abs_i32(x - f->ema_q4) > (int32_t)snap * 16) {
        if (++f->snap_cnt >= 2U) {
            f->ema_q4   = x;
            f->shown    = med;
            f->snap_cnt = 0U;
        }
    } else {
        f->snap_cnt = 0U;
        f->ema_q4  += (x - f->ema_q4) / 16;
    }

    uint16_t avg = (uint16_t)((f->ema_q4 + 8) / 16);
    if (math_abs_diff_u16(avg, f->shown) > dead) {
        f->shown = avg;
    }
    return f->shown;
}

static void process_block(const volatile uint16_t *blk)
{
    if (warmup) {
        warmup--;
        return;
    }

    /* Single-cycle (20 ms) RMS for fast trip path, and push into 16-cycle ring. */
    for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
        BlkSum_t s = block_sums(blk, ch);
        ring[ch][ring_idx] = s;
        uint32_t q10 = isqrt64(var_q20(s.sum, s.sumsq, LOG2_SAMPLES_BLOCK));
        *k_ch[ch].rms_q10 = q10;
        *k_ch[ch].raw_u   = to_units(ch, q10);
    }

    pending_blk = blk;
    ring_idx = (uint8_t)((ring_idx + 1U) & (WIN_BLOCKS - 1U));
    if (ring_fill < WIN_BLOCKS) ring_fill++;

    fsm_on_block(&g_sens);
    g_sens.blocks++;
    g_block_ready = true;
}

void adc_process_pending(void)
{
    if (!g_block_ready) return;

    uint32_t sum[ADC_NCH];
    uint32_t sumsq[ADC_NCH];
    uint8_t  fill;

    do {
        g_block_ready = false;
        const volatile uint16_t *blk = pending_blk;
        fill = ring_fill;
        for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
            uint32_t s  = 0;
            uint32_t sq = 0;
            for (uint8_t k = 0; k < fill; k++) {
                s  += ring[ch][k].sum;
                sq += ring[ch][k].sumsq;
            }
            sum[ch]   = s;
            sumsq[ch] = sq;
        }
        if (scan_on && blk) scan_record_peaks(blk);
    } while (g_block_ready);

    if (fill == 0U) return;

    /* 16-cycle (320 ms) RMS window for display, delay window, and calibration. */
    for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
        if (fill < WIN_BLOCKS) {
            *k_ch[ch].win_u = *k_ch[ch].raw_u;
        } else {
            uint32_t q10 = isqrt64(var_q20(sum[ch], sumsq[ch], LOG2_SAMPLES_BLOCK + LOG2_WIN_BLOCKS));
            if (scan_on) {
                uint8_t sh = LOG2_SAMPLES_BLOCK + LOG2_WIN_BLOCKS;
                scan_dc[ch] = (uint16_t)((sum[ch] + (1UL << (sh - 1U))) >> sh);
                uint32_t r100 = (q10 * 100UL + 512UL) >> 10;
                scan_rms100[ch] = (r100 > 65535UL) ? 65535U : (uint16_t)r100;
            }
            *k_ch[ch].win_u = to_units(ch, q10);
        }
        *k_ch[ch].disp_u = filter_update(&filt[ch], *k_ch[ch].win_u, k_ch[ch].snap, k_ch[ch].dead);
    }
}

void adc_resync(void)
{
    warmup = 2U;
}

void adc_filter_reset(void)
{
    for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
        filt[ch].init = false;
    }
}

void DMA1_Channel1_IRQHandler(void) __attribute__((interrupt));
void DMA1_Channel1_IRQHandler(void)
{
    uint32_t flags = DMA1->INTFR;
    if (flags & DMA_HTIF1) {
        DMA1->INTFCR = DMA_CHTIF1;
        process_block(&dma_buf[0]);
    }
    if (flags & DMA_TCIF1) {
        DMA1->INTFCR = DMA_CTCIF1;
        process_block(&dma_buf[BUF_HALF_WORDS]);
    }
}

void adc_init(void)
{
    RCC->APB2PCENR |= RCC_APB2Periph_ADC1 | RCC_APB2Periph_TIM1;
    RCC->AHBPCENR  |= RCC_AHBPeriph_DMA1;

    RCC->APB2PRSTR |= RCC_APB2Periph_ADC1;
    RCC->APB2PRSTR &= ~RCC_APB2Periph_ADC1;

    /* ADC clock = 48 MHz / 4 = 12 MHz; 43-cycle sample time on all active channels. */
    RCC->CFGR0 = (RCC->CFGR0 & ~RCC_ADCPRE) | RCC_ADCPRE_DIV4;
    uint32_t t = ADC_SAMPLE_TIME_CODE;
    ADC1->SAMPTR2 = (t << (REG_ADC_SAMPTR_BITS * ADC_CH_VAC)) |
                    (t << (REG_ADC_SAMPTR_BITS * ADC_CH_CT))  |
                    (t << (REG_ADC_SAMPTR_BITS * ADC_CH_KEY)) |
                    (t << (REG_ADC_SAMPTR_BITS * ADC_CH_VREF));

    ADC1->RSQR1 = (uint32_t)(ADC_NCH - 1U) << REG_ADC_RSQR1_LEN_SHIFT;
    ADC1->RSQR3 = ADC_CH_VAC
#if ENABLE_CT
                | ((uint32_t)ADC_CH_CT << REG_ADC_RSQR3_SLOT_SHIFT)
#endif
                ;
    ADC1->CTLR1 = REG_ADC_CTLR1_SCAN;
    ADC1->CTLR2 = ADC_ADON | REG_ADC_CTLR2_JEXTTRIG | REG_ADC_CTLR2_JEXTSEL_SW;
    Delay_Us(20);

    ADC1->CTLR2 |= ADC_RSTCAL;
    while (ADC1->CTLR2 & ADC_RSTCAL) {}
    ADC1->CTLR2 |= ADC_CAL;
    while (ADC1->CTLR2 & ADC_CAL) {}

    g_sens.vdd_mv = 5000U;
}

void adc_start(void)
{
    NVIC_SetPriority(DMA1_Channel1_IRQn, 0x00U);
    NVIC_SetPriority(SysTick_IRQn, 0x80U);

    DMA1_Channel1->CFGR  = 0;
    DMA1_Channel1->CNTR  = 2U * BUF_HALF_WORDS;
    DMA1_Channel1->PADDR = (uint32_t)&ADC1->RDATAR;
    DMA1_Channel1->MADDR = (uint32_t)dma_buf;
    DMA1_Channel1->CFGR  = DMA_CFGR1_MINC | DMA_CFGR1_PSIZE_0 | DMA_CFGR1_MSIZE_0 |
                           DMA_CFGR1_CIRC | DMA_CFGR1_HTIE | DMA_CFGR1_TCIE |
                           DMA_CFGR1_PL_1 | DMA_CFGR1_EN;
    NVIC_EnableIRQ(DMA1_Channel1_IRQn);

    ADC1->CTLR2 |= ADC_DMA | ADC_EXTTRIG;

    TIM1->CTLR1  = 0;
    TIM1->CTLR2  = REG_TIM1_MMS_UPDATE;
    TIM1->PSC    = 0;
    TIM1->ATRLR  = TIM1_PERIOD - 1U;
    TIM1->RPTCR  = 0;
    TIM1->SWEVGR = TIM_UG;
    TIM1->CTLR1  = TIM_CEN;
}

uint16_t adc_read_injected(uint8_t channel)
{
    bool     timer_running = (TIM1->CTLR1 & TIM_CEN) != 0U;
    uint32_t irq           = cpu_irq_save();

    if (timer_running) {
        uint32_t c;
        do { c = TIM1->CNT; } while (c < INJ_SAFE_MIN || c > INJ_SAFE_MAX);
    }
    ADC1->ISQR   = (uint32_t)channel << REG_ADC_ISQR_JSQ4_SHIFT;
    ADC1->STATR &= ~REG_ADC_STATR_JEOC;
    ADC1->CTLR2 |= REG_ADC_CTLR2_JSWSTART;
    for (uint32_t g = 2000U; !(ADC1->STATR & REG_ADC_STATR_JEOC) && g; g--) {}
    uint16_t result = (uint16_t)ADC1->IDATAR1;

    cpu_irq_restore(irq);
    return result;
}

void adc_service(void)
{
    static uint32_t last = 1UL;
    static int32_t  vdd_ema_q4 = 0;

    if (vdd_ema_q4 != 0 && (uint32_t)(g_ms - last) < 500UL) return;
    last = g_ms ? g_ms : 1UL;

    uint32_t sum = 0;
    uint32_t lo  = 0xFFFFFFFFUL;
    uint32_t hi  = 0;
    for (uint8_t i = 0; i < 6U; i++) {
        uint32_t r = adc_read_injected(ADC_CH_VREF);
        sum += r;
        if (r < lo) lo = r;
        if (r > hi) hi = r;
    }
    sum -= (lo + hi);
    if (sum == 0UL) return;

    /* VREFINT = 1200 mV = (ADC / 1024) * VDD -> VDD = (1200 * 1024 * 4) / sum_of_4. */
    uint32_t mv = (1200UL * 1024UL * 4UL) / sum;
    if (mv >= 2800UL && mv <= 5500UL) {
        int32_t x = (int32_t)mv * 16;
        vdd_ema_q4 = (vdd_ema_q4 == 0) ? x : (vdd_ema_q4 + (x - vdd_ema_q4) / 8);
        g_sens.vdd_mv = (uint16_t)((vdd_ema_q4 + 8) / 16);
    }
}

uint16_t adc_measure_noise_q6(uint8_t which)
{
    uint64_t acc = 0;
    for (uint8_t n = 0; n < RMS_AVG_BLOCKS; n++) {
        uint32_t b = g_sens.blocks;
        while (g_sens.blocks == b) {
            hal_wdg_kick();
            if (g_block_ready) adc_process_pending();
        }
        uint64_t r = (which < ADC_NCH) ? *k_ch[which].rms_q10 : 0ULL;
        acc += r * r;
    }
    uint32_t q10 = isqrt64(acc >> LOG2_RMS_AVG_BLOCKS);
    uint32_t q6  = (q10 + 8U) >> 4;
    return (q6 > 65535UL) ? 65535U : (uint16_t)q6;
}

void adc_scan_reset_peaks(void)
{
    uint32_t irq = cpu_irq_save();
    for (uint8_t ch = 0; ch < ADC_NCH; ch++) {
        scan_lo[ch] = 1023U;
        scan_hi[ch] = 0U;
    }
    cpu_irq_restore(irq);
}

void adc_scan_enable(bool on)
{
    if (on) adc_scan_reset_peaks();
    scan_on = on;
}

void adc_scan_read(uint8_t ch, ScanCh_t *out)
{
    if (ch >= ADC_NCH) ch = 0U;
    uint32_t irq = cpu_irq_save();
    out->dc       = scan_dc[ch];
    out->lo       = scan_lo[ch];
    out->hi       = scan_hi[ch];
    out->rms_x100 = scan_rms100[ch];
    cpu_irq_restore(irq);
}
