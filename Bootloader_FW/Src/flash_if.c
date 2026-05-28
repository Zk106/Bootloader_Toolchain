/**
 * @file    flash_if.c
 * @brief   Flash erase/write interface for STM32F103 (register level)
 */
#include "flash_if.h"
#include "stm32f1xx.h"

int Flash_EraseApp(void)
{
    FLASH_Status status;
    FLASH_Unlock();

    uint32_t addr = ADDR_APP;
    uint32_t end  = ADDR_APP + SIZE_APP;

    while (addr < end) {
        status = FLASH_ErasePage(addr);
        if (status != FLASH_COMPLETE)
            return -1;
        addr += FLASH_PAGE_SIZE;
    }

    FLASH_Lock();
    return 0;
}

int Flash_Write(uint32_t addr, const uint8_t *data, uint32_t len)
{
    FLASH_Status status;
    FLASH_Unlock();

    for (uint32_t i = 0; i < len; i += 2) {
        uint16_t halfword = (i + 1 < len)
            ? (uint16_t)data[i] | ((uint16_t)data[i + 1] << 8)
            : (uint16_t)data[i];
        status = FLASH_ProgramHalfWord(addr + i, halfword);
        if (status != FLASH_COMPLETE) {
            FLASH_Lock();
            return -1;
        }
    }

    FLASH_Lock();
    return 0;
}

void Flash_Read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        buf[i] = *(volatile uint8_t *)(addr + i);
}
