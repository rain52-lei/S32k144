#ifndef BCM_DIAGNOSTIC_H
#define BCM_DIAGNOSTIC_H
#include "bcm.h"
#include "boot_manager.h"
typedef struct {
    bcm_t *bcm;
    boot_manager_t *boot;
    uint8_t session, failed_keys;
    uint32_t last_request, seed, seed_at, lock_until, reset_at, pending_at;
    bool unlocked, seed_valid, reset_requested, program_requested, erase_response_pending;
    bool security_delay;
    uint8_t nv_pending_sid;
    uint32_t nv_started;
} diagnostic_t;
void diagnostic_init(diagnostic_t *d, bcm_t *b, boot_manager_t *boot);
size_t diagnostic_process(diagnostic_t *d, const uint8_t *q, size_t n, uint8_t *r, size_t capacity,
                          uint32_t now);
size_t diagnostic_poll(diagnostic_t *d, uint8_t *r, size_t capacity, uint32_t now);
uint32_t diagnostic_teaching_key(uint32_t seed);
#endif
