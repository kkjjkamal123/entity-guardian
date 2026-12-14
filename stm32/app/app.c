/* STM32 safety controller: watches the QNX guardian over UART and owns the safe state.
 *
 * NORMAL  green LED (yellow when the guardian reports shedding/containment)
 * SAFE    red LED + SAFE_OUT high (limp-home), entered on its own when:
 *           - no valid heartbeat for HB_TIMEOUT_MS (guardian or QNX hung, cable cut), or
 *           - guardian reports risk >= RISK_SAFE_PCT for RISK_SAFE_MS
 *         left only after RECOVER_HB consecutive good heartbeats with normal risk.
 * Button  sends BTN: the guardian cycles baseline -> fixed -> smart -> signal live.
 *
 * Signal node: every SIG_MS it samples the (simulated) wheel speed and steering angle and sends
 *   SIG,<seq>,<hb_seq>,<d_ms>,<speed_x10>,<steer_x10>
 * hb_seq is the last heartbeat received before the sample and d_ms the time from that heartbeat to
 * the sample, so QNX can compute each sample's age on its own clock (no clock sync needed).
 * FI,<lat_ms>,<drop_pct> from the guardian emulates a congested sensor link: samples are held for
 * lat_ms before sending and drop_pct of them are lost.
 *
 * CubeMX pin labels needed: LED_G, LED_Y, LED_R, SAFE_OUT (GPIO output), BTN (GPIO input).
 * If IWDG is enabled in CubeMX it is refreshed here, so a firmware hang resets the MCU.
 */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frame.h"

#define HB_TIMEOUT_MS 200
#define RECOVER_HB    10
#define RISK_SAFE_PCT 95
#define RISK_SAFE_MS  1000
#define DEBOUNCE_MS   30
#define SIG_MS        20
#define SIG_RING      32 /* holds up to (SIG_RING - 1) * SIG_MS = 620 ms of samples */
#define LAT_MAX_MS    600
#ifndef BTN_ACTIVE_LOW
#define BTN_ACTIVE_LOW 1 /* Nucleo B1 pulls low when pressed */
#endif

#ifdef HAL_IWDG_MODULE_ENABLED
extern IWDG_HandleTypeDef hiwdg;
#endif

enum { ST_WAIT, ST_NORMAL, ST_SAFE };

static UART_HandleTypeDef *link;
static uint8_t rx_byte;
static volatile uint8_t ring[128];
static volatile uint16_t head;
static uint16_t tail;
static char line[64];
static uint8_t len;
static int state = ST_WAIT, good_hb, degraded;
static uint32_t last_hb, risk_since;
static uint32_t hb_seq, hb_rx, next_sig, lat_ms, drop_pct;
static uint16_t sig_seq;
static struct { uint16_t seq; uint32_t hb, d, t; } sig[SIG_RING];
static uint8_t sig_w, sig_r;

static void send(const char *payload)
{
    char b[48];
    int n = frame_seal(b, sizeof b, payload);
    if (n > 0)
        HAL_UART_Transmit(link, (uint8_t *)b, (uint16_t)n, 20);
}

static void enter(int s)
{
    if (s == state)
        return;
    state = s;
    good_hb = 0;
    send(s == ST_SAFE ? "SAFE" : "OK");
}

static void on_heartbeat(int risk, int shed, uint32_t now)
{
    last_hb = now;
    degraded = shed;
    if (risk >= RISK_SAFE_PCT) {
        if (!risk_since)
            risk_since = now ? now : 1;
        else if (now - risk_since >= RISK_SAFE_MS)
            enter(ST_SAFE); /* deadlines keep failing: stop trusting the compute side */
        return;
    }
    risk_since = 0;
    if (state == ST_WAIT || (state == ST_SAFE && ++good_hb >= RECOVER_HB))
        enter(ST_NORMAL);
}

static void on_line(char *s, uint32_t now)
{
    if (frame_check(s) != 0)
        return;
    char *f[5];
    int n = 0;
    for (char *p = s; p && n < 5;) { /* HB,seq,mode,risk,shed  or  FI,lat,drop */
        f[n++] = p;
        if ((p = strchr(p, ',')))
            *p++ = 0;
    }
    if (n == 5 && strcmp(f[0], "HB") == 0) {
        hb_seq = strtoul(f[1], NULL, 10);
        hb_rx = now;
        on_heartbeat(atoi(f[3]), atoi(f[4]), now);
    } else if (n == 3 && strcmp(f[0], "FI") == 0) {
        long l = atol(f[1]), d = atol(f[2]);
        if (l >= 0 && l <= LAT_MAX_MS && d >= 0 && d <= 100) { /* ignore out-of-range commands */
            lat_ms = (uint32_t)l;
            drop_pct = (uint32_t)d;
        }
    }
}

static int tri(uint32_t t, uint32_t period, int lo, int hi) /* triangle wave, integer only */
{
    uint32_t p = t % period, half = period / 2;
    uint32_t x = p < half ? p : period - p;
    return lo + (int)((int64_t)(hi - lo) * x / half);
}

static void signals(uint32_t now)
{
    if ((int32_t)(now - next_sig) >= 0) { /* sample */
        next_sig = now + SIG_MS;
        uint8_t nx = (uint8_t)((sig_w + 1) % SIG_RING);
        if (nx == sig_r) /* full: the oldest sample is lost */
            sig_r = (uint8_t)((sig_r + 1) % SIG_RING);
        sig[sig_w].seq = sig_seq++;
        sig[sig_w].hb = hb_seq;
        sig[sig_w].d = now - hb_rx;
        sig[sig_w].t = now;
        sig_w = nx;
    }
    for (int sent = 0; sent < 2 && sig_r != sig_w && now - sig[sig_r].t >= lat_ms; sent++) {
        uint16_t q = sig[sig_r].seq;
        if ((uint32_t)(q * 37u % 100u) >= drop_pct) { /* deterministic loss pattern */
            char b[48];
            snprintf(b, sizeof b, "SIG,%u,%lu,%lu,%d,%d", q, (unsigned long)sig[sig_r].hb,
                     (unsigned long)sig[sig_r].d, tri(sig[sig_r].t, 20000, 300, 900), tri(sig[sig_r].t, 6000, -150, 150));
            send(b);
        }
        sig_r = (uint8_t)((sig_r + 1) % SIG_RING);
    }
}

static void button(uint32_t now)
{
    static int stable, last;
    static uint32_t since;
    int raw = HAL_GPIO_ReadPin(BTN_GPIO_Port, BTN_Pin) == (BTN_ACTIVE_LOW ? GPIO_PIN_RESET : GPIO_PIN_SET);
    if (raw != last) {
        last = raw;
        since = now;
    } else if (raw != stable && now - since >= DEBOUNCE_MS) {
        stable = raw;
        if (stable)
            send("BTN");
    }
}

static void leds(uint32_t now)
{
    int blink = (now / 250) & 1;
    HAL_GPIO_WritePin(LED_G_GPIO_Port, LED_G_Pin, (GPIO_PinState)(state == ST_NORMAL && !degraded));
    HAL_GPIO_WritePin(LED_Y_GPIO_Port, LED_Y_Pin,
                      (GPIO_PinState)((state == ST_NORMAL && degraded) || (state == ST_WAIT && blink)));
    HAL_GPIO_WritePin(LED_R_GPIO_Port, LED_R_Pin, (GPIO_PinState)(state == ST_SAFE));
    HAL_GPIO_WritePin(SAFE_OUT_GPIO_Port, SAFE_OUT_Pin, (GPIO_PinState)(state == ST_SAFE));
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if (h != link)
        return;
    uint16_t nx = (uint16_t)((head + 1) % sizeof ring);
    if (nx != tail) {
        ring[head] = rx_byte;
        head = nx;
    }
    HAL_UART_Receive_IT(link, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if (h == link) /* overrun/noise: re-arm reception */
        HAL_UART_Receive_IT(link, &rx_byte, 1);
}

void app_init(UART_HandleTypeDef *l)
{
    link = l;
    HAL_UART_Receive_IT(link, &rx_byte, 1);
    send("OK");
}

void app_loop(void)
{
    uint32_t now = HAL_GetTick();
    while (tail != head) {
        char c = (char)ring[tail];
        tail = (uint16_t)((tail + 1) % sizeof ring);
        if (c == '\r')
            continue;
        if (c == '\n') {
            line[len] = 0;
            len = 0;
            on_line(line, now);
        } else if (len < sizeof line - 1) {
            line[len++] = c;
        } else {
            len = 0;
        }
    }
    if (state == ST_NORMAL && now - last_hb > HB_TIMEOUT_MS)
        enter(ST_SAFE);
    if (state == ST_SAFE && now - last_hb > HB_TIMEOUT_MS)
        good_hb = 0; /* recovery needs consecutive heartbeats */
    signals(now);
    button(now);
    leds(now);
#ifdef HAL_IWDG_MODULE_ENABLED
    HAL_IWDG_Refresh(&hiwdg);
#endif
}
