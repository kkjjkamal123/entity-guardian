/* Independent safety controller for the QNX guardian. Board-agnostic (STM32 F/G series, HAL).
 * From CubeMX main.c:  USER CODE 2: app_init(&huartX);   while(1) USER CODE 3: app_loop(); */
#ifndef APP_H
#define APP_H
#include "main.h"

void app_init(UART_HandleTypeDef *link);
void app_loop(void);

#endif
