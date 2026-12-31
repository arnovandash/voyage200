/* LH28F320BF NOR flash driver for the /home filesystem area ($280000-$5FFFFF).
 * Never erases or writes below FLASH_FS_BASE (boot block and OS image stay safe). */
#pragma once
#include <stdint.h>

#define FLASH_FS_BASE     0x280000u
#define FLASH_FS_END      0x600000u
#define FLASH_SECTOR_SIZE 0x10000u    /* 64 KB per sector (56 sectors = 3.5 MB) */
#define FLASH_FS_SECTORS  ((FLASH_FS_END - FLASH_FS_BASE) / FLASH_SECTOR_SIZE)

/* Erase one 64 KB sector. addr must be sector-aligned in [FLASH_FS_BASE, FLASH_FS_END).
 * Returns 0 on success, -1 on bounds/alignment error, or status error bits (>0). */
int flash_erase_sector(uint32_t addr);

/* Program byte_len bytes starting at word-aligned addr. An odd trailing byte is
 * padded with 0xFF. Returns 0 on success, -1 on bounds/alignment error, or status bits. */
int flash_write_words(uint32_t addr, const void *src, uint32_t byte_len);
