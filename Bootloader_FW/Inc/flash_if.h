#ifndef __FLASH_IF_H
#define __FLASH_IF_H

#include <stdint.h>

/* Flash partition map for STM32F103ZET6 (512KB total) */
#define ADDR_BOOTLOADER     0x08000000UL
#define SIZE_BOOTLOADER     (32 * 1024UL)       /* 32KB */

#define ADDR_APP            0x08008000UL        /* After bootloader */
#define SIZE_APP            (512 * 1024UL)      /* 512KB */

#define ADDR_BACKUP         0x08088000UL        /* After app sector */
#define SIZE_BACKUP         0x08000000UL + 0x00080000UL - ADDR_BACKUP

#define FLASH_PAGE_SIZE     (2 * 1024UL)        /* 2KB per page */

int  Flash_EraseApp(void);
int  Flash_Write(uint32_t addr, const uint8_t *data, uint32_t len);
void Flash_Read(uint32_t addr, uint8_t *buf, uint32_t len);

#endif /* __FLASH_IF_H */
