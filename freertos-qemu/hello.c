#include "uart.h"

int main(void)
{
    uart_init();
    uart_puts("Hello: entered main on hart 0!\n");

    for (;;)
        __asm__ volatile ("wfi");
}