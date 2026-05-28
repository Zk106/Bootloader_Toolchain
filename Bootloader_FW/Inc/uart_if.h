#ifndef __UART_IF_H
#define __UART_IF_H

#include <stdint.h>

/* USART3 — USB-TTL (wired) */
void UART3_Init(void);
void UART3_SendByte(uint8_t ch);
int  UART3_RecvByte(uint8_t *ch, uint32_t timeout_ms);

/* USART2 — HC-06 Bluetooth (wireless) */
void UART_BT_Init(void);
void UART_BT_SendByte(uint8_t ch);
int  UART_BT_RecvByte(uint8_t *ch, uint32_t timeout_ms);

/* Generic UART1 — debug printf */
void UART_Init(void);
void UART_SendByte(uint8_t ch);
int  UART_RecvByte(uint8_t *ch, uint32_t timeout_ms);
void UART_Printf(const char *fmt, ...);

#endif /* __UART_IF_H */
