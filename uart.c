#include "uart.h"
#define UART ((volatile unsigned char *)0x10000000UL)

void uart_init(void)
{
    UART[1] = 0x00;  /* 禁止串口中断 */
    UART[3] = 0x80;  /* 开启波特率除数访问 */
    UART[0] = 0x03;
    UART[1] = 0x00;
    UART[3] = 0x03;  /* 8 位数据 */
    UART[2] = 0x07;  /* 开启并清空 FIFO */
}

static void uart_putc(char c)
{
    while ((UART[5] & 0x20) == 0)
        ;

    UART[0] = (unsigned char)c;
}

void uart_puts(const char *s)
{
    while (*s) {
        if (*s == '\n')
            uart_putc('\r');

        uart_putc(*s++);
    }
}

void uart_put_uint(unsigned long value)
{
    char buf[24];
    unsigned int n = 0;

    do {
        buf[n++] = '0' + value % 10;
        value /= 10;
    } while (value);

    while (n)
        uart_putc(buf[--n]);
}