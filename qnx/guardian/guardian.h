/* Interfaces between the guardian's threads. g_* functions take g_mtx themselves. */
#ifndef GUARDIAN_H
#define GUARDIAN_H
#include <stddef.h>

void g_status(char *buf, size_t cap);   /* text snapshot for `cat /dev/guardian` */
int g_command(const char *cmd);         /* "mode=smart|fixed|baseline", "reset"; 0 ok, -1 bad */
void g_stm32_event(const char *ev);     /* "BTN", "SAFE", "OK" from the STM32 */

int resmgr_start(const char *path);     /* /dev/guardian resource manager thread */
int uart_start(const char *dev);        /* STM32 link reader thread */
void uart_send(const char *payload);    /* framed line to the STM32 */

#endif
