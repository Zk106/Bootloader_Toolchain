/**
 * @file    uart_if.c
 * @brief   UART drivers for Bootloader (register-level, STM32F103)
 *
 * Three UART instances:
 *   USART1 (PA9/PA10) — debug printf
 *   USART2 (PA2/PA3)  — HC-06 Bluetooth
 *   USART3 (PB10/PB11) — USB-TTL (CH340G)
 */
#include "uart_if.h"
#include "stm32f1xx.h"
#include <stdarg.h>

/* ------------------------------------------------------------------ */
/*  Ring buffer for non-blocking receive                               */
/* ------------------------------------------------------------------ */
#define RBUF_SIZE 256
static volatile struct {
    uint8_t buf[RBUF_SIZE];
    volatile uint16_t head;
    volatile uint16_t tail;
} rbuf[3];  /* 0=USART1, 1=USART2, 2=USART3 */

static void rbuf_push(int idx, uint8_t ch)
{
    uint16_t next = (rbuf[idx].head + 1) & (RBUF_SIZE - 1);
    if (next != rbuf[idx].tail) {
        rbuf[idx].buf[rbuf[idx].head] = ch;
        rbuf[idx].head = next;
    }
}

static int rbuf_pop(int idx, uint8_t *ch)
{
    if (rbuf[idx].tail == rbuf[idx].head)
        return -1;
    *ch = rbuf[idx].buf[rbuf[idx].tail];
    rbuf[idx].tail = (rbuf[idx].tail + 1) & (RBUF_SIZE - 1);
    return 0;
}

/* ------------------------------------------------------------------ */
/*  USART1 (PA9-TX, PA10-RX) — debug printf                           */
/* ------------------------------------------------------------------ */
void UART_Init(void)
{
    /* Enable clocks */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    /* PA9=TX(af-pp), PA10=RX(input-floating) */
    GPIOA->CRH   &= ~(GPIO_CRH_CNF9  | GPIO_CRH_MODE9  | GPIO_CRH_CNF10 | GPIO_CRH_MODE10);
    GPIOA->CRH   |= GPIO_CRH_CNF9_1  | GPIO_CRH_MODE9_1 | GPIO_CRH_CNF10_0;

    USART1->BRR  = 72000000 / 115200;   /* 72MHz / 115200 */
    USART1->CR1  = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_EnableIRQ(USART1_IRQn);
}

void UART_SendByte(uint8_t ch)
{
    while (!(USART1->SR & USART_SR_TXE));
    USART1->DR = ch;
}

int UART_RecvByte(uint8_t *ch, uint32_t timeout_ms)
{
    uint32_t start = 0;  /* simplified: polling rbuf */
    (void)start;
    while (timeout_ms--) {
        if (rbuf_pop(0, ch) == 0) return 0;
        for (volatile uint32_t d = 0; d < 10000; d++); /* ~1ms delay @72MHz */
    }
    return -1;
}

void USART1_IRQHandler(void)
{
    if (USART1->SR & USART_SR_RXNE)
        rbuf_push(0, (uint8_t)(USART1->DR & 0xFF));
}

/* ------------------------------------------------------------------ */
/*  USART2 (PA2-TX, PA3-RX) — HC-06 Bluetooth                         */
/* ------------------------------------------------------------------ */
void UART_BT_Init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;

    GPIOA->CRL   &= ~(GPIO_CRL_CNF2  | GPIO_CRL_MODE2  | GPIO_CRL_CNF3  | GPIO_CRL_MODE3);
    GPIOA->CRL   |= GPIO_CRL_CNF2_1  | GPIO_CRL_MODE2_1 | GPIO_CRL_CNF3_0;

    /* HC-06 default: 9600 baud */
    USART2->BRR  = 72000000 / 9600;
    USART2->CR1  = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_EnableIRQ(USART2_IRQn);
}

void UART_BT_SendByte(uint8_t ch)
{
    while (!(USART2->SR & USART_SR_TXE));
    USART2->DR = ch;
}

int UART_BT_RecvByte(uint8_t *ch, uint32_t timeout_ms)
{
    while (timeout_ms--) {
        if (rbuf_pop(1, ch) == 0) return 0;
        for (volatile uint32_t d = 0; d < 10000; d++);
    }
    return -1;
}

void USART2_IRQHandler(void)
{
    if (USART2->SR & USART_SR_RXNE)
        rbuf_push(1, (uint8_t)(USART2->DR & 0xFF));
}

/* ------------------------------------------------------------------ */
/*  USART3 (PB10-TX, PB11-RX) — USB-TTL (CH340G)                     */
/* ------------------------------------------------------------------ */
void UART3_Init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;

    GPIOB->CRH   &= ~(GPIO_CRH_CNF10 | GPIO_CRH_MODE10 | GPIO_CRH_CNF11 | GPIO_CRH_MODE11);
    GPIOB->CRH   |= GPIO_CRH_CNF10_1 | GPIO_CRH_MODE10_1 | GPIO_CRH_CNF11_0;

    USART3->BRR  = 72000000 / 115200;
    USART3->CR1  = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_EnableIRQ(USART3_IRQn);
}

void UART3_SendByte(uint8_t ch)
{
    while (!(USART3->SR & USART_SR_TXE));
    USART3->DR = ch;
}

int UART3_RecvByte(uint8_t *ch, uint32_t timeout_ms)
{
    while (timeout_ms--) {
        if (rbuf_pop(2, ch) == 0) return 0;
        for (volatile uint32_t d = 0; d < 10000; d++);
    }
    return -1;
}

void USART3_IRQHandler(void)
{
    if (USART3->SR & USART_SR_RXNE)
        rbuf_push(2, (uint8_t)(USART3->DR & 0xFF));
}

/* ------------------------------------------------------------------ */
/*  UART_Printf — vsnprintf + UART_SendByte                           */
/* ------------------------------------------------------------------ */
void UART_Printf(const char *fmt, ...)
{
    char buf[256];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (n > (int)sizeof(buf) - 1)
        n = (int)sizeof(buf) - 1;
    for (int i = 0; i < n; i++)
        UART_SendByte((uint8_t)buf[i]);
}
