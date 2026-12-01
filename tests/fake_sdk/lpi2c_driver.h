#ifndef TEST_LPI2C_DRIVER_H
#define TEST_LPI2C_DRIVER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { STATUS_SUCCESS, STATUS_ERROR } status_t;
typedef struct {
    unsigned unused;
} lpi2c_master_state_t;
typedef struct {
    unsigned slaveAddress, baudRate, transferType;
} lpi2c_master_user_config_t;
#define LPI2C_USING_INTERRUPTS 0U
void LPI2C_DRV_MasterGetDefaultConfig(lpi2c_master_user_config_t *config);
status_t LPI2C_DRV_MasterInit(uint32_t instance, const lpi2c_master_user_config_t *config,
                              lpi2c_master_state_t *state);
status_t LPI2C_DRV_MasterSendDataBlocking(uint32_t instance, const uint8_t *data, uint32_t length,
                                          bool stop, uint32_t timeout);
status_t LPI2C_DRV_MasterReceiveDataBlocking(uint32_t instance, uint8_t *data, uint32_t length,
                                             bool stop, uint32_t timeout);
#endif
