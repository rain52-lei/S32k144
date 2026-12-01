#include "device_registers.h"
#include "app_config.h"
#include "lpi2c_driver.h"
#include "platform.h"
#include <string.h>
static lpi2c_master_state_t state;
static uint8_t record[128], selected;
static uint32_t generation, revision, at;
static unsigned step;
static bool available;
static void encode_address(uint16_t address, uint8_t *bytes) {
#if BCM_EEPROM_ADDRESS_BYTES == 2U
    bytes[0] = (uint8_t)(address >> 8);
    bytes[1] = (uint8_t)address;
#else
    bytes[0] = (uint8_t)address;
#endif
}
static bool read_eeprom(uint16_t address, uint8_t *data, unsigned length) {
    uint8_t bytes[BCM_EEPROM_ADDRESS_BYTES];
    encode_address(address, bytes);
    if (LPI2C_DRV_MasterSendDataBlocking(0U, bytes, sizeof(bytes), false, 5U) != STATUS_SUCCESS) {
        return false;
    }
    return LPI2C_DRV_MasterReceiveDataBlocking(0U, data, length, true, 20U) == STATUS_SUCCESS;
}
static bool write_eeprom(uint16_t address, const uint8_t *data, unsigned length) {
    uint8_t bytes[BCM_EEPROM_ADDRESS_BYTES + 8U];
    if (length > 8U) {
        return false;
    }
    encode_address(address, bytes);
    memcpy(bytes + BCM_EEPROM_ADDRESS_BYTES, data, length);
    return LPI2C_DRV_MasterSendDataBlocking(0U, bytes, length + BCM_EEPROM_ADDRESS_BYTES, true,
                                           5U) == STATUS_SUCCESS;
}
void platform_nv_init(bcm_t *b) {
    lpi2c_master_user_config_t config;
    uint8_t a[128], c[128];
    bcm_t first = *b, second = *b;
    uint32_t ga = 0U, gb = 0U;
    bool va, vb;
    step = 0U;
    at = 0U;
    PORTA->PCR[2] = PORT_PCR_MUX(3U) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK;
    PORTA->PCR[3] = PORT_PCR_MUX(3U) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK;
    PCC->PCCn[PCC_LPI2C0_INDEX] = PCC_PCCn_PCS(3U) | PCC_PCCn_CGC_MASK;
    LPI2C_DRV_MasterGetDefaultConfig(&config);
    config.slaveAddress = 0x50U;
    config.baudRate = 100000U;
    config.transferType = LPI2C_USING_INTERRUPTS;
    available = LPI2C_DRV_MasterInit(0U, &config, &state) == STATUS_SUCCESS;
    if (!available) {
        b->nvm_fault = true;
        return;
    }
    if (!read_eeprom(0U, a, 128U) || !read_eeprom(128U, c, 128U)) {
        available = false;
        b->nvm_fault = true;
        return;
    }
    va = bcm_nv_decode(&first, a, &ga);
    vb = bcm_nv_decode(&second, c, &gb);
    if (vb && (!va || (int32_t)(gb - ga) > 0)) {
        *b = second;
        generation = gb;
        selected = 1U;
    } else if (va) {
        *b = first;
        generation = ga;
        selected = 0U;
    } else {
        generation = 0U;
        selected = 1U;
        b->dirty = true;
    }
}
bool platform_nv_idle(void) {
    return step == 0U;
}
void platform_nv_poll(bcm_t *b, uint32_t now) {
    uint8_t zero = 0U, commit = 0xA5U, verify[16];
    unsigned page;
    uint8_t base = (uint8_t)((selected ^ 1U) * 128U);
    if (!available) {
        return;
    }
    if (step == 0U) {
        if (!b->dirty || now - at < 1000U) {
            return;
        }
        revision = b->nvm_revision;
        bcm_nv_encode(b, generation + 1U, record);
        record[127] = 0U;
        if (!write_eeprom((uint8_t)(base + 127U), &zero, 1U)) {
            b->nvm_fault = true;
            at = now;
            return;
        }
        step = 1U;
        at = now;
        return;
    }
    if (now - at < 6U) {
        return;
    }
    at = now;
    if (step <= 16U) {
        page = step - 1U;
        if (!write_eeprom((uint8_t)(base + page * 8U), record + page * 8U, 8U)) {
            step = 0U;
            b->nvm_fault = true;
            return;
        }
        ++step;
        return;
    }
    if (step == 17U) {
        if (!write_eeprom((uint8_t)(base + 127U), &commit, 1U)) {
            step = 0U;
            b->nvm_fault = true;
            return;
        }
        ++step;
        return;
    }
    record[127] = commit;
    /* 运行期分16字节回读，避免100k I2C一次读128字节阻塞CAN轮询约12ms。 */
    page = (step - 18U) * 16U;
    if (!read_eeprom((uint8_t)(base + page), verify, sizeof(verify)) ||
        memcmp(verify, record + page, sizeof(verify))) {
        step = 0U;
        b->nvm_fault = true;
        return;
    }
    if (++step < 26U) {
        return;
    }
    ++generation;
    selected ^= 1U;
    step = 0U;
    b->nvm_loaded = true;
    b->nvm_fault = false;
    if (revision == b->nvm_revision) {
        b->dirty = false;
    }
}
