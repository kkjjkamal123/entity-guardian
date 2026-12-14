/* Minimal Cortex-M4 startup for STM32G474: vector table, .data/.bss init, then main(). */
#include <stdint.h>

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

void Reset_Handler(void)
{
    uint32_t *s = &_sidata, *d = &_sdata;
    while (d < &_edata)
        *d++ = *s++;
    for (d = &_sbss; d < &_ebss;)
        *d++ = 0;
    main();
    for (;;) {}
}

static void Default_Handler(void) { for (;;) {} }
void NMI_Handler(void) __attribute__((weak, alias("Default_Handler")));
void HardFault_Handler(void) __attribute__((weak, alias("Default_Handler")));
void SysTick_Handler(void) __attribute__((weak, alias("Default_Handler")));
void USART1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));
void LPUART1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));

/* 16 core entries + IRQ 0..101; only the ones we enable are filled in. */
__attribute__((section(".isr_vector"), used)) void (*const vectors[16 + 102])(void) = {
    [0] = (void (*)(void))&_estack,
    [1] = Reset_Handler,
    [2] = NMI_Handler,
    [3] = HardFault_Handler,
    [4] = HardFault_Handler, /* MemManage, BusFault, UsageFault */
    [5] = HardFault_Handler,
    [6] = HardFault_Handler,
    [15] = SysTick_Handler,
    [16 + 37] = USART1_IRQHandler,
    [16 + 91] = LPUART1_IRQHandler,
};
