/* Host stand-in for CubeMX main.h: just enough HAL to unit-test app.c. */
#pragma once
#include <stdint.h>
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
typedef struct { int dummy; } UART_HandleTypeDef;
typedef struct { int dummy; } GPIO_TypeDef;
extern GPIO_TypeDef port;
extern int pins[5];
#define LED_G_GPIO_Port (&port)
#define LED_G_Pin 0
#define LED_Y_GPIO_Port (&port)
#define LED_Y_Pin 1
#define LED_R_GPIO_Port (&port)
#define LED_R_Pin 2
#define SAFE_OUT_GPIO_Port (&port)
#define SAFE_OUT_Pin 3
#define BTN_GPIO_Port (&port)
#define BTN_Pin 4
uint32_t HAL_GetTick(void);
int HAL_UART_Transmit(UART_HandleTypeDef *, uint8_t *, uint16_t, uint32_t);
int HAL_UART_Receive_IT(UART_HandleTypeDef *, uint8_t *, uint16_t);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *, uint16_t);
void HAL_GPIO_WritePin(GPIO_TypeDef *, uint16_t, GPIO_PinState);
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *);
void HAL_UART_ErrorCallback(UART_HandleTypeDef *);
