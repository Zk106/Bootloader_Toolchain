#ifndef __YMODEM_H
#define __YMODEM_H

#include <stdint.h>

/* YModem I/O abstraction — decouples protocol from transport (UART/USB/BT) */
typedef struct {
    void (*send)(uint8_t ch);                    /* send one byte */
    int  (*recv)(uint8_t *ch, uint32_t timeout_ms); /* recv one byte, 0=OK, -1=timeout */
    int  (*write)(const uint8_t *data, uint32_t len); /* flash write callback */
} YModem_IO;

/* Receive one file via YModem. Returns 0 on success, -1 on error. */
int YModem_Receive(YModem_IO *io, uint32_t *total_received);

#endif /* __YMODEM_H */
