/**
 * @file le_nvram.h
 * @brief Values that survive a restart: retained registers, the list of changes (SER), and
 *        event records.
 *
 * The board gives the library one storage region, and says what kind it is:
 *
 *  - **RAM** (`le_nvram_init_ram`): an array in RAM. Values survive a reset or a new upload, but
 *    not a power cycle. For bring-up and the simulators.
 *  - **Bytes** (`le_nvram_init_bytes`): FRAM, MRAM, EEPROM, or battery-backed RAM. Any byte can be
 *    written at any time.
 *  - **Flash** (`le_nvram_init_flash`): sectors that must be erased before they are written again.
 *
 * The library lays the region out by itself, and the program decides what is kept. All three
 * kinds use the same log: each save is appended behind the last one, and becomes valid only
 * when its last byte is written. A power cut during a save leaves the save before it. Old saves
 * are cleared a sector at a time, oldest first, so the wear is spread over the whole region.
 *
 * The board calls these:
 *
 *  1. One `le_nvram_init_*` at start, before the program is loaded.
 *  2. `le_nvram_service(now_ms)` from its main loop, between scans. It saves what changed, as
 *     often as `le_nvram_policy_t` allows, and makes room in the region. A call can take as long
 *     as one erase of a sector and one save, so it must not run where the scan waits for it.
 *     A flash that can erase in the background (`erase_start` and `erase_busy`) takes no
 *     erase time out of a call: the call starts the erase and returns, and later calls leave
 *     the flash alone until it is done.
 *  3. `le_nvram_power_fail()` when the supply is going down, for example from the interrupt of a
 *     power-fail comparator. The next `le_nvram_service` then saves everything at once, without
 *     erasing, into room that was kept free for this.
 *
 * The loader restores the values of each program when it is loaded, swapped in, or reset. A
 * program gets back only values that it saved itself: the compiler marks them with a number
 * made from the names and types of its retained elements.
 */

#ifndef LE_NVRAM_H
#define LE_NVRAM_H

#include "le_types.h"
#include "le_config.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Most sectors the library can manage in one region. Larger regions need larger sectors. */
#ifndef LE_NVRAM_MAX_SECTORS
#define LE_NVRAM_MAX_SECTORS 64
#endif

/** @brief Largest write unit of a flash (bytes) that the library can align its records to. */
#define LE_NVRAM_MAX_WRITE_SIZE 256u

/** @brief Kind of the storage region. */
typedef enum {
    LE_NVRAM_NONE  = 0,  /**< No region: nothing is kept */
    LE_NVRAM_RAM   = 1,  /**< An array in RAM: kept through a reset, lost at a power cycle */
    LE_NVRAM_BYTES = 2,  /**< FRAM, MRAM, EEPROM, battery-backed RAM: any byte, any time */
    LE_NVRAM_FLASH = 3   /**< Erase before write, a sector at a time */
} le_nvram_kind_t;

/**
 * @brief The storage region of the board.
 *
 * Offsets count from the start of the region, so the port adds its own base address.
 */
typedef struct {
    uint32_t size;          /**< Bytes in the region. For flash, a multiple of sector_size. */
    uint32_t sector_size;   /**< Flash: the erase unit (e.g. 4096). Bytes: 0 lets the library choose. */
    uint32_t write_size;    /**< Flash: the smallest write, a power of two up to 256 (e.g. 1, 8, 16, 256). 0 means 1. */
    uint32_t rated_erases;  /**< Flash: rated erase cycles of a sector. 0 means LE_NVRAM_MAX_ERASE_CYCLES. */
    bool (*read)(uint32_t offset, void* buf, size_t len);
    bool (*write)(uint32_t offset, const void* buf, size_t len);
    bool (*erase)(uint32_t offset);  /**< Flash only: erase the sector that starts at offset */
    /**
     * Flash, optional: start the erase of the sector at offset, and return at once. With this
     * and erase_busy, le_nvram_service no longer waits for erases, so the scan goes on while
     * the flash erases. The library doesn't touch the region until erase_busy says false; a
     * save that must happen at once (le_nvram_power_fail, le_nvram_save_now) waits for it.
     * A port whose program or code is read from the same chip must not use this.
     */
    bool (*erase_start)(uint32_t offset);
    bool (*erase_busy)(void);        /**< With erase_start: true while the erase runs */
} le_nvram_device_t;

/**
 * @brief How often the library saves. Zero in a field keeps its default.
 *
 * Defaults: on flash, retained values at most once a second, and a new entry in the list of
 * changes within 10 seconds. On bytes and RAM, both at once. A finished event record is saved
 * at once on every kind, and everything is saved at once after `le_nvram_power_fail`.
 */
typedef struct {
    uint32_t regs_min_ms;   /**< Least time between two saves of the retained values */
    uint32_t ser_max_ms;    /**< Longest time that a new entry in the list of changes waits */
} le_nvram_policy_t;

/** @brief What `le_nvram_get_stats` reports. */
typedef struct {
    uint8_t  kind;              /**< le_nvram_kind_t */
    bool     keeps_regs;        /**< The running program's retained values fit and are kept */
    bool     keeps_ser;         /**< Its list of changes fits and is kept */
    bool     keeps_records;     /**< Its event records fit and are kept */
    uint32_t size;              /**< Bytes in the region */
    uint32_t sector_size;
    uint32_t sector_count;
    uint32_t live_bytes;        /**< Bytes of the newest saves, the ones that would be restored */
    uint32_t free_bytes;        /**< Bytes that can be written without an erase */
    uint32_t saves;             /**< Saves since start */
    uint32_t failed_saves;      /**< Saves that didn't fit, or that the device refused */
    uint32_t erases;            /**< Sectors erased since start */
    uint32_t min_erase_count;   /**< Least erase cycles of a sector */
    uint32_t max_erase_count;   /**< Most erase cycles of a sector */
    uint32_t rated_erases;
    float    wear_pct;          /**< max_erase_count / rated_erases, in percent */
    bool     erasing;           /**< An erase runs in the background */
    uint32_t erase_waits;       /**< Times a save had to wait for an erase in the background */
} le_nvram_stats_t;

/* ========================================================================== */
/* For the port                                                               */
/* ========================================================================== */

/** @brief Keeps values in @p buf, which must stay in memory. False if it's smaller than 1 KB. */
bool le_nvram_init_ram(void* buf, uint32_t size);

/** @brief Keeps values in a memory that can write any byte at any time. */
bool le_nvram_init_bytes(const le_nvram_device_t* dev);

/** @brief Keeps values in flash. False if the region has fewer than 3 sectors or more than LE_NVRAM_MAX_SECTORS. */
bool le_nvram_init_flash(const le_nvram_device_t* dev);

/** @brief Changes how often the library saves. NULL restores the defaults. */
void le_nvram_set_policy(const le_nvram_policy_t* policy);

/** @brief Saves what changed and makes room. Call it from the main loop, between scans. */
void le_nvram_service(uint32_t now_ms);

/** @brief The supply is going down. Safe in an interrupt: the next le_nvram_service saves everything. */
void le_nvram_power_fail(void);

/** @brief Saves everything that changed, now, whatever the policy says. False if a save failed. */
bool le_nvram_save_now(void);

/** @brief Erases the region: all kept values are lost. */
bool le_nvram_format(void);

/** @brief Fills @p out. False if no region was set up. */
bool le_nvram_get_stats(le_nvram_stats_t* out);

/** @brief Forgets the region. For tests that start the board again. */
void le_nvram_deinit(void);

/* ========================================================================== */
/* For the runtime                                                            */
/* ========================================================================== */

struct le_vm_s;

/**
 * @brief The loader calls this at the end of a load.
 *
 * It restores what the program in @p vm saved before: retained values, the list of changes, and
 * finished event records. @p nvmd may be NULL when the program keeps no values. @p ser_ident and
 * @p rec_ident tell the list of changes and the event records of different programs apart.
 */
void le_nvram_program_loaded(struct le_vm_s* vm, const uint8_t* nvmd, uint32_t nvmd_len,
                             uint32_t ser_ident, uint32_t rec_ident);

/** @brief le_vm_stop and le_vm_reset call this: saves retained values that changed, now. */
void le_nvram_save_values(struct le_vm_s* vm);

/** @brief le_vm_reset calls this: retained values come back after a reset too. */
void le_nvram_restore_values(struct le_vm_s* vm);

/** @brief Checks an NVMD chunk: LE_OK, or LE_ERR_INVALID_HEADER if its sizes don't add up. */
le_status_t le_nvram_check_desc(const uint8_t* nvmd, uint32_t len);

/** @brief Bytes that a value of @p bytes takes in the region, with its records, for this sector and write size. */
uint32_t le_nvram_save_cost(uint32_t bytes, uint32_t sector_size, uint32_t write_size);

/**
 * @brief What a region keeps of a program. The board decides the same way when it loads the program.
 *
 * Retained values come first, then the list of changes, then the records. The values and the list
 * need room twice: once for their save, and once kept erased for a save at a power failure.
 */
typedef struct {
    uint32_t room;          /**< Bytes for saves: all sectors but two, without their headers */
    uint32_t values_need;   /**< Bytes the retained values take, 0 if there are none */
    uint32_t changes_need;  /**< Bytes the list of changes takes, 0 if there is none */
    uint32_t records_need;  /**< Bytes all finished records take, 0 if there are none */
    bool keeps_values;
    bool keeps_changes;
    bool keeps_records;
} le_nvram_plan_t;

/**
 * @brief Works out what a region keeps, before a board has one: for the compiler and the IDE.
 *
 * @param region_bytes  Size of the region (LE_NVRAM_TOTAL_BYTES)
 * @param sector_size   Its erase sector; 0 picks it as le_nvram_init_ram and le_nvram_init_bytes do
 * @param write_size    Smallest write; 0 means 1
 * @param values_bytes  Bytes of the retained values (payload_bytes of the NVMD chunk)
 * @param changes       Entries in the list of changes (its capacity), 0 for none
 * @param record_bytes  Sample bytes of each level of the recorder (le_event_rec_calc_level_bytes)
 * @param levels        Levels in @p record_bytes
 * @return false if the region can't be used at all (too small, or too many sectors)
 */
bool le_nvram_plan(uint32_t region_bytes, uint32_t sector_size, uint32_t write_size,
                   uint32_t values_bytes, uint32_t changes, const uint32_t* record_bytes, uint8_t levels,
                   le_nvram_plan_t* out);

#ifdef __cplusplus
}
#endif

#endif /* LE_NVRAM_H */
