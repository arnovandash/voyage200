#include "flash.h"
#include "hw.h"

extern void flash_prot_unlock(void);
extern void flash_prot_lock(void);

/* RAM trampolines: executed from .data in RAM while NOR flash is in command mode.
 * Must NOT call any external functions or read anything from flash. */
static uint16_t __attribute__((section(".data"), noinline))
flash_ram_erase(uint32_t addr)
{
    volatile uint16_t *p = (volatile uint16_t *)(uintptr_t)addr;
    *p = 0x0050;                    /* clear status */
    *p = 0x0020;                    /* block erase setup */
    *p = 0x00D0;                    /* block erase confirm */
    uint16_t st;
    do { st = *p; } while (!(st & 0x0080));
    *p = 0x00FF;                    /* back to ReadArray */
    return (uint16_t)(st & 0x0030);
}

static uint16_t __attribute__((section(".data"), noinline))
flash_ram_prog_word(uint32_t addr, uint16_t word)
{
    volatile uint16_t *p = (volatile uint16_t *)(uintptr_t)addr;
    *p = 0x0050;                    /* clear status */
    *p = 0x0040;                    /* word program setup */
    *p = word;
    uint16_t st;
    do { st = *p; } while (!(st & 0x0080));
    *p = 0x00FF;                    /* back to ReadArray */
    return (uint16_t)(st & 0x0030);
}

int flash_erase_sector(uint32_t addr)
{
    if (addr < FLASH_FS_BASE || addr >= FLASH_FS_END || (addr & (FLASH_SECTOR_SIZE - 1)))
        return -1;
    irq_disable();
    flash_prot_unlock();
    uint16_t err = flash_ram_erase(addr);
    flash_prot_lock();
    irq_enable();
    return err ? (int)err : 0;
}

int flash_write_words(uint32_t addr, const void *src, uint32_t byte_len)
{
    if (!byte_len) return 0;
    if ((addr & 1) || addr < FLASH_FS_BASE || addr >= FLASH_FS_END)
        return -1;
    uint32_t aligned = (byte_len + 1) & ~1u;
    if (aligned > FLASH_FS_END - addr)
        return -1;

    const uint8_t *b = (const uint8_t *)src;
    uint16_t err = 0;

    irq_disable();
    flash_prot_unlock();
    for (uint32_t i = 0; i < byte_len; i += 2) {
        uint8_t hi = b[i];
        uint8_t lo = (i + 1 < byte_len) ? b[i + 1] : 0xFF;
        uint16_t w = (uint16_t)((uint16_t)hi << 8 | lo);
        err = flash_ram_prog_word(addr + i, w);
        if (err) break;
    }
    flash_prot_lock();
    irq_enable();
    return err ? (int)err : 0;
}
