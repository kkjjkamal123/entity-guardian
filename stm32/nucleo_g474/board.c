/* NUCLEO-G474RE board layer: clocks, GPIO, UARTs, SysTick, IWDG and main() for app.c.
 * Runs on the reset clock (HSI16, 16 MHz): plenty for a 115200 heartbeat link. */
#include "main.h"
#include "app.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define RCC_AHB2ENR REG(0x4002104C)
#define RCC_APB1ENR2 REG(0x4002105C)
#define RCC_APB2ENR REG(0x40021060)
#define NVIC_ISER(n) REG(0xE000E100 + 4 * ((n) / 32))
#define SYST_CSR REG(0xE000E010)
#define SYST_RVR REG(0xE000E014)
#define IWDG_KR REG(0x40003000)
#define IWDG_PR REG(0x40003004)
#define IWDG_RLR REG(0x40003008)
#define IWDG_SR REG(0x4000300C)

enum { CR1 = 0, BRR = 3, ISR = 7, ICR = 8, RDR = 9, TDR = 10 }; /* USART word offsets */
#define RXNE (1u << 5)
#define TXE (1u << 7)
#define TC (1u << 6)
#define ERRS 0xEu /* ORE | NE | FE */

static UART_HandleTypeDef usart1 = {(volatile uint32_t *)0x40013800, 0};
static UART_HandleTypeDef lpuart1 = {(volatile uint32_t *)0x40008000, 0};
IWDG_HandleTypeDef hiwdg;
static volatile uint32_t ticks;

void SysTick_Handler(void) { ticks++; }
uint32_t HAL_GetTick(void) { return ticks; }

static void pin_mode(GPIO_TypeDef *g, int p, int mode, int af, int pull)
{
    g->MODER = (g->MODER & ~(3u << 2 * p)) | ((uint32_t)mode << 2 * p);
    g->PUPDR = (g->PUPDR & ~(3u << 2 * p)) | ((uint32_t)pull << 2 * p);
    g->AFR[p >> 3] = (g->AFR[p >> 3] & ~(0xFu << 4 * (p & 7))) | ((uint32_t)af << 4 * (p & 7));
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint16_t p) { return (GPIO_PinState)((g->IDR >> p) & 1); }
void HAL_GPIO_WritePin(GPIO_TypeDef *g, uint16_t p, GPIO_PinState s) { g->BSRR = s ? 1u << p : 1u << (p + 16); }
void HAL_IWDG_Refresh(IWDG_HandleTypeDef *h) { (void)h; IWDG_KR = 0xAAAA; }

static void put(UART_HandleTypeDef *h, const uint8_t *b, uint16_t n)
{
    while (n--) {
        while (!(h->base[ISR] & TXE)) {}
        h->base[TDR] = *b++;
    }
    while (!(h->base[ISR] & TC)) {}
}

int HAL_UART_Transmit(UART_HandleTypeDef *h, uint8_t *b, uint16_t n, uint32_t timeout)
{
    (void)timeout; /* 115200 baud never stalls: TXE always comes */
    put(h, b, n);
    if (h != &lpuart1)
        put(&lpuart1, b, n); /* mirror to the ST-LINK USB serial so a PC can watch the state */
    return 0;
}

int HAL_UART_Receive_IT(UART_HandleTypeDef *h, uint8_t *b, uint16_t n)
{
    (void)n; /* app.c always asks for one byte */
    h->rx = b;
    return 0;
}

static void uart_irq(UART_HandleTypeDef *h)
{
    uint32_t isr = h->base[ISR];
    if (isr & RXNE) {
        uint8_t c = (uint8_t)h->base[RDR]; /* always read, or the IRQ never clears */
        if (h->rx) {
            *h->rx = c;
            h->rx = 0;
            HAL_UART_RxCpltCallback(h);
        }
    }
    if (isr & ERRS) {
        h->base[ICR] = ERRS;
        HAL_UART_ErrorCallback(h);
    }
}
void USART1_IRQHandler(void) { uart_irq(&usart1); }
void LPUART1_IRQHandler(void) { uart_irq(&lpuart1); }

static void uart_init(UART_HandleTypeDef *h, uint32_t brr, int irq)
{
    h->base[BRR] = brr;
    h->base[CR1] = (1u << 5) | (1u << 3) | (1u << 2) | 1u; /* RXNEIE TE RE UE, 8N1 */
    NVIC_ISER(irq) = 1u << (irq % 32);
}

int main(void)
{
    RCC_AHB2ENR |= 0x7;          /* GPIOA, B, C */
    RCC_APB2ENR |= 1u << 14;     /* USART1 */
    RCC_APB1ENR2 |= 1u;          /* LPUART1 */
    (void)RCC_APB1ENR2;

    for (int p = 5; p <= 7; p++)
        pin_mode(GPIOA, p, 1, 0, 0);
    pin_mode(GPIOB, 0, 1, 0, 0);
    pin_mode(GPIOC, 13, 0, 0, 2);  /* B1, pull-down */
    pin_mode(GPIOA, 9, 2, 7, 0);   /* USART1 TX */
    pin_mode(GPIOA, 10, 2, 7, 1);  /* USART1 RX, pull-up so an unplugged wire idles high */
    pin_mode(GPIOA, 2, 2, 12, 0);  /* LPUART1 TX (ST-LINK VCP) */
    pin_mode(GPIOA, 3, 2, 12, 1);  /* LPUART1 RX */

    uart_init(&usart1, 139, 37);        /* 16 MHz / 115200 */
    uart_init(&lpuart1, 35556, 91);     /* 256 * 16 MHz / 115200 */

    SYST_RVR = 16000 - 1;
    SYST_CSR = 7; /* 1 ms tick from the core clock */

    IWDG_KR = 0xCCCC; /* start (also starts LSI) */
    IWDG_KR = 0x5555;
    IWDG_PR = 3;      /* LSI 32 kHz / 32 = 1 kHz */
    IWDG_RLR = 500;   /* firmware hang -> reset after ~0.5 s */
    while (IWDG_SR) {}
    IWDG_KR = 0xAAAA;

#if LINK_VCP
    app_init(&lpuart1);
#else
    app_init(&usart1);
#endif
    for (;;)
        app_loop();
}
