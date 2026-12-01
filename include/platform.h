#ifndef BCM_PLATFORM_H
#define BCM_PLATFORM_H
#include "bcm.h"
#include "boot_manager.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t id;
    uint8_t data[8], length;
} platform_frame_t;
bool platform_init(bool boot);
bool platform_can_take(platform_frame_t *frame);
bool platform_can_send(uint32_t id, const uint8_t data[8], bool diagnostic);
bool platform_can_tx_idle(bool diagnostic);
void platform_can_poll(uint32_t now);
bool platform_can_bus_off(void);
unsigned platform_key(void);
bool platform_output(const bcm_output_t *output);
void platform_lin_init(void);
void platform_lin_tick(bcm_t *b, uint32_t now);
void platform_lin_timeout(void);
void platform_nv_init(bcm_t *b);
void platform_nv_poll(bcm_t *b, uint32_t now);
bool platform_nv_idle(void);
boot_flash_t platform_flash(void);
void platform_reset(uint32_t command, uint32_t slot, uint32_t generation);
void platform_jump(uint32_t address, uint32_t slot, uint32_t generation, bool trial);
uint32_t platform_handoff(unsigned field);
void platform_handoff_clear(void);
void platform_shutdown(void);
extern volatile uint32_t g_can_dropped, g_can_errors, g_can_recoveries;
#endif
