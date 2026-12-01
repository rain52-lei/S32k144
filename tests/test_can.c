#include "app_config.h"
#include "can_pal1.h"
#include "flexcan_driver.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>
const can_instance_t can_pal1_instance = {0U, 0U};
const can_user_config_t can_pal1_Config0 = {0};
static can_message_t *buffers[5];
static status_t statuses[7];
static uint32_t error_status, init_count, sent_count;
static bool fail_init, fail_receive;
static unsigned checks, failures;
extern bool bcm_can_init(void);
#define EXPECT(c, m)                                                                               \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(c)) {                                                                                \
            ++failures;                                                                            \
            printf("FAIL: %s\n", m);                                                               \
        }                                                                                          \
    } while (0)
uint32_t FLEXCAN_DRV_GetErrorStatus(uint32_t instance) {
    (void)instance;
    return error_status;
}
status_t CAN_Init(const can_instance_t *instance, const can_user_config_t *config) {
    (void)instance;
    ++init_count;
    EXPECT(config->mode == CAN_NORMAL_MODE && !config->enableFD, "Classic CAN normal mode");
    EXPECT(config->nominalBitrate.propSeg == 7U && config->nominalBitrate.phaseSeg1 == 4U &&
               config->nominalBitrate.phaseSeg2 == 1U && config->nominalBitrate.preDivider == 0U,
           "500k timing at 8MHz");
    if (fail_init) {
        error_status = 0U;
        return STATUS_ERROR;
    }
    error_status = 0U;
    memset(statuses, 0, sizeof(statuses));
    return STATUS_SUCCESS;
}
status_t CAN_Deinit(const can_instance_t *instance) {
    (void)instance;
    return STATUS_SUCCESS;
}
status_t CAN_ConfigRxBuff(const can_instance_t *instance, uint32_t index,
                          const can_buff_config_t *config, uint32_t id) {
    static const uint32_t expected[] = {0x100U, 0x110U, 0x120U, 0x130U, 0x7E0U};
    (void)instance;
    EXPECT(index < 5U && id == expected[index] && !config->isRemote && !config->enableFD &&
               config->idType == CAN_MSG_ID_STD,
           "RX mailbox IDs and format");
    return STATUS_SUCCESS;
}
status_t CAN_SetRxFilter(const can_instance_t *instance, unsigned type, uint32_t index,
                         uint32_t mask) {
    (void)instance;
    (void)type;
    (void)index;
    EXPECT(mask == 0x7FFU, "exact standard-ID filtering");
    return STATUS_SUCCESS;
}
status_t CAN_Receive(const can_instance_t *instance, uint32_t index, can_message_t *message) {
    (void)instance;
    if (fail_receive) {
        return STATUS_ERROR;
    }
    buffers[index] = message;
    statuses[index] = STATUS_BUSY;
    return STATUS_SUCCESS;
}
status_t CAN_ConfigTxBuff(const can_instance_t *instance, uint32_t index,
                          const can_buff_config_t *config) {
    (void)instance;
    (void)config;
    EXPECT(index == 5U || index == 6U, "separate TX mailboxes");
    return STATUS_SUCCESS;
}
status_t CAN_GetTransferStatus(const can_instance_t *instance, uint32_t index) {
    (void)instance;
    return statuses[index];
}
status_t CAN_Send(const can_instance_t *instance, uint32_t index, const can_message_t *message) {
    (void)instance;
    EXPECT(message->length == 8U, "Classic CAN DLC8 transmit");
    statuses[index] = STATUS_BUSY;
    ++sent_count;
    return STATUS_SUCCESS;
}
static void inject(unsigned index, unsigned value) {
    static const uint32_t ids[] = {0x100U, 0x110U, 0x120U, 0x130U, BCM_DIAG_RX};
    buffers[index]->id = ids[index];
    buffers[index]->length = 8U;
    memset(buffers[index]->data, (int)value, 8U);
    statuses[index] = STATUS_SUCCESS;
}
int main(void) {
    platform_frame_t frame;
    uint8_t data[8] = {0U};
    unsigned i, received = 0U;
    uint32_t before;
    EXPECT(bcm_can_init(), "initial CAN initialization");
    error_status = CAN_ESR1_FLTCONF(0U);
    EXPECT(!platform_can_bus_off(), "error active is not bus off");
    error_status = CAN_ESR1_FLTCONF(1U);
    EXPECT(!platform_can_bus_off(), "error passive is not bus off");
    error_status = CAN_ESR1_FLTCONF(2U);
    EXPECT(platform_can_bus_off(), "FLTCONF 10 is bus off");
    error_status = CAN_ESR1_FLTCONF(3U);
    EXPECT(platform_can_bus_off(), "FLTCONF 11 is also bus off per SDK 1x encoding");
    error_status = 0U;
    inject(1U, 42U);
    platform_can_poll(10U);
    EXPECT(platform_can_take(&frame) && frame.id == 0x110U && frame.data[0] == 42U,
           "RX data queued");
    EXPECT(!platform_can_take(&frame), "RX queue consumed exactly once");
    EXPECT(platform_can_send(0x200U, data, false), "application TX");
    EXPECT(!platform_can_send(0x210U, data, false), "busy TX mailbox must retain old message");
    EXPECT(platform_can_send(BCM_DIAG_TX, data, true),
           "diagnostic TX independent of application busy");
    EXPECT(sent_count == 2U, "busy TX does not submit a new message");
    for (i = 0U; i < 35U; ++i) {
        inject(0U, i);
        platform_can_poll(20U + i);
    }
    while (platform_can_take(&frame)) {
        ++received;
    }
    EXPECT(received == 32U && g_can_dropped == 3U, "bounded RX queue and overflow count");
    before = init_count;
    error_status = CAN_ESR1_FLTCONF(2U);
    fail_init = true;
    platform_can_poll(1000U);
    EXPECT(init_count == before + 1U && platform_can_bus_off(),
           "failed bus-off recovery remains pending");
    fail_init = false;
    platform_can_poll(1500U);
    EXPECT(init_count == before + 1U, "recovery backoff avoids busy reset loop");
    platform_can_poll(2000U);
    EXPECT(init_count == before + 2U && !platform_can_bus_off() && g_can_recoveries == 1U,
           "successful recovery resumes normal state");
    fail_receive = true;
    EXPECT(!bcm_can_init(), "CAN initialization must fail if receive mailboxes cannot be armed");
    printf("CAN platform checks: %u checked, %u failed\n", checks, failures);
    return failures ? 1 : 0;
}
