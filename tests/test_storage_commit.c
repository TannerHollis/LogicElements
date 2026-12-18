/**
 * @file test_storage_commit.c
 * @brief Committing an upload on a board without RAM for its slots.
 *
 * Built twice, with LE_STORAGE_PARTITION_MODE set to SINGLE_CACHE and to ZERO_RAM. In both,
 * the staged image and the slots live in the simulator's flash. A commit must check the
 * whole staged image before it erases the target slot, so that a broken transfer leaves
 * the program that was there.
 */
#include "le_config.h"
#include "le_hal.h"
#include "le_loader.h"
#include "le_storage.h"
#include <stdio.h>
#include <string.h>

/* The simulator HAL (le_hal_sim.c) */
const le_hal_t* le_hal_get_sim(void);

static const uint8_t k_program[] = {
    0x32, 0x42, 0x45, 0x4C, 0x0D, 0x00, 0x01, 0x00, 0x9A, 0x00, 0x00, 0x00, 
    0x03, 0x00, 0x00, 0x00, 0x65, 0x2E, 0x96, 0x0C, 0x48, 0x45, 0x41, 0x44, 
    0x2C, 0x00, 0x00, 0x00, 0x2C, 0xAB, 0xD6, 0x26, 0x00, 0x00, 0x00, 0x00, 
    0x32, 0x42, 0x45, 0x4C, 0x0D, 0x00, 0x01, 0x00, 0x04, 0x00, 0x02, 0x00, 
    0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
    0x01, 0x00, 0x00, 0x00, 0x00, 0x36, 0x75, 0x37, 0x49, 0x4E, 0x53, 0x54, 
    0x20, 0x00, 0x00, 0x00, 0xD7, 0x50, 0x46, 0xF5, 0x00, 0x00, 0x00, 0x00, 
    0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x40, 0x03, 0x00, 0x00, 0x00, 
    0x01, 0x00, 0x01, 0x40, 0x01, 0x00, 0x00, 0x40, 0xFF, 0xFF, 0x00, 0x10, 
    0x01, 0x00, 0x01, 0x40, 0xFF, 0xFF, 0x01, 0x10, 0x54, 0x49, 0x4D, 0x45, 
    0x0A, 0x00, 0x00, 0x00, 0x52, 0x3D, 0x5E, 0x21, 0x00, 0x00, 0x00, 0x00, 
    0x04, 0x00, 0x00, 0x00, 0x96, 0x00, 0x00, 0x00, 0x00, 0x00
}; /* 154 bytes, version 13 LEB2 chunked container (20-byte container header + HEAD + INST + TIME chunks) */

static int g_passed = 0;
static int g_failed = 0;

#define TEST_ASSERT(cond, msg) do { \
    if (!(cond)) { printf("  [FAIL] Line %d: %s\n", __LINE__, msg); g_failed++; } \
    else { g_passed++; } \
} while (0)

static const le_hal_t* s_hal;
static le_storage_t s_storage;

/** Reads a slot's bytes straight from flash. */
static void read_slot(uint8_t slot, uint8_t* out, size_t len)
{
    s_hal->storage_read(le_storage_get_sector(slot), 0, out, len);
}

/** Stages @p len bytes of @p image as an upload would, in pieces. */
static void stage(const uint8_t* image, size_t len)
{
    const uint8_t phantom = le_storage_get_phantom_slot(&s_storage);
    for (size_t off = 0; off < len; off += 64) {
        size_t n = (len - off < 64) ? len - off : 64;
        le_storage_write_chunk(&s_storage, phantom, (uint32_t)off, image + off, n);
    }
}

/** Slot 1 still holds the good program, byte for byte. */
static int slot1_intact(void)
{
    uint8_t now[sizeof(k_program)];
    read_slot(1, now, sizeof(now));
    return memcmp(now, k_program, sizeof(k_program)) == 0 &&
           le_storage_verify_slot(&s_storage, 1, NULL) == LE_OK;
}

int main(void)
{
    printf("Running test_storage_commit (partition mode %d, %d RAM slot buffers)...\n",
           LE_STORAGE_PARTITION_MODE, LE_PHYSICAL_SLOT_COUNT);
    s_hal = le_hal_get_sim();
    s_hal->init();
    le_hal_set(s_hal);
    le_storage_init(&s_storage, s_hal);

    /* A good upload commits, and the slot holds exactly the program. */
    stage(k_program, sizeof(k_program));
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(k_program)) == LE_OK, "A good upload commits");
    TEST_ASSERT(slot1_intact(), "And slot 1 holds it");

    /* A transfer that stopped halfway: the container header is whole, the rest is erased flash. */
    stage(k_program, sizeof(k_program) / 2);
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(k_program)) == LE_ERR_CRC_MISMATCH,
                "A transfer that stopped halfway is refused");
    TEST_ASSERT(slot1_intact(), "And slot 1 keeps the program it had");

    /* One byte changed on the way, in the instructions. */
    uint8_t bad[sizeof(k_program)];
    memcpy(bad, k_program, sizeof(bad));
    bad[100] ^= 0x01;
    stage(bad, sizeof(bad));
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(bad)) == LE_ERR_CRC_MISMATCH,
                "An image with one wrong byte is refused");
    TEST_ASSERT(slot1_intact(), "And slot 1 keeps the program it had");

    /* One byte changed in the container header. */
    memcpy(bad, k_program, sizeof(bad));
    bad[12] ^= 0x01; /* chunk_count */
    stage(bad, sizeof(bad));
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(bad)) == LE_ERR_CRC_MISMATCH,
                "A container header with a wrong byte is refused");
    TEST_ASSERT(slot1_intact(), "And slot 1 keeps the program it had");

    /* Something that isn't a program at all. */
    memset(bad, 0xAB, sizeof(bad));
    stage(bad, sizeof(bad));
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(bad)) == LE_ERR_INVALID_MAGIC, "Garbage is refused");
    TEST_ASSERT(slot1_intact(), "And slot 1 keeps the program it had");

    /* Fewer bytes said to have arrived than the container has. */
    stage(k_program, sizeof(k_program));
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 1, sizeof(k_program) - 10) == LE_ERR_OUT_OF_BOUNDS,
                "An upload shorter than its container is refused");
    TEST_ASSERT(slot1_intact(), "And slot 1 keeps the program it had");

    /* The good image again, into another slot: it was only ever refused for what was wrong with it. */
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 2, 0) == LE_OK, "A good upload commits with no size given");
    TEST_ASSERT(le_storage_verify_slot(&s_storage, 2, NULL) == LE_OK, "And slot 2 holds it");
    TEST_ASSERT(le_storage_commit_upload(&s_storage, 0, sizeof(k_program)) == LE_ERR_ACTIVE_SLOT,
                "The running slot is still refused");

    printf("\n Test Summary: %d/%d passed (%d failed)\n", g_passed, g_passed + g_failed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
