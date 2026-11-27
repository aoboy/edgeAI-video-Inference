/**
 * @file ext_ram.h
 * @brief Large detector buffers must live in ESP32-S3 PSRAM.
 *
 * The application keeps its system heap small for internal SRAM. Static
 * buffers carrying this attribute are placed in the Espressif linker's
 * `.ext_ram.bss` NOLOAD section when the board enables PSRAM. On hosts and
 * non-Espressif targets the attribute degrades to normal aligned BSS.
 */
#ifndef PG_EXT_RAM_H
#define PG_EXT_RAM_H

#if defined(CONFIG_ESP_SPIRAM)
#define PG_EXT_RAM_BSS __attribute__((section(".ext_ram.bss"), aligned(16)))
#else
#define PG_EXT_RAM_BSS __attribute__((aligned(16)))
#endif

#endif /* PG_EXT_RAM_H */
