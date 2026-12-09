/* display_tm1637.c - Bit-banged 2-wire driver for TM1637 4-digit 7-segment display.
 * Sends updates only when digits change or every 500 ms for EMI glitch recovery. */
#include "system.h"

#define SEG_COLON           0x80U
#define TM_CMD_DATA_AUTOINC 0x40U
#define TM_CMD_ADDR0        0xC0U
#define TM_CMD_DISPLAY_ON   0x88U

static uint8_t  buf[4];
static uint8_t  shown[4] = { 0xFFU, 0xFFU, 0xFFU, 0xFFU };
static uint32_t last_refresh = 170UL;

/* Keep one Flash copy; call overhead (~40 ns) is negligible vs the 3 us bus delay. */
__attribute__((noinline)) static void tm_set(uint8_t pin, uint8_t val)
{
    funDigitalWrite(pin, val);
    Delay_Us(3);
}

static void tm_start(void)
{
    tm_set(PIN_TM_DIO, 1);
    tm_set(PIN_TM_CLK, 1);
    tm_set(PIN_TM_DIO, 0);
    tm_set(PIN_TM_CLK, 0);
}

static void tm_stop(void)
{
    tm_set(PIN_TM_CLK, 0);
    tm_set(PIN_TM_DIO, 0);
    tm_set(PIN_TM_CLK, 1);
    tm_set(PIN_TM_DIO, 1);
}

static void tm_write(uint8_t b)
{
    for (uint8_t i = 0; i < 8U; i++) {
        tm_set(PIN_TM_CLK, 0);
        tm_set(PIN_TM_DIO, b & 0x01U);
        tm_set(PIN_TM_CLK, 1);
        b >>= 1;
    }
    /* 9th clock ACK slot (drive DIO low to avoid bus contention). */
    tm_set(PIN_TM_CLK, 0);
    tm_set(PIN_TM_DIO, 0);
    tm_set(PIN_TM_CLK, 1);
    tm_set(PIN_TM_CLK, 0);
}

static void tm_cmd(uint8_t cmd)
{
    tm_start();
    tm_write(cmd);
    tm_stop();
}

static uint8_t seg_for(char c)
{
    static const uint8_t digits[10] = {
        0x3FU, 0x06U, 0x5BU, 0x4FU, 0x66U, 0x6DU, 0x7DU, 0x07U, 0x7FU, 0x6FU
    };
    static const struct { char ch; uint8_t seg; } k_glyphs[] = {
        { 'A', 0x77U }, { 'C', 0x39U }, { 'd', 0x5EU }, { 'E', 0x79U },
        { 'e', 0x79U }, { 'H', 0x76U }, { 'i', 0x04U }, { 'L', 0x38U },
        { 'n', 0x54U }, { 'O', 0x3FU }, { 'o', 0x5CU }, { 'P', 0x73U },
        { 'r', 0x50U }, { 'S', 0x6DU }, { 't', 0x78U }, { 'U', 0x3EU },
        { 'V', 0x3EU }, { '-', 0x40U },
    };

    if (c >= '0' && c <= '9') return digits[c - '0'];
    for (uint8_t i = 0; i < (uint8_t)(sizeof(k_glyphs) / sizeof(k_glyphs[0])); i++) {
        if (k_glyphs[i].ch == c) return k_glyphs[i].seg;
    }
    return 0x00U;
}

static void render_dec(uint16_t v, uint8_t first_col, bool zero_pad)
{
    for (int8_t i = 3; i >= (int8_t)first_col; i--) {
        if (v == 0U && !zero_pad && i < 3) {
            buf[i] = 0x00U;
        } else {
            buf[i] = seg_for((char)('0' + (v % 10U)));
        }
        v /= 10U;
    }
}

void display_init(void)
{
    for (uint8_t i = 0; i < 4U; i++) {
        buf[i]   = 0x00U;
        shown[i] = 0xFFU; /* Force immediate first flush */
    }
}

void display_text(const char *s)
{
    for (uint8_t i = 0; i < 4U; i++) {
        buf[i] = (*s) ? seg_for(*s++) : 0x00U;
    }
}

void display_uint(uint16_t v)
{
    if (v > 9999U) v = 9999U;
    render_dec(v, 0U, false);
}

void display_uint_pad4(uint16_t v)
{
    if (v > 9999U) v = 9999U;
    render_dec(v, 0U, true);
}

void display_labeled(char label, uint16_t v)
{
    if (v > 999U) v = 999U;
    buf[0] = seg_for(label);
    render_dec(v, 1U, true);
}

void display_mmss(uint16_t seconds)
{
    uint16_t m = seconds / 60U;
    uint16_t s = seconds % 60U;
    if (m > 99U) m = 99U;
    render_dec((uint16_t)(m * 100U + s), 0U, true);
    buf[1] |= SEG_COLON;
}

void display_flush(void)
{
    bool changed = false;
    for (uint8_t i = 0; i < 4U; i++) {
        if (buf[i] != shown[i]) changed = true;
    }
    bool periodic = ((int32_t)(g_ms - last_refresh) >= 500);
    if (!changed && !periodic) return;
    if (periodic) last_refresh = g_ms;

    tm_cmd(TM_CMD_DATA_AUTOINC);
    tm_start();
    tm_write(TM_CMD_ADDR0);
    for (uint8_t i = 0; i < 4U; i++) {
        tm_write(buf[i]);
        shown[i] = buf[i];
    }
    tm_stop();
    tm_cmd((uint8_t)(TM_CMD_DISPLAY_ON | DISPLAY_BRIGHTNESS));
}
