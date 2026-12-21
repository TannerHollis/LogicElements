/**
 * @file pico_stub.h
 * @brief As much of the Pico SDK as ports/rp2040 needs, for test_pico_port.c on a computer.
 */
#ifndef PICO_STUB_H
#define PICO_STUB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef unsigned int uint;

#define PICO_FLASH_SIZE_BYTES (2u * 1024u * 1024u)
#define FLASH_SECTOR_SIZE 4096u
#define FLASH_PAGE_SIZE 256u
extern uint8_t stub_flash[PICO_FLASH_SIZE_BYTES];
#define XIP_BASE ((uintptr_t)stub_flash)
void flash_range_erase(uint32_t at, size_t len);
void flash_range_program(uint32_t at, const uint8_t* data, size_t len);
uint32_t save_and_disable_interrupts(void);
void restore_interrupts(uint32_t status);

typedef struct {
    void (*out_chars)(const char* buf, int len);
    int (*in_chars)(char* buf, int len);
} stdio_driver_t;
extern stdio_driver_t stdio_usb;
bool stdio_usb_init(void);

#define GPIO_IN 0
#define GPIO_OUT 1
static inline void gpio_init(uint pin) { (void)pin; }
static inline void gpio_set_dir(uint pin, bool out) { (void)pin; (void)out; }
static inline void gpio_pull_up(uint pin) { (void)pin; }
static inline bool gpio_get(uint pin) { (void)pin; return true; }
static inline void gpio_put(uint pin, bool on) { (void)pin; (void)on; }

typedef uint64_t absolute_time_t;
extern uint64_t stub_time_us;
static inline absolute_time_t get_absolute_time(void) { return stub_time_us; }
static inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000u); }
static inline uint64_t to_us_since_boot(absolute_time_t t) { return t; }

#define i2c_default 0
#define spi_default 0
static inline int i2c_write_blocking(int bus, uint8_t addr, const uint8_t* tx, size_t n, bool more) { (void)bus; (void)addr; (void)tx; (void)more; return (int)n; }
static inline int i2c_read_blocking(int bus, uint8_t addr, uint8_t* rx, size_t n, bool more) { (void)bus; (void)addr; (void)rx; (void)more; return (int)n; }
static inline int spi_write_read_blocking(int bus, const uint8_t* tx, uint8_t* rx, size_t n) { (void)bus; (void)tx; (void)rx; return (int)n; }
static inline int spi_write_blocking(int bus, const uint8_t* tx, size_t n) { (void)bus; (void)tx; return (int)n; }
static inline int spi_read_blocking(int bus, uint8_t fill, uint8_t* rx, size_t n) { (void)bus; (void)fill; (void)rx; return (int)n; }

#endif /* PICO_STUB_H */
