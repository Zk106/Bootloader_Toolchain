#ifndef __CRYPTO_H
#define __CRYPTO_H

#include <stdint.h>

/**
 * @brief  XOR scramble/descramble (symmetric)
 *         Apply twice to get original data.
 */
void Crypto_XOR_Scramble(uint8_t *data, uint32_t len, uint8_t key);

/**
 * @brief  XOR with offset-based key to reduce pattern visibility
 */
void Crypto_XOR_Scramble_WithOffset(uint8_t *data, uint32_t len,
                                    uint8_t key, uint32_t start_offset);

#endif /* __CRYPTO_H */
