#include "device_registers.h"
#include "lpi2c_driver.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
test_port_t test_port;
test_pcc_t test_pcc;
#ifndef TEST_EEPROM_ADDRESS_BYTES
#define TEST_EEPROM_ADDRESS_BYTES 2U
#endif
static uint8_t eeprom[8192];
static uint16_t pointer;
static int byte_budget = -1;
static unsigned runtime_read_max;
void LPI2C_DRV_MasterGetDefaultConfig(lpi2c_master_user_config_t *config) {
    memset(config, 0, sizeof(*config));
}
status_t LPI2C_DRV_MasterInit(uint32_t instance, const lpi2c_master_user_config_t *config,
                              lpi2c_master_state_t *state) {
    (void)state;
    assert(instance == 0U && config->slaveAddress == 0x50U && config->baudRate == 100000U);
    return STATUS_SUCCESS;
}
status_t LPI2C_DRV_MasterSendDataBlocking(uint32_t instance, const uint8_t *data, uint32_t length,
                                          bool stop, uint32_t timeout) {
    uint32_t i;
    (void)instance;
    (void)timeout;
    assert(length >= TEST_EEPROM_ADDRESS_BYTES);
    pointer = TEST_EEPROM_ADDRESS_BYTES == 2U ? (uint16_t)((uint16_t)data[0] << 8 | data[1])
                                            : data[0];
    if (!stop) {
        assert(length == TEST_EEPROM_ADDRESS_BYTES);
        return STATUS_SUCCESS;
    }
    assert(length > TEST_EEPROM_ADDRESS_BYTES && length <= TEST_EEPROM_ADDRESS_BYTES + 8U);
    assert((pointer & 7U) + length - TEST_EEPROM_ADDRESS_BYTES <= 8U);
    for (i = TEST_EEPROM_ADDRESS_BYTES; i < length; ++i) {
        if (byte_budget == 0) {
            return STATUS_ERROR;
        }
        if (byte_budget > 0) {
            --byte_budget;
        }
        eeprom[pointer++] = data[i];
    }
    return STATUS_SUCCESS;
}
status_t LPI2C_DRV_MasterReceiveDataBlocking(uint32_t instance, uint8_t *data, uint32_t length,
                                             bool stop, uint32_t timeout) {
    (void)instance;
    (void)stop;
    (void)timeout;
    assert((uint32_t)pointer + length <= sizeof(eeprom));
    if (length > runtime_read_max) {
        runtime_read_max = length;
    }
    memcpy(data, eeprom + pointer, length);
    return STATUS_SUCCESS;
}
int main(void) {
    bcm_t b, reboot;
    uint8_t old[128];
    unsigned cut, cases = 0U;
    uint32_t now;
    bcm_init(&b, 0U);
    bcm_nv_encode(&b, 5U, old);
    for (cut = 0U; cut <= 130U; ++cut) {
        memset(eeprom, 0xFF, sizeof(eeprom));
        memcpy(eeprom, old, sizeof(old));
        byte_budget = -1;
        bcm_init(&b, 0U);
        platform_nv_init(&b);
        b.default_brightness = 40U;
        b.dirty = true;
        ++b.nvm_revision;
        byte_budget = (int)cut;
        runtime_read_max = 0U;
        for (now = 1000U; now < 1400U; now += 6U) {
            platform_nv_poll(&b, now);
            if (b.nvm_fault || !b.dirty) {
                break;
            }
        }
        assert(memcmp(old, eeprom, sizeof(old)) == 0);
        assert(runtime_read_max <= 16U);
        byte_budget = -1;
        bcm_init(&reboot, 0U);
        platform_nv_init(&reboot);
        assert(reboot.nvm_loaded && !reboot.nvm_fault);
        assert(reboot.default_brightness == (cut == 130U ? 40U : 70U));
        ++cases;
    }
    printf("EEPROM %u-bit address: %u byte-cut/reboot cases passed\n",
           TEST_EEPROM_ADDRESS_BYTES * 8U, cases);
    return 0;
}
