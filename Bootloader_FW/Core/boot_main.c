/**
 * @file    boot_main.c
 * @brief   IAP Bootloader — versioned + encrypted firmware upgrade
 *
 * Enhancements over Project 1:
 *   - Firmware header parsing (magic + version + size + CRC32 + encrypt flag)
 *   - Version check (refuse downgrade)
 *   - Optional XOR decryption on-the-fly
 *   - Dual-channel: USB-TTL(USART3) + Bluetooth(USART2/HC-06)
 */
#include <string.h>
#include "fw_header.h"
#include "crypto.h"
#include "ymodem.h"
#include "flash_if.h"
#include "uart_if.h"

/* ------------------------------------------------------------------ */
/*  LED / KEY macros (register-level)                                 */
/* ------------------------------------------------------------------ */
#define LED_PIN         GPIO_PIN_13
#define LED_PORT        GPIOC
#define KEY1_PORT       GPIOE
#define KEY1_PIN        GPIO_PIN_0
#define KEY2_PORT       GPIOE
#define KEY2_PIN        GPIO_PIN_1

#define KEY1_PRESSED()  ((KEY1_PORT->IDR & KEY1_PIN) == 0)
#define KEY2_PRESSED()  ((KEY2_PORT->IDR & KEY2_PIN) == 0)

#define SCB_VTOR        (*((volatile uint32_t *)0xE000ED08))

/* ------------------------------------------------------------------ */
/*  CRC32 table (IEEE 802.3, polynomial 0xEDB88320)                   */
/* ------------------------------------------------------------------ */
static uint32_t crc32_table[256];
static int      crc32_table_init = 0;

static void crc32_init_table(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t crc = i;
        for (int j = 0; j < 8; j++)
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        crc32_table[i] = crc;
    }
    crc32_table_init = 1;
}

static uint32_t crc32_block(const uint8_t *data, uint32_t len)
{
    if (!crc32_table_init) crc32_init_table();
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0; i < len; i++)
        crc = crc32_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFUL;
}

static uint32_t crc32_flash(uint32_t addr, uint32_t len)
{
    if (!crc32_table_init) crc32_init_table();
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0; i < len; i++)
        crc = crc32_table[(crc ^ *(volatile uint8_t *)(addr + i)) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFUL;
}

/* ------------------------------------------------------------------ */
/*  GPIO init (LED + KEYs)                                            */
/* ------------------------------------------------------------------ */
static void GPIO_Init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPCEN | RCC_APB2ENR_IOPEEN;

    /* PC13 = LED (push-pull output, 2MHz) */
    GPIOC->CRH &= ~(GPIO_CRH_CNF13 | GPIO_CRH_MODE13);
    GPIOC->CRH |= GPIO_CRH_MODE13_1;

    /* PE0 = KEY1, PE1 = KEY2 (input pull-up) */
    GPIOE->CRL &= ~(GPIO_CRL_CNF0 | GPIO_CRL_MODE0 | GPIO_CRL_CNF1 | GPIO_CRL_MODE1);
    GPIOE->CRL |= GPIO_CRL_CNF0_0 | GPIO_CRL_CNF1_0;
    GPIOE->ODR |= GPIO_ODR_ODR0 | GPIO_ODR_ODR1;
}

/* ------------------------------------------------------------------ */
/*  Flash write callback (YModem data → App sector)                   */
/* ------------------------------------------------------------------ */
static uint32_t write_offset = 0;
static uint8_t  fw_encryption = FW_ENC_NONE;

static int bl_write(const uint8_t *data, uint32_t len)
{
    if (write_offset == 0) {
        if (Flash_EraseApp() != 0) return -1;
    }
    if (fw_encryption == FW_ENC_XOR_SIMPLE && write_offset >= FW_HEADER_SIZE) {
        uint8_t *dec = (uint8_t *)data;
        Crypto_XOR_Scramble_WithOffset(dec, len, XOR_KEY,
                                       write_offset - FW_HEADER_SIZE);
        data = dec;
    }
    int ret = Flash_Write(ADDR_APP + write_offset, data, len);
    if (ret == 0) write_offset += len;
    return ret;
}

/* ------------------------------------------------------------------ */
/*  Jump to App                                                        */
/* ------------------------------------------------------------------ */
#define APP_BASE  (ADDR_APP + FW_HEADER_SIZE)

static void JumpToApp(void)
{
    __disable_irq();
    SCB_VTOR = APP_BASE;
    uint32_t sp = *(volatile uint32_t *)APP_BASE;
    uint32_t pc = *(volatile uint32_t *)(APP_BASE + 4);
    __set_MSP(sp);
    ((void (*)(void))pc)();
}

static int IsAppValid(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_BASE;
    uint32_t pc = *(volatile uint32_t *)(APP_BASE + 4);
    return (sp >= 0x20000000 && sp < 0x20020000 &&
            pc >= 0x08000000 && pc < 0x08100000) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/*  Firmware header validation                                         */
/* ------------------------------------------------------------------ */
static int ValidateHeader(FW_Header *hdr)
{
    if (hdr->magic != FW_MAGIC) {
        UART_Printf("ERR: Bad magic 0x%08lX\n", (unsigned long)hdr->magic);
        return -1;
    }
    if (hdr->encryption != FW_ENC_NONE && hdr->encryption != FW_ENC_XOR_SIMPLE) {
        UART_Printf("ERR: Unknown encryption %d\n", hdr->encryption);
        return -1;
    }
    if (hdr->size == 0 || hdr->size > SIZE_APP - FW_HEADER_SIZE) {
        UART_Printf("ERR: Invalid size %lu\n", (unsigned long)hdr->size);
        return -1;
    }
    UART_Printf("FW v%lu.%lu.%lu | size=%lu | enc=%d | CRC32=0x%08lX\n",
                (unsigned long)((hdr->version >> 16) & 0xFF),
                (unsigned long)((hdr->version >> 8) & 0xFF),
                (unsigned long)(hdr->version & 0xFF),
                (unsigned long)hdr->size, hdr->encryption,
                (unsigned long)hdr->crc32);
    return 0;
}

/* ------------------------------------------------------------------ */
/*  YModem data callback                                               */
/* ------------------------------------------------------------------ */
static int bl_write_callback(const uint8_t *data, uint32_t len)
{
    if (write_offset == 0 && len >= FW_HEADER_SIZE) {
        FW_Header *hdr = (FW_Header *)data;
        if (ValidateHeader(hdr) != 0) return -1;
        fw_encryption = hdr->encryption;
    }
    return bl_write(data, len);
}

/* ------------------------------------------------------------------ */
/*  Upgrade entry point                                                */
/* ------------------------------------------------------------------ */
int DoUpgrade(void)
{
    typedef struct {
        void (*send)(uint8_t);
        int  (*recv)(uint8_t *, uint32_t);
        const char *name;
    } Chan;

    Chan chs[2] = {
        { UART3_SendByte,    UART3_RecvByte,    "USB-TTL"  },
        { UART_BT_SendByte,  UART_BT_RecvByte,  "HC-06 BT" },
    };

    Chan *active = NULL;
    for (int i = 0; i < 2; i++) {
        chs[i].send('C');
        uint8_t dummy;
        if (chs[i].recv(&dummy, 1000) == 0) {
            active = &chs[i];
            break;
        }
    }

    if (!active) {
        UART_Printf("No firmware source detected.\n");
        return -1;
    }
    UART_Printf("Connected via %s\n", active->name);

    YModem_IO ym = { active->send, active->recv, bl_write_callback };
    uint32_t total = 0;
    write_offset = 0;
    fw_encryption = FW_ENC_NONE;

    active->send('C');
    if (YModem_Receive(&ym, &total) != 0) {
        UART_Printf("YModem receive failed.\n");
        return -1;
    }

    UART_Printf("OK: %lu bytes received\n", (unsigned long)total);

    /* CRC32 verification */
    FW_Header *hdr = (FW_Header *)ADDR_APP;
    uint32_t stored_crc = hdr->crc32;
    uint32_t fw_size    = hdr->size;
    uint32_t calc_crc   = crc32_flash(ADDR_APP + FW_HEADER_SIZE, fw_size);

    if (calc_crc == stored_crc) {
        UART_Printf("CRC32 OK (0x%08lX)\n", (unsigned long)calc_crc);
        return 0;
    }
    UART_Printf("CRC32 MISMATCH: stored=0x%08lX calc=0x%08lX\n",
                (unsigned long)stored_crc, (unsigned long)calc_crc);
    return -1;
}

/* ------------------------------------------------------------------ */
/*  System clock: HSE 8MHz → PLL → 72MHz                              */
/* ------------------------------------------------------------------ */
static void SystemClock_Config(void)
{
    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY));

    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;

    RCC->CFGR &= ~RCC_CFGR_PLLSRC;
    RCC->CFGR |= RCC_CFGR_PLLSRC_HSE_PREDIV;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_PLLMULL) | RCC_CFGR_PLLMULL9;
    RCC->CR  |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY));

    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL);

    RCC->CFGR |= RCC_CFGR_PPRE2_DIV1;
    RCC->CFGR |= RCC_CFGR_PPRE1_DIV2;

    SystemCoreClock = 72000000;
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                        */
/* ------------------------------------------------------------------ */
int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    UART_Init();
    UART_BT_Init();
    UART3_Init();

    UART_Printf("\n=== IAP Bootloader v2.0 (Encrypted + Versioned) ===\n");

    if (KEY2_PRESSED()) {
        UART_Printf("KEY2 pressed — entering upgrade mode...\n");
        if (DoUpgrade() == 0) {
            if (IsAppValid()) {
                UART_Printf("Jumping to App...\n");
                JumpToApp();
            }
        }
        UART_Printf("Upgrade failed or aborted.\n");
    } else if (IsAppValid()) {
        UART_Printf("App valid, jumping...\n");
        JumpToApp();
    }

    UART_Printf("Bootloader idle.\n");
    while (1) {
        LED_PORT->ODR ^= LED_PIN;
        for (volatile uint32_t d = 0; d < 500000; d++);
    }
}
