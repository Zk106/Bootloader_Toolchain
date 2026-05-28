/**
 * @file    ymodem.c
 * @brief   YModem receiver state machine (CRC mode, 128-byte packets)
 *
 * Implements the receiver side of YModem:
 *   1. Send 'C' to initiate CRC-mode handshake
 *   2. Receive SOH + seq + ~seq + data[128] + CRC16
 *   3. Validate sequence number and CRC16
 *   4. ACK/NAK accordingly
 *   5. Handle EOT and NULL packet termination
 */
#include "ymodem.h"
#include <string.h>

/* YModem control characters */
#define SOH     0x01
#define STX     0x02
#define EOT     0x04
#define ACK     0x06
#define NAK     0x15
#define CAN     0x18
#define CRC_CHR 'C'

#define PACKET_SIZE     128
#define MAX_RETRIES     5
#define TIMEOUT_MS      1000

/* CRC16-CCITT (poly 0x1021, init 0x0000) */
static uint16_t crc16_ccitt(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; j++)
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return crc;
}

/* Receive exactly `len` bytes or timeout. Returns 0 on success. */
static int recv_bytes(YModem_IO *io, uint8_t *buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        if (io->recv(&buf[i], TIMEOUT_MS) != 0)
            return -1;
    }
    return 0;
}

int YModem_Receive(YModem_IO *io, uint32_t *total_received)
{
    uint8_t buf[PACKET_SIZE + 4];      /* SOH(1) + seq(1) + ~seq(1) + data(128) + CRC16(2) */
    uint32_t total = 0;
    uint8_t expected_seq = 1;
    int retries;

    /* Step 1: Send 'C' to request CRC mode */
    io->send(CRC_CHR);

    while (1) {
        retries = 0;

        /* Wait for SOH, STX, EOT, or CAN */
        uint8_t ctrl;
        while (retries < MAX_RETRIES) {
            if (io->recv(&ctrl, TIMEOUT_MS) == 0)
                break;
            /* Timeout: re-send 'C' */
            io->send(CRC_CHR);
            retries++;
        }
        if (retries >= MAX_RETRIES)
            return -1;

        if (ctrl == EOT) {
            /* End of transmission */
            io->send(ACK);
            /* Send 'C' for possible next file (bootloader expects one file only) */
            io->send(CRC_CHR);

            /* Wait for NULL packet or another SOH */
            retries = 0;
            while (retries < MAX_RETRIES) {
                if (io->recv(&ctrl, TIMEOUT_MS) == 0)
                    break;
                io->send(CRC_CHR);
                retries++;
            }
            if (retries >= MAX_RETRIES)
                return -1;

            if (ctrl == SOH) {
                /* Got another file, continue reading */
                /* Read seq + ~seq + data[128] + CRC16 */
                if (recv_bytes(io, buf, 3 + PACKET_SIZE + 2) != 0)
                    return -1;

                /* Check if null packet (seq=0, data all zeros) */
                uint8_t seq_byte = buf[0];
                uint8_t seq_neg  = buf[1];
                if (seq_byte == 0 && seq_neg == 0xFF) {
                    /* Null packet: end of batch */
                    io->send(ACK);
                    *total_received = total;
                    return 0;
                }
                io->send(ACK);
                expected_seq = 1;
                continue;
            } else if (ctrl == CAN) {
                return -1;
            } else {
                /* Unexpected byte, assume done */
                *total_received = total;
                return 0;
            }
        }

        if (ctrl == CAN) {
            return -1;
        }

        /* Not EOT or CAN, must be SOH (or STX for 1024-byte) */
        if (ctrl != SOH && ctrl != STX) {
            io->send(NAK);
            continue;
        }

        int data_len = (ctrl == SOH) ? PACKET_SIZE : 1024;

        /* Read frame: seq(1) + ~seq(1) + data(N) + CRC16(2) */
        int frame_len = 1 + 1 + data_len + 2;
        if (recv_bytes(io, buf, frame_len) != 0) {
            io->send(NAK);
            continue;
        }

        uint8_t seq     = buf[0];
        uint8_t seq_neg = buf[1];
        uint8_t *data   = &buf[2];
        uint16_t crc_rcv = (uint16_t)buf[2 + data_len] << 8
                          | (uint16_t)buf[2 + data_len + 1];

        /* Validate sequence number */
        if (seq != expected_seq || (seq_neg != (uint8_t)(~expected_seq))) {
            io->send(NAK);
            continue;
        }

        /* Validate CRC16 */
        uint16_t crc_calc = crc16_ccitt(data, data_len);
        if (crc_calc != crc_rcv) {
            io->send(NAK);
            continue;
        }

        /* All checks passed — write via callback */
        if (io->write(data, data_len) != 0) {
            io->send(NAK);
            return -1;
        }

        total += data_len;
        io->send(ACK);
        expected_seq++;
    }
}
