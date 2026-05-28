/**
 * @file    crypto.c
 * @brief   Simple firmware encryption/decryption for IAP
 *
 * WARNING: This is NOT cryptographically secure.
 * Purpose: prevent casual inspection, demonstrate security awareness.
 */
#include "crypto.h"
#include "fw_header.h"

void Crypto_XOR_Scramble(uint8_t *data, uint32_t len, uint8_t key)
{
    for (uint32_t i = 0; i < len; i++)
        data[i] ^= key;
}

void Crypto_XOR_Scramble_WithOffset(uint8_t *data, uint32_t len,
                                    uint8_t key, uint32_t start_offset)
{
    for (uint32_t i = 0; i < len; i++)
        data[i] ^= (key + (uint8_t)((start_offset + i) & 0xFF));
}
