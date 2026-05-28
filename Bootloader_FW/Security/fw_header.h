/**
 * @file    fw_header.h
 * @brief   Firmware header definition for IAP bootloader
 *
 * The host tool prepends this header before the raw BIN.
 * Bootloader parses it to validate version, integrity, and decrypt.
 *
 * Layout in flash (App sector):
 *   [FW_Header 32B] [Firmware data ...] [CRC32 footer 4B]
 */
#ifndef __FW_HEADER_H
#define __FW_HEADER_H

#include <stdint.h>

#define FW_MAGIC            0xA5A5A5A5UL
#define FW_HEADER_SIZE      32

/* Encryption types */
#define FW_ENC_NONE         0
#define FW_ENC_XOR_SIMPLE   1

/* Version format: major.minor.patch (each 8 bits) */
#define FW_VERSION(major, minor, patch) \
    (((major) << 16) | ((minor) << 8) | (patch))

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;         /* Magic: 0xA5A5A5A5 */
    uint32_t version;       /* e.g. 0x00010000 = v1.0.0 */
    uint32_t size;          /* Firmware payload size (bytes) */
    uint32_t crc32;         /* CRC32 of firmware data */
    uint8_t  encryption;    /* FW_ENC_NONE or FW_ENC_XOR_SIMPLE */
    uint8_t  reserved[15];
    /* Firmware data follows immediately */
} FW_Header;
#pragma pack(pop)

/* Default XOR key for simple scrambling */
#define XOR_KEY             0x5A

#endif /* __FW_HEADER_H */
