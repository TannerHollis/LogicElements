/**
 * @file le_storage.c
 * @brief Implementation of multi-configuration slot storage with sector descriptors.
 */

#include "le_storage.h"
#include "le_loader.h"
#include "le_process_image.h"
#include <stddef.h>
#include <string.h>

static bool storage_erase_flash_sector(const le_hal_t* hal, const le_storage_sector_t* sec)
{
    if (!hal || !sec) return false;
    if (sec->erase_size == 0 || sec->medium == LE_MEDIUM_RAM) return true;
    if (hal->storage_erase_sector) {
        return hal->storage_erase_sector(sec);
    }
    return true;
}

static bool storage_write_to_flash(const le_hal_t* hal, const le_storage_sector_t* sec,
                                   uint32_t offset_in_sector, const uint8_t* data, size_t len)
{
    if (!hal || !sec || !data || len == 0) return false;
    if (!hal->storage_write_page) return false;

    size_t page_sz = (sec->page_size > 0) ? sec->page_size : LE_STORAGE_PAGE_SIZE;
    size_t written = 0;
    uint8_t pad_buf[256];

    while (written < len) {
        size_t chunk = len - written;
        uint32_t page_offset = offset_in_sector + (uint32_t)written;

        if (chunk >= page_sz) {
            if (!hal->storage_write_page(sec, page_offset, data + written, page_sz)) {
                return false;
            }
            written += page_sz;
        } else {
            /* Partial page: pad trailing bytes with 0xFF */
            if (page_sz <= sizeof(pad_buf)) {
                memset(pad_buf, 0xFF, page_sz);
                memcpy(pad_buf, data + written, chunk);
                if (!hal->storage_write_page(sec, page_offset, pad_buf, page_sz)) {
                    return false;
                }
            } else {
                if (!hal->storage_write_page(sec, page_offset, data + written, chunk)) {
                    return false;
                }
            }
            written += chunk;
        }
    }
    return true;
}

#if LE_PHYSICAL_SLOT_COUNT <= 1
/**
 * Checks a container in flash as le_loader_validate() checks one in RAM, reading it in small pieces:
 * the container header and its CRC, the bounds and the payload CRC of every chunk, and what the
 * program header asks of the board. A board without RAM for a whole slot can then refuse a broken
 * upload before it erases anything.
 *
 * @param[out] out_total The size of the container, to copy.
 */
static le_status_t storage_validate_in_flash(const le_hal_t* hal, const le_storage_sector_t* sec, size_t* out_total)
{
    le_container_header_t cont;
    if (!hal->storage_read(sec, 0, (uint8_t*)&cont, sizeof(cont))) return LE_ERR_STORAGE;
    if (cont.magic != LE_BIN_MAGIC) return LE_ERR_INVALID_MAGIC;
    if (cont.version != LE_CONTAINER_VERSION) return LE_ERR_INVALID_VERSION;
    if (cont.total_size < sizeof(cont) || cont.total_size > LE_SLOT_SIZE_BYTES) return LE_ERR_OUT_OF_BOUNDS;
    le_container_header_t zeroed = cont;
    zeroed.header_crc32 = 0;
    if (le_crc32((const uint8_t*)&zeroed, sizeof(zeroed)) != cont.header_crc32) return LE_ERR_CRC_MISMATCH;

    bool have_head = false;
    le_header_t head;
    size_t off = sizeof(cont);
    for (uint16_t i = 0; i < cont.chunk_count; i++) {
        le_chunk_header_t chk;
        if (off + sizeof(chk) > (size_t)cont.total_size) return LE_ERR_OUT_OF_BOUNDS;
        if (!hal->storage_read(sec, (uint32_t)off, (uint8_t*)&chk, sizeof(chk))) return LE_ERR_STORAGE;
        off += sizeof(chk);
        if (off + (size_t)chk.length > (size_t)cont.total_size) return LE_ERR_OUT_OF_BOUNDS;

        uint32_t crc = 0xFFFFFFFFu;
        uint8_t piece[64];
        for (size_t done = 0; done < chk.length;) {
            size_t n = chk.length - done < sizeof(piece) ? chk.length - done : sizeof(piece);
            if (!hal->storage_read(sec, (uint32_t)(off + done), piece, n)) return LE_ERR_STORAGE;
            crc = le_crc32_update(crc, piece, n);
            done += n;
        }
        if ((chk.length == 0 ? 0u : ~crc) != chk.crc32) return LE_ERR_CRC_MISMATCH; /* le_crc32 of nothing is 0 */

        if (chk.tag == LE_CHUNK_TAG_HEAD) {
            if (chk.length < sizeof(head)) return LE_ERR_INVALID_HEADER;
            if (!hal->storage_read(sec, (uint32_t)off, (uint8_t*)&head, sizeof(head))) return LE_ERR_STORAGE;
            have_head = true;
        }
        off += chk.length;
    }
    if (!have_head) return LE_ERR_INVALID_HEADER;

    if (head.digital_in_count > LE_MAX_DIGITAL_IN ||
        head.digital_out_count > LE_MAX_DIGITAL_OUT ||
#if LE_ENABLE_ANALOG
        head.analog_in_count > LE_MAX_ANALOG_IN ||
        head.analog_out_count > LE_MAX_ANALOG_OUT ||
#endif
        (uint32_t)le_process_image_regs_len(&head) + (uint32_t)head.state_img_len > (uint32_t)LE_RAM_WORKSPACE_BYTES)
    {
        return LE_ERR_CAPACITY;
    }

    *out_total = cont.total_size;
    return LE_OK;
}
#endif

/* -------------------------------------------------------------------------- */
/* The slot to start with                                                     */
/* -------------------------------------------------------------------------- */

#define START_RECORD_MAGIC 0x5453454CUL /* "LEST" */

/** One record per flash page. The valid record with the highest number counts. */
typedef struct {
    uint32_t magic;
    uint32_t number;
    uint32_t slot;
    uint32_t crc32;
} start_record_t;

/** The board's memory for start records, or NULL. le_storage_get_sector() would make one up. */
static const le_storage_sector_t* start_sector(const le_storage_t* storage)
{
    if (!storage->hal || !storage->hal->storage_read || !storage->hal->storage_write_page) return NULL;
    for (size_t i = 0; i < g_board_storage_sector_count; i++) {
        if (g_board_storage_sectors[i].slot_id == LE_SLOT_START_RECORD) return &g_board_storage_sectors[i];
    }
    return NULL;
}

static uint32_t start_record_step(const le_storage_sector_t* sec)
{
    return (sec->page_size > sizeof(start_record_t)) ? sec->page_size : (uint32_t)sizeof(start_record_t);
}

static bool start_record_read(const le_storage_t* storage, const le_storage_sector_t* sec, uint32_t at, start_record_t* rec)
{
    return storage->hal->storage_read(sec, at, (uint8_t*)rec, sizeof(*rec)) &&
           rec->magic == START_RECORD_MAGIC && rec->slot < LE_MAX_CONFIG_SLOTS &&
           rec->crc32 == le_crc32((const uint8_t*)rec, offsetof(start_record_t, crc32));
}

/** Finds the latest record. Returns false if there is none. */
static bool start_record_find(const le_storage_t* storage, const le_storage_sector_t* sec, start_record_t* latest, uint32_t* latest_at)
{
    bool found = false;
    uint32_t step = start_record_step(sec);
    for (uint32_t at = 0; at + step <= sec->size_bytes; at += step) {
        start_record_t rec;
        if (start_record_read(storage, sec, at, &rec) && (!found || rec.number > latest->number)) {
            *latest = rec;
            *latest_at = at;
            found = true;
        }
    }
    return found;
}

/**
 * Notes that the board starts with @p slot from now on.
 *
 * The records go around in at least two blocks of flash. A block is only erased when the latest
 * record is in the other one, so there is a valid record at every moment.
 */
static bool start_record_write(const le_storage_t* storage, uint8_t slot)
{
    const le_storage_sector_t* sec = start_sector(storage);
    if (!sec) return false;

    uint32_t step = start_record_step(sec);
    start_record_t rec = { 0 };
    uint32_t at = 0;
    if (start_record_find(storage, sec, &rec, &at)) {
        if (rec.slot == slot) return true;
        at += step;
    }
    rec.magic = START_RECORD_MAGIC;
    rec.number++;
    rec.slot = slot;
    rec.crc32 = le_crc32((const uint8_t*)&rec, offsetof(start_record_t, crc32));

    /* A page can be spoiled if the power went off while it was written. Then the next one is used.
     * Not more pages than one block has, so that this doesn't come around to the latest record. */
    uint32_t tries = ((sec->erase_size > 0) ? sec->erase_size : sec->size_bytes) / step;
    for (; tries > 0; tries--, at += step) {
        if (at + step > sec->size_bytes) at = 0;
        if (sec->erase_size > 0 && at % sec->erase_size == 0) {
            le_storage_sector_t block = *sec;
            block.phys_addr += at;
            block.size_bytes = sec->erase_size;
            block.hw_sector_id = (uint16_t)(sec->hw_sector_id + at / sec->erase_size);
            if (!storage_erase_flash_sector(storage->hal, &block)) return false;
        }
        start_record_t back;
        if (storage_write_to_flash(storage->hal, sec, at, (const uint8_t*)&rec, sizeof(rec)) &&
            start_record_read(storage, sec, at, &back) && back.number == rec.number) {
            return true;
        }
    }
    return false;
}

bool le_storage_get_start_slot(const le_storage_t* storage, uint8_t* slot)
{
    if (!storage || !slot) return false;
    const le_storage_sector_t* sec = start_sector(storage);
    start_record_t rec;
    uint32_t at;
    if (!sec || !start_record_find(storage, sec, &rec, &at)) return false;
    *slot = (uint8_t)rec.slot;
    return true;
}

void le_storage_init(le_storage_t* storage, const le_hal_t* hal)
{
    if (!storage) return;
    memset(storage, 0, sizeof(le_storage_t));
    storage->hal = hal;
    storage->active_slot = 0;

    /* If HAL storage is available, populate RAM partitions from Flash */
#if LE_PHYSICAL_SLOT_COUNT > 0 && !LE_STORAGE_UPLOAD_IN_RAM
    if (hal && hal->storage_read) {
#if LE_PHYSICAL_SLOT_COUNT == 1
        const le_storage_sector_t* sec = le_storage_get_sector(0);
        hal->storage_read(sec, 0, storage->ram_partitions[0], LE_SLOT_SIZE_BYTES);
#else
        for (uint8_t s = 0; s < LE_PHYSICAL_SLOT_COUNT; s++) {
            const le_storage_sector_t* sec = le_storage_get_sector(s);
            hal->storage_read(sec, 0, storage->ram_partitions[s], LE_SLOT_SIZE_BYTES);
        }
#endif
    }
#endif
}

uint8_t le_storage_get_phantom_slot(const le_storage_t* storage)
{
    (void)storage;
    return LE_MAX_CONFIG_SLOTS;
}

uint8_t le_storage_get_slot_count(const le_storage_t* storage)
{
    (void)storage;
    return LE_MAX_CONFIG_SLOTS;
}

bool le_storage_write_chunk(le_storage_t* storage, uint8_t slot, uint32_t offset, const uint8_t* data, size_t len)
{
    /* Physical slots include the hidden phantom (index LE_MAX_CONFIG_SLOTS) so
     * uploads can stream into it; user slots are [0, LE_MAX_CONFIG_SLOTS). */
    if (!storage || !data || slot > LE_MAX_CONFIG_SLOTS) return false;
    if (offset > LE_SLOT_SIZE_BYTES || len > LE_SLOT_SIZE_BYTES - offset) return false;

#if LE_STORAGE_UPLOAD_IN_RAM
    if (slot == LE_MAX_CONFIG_SLOTS) {
        /* As flash is erased for a new upload: nothing of the last one may stay behind */
        if (offset == 0) memset(storage->ram_partitions[0], 0xFF, LE_SLOT_SIZE_BYTES);
        memcpy(&storage->ram_partitions[0][offset], data, len);
        return true;
    }
#elif LE_PHYSICAL_SLOT_COUNT == 1
    if (slot == storage->active_slot) {
        memcpy(&storage->ram_partitions[0][offset], data, len);
    }
#elif LE_PHYSICAL_SLOT_COUNT > 1
    if (slot < LE_PHYSICAL_SLOT_COUNT) {
        memcpy(&storage->ram_partitions[slot][offset], data, len);
    }
#endif

    /* Write to non-volatile storage if HAL is available */
    if (storage->hal && storage->hal->storage_write_page) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        if (offset == 0) {
            storage_erase_flash_sector(storage->hal, sec);
        }
        return storage_write_to_flash(storage->hal, sec, offset, data, len);
    }

    return (LE_PHYSICAL_SLOT_COUNT > 0);
}

bool le_storage_read_chunk(const le_storage_t* storage, uint8_t slot, uint32_t offset, uint8_t* buffer, size_t len)
{
    if (!storage || !buffer || slot > LE_MAX_CONFIG_SLOTS) return false;
    if (offset > LE_SLOT_SIZE_BYTES || len > LE_SLOT_SIZE_BYTES - offset) return false;

#if LE_STORAGE_UPLOAD_IN_RAM
    if (slot == LE_MAX_CONFIG_SLOTS) {
        memcpy(buffer, &storage->ram_partitions[0][offset], len);
        return true;
    }
    if (storage->hal && storage->hal->storage_read) {
        return storage->hal->storage_read(le_storage_get_sector(slot), offset, buffer, len);
    }
    return false;
#elif LE_PHYSICAL_SLOT_COUNT == 0
    if (storage->hal && storage->hal->storage_read) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        return storage->hal->storage_read(sec, offset, buffer, len);
    }
    return false;
#elif LE_PHYSICAL_SLOT_COUNT == 1
    if (slot == storage->active_slot) {
        memcpy(buffer, &storage->ram_partitions[0][offset], len);
        return true;
    }
    if (storage->hal && storage->hal->storage_read) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        return storage->hal->storage_read(sec, offset, buffer, len);
    }
    return false;
#else
    if (slot < LE_PHYSICAL_SLOT_COUNT) {
        memcpy(buffer, &storage->ram_partitions[slot][offset], len);
        return true;
    }
    return false;
#endif
}

le_status_t le_storage_verify_slot(const le_storage_t* storage, uint8_t slot, le_header_t* out_header)
{
    if (!storage || slot >= LE_MAX_CONFIG_SLOTS) return LE_ERR_OUT_OF_BOUNDS;

#if LE_PHYSICAL_SLOT_COUNT <= 1
#if LE_PHYSICAL_SLOT_COUNT == 1 && !LE_STORAGE_UPLOAD_IN_RAM
    if (slot == storage->active_slot) {
        const uint8_t* slot_data = storage->ram_partitions[0];
        return le_loader_validate(slot_data, LE_SLOT_SIZE_BYTES, out_header);
    }
#endif
    if (storage->hal && storage->hal->storage_read) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        uint8_t buf[256];
        if (storage->hal->storage_read(sec, 0, buf, sizeof(buf))) {
            uint32_t magic = *(const uint32_t*)buf;
            if (magic == LE_BIN_MAGIC) {
                const le_container_header_t* cont = (const le_container_header_t*)buf;
                if (cont->version == LE_CONTAINER_VERSION && cont->total_size <= LE_SLOT_SIZE_BYTES) {
                    size_t off = sizeof(le_container_header_t);
                    while (off + sizeof(le_chunk_header_t) <= sizeof(buf)) {
                        const le_chunk_header_t* chk = (const le_chunk_header_t*)(buf + off);
                        if (chk->tag == LE_CHUNK_TAG_HEAD && (off + sizeof(le_chunk_header_t) + sizeof(le_header_t) <= sizeof(buf))) {
                            if (out_header) {
                                *out_header = *(const le_header_t*)(buf + off + sizeof(le_chunk_header_t));
                            }
                            return LE_OK;
                        }
                        off += sizeof(le_chunk_header_t) + chk->length;
                    }
                    if (out_header) {
                        memset(out_header, 0, sizeof(*out_header));
                        out_header->magic = magic;
                        out_header->version = LE_BIN_VERSION;
                        out_header->flags = cont->flags;
                    }
                    return LE_OK;
                }
            }
        }
    }
    return LE_ERR_INVALID_MAGIC;
#else
    const uint8_t* slot_data = storage->ram_partitions[slot];
    return le_loader_validate(slot_data, LE_SLOT_SIZE_BYTES, out_header);
#endif
}

bool le_storage_get_slot_info(const le_storage_t* storage, uint8_t slot, le_slot_info_t* info)
{
    if (!storage || !info || slot >= LE_MAX_CONFIG_SLOTS) return false;

    memset(info, 0, sizeof(le_slot_info_t));
    info->slot_id = slot;

    le_header_t header;
    le_status_t status = le_storage_verify_slot(storage, slot, &header);
    if (status == LE_OK) {
        info->valid = true;
        info->instruction_count = header.instruction_count;
        /* The whole container, which is what a copy or a parse of the slot needs */
        le_container_header_t cont;
        info->program_size = le_storage_read_chunk(storage, slot, 0, (uint8_t*)&cont, sizeof(cont)) &&
                             cont.magic == LE_BIN_MAGIC && cont.total_size <= LE_SLOT_SIZE_BYTES
                             ? cont.total_size : 0;
        info->crc32 = header.crc32;
        info->flags = header.flags;
        return true;
    }

    return false;
}

uint8_t le_storage_get_active_slot(const le_storage_t* storage)
{
    if (!storage) return 0;
    return storage->active_slot;
}

le_status_t le_storage_check_upload(const le_storage_t* storage)
{
    if (!storage) return LE_ERR_NULL_PTR;
#if LE_STORAGE_UPLOAD_IN_RAM
    return le_loader_validate(storage->ram_partitions[0], LE_SLOT_SIZE_BYTES, NULL);
#elif LE_PHYSICAL_SLOT_COUNT <= 1
    if (!storage->hal || !storage->hal->storage_read) return LE_ERR_STORAGE;
    size_t total = 0;
    return storage_validate_in_flash(storage->hal, le_storage_get_sector(LE_MAX_CONFIG_SLOTS), &total);
#else
    return le_loader_validate(storage->ram_partitions[LE_MAX_CONFIG_SLOTS], LE_SLOT_SIZE_BYTES, NULL);
#endif
}

le_status_t le_storage_commit_upload(le_storage_t* storage, uint8_t target_slot, size_t expected_size)
{
    if (!storage) return LE_ERR_NULL_PTR;
    if (target_slot >= LE_MAX_CONFIG_SLOTS) return LE_ERR_OUT_OF_BOUNDS;
#if LE_MAX_CONFIG_SLOTS > 1
    if (target_slot == storage->active_slot) return LE_ERR_ACTIVE_SLOT;
#endif
    if (expected_size > LE_SLOT_SIZE_BYTES) return LE_ERR_CAPACITY;

    const uint8_t phantom = LE_MAX_CONFIG_SLOTS;

#if LE_STORAGE_UPLOAD_IN_RAM
    /* The upload is in RAM: check all of it before the slot in flash is erased */
    {
        le_status_t status = le_loader_validate(storage->ram_partitions[0], LE_SLOT_SIZE_BYTES, NULL);
        if (status != LE_OK) return status;
        const size_t to_copy = ((const le_container_header_t*)storage->ram_partitions[0])->total_size;
        if (expected_size > 0 && expected_size < to_copy) return LE_ERR_OUT_OF_BOUNDS;
        if (!storage->hal || !storage->hal->storage_read || !storage->hal->storage_write_page) return LE_ERR_STORAGE;

        const le_storage_sector_t* target_sec = le_storage_get_sector(target_slot);
        if (!storage_erase_flash_sector(storage->hal, target_sec) ||
            !storage_write_to_flash(storage->hal, target_sec, 0, storage->ram_partitions[0], to_copy)) {
            return LE_ERR_STORAGE;
        }
        size_t written = 0;
        if (storage_validate_in_flash(storage->hal, target_sec, &written) != LE_OK || written != to_copy) {
            return LE_ERR_STORAGE;
        }
        (void)phantom;
        return LE_OK;
    }
#elif LE_PHYSICAL_SLOT_COUNT <= 1
    if (storage->hal && storage->hal->storage_read && storage->hal->storage_write_page) {
        const le_storage_sector_t* phantom_sec = le_storage_get_sector(phantom);
        const le_storage_sector_t* target_sec  = le_storage_get_sector(target_slot);

        /* The whole staged image is checked before the target is erased: a broken or truncated
         * transfer fails here, and the program in the target slot stays as it was. */
        size_t to_copy = 0;
        le_status_t status = storage_validate_in_flash(storage->hal, phantom_sec, &to_copy);
        if (status != LE_OK) {
            return status;
        }
        if (expected_size > 0 && expected_size < to_copy) {
            return LE_ERR_OUT_OF_BOUNDS; /* fewer bytes arrived than the container says it has */
        }

        uint8_t copy_buf[256];
        size_t copied = 0;

        if (!storage_erase_flash_sector(storage->hal, target_sec)) {
            return LE_ERR_STORAGE;
        }

        while (copied < to_copy) {
            size_t chunk = (to_copy - copied > sizeof(copy_buf)) ? sizeof(copy_buf) : (to_copy - copied);
            if (!storage->hal->storage_read(phantom_sec, (uint32_t)copied, copy_buf, chunk)) {
                return LE_ERR_STORAGE;
            }
            if (!storage_write_to_flash(storage->hal, target_sec, (uint32_t)copied, copy_buf, chunk)) {
                return LE_ERR_STORAGE;
            }
            copied += chunk;
        }

        /* And the copy is checked too, in case the flash didn't take it */
        size_t written = 0;
        if (storage_validate_in_flash(storage->hal, target_sec, &written) != LE_OK || written != to_copy) {
            return LE_ERR_STORAGE;
        }
#if LE_PHYSICAL_SLOT_COUNT == 1
        if (target_slot == storage->active_slot && storage->hal->storage_read) {
            storage->hal->storage_read(target_sec, 0, storage->ram_partitions[0], to_copy);
        }
#endif
        return LE_OK;
    }
    return LE_ERR_STORAGE;
#else
    /* Full structural + CRC32 validation of the staged phantom image. Only a
     * fully-valid image is ever allowed to overwrite the target slot. A bad or
     * truncated transmission fails here and leaves the target untouched. */
    le_status_t status = le_loader_validate(storage->ram_partitions[phantom], LE_SLOT_SIZE_BYTES, NULL);
    if (status != LE_OK) {
        return status;
    }

    /* Commit: phantom -> target, in RAM ... */
    memcpy(storage->ram_partitions[target_slot], storage->ram_partitions[phantom], LE_SLOT_SIZE_BYTES);

    /* ... and in non-volatile storage when available. Erase target sector before writing. */
    if (storage->hal && storage->hal->storage_write_page) {
        const le_storage_sector_t* target_sec = le_storage_get_sector(target_slot);
        if (!storage_erase_flash_sector(storage->hal, target_sec)) {
            return LE_ERR_STORAGE;
        }
        if (!storage_write_to_flash(storage->hal, target_sec, 0, storage->ram_partitions[phantom], LE_SLOT_SIZE_BYTES)) {
            return LE_ERR_STORAGE;
        }
    }

    return LE_OK;
#endif
}

/** Loads a slot, without noting it as the one to start with. */
static bool storage_load_slot(le_storage_t* storage, uint8_t slot, le_vm_t* vm)
{
    if (!storage || !vm || slot >= LE_MAX_CONFIG_SLOTS) return false;

#if LE_PHYSICAL_SLOT_COUNT == 0 || LE_STORAGE_UPLOAD_IN_RAM
    if (storage->hal && storage->hal->storage_get_xip_ptr) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        const uint8_t* xip_ptr = storage->hal->storage_get_xip_ptr(sec, 0);
        if (xip_ptr) {
            le_status_t status = le_loader_load(vm, xip_ptr, LE_SLOT_SIZE_BYTES);
            if (status != LE_OK) {
                return false;
            }
            storage->active_slot = slot;
            return true;
        }
    }
    return false;
#elif LE_PHYSICAL_SLOT_COUNT == 1
    if (slot != storage->active_slot) {
        if (storage->hal && storage->hal->storage_read) {
            const le_storage_sector_t* sec = le_storage_get_sector(slot);
            if (!storage->hal->storage_read(sec, 0, storage->ram_partitions[0], LE_SLOT_SIZE_BYTES)) {
                return false;
            }
        }
    }
    le_status_t status = le_loader_load(vm, storage->ram_partitions[0], LE_SLOT_SIZE_BYTES);
    if (status != LE_OK) {
        return false;
    }
    storage->active_slot = slot;
    return true;
#else
    le_status_t status = le_loader_load(vm, storage->ram_partitions[slot], LE_SLOT_SIZE_BYTES);
    if (status != LE_OK) {
        return false;
    }

    storage->active_slot = slot;
    return true;
#endif
}

bool le_storage_activate_slot(le_storage_t* storage, uint8_t slot, le_vm_t* vm)
{
    if (!storage_load_slot(storage, slot, vm)) return false;
    (void)start_record_write(storage, slot); /* a board without such records starts with its default slot */
    return true;
}

static bool storage_swap_slot(le_storage_t* storage, uint8_t slot, le_vm_t* vm)
{
    if (!storage || !vm || slot >= LE_MAX_CONFIG_SLOTS) return false;

#if LE_PHYSICAL_SLOT_COUNT == 0 || LE_STORAGE_UPLOAD_IN_RAM
    if (storage->hal && storage->hal->storage_get_xip_ptr) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        const uint8_t* xip_ptr = storage->hal->storage_get_xip_ptr(sec, 0);
        if (xip_ptr) {
            le_status_t status = le_loader_swap_online(vm, xip_ptr, LE_SLOT_SIZE_BYTES);
            if (status != LE_OK) {
                return false;
            }
            storage->active_slot = slot;
            return true;
        }
    }
    return false;
#elif LE_PHYSICAL_SLOT_COUNT == 1
    if (storage->hal && storage->hal->storage_read) {
        const le_storage_sector_t* sec = le_storage_get_sector(slot);
        if (!storage->hal->storage_read(sec, 0, storage->ram_partitions[0], LE_SLOT_SIZE_BYTES)) {
            return false;
        }
    }
    le_status_t status = le_loader_swap_online(vm, storage->ram_partitions[0], LE_SLOT_SIZE_BYTES);
    if (status != LE_OK) {
        return false;
    }
    storage->active_slot = slot;
    return true;
#else
    le_status_t status = le_loader_swap_online(vm, storage->ram_partitions[slot], LE_SLOT_SIZE_BYTES);
    if (status != LE_OK) {
        return false;
    }

    storage->active_slot = slot;
    return true;
#endif
}

bool le_storage_swap_slot_online(le_storage_t* storage, uint8_t slot, le_vm_t* vm)
{
    if (!storage_swap_slot(storage, slot, vm)) return false;
    (void)start_record_write(storage, slot);
    return true;
}

le_status_t le_storage_autostart_or_demo(le_vm_t* vm, le_storage_t* storage,
                                        uint8_t default_slot,
                                        const uint8_t* demo_prog, size_t demo_len,
                                        const char** out_source_desc)
{
    if (!vm) return LE_ERR_NULL_PTR;

    if (out_source_desc) *out_source_desc = "None";

    /* Attempt 1: the slot that was selected last, or the default one. The record of the last one
     * isn't changed here, so that a slot that is repaired later starts again. */
    uint8_t start_slot = default_slot;
    bool loaded = false;
    if (storage) {
        if (le_storage_get_start_slot(storage, &start_slot)) loaded = storage_load_slot(storage, start_slot, vm);
        if (!loaded) {
            start_slot = default_slot;
            loaded = storage_load_slot(storage, start_slot, vm);
        }
    }
    if (loaded) {
        if (out_source_desc) {
            *out_source_desc = (start_slot == 0) ? "Flash Slot 0 (XIP)" : "Persistent Storage Slot";
        }
        le_vm_start(vm);
        return LE_OK;
    }

    /* Attempt 2: Fall back to embedded demo program */
    if (demo_prog && demo_len > 0) {
        le_status_t st = le_loader_load(vm, demo_prog, demo_len);
        if (st == LE_OK) {
            if (out_source_desc) *out_source_desc = "Embedded Demo (ROM)";
            le_vm_start(vm);
            return LE_OK;
        }
        return st;
    }

    return LE_ERR_STORAGE;
}
