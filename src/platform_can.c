#include "app_config.h"
#include "can_pal1.h"
#include "flexcan_driver.h"
#include "pins_driver.h"
#include "platform.h"
#include <string.h>
static can_message_t rx[5], tx[2];
static bool armed[5];
static platform_frame_t queue[32];
static uint8_t head, tail, count;
static uint32_t retry_at;
static bool recovery_needed;
static const uint32_t ids[5] = {0x100U, 0x110U, 0x120U, 0x130U, BCM_DIAG_RX};
static const can_buff_config_t buffer = {false, false, 0U, CAN_MSG_ID_STD, false};
volatile uint32_t g_can_dropped, g_can_errors, g_can_recoveries;
bool bcm_can_init(void) {
    unsigned i;
    can_user_config_t config = can_pal1_Config0;
    config.mode = CAN_NORMAL_MODE;
    config.enableFD = false;
    config.payloadSize = CAN_PAYLOAD_SIZE_8;
    config.nominalBitrate.propSeg = 7U;
    config.nominalBitrate.phaseSeg1 = 4U;
    config.nominalBitrate.phaseSeg2 = 1U;
    config.nominalBitrate.preDivider = 0U;
    config.nominalBitrate.rJumpwidth = 1U;
    if (CAN_Init(&can_pal1_instance, &config) != STATUS_SUCCESS) {
        return false;
    }
    for (i = 0; i < 5U; i++) {
        if (CAN_ConfigRxBuff(&can_pal1_instance, i, &buffer, ids[i]) != STATUS_SUCCESS ||
            CAN_SetRxFilter(&can_pal1_instance, CAN_MSG_ID_STD, i, 0x7FFU) != STATUS_SUCCESS) {
            return false;
        }
        armed[i] = CAN_Receive(&can_pal1_instance, i, &rx[i]) == STATUS_SUCCESS;
        if (!armed[i]) {
            return false;
        }
    }
    for (i = 5U; i < 7U; i++) {
        if (CAN_ConfigTxBuff(&can_pal1_instance, i, &buffer) != STATUS_SUCCESS) {
            return false;
        }
    }
    return true;
}
bool platform_can_bus_off(void) {
    return recovery_needed || (FLEXCAN_DRV_GetErrorStatus(0U) & CAN_ESR1_FLTCONF(2U)) != 0U;
}
void platform_can_poll(uint32_t now) {
    unsigned i;
    if (platform_can_bus_off()) {
        recovery_needed = true;
        if (now - retry_at >= 1000U) {
            retry_at = now;
            (void)CAN_Deinit(&can_pal1_instance);
            memset(armed, 0, sizeof(armed));
            if (bcm_can_init()) {
                recovery_needed = false;
                head = tail = count = 0U;
                ++g_can_recoveries;
            } else {
                ++g_can_errors;
            }
        }
        return;
    }
    for (i = 0; i < 5U; i++) {
        status_t status = armed[i] ? CAN_GetTransferStatus(&can_pal1_instance, i) : STATUS_ERROR;
        if (status == STATUS_SUCCESS) {
            if (rx[i].id == ids[i] && rx[i].length <= 8U) {
                if (count < 32U) {
                    queue[head].id = rx[i].id;
                    queue[head].length = (uint8_t)rx[i].length;
                    memcpy(queue[head].data, rx[i].data, 8U);
                    head = (uint8_t)((head + 1U) % 32U);
                    ++count;
                } else {
                    ++g_can_dropped;
                }
            } else {
                ++g_can_errors;
            }
            armed[i] = false;
        } else if (status != STATUS_BUSY && armed[i]) {
            ++g_can_errors;
            armed[i] = false;
        }
        if (!armed[i]) {
            armed[i] = CAN_Receive(&can_pal1_instance, i, &rx[i]) == STATUS_SUCCESS;
        }
    }
}
bool platform_can_take(platform_frame_t *frame) {
    if (!count) {
        return false;
    }
    *frame = queue[tail];
    tail = (uint8_t)((tail + 1U) % 32U);
    --count;
    return true;
}
bool platform_can_tx_idle(bool diagnostic) {
    return CAN_GetTransferStatus(&can_pal1_instance, diagnostic ? 6U : 5U) != STATUS_BUSY;
}
bool platform_can_send(uint32_t id, const uint8_t data[8], bool diagnostic) {
    unsigned i = diagnostic ? 1U : 0U;
    if (!platform_can_tx_idle(diagnostic) || platform_can_bus_off()) {
        return false;
    }
    tx[i].cs = 0U;
    tx[i].id = id;
    tx[i].length = 8U;
    memcpy(tx[i].data, data, 8U);
    return CAN_Send(&can_pal1_instance, diagnostic ? 6U : 5U, &tx[i]) == STATUS_SUCCESS;
}
