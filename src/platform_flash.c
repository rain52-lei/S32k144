#include "device_registers.h"
#include "flash_driver.h"
#include "platform.h"
#include "system_S32K144.h"
#include "timebase.h"
#include <string.h>
static flash_ssd_config_t flash_config;
static bool initialized;
extern volatile uint32_t g_ms;
static void init(void) {
    flash_user_config_t config;
    if (!initialized) {
        /* SDK用NULL_CALLBACK(0xFFFFFFFF)表示无回调，普通NULL会被当作可调用地址。 */
        FLASH_DRV_GetDefaultConfig(&config);
        initialized = FLASH_DRV_Init(&config, &flash_config) == STATUS_SUCCESS;
    }
}
static bool read_memory(void *u, uint32_t address, uint8_t *data, size_t length) {
    (void)u;
    if (address >= 0x80000U || length > 0x80000U - address) {
        return false;
    }
    memcpy(data, (const void *)(uintptr_t)address, length);
    return true;
}
static bool command(uint32_t address, const uint8_t *data, size_t length, bool erase) {
    uint32_t mask, before, after;
    status_t status;
    init();
    if (!initialized || address < BCM_SLOT_A || address >= 0x7A000U) {
        return false;
    }
    if (erase && (address & (BCM_SECTOR_SIZE - 1U))) {
        return false;
    }
    if (!erase && ((address & 7U) || (length & 7U) || length > 0x7A000U - address)) {
        return false;
    }
    *(volatile uint32_t *)0xE000EDFCU |= 1U << 24;
    *(volatile uint32_t *)0xE0001000U |= 1U;
    __asm__ volatile("mrs %0, primask\n cpsid i" : "=r"(mask)::"memory");
    before = *(volatile uint32_t *)0xE0001004U;
    /* SDK命令启动与忙等待位于.code_ram；屏蔽IRQ以避免同一PFlash分区取指。 */
    status = erase ? FLASH_DRV_EraseSector(&flash_config, address, BCM_SECTOR_SIZE)
                   : FLASH_DRV_Program(&flash_config, address, (uint32_t)length, data);
    after = *(volatile uint32_t *)0xE0001004U;
    g_ms += (after - before) / (SystemCoreClock / 1000U);
    LMEM->PCCCR |= LMEM_PCCCR_INVW0_MASK | LMEM_PCCCR_INVW1_MASK | LMEM_PCCCR_GO_MASK;
    __asm__ volatile("dsb\n isb\n msr primask, %0" ::"r"(mask) : "memory");
    return status == STATUS_SUCCESS;
}
static bool erase_sector(void *u, uint32_t address) {
    (void)u;
    return command(address, NULL, 0U, true);
}
static bool program(void *u, uint32_t address, const uint8_t *data, size_t length) {
    (void)u;
    return command(address, data, length, false);
}
boot_flash_t platform_flash(void) {
    boot_flash_t result = {NULL, read_memory, program, erase_sector};
    return result;
}
uint32_t platform_handoff(unsigned field) {
    volatile uint32_t *p = (volatile uint32_t *)BCM_HANDOFF;
    return field < 8U ? p[field] : 0U;
}
void platform_handoff_clear(void) {
    volatile uint32_t *p = (volatile uint32_t *)BCM_HANDOFF;
    unsigned i;
    for (i = 0; i < 8U; i++) {
        p[i] = 0U;
    }
}
void platform_reset(uint32_t command_code, uint32_t slot, uint32_t generation) {
    volatile uint32_t *p = (volatile uint32_t *)BCM_HANDOFF;
    p[0] = 0x42434D48U;
    p[1] = command_code;
    p[2] = slot;
    p[3] = generation;
    p[4] = p[0] ^ p[1] ^ p[2] ^ p[3] ^ 0xA55AA55AU;
    __asm__ volatile("dsb" ::: "memory");
    SystemSoftwareReset();
    for (;;) {
    }
}
__attribute__((naked, noreturn)) static void branch(uint32_t address __attribute__((unused))) {
    __asm__ volatile("ldr r1, [r0]\n ldr r2, [r0, #4]\n movs r3, #0\n msr control, r3\n msr msp, "
                     "r1\n msr psp, r1\n isb\n bx r2");
}
void platform_jump(uint32_t address, uint32_t slot, uint32_t generation, bool trial) {
    volatile uint32_t *p = (volatile uint32_t *)BCM_HANDOFF;
    platform_shutdown();
    __asm__ volatile("cpsid i" ::: "memory");
    p[0] = 0x42434D48U;
    p[1] = trial ? 3U : 0U;
    p[2] = slot;
    p[3] = generation;
    p[4] = p[0] ^ p[1] ^ p[2] ^ p[3] ^ 0xA55AA55AU;
    S32_SCB->VTOR = address;
    __asm__ volatile("dsb\n isb" ::: "memory");
    branch(address);
}
