/* Host test of the STM32 safety state machine: cc -I. -I../app -I../../common test_app.c ../app/app.c ../../common/frame.c */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "frame.h"

GPIO_TypeDef port;
int pins[5] = { 0, 0, 0, 0, 1 }; /* button released (active low) */
static uint32_t tick;
static char tx[256];
static UART_HandleTypeDef huart;
static uint8_t *rx_buf;
static int sigs; /* SIG frames sent, counted apart so they don't flood tx */

uint32_t HAL_GetTick(void) { return tick; }
int HAL_UART_Transmit(UART_HandleTypeDef *h, uint8_t *d, uint16_t n, uint32_t t)
{
    (void)h; (void)t;
    if (n >= 4 && memcmp(d, "SIG,", 4) == 0)
        sigs++;
    else if (strlen(tx) + n < sizeof tx)
        strncat(tx, (const char *)d, n);
    return 0;
}
int HAL_UART_Receive_IT(UART_HandleTypeDef *h, uint8_t *b, uint16_t n) { (void)h; (void)n; rx_buf = b; return 0; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *p, uint16_t pin) { (void)p; return (GPIO_PinState)pins[pin]; }
void HAL_GPIO_WritePin(GPIO_TypeDef *p, uint16_t pin, GPIO_PinState s) { (void)p; pins[pin] = s; }

static void rx(const char *payload) /* feed one framed line through the UART callback */
{
    char b[64];
    int n = frame_seal(b, sizeof b, payload);
    for (int i = 0; i < n; i++) {
        *rx_buf = (uint8_t)b[i];
        HAL_UART_RxCpltCallback(&huart);
    }
}

static void run(uint32_t ms, const char *hb, uint32_t every)
{
    for (uint32_t t = 0; t < ms; t++, tick++) {
        if (hb && t % every == 0)
            rx(hb);
        app_loop();
    }
}

int main(void)
{
    app_init(&huart);
    run(50, NULL, 0);
    assert(pins[LED_Y_Pin] || !pins[LED_G_Pin]); /* waiting */
    run(500, "HB,1,smart,10,0", 50);
    assert(pins[LED_G_Pin] && !pins[LED_R_Pin]);
    run(300, "HB,1,smart,10,1", 50);
    assert(pins[LED_Y_Pin] && !pins[LED_G_Pin]); /* guardian is shedding */

    tx[0] = 0;
    run(250, NULL, 0); /* guardian killed */
    assert(pins[LED_R_Pin] && pins[SAFE_OUT_Pin] && strstr(tx, "SAFE"));
    run(9 * 50 - 1, "HB,1,smart,10,0", 50); /* 9 heartbeats: not yet */
    assert(pins[SAFE_OUT_Pin]);
    run(100, "HB,1,smart,10,0", 50);
    assert(!pins[SAFE_OUT_Pin] && pins[LED_G_Pin]);

    run(1200, "HB,1,smart,99,1", 50); /* deadlines failing for > 1 s */
    assert(pins[SAFE_OUT_Pin]);
    run(600, "HB,1,smart,10,0", 50);
    assert(!pins[SAFE_OUT_Pin]);

    tx[0] = 0;
    pins[BTN_Pin] = 0; /* press */
    run(50, "HB,1,smart,10,0", 50);
    assert(strstr(tx, "BTN"));

    rx("HB,1,smart,10,0*00"); /* bad CRC is ignored, so no heartbeat arrives */
    run(250, NULL, 0);
    assert(pins[SAFE_OUT_Pin]);

    /* signal node: one sample per 20 ms; FI holds samples back and drops a share of them */
    run(600, "HB,1,smart,10,0", 50); /* recover */
    sigs = 0;
    run(1000, "HB,2,smart,10,0", 50);
    assert(sigs >= 49 && sigs <= 51);
    rx("FI,100,0");
    sigs = 0;
    run(80, "HB,3,smart,10,0", 50);
    assert(sigs == 0); /* everything newer than 100 ms is held */
    run(1000, "HB,3,smart,10,0", 50);
    assert(sigs >= 48 && sigs <= 52);
    rx("FI,9999,0"); /* out of range: ignored, still 100 ms */
    rx("FI,0,50");
    sigs = 0;
    run(1000, "HB,4,smart,10,0", 50);
    assert(sigs >= 25 && sigs <= 36); /* ~half of 50, plus the ~5 held samples flushed at once */
    puts("stm32 safety tests passed");
    return 0;
}
