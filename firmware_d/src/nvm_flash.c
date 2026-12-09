/* nvm_flash.c - Dual-page power-fail-safe Flash configuration storage (64-byte fast pages).
 * Alternates between NVM_PAGE_A_ADDR and NVM_PAGE_B_ADDR using a monotonic sequence counter
 * and CRC-16/CCITT-FALSE checksum so a power loss during write never corrupts saved calibration. */
#include "system.h"
#include <string.h>

#define NVM_VERSION  1U
#define NVM_WORDS    (sizeof(SystemConfig_t) / 4U)

static uint32_t active_addr = 0UL;
static uint32_t active_seq  = 0UL;

static uint16_t crc16_ccitt(const uint8_t *p, uint32_t len)
{
    uint16_t crc = 0xFFFFU;
    while (len--) {
        crc ^= (uint16_t)(*p++) << 8;
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

__attribute__((noinline)) static void flash_wait(void)
{
    while (FLASH->STATR & REG_FLASH_STATR_BUSY) {
        hal_wdg_kick();
    }
}

static bool page_valid(uint32_t addr, uint32_t *seq_out)
{
    const SystemConfig_t *f = (const SystemConfig_t *)addr;
    if (f->version != NVM_VERSION) return false;
    if (f->crc != crc16_ccitt((const uint8_t *)f, sizeof(*f) - 2U)) return false;
    *seq_out = ((uint32_t)f->seq_hi << 16) | f->seq_lo;
    return true;
}

static void flash_write_page(uint32_t addr, const SystemConfig_t *cfg)
{
    /* Pause DMA ISR only if already running so Flash stall cannot preempt execution. */
    bool dma_active = (DMA1_Channel1->CFGR & DMA_CFGR1_EN) != 0U;
    if (dma_active) NVIC_DisableIRQ(DMA1_Channel1_IRQn);

    FLASH->KEYR     = REG_FLASH_KEY1;
    FLASH->KEYR     = REG_FLASH_KEY2;
    FLASH->MODEKEYR = REG_FLASH_KEY1;
    FLASH->MODEKEYR = REG_FLASH_KEY2;
    flash_wait();

    /* Step 1: Erase target 64-byte page. */
    FLASH->CTLR |= REG_FLASH_CTLR_FTER;
    FLASH->ADDR  = addr;
    FLASH->CTLR |= REG_FLASH_CTLR_START;
    flash_wait();
    FLASH->CTLR &= ~REG_FLASH_CTLR_FTER;

    /* Step 2: Reset page buffer and latch 16 x 32-bit words. */
    FLASH->CTLR |= REG_FLASH_CTLR_FTPG | REG_FLASH_CTLR_BUFRST;
    flash_wait();

    const uint32_t *src    = (const uint32_t *)cfg;
    volatile uint32_t *dst = (volatile uint32_t *)addr;
    for (uint32_t i = 0; i < NVM_WORDS; i++) {
        dst[i] = src[i];
        FLASH->CTLR |= REG_FLASH_CTLR_BUFLOAD;
        flash_wait();
    }

    /* Step 3: Commit page buffer and re-lock Flash controller. */
    FLASH->ADDR  = addr;
    FLASH->CTLR |= REG_FLASH_CTLR_START;
    flash_wait();
    FLASH->CTLR &= ~REG_FLASH_CTLR_FTPG;
    FLASH->CTLR |= REG_FLASH_CTLR_LOCK | REG_FLASH_CTLR_FLOCK;

    if (dma_active) {
        adc_resync();
        NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    }
}

void nvm_params_defaults(SystemConfig_t *c)
{
    c->ov_v      = DEF_OV_V;
    c->uv_v      = DEF_UV_V;
    c->hys_v     = DEF_HYS_V;
    c->oc_ca     = DEF_OC_CA;
    c->inr_x10   = DEF_INR_X10;
    c->tin_ds    = DEF_TIN_DS;
    c->toc_ds    = DEF_TOC_DS;
    c->delay_min = DEF_DELAY_MIN;
    c->ret_cnt   = DEF_RET_CNT;
}

static void nvm_all_defaults(SystemConfig_t *c)
{
    memset(c, 0, sizeof(*c));
    nvm_params_defaults(c);
    c->cal_v_q12 = DEF_CAL_V_Q12;
    c->cal_a_q12 = DEF_CAL_A_Q12;
    c->zero_v_q6 = DEF_ZERO_Q6;
    c->zero_a_q6 = DEF_ZERO_Q6;
    c->version   = NVM_VERSION;
}

bool nvm_save(void)
{
    uint32_t target = (active_addr == NVM_PAGE_B_ADDR) ? NVM_PAGE_A_ADDR : NVM_PAGE_B_ADDR;
    uint32_t seq    = active_seq + 1UL;

    g_cfg.version = NVM_VERSION;
    g_cfg.seq_lo  = (uint16_t)seq;
    g_cfg.seq_hi  = (uint16_t)(seq >> 16);
    g_cfg.crc     = crc16_ccitt((const uint8_t *)&g_cfg, sizeof(g_cfg) - 2U);

    flash_write_page(target, &g_cfg);

    if (memcmp((const void *)target, &g_cfg, sizeof(g_cfg)) != 0) return false;
    active_addr = target;
    active_seq  = seq;
    return true;
}

void nvm_load(void)
{
    uint32_t seq_a = 0UL;
    uint32_t seq_b = 0UL;
    bool va = page_valid(NVM_PAGE_A_ADDR, &seq_a);
    bool vb = page_valid(NVM_PAGE_B_ADDR, &seq_b);

    if (va || vb) {
        /* Signed subtraction keeps ordering valid across 32-bit sequence rollover. */
        bool use_a = va && (!vb || (int32_t)(seq_a - seq_b) > 0);
        active_addr = use_a ? NVM_PAGE_A_ADDR : NVM_PAGE_B_ADDR;
        active_seq  = use_a ? seq_a : seq_b;
        memcpy(&g_cfg, (const void *)active_addr, sizeof(g_cfg));

        /* Plausibility guard: ensure positive gains and non-overlapping hysteresis window. */
        if (g_cfg.cal_v_q12 > 0U && g_cfg.cal_a_q12 > 0U &&
            (uint32_t)g_cfg.ov_v > ((uint32_t)g_cfg.uv_v + (2UL * g_cfg.hys_v))) {
            return;
        }
    } else {
        active_addr = 0UL;
        active_seq  = 0UL;
    }
    nvm_all_defaults(&g_cfg);
    (void)nvm_save();
}

void nvm_clear_fail(void)
{
    if (g_cfg.oc_fail != 0U) {
        g_cfg.oc_fail = 0U;
        (void)nvm_save();
    }
}
