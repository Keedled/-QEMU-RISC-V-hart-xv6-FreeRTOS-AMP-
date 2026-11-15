#ifndef UART_H
#define UART_H

void uart_init(void);
void uart_puts(const char *s);
void uart_put_uint(unsigned long value);

#endif