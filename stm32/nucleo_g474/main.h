/* NUCLEO-G474RE port: the few HAL names app.c uses, on bare registers (no CubeMX needed).
 * Pins: LED_R = PA5 (on-board LD2, lit in SAFE), LED_G = PA6 (D12), LED_Y = PA7 (D11),
 *       SAFE_OUT = PB0 (A3), BTN = PC13 (blue B1, active-high on this board).
 * Link: USART1 PA9 TX (D8) / PA10 RX (D2) to the Pi; build with LINK_VCP=1 to use the
 *       ST-LINK USB serial (LPUART1) instead, for testing from a PC with no Pi. */
#pragma once
#include <stdint.h>

typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
typedef struct {
    volatile uint32_t MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR, AFR[2];
} GPIO_TypeDef;
typedef struct {
    volatile uint32_t *base;
    uint8_t *rx;
} UART_HandleTypeDef;
typedef struct { int unused; } IWDG_HandleTypeDef;

#define GPIOA ((GPIO_TypeDef *)0x48000000)
#define GPIOB ((GPIO_TypeDef *)0x48000400)
#define GPIOC ((GPIO_TypeDef *)0x48000800)

#define LED_R_GPIO_Port GPIOA
#define LED_R_Pin 5
#define LED_G_GPIO_Port GPIOA
#define LED_G_Pin 6
#define LED_Y_GPIO_Port GPIOA
#define LED_Y_Pin 7
#define SAFE_OUT_GPIO_Port GPIOB
#define SAFE_OUT_Pin 0
#define BTN_GPIO_Port GPIOC
#define BTN_Pin 13
#define BTN_ACTIVE_LOW 0

#define HAL_IWDG_MODULE_ENABLED
extern IWDG_HandleTypeDef hiwdg;

uint32_t HAL_GetTick(void);
int HAL_UART_Transmit(UART_HandleTypeDef *, uint8_t *, uint16_t, uint32_t);
int HAL_UART_Receive_IT(UART_HandleTypeDef *, uint8_t *, uint16_t);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *, uint16_t);
void HAL_GPIO_WritePin(GPIO_TypeDef *, uint16_t, GPIO_PinState);
void HAL_IWDG_Refresh(IWDG_HandleTypeDef *);
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *);
void HAL_UART_ErrorCallback(UART_HandleTypeDef *);
