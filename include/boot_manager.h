#ifndef BCM_BOOT_MANAGER_H
#define BCM_BOOT_MANAGER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define BCM_SLOT_A 0x00010000U
#define BCM_SLOT_B 0x00044000U
#define BCM_SLOT_SIZE 0x00034000U
#define BCM_META_0 0x00078000U
#define BCM_META_1 0x00079000U
#define BCM_SECTOR_SIZE 4096U
#define BCM_HANDOFF 0x20006F00U
typedef bool (*boot_read_fn)(void *, uint32_t, uint8_t *, size_t);
typedef bool (*boot_write_fn)(void *, uint32_t, const uint8_t *, size_t);
typedef bool (*boot_erase_fn)(void *, uint32_t);
typedef struct {
    void *user;
    boot_read_fn read;
    boot_write_fn program;
    boot_erase_fn erase;
} boot_flash_t;
typedef struct {
    uint32_t length, crc, version;
} boot_image_t;
typedef struct {
    boot_flash_t flash;
    boot_image_t image[2];
    uint32_t generation;
    uint8_t active, pending, tried, copy;
    bool valid, storage_fault;
    uint32_t download_size, download_pos, erase_pos;
    uint8_t download_slot, last_sequence;
    uint16_t last_length;
    uint32_t last_block_crc;
    bool erasing, erased, downloading, exited;
} boot_manager_t;
void boot_encode(const boot_manager_t *m, uint8_t record[128]);
bool boot_decode(boot_manager_t *m, const uint8_t record[128]);
bool boot_load(boot_manager_t *m, const boot_flash_t *flash);
bool boot_store(boot_manager_t *m);
uint32_t boot_slot_address(unsigned slot);
bool boot_image_valid(const boot_manager_t *m, unsigned slot);
int boot_select(boot_manager_t *m);
bool boot_confirm(boot_manager_t *m, unsigned slot, uint32_t generation);
bool boot_begin_erase(boot_manager_t *m);
int boot_erase_step(boot_manager_t *m);
bool boot_request_download(boot_manager_t *m, uint32_t address, uint32_t length);
bool boot_transfer(boot_manager_t *m, uint8_t sequence, const uint8_t *data, size_t length);
bool boot_transfer_exit(boot_manager_t *m);
bool boot_verify_candidate(boot_manager_t *m, uint32_t crc, uint32_t version);
#endif
