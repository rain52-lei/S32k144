#ifndef TEST_CAN_PAL1_H
#define TEST_CAN_PAL1_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { STATUS_SUCCESS, STATUS_ERROR, STATUS_BUSY } status_t;
typedef struct {
    uint32_t type, index;
} can_instance_t;
typedef struct {
    uint32_t propSeg, phaseSeg1, phaseSeg2, preDivider, rJumpwidth;
} can_time_segment_t;
typedef struct {
    bool enableFD, enableBRS;
    uint8_t fdPadding;
    unsigned idType;
    bool isRemote;
} can_buff_config_t;
typedef struct {
    uint32_t cs, id;
    uint8_t data[64], length;
} can_message_t;
typedef struct {
    uint32_t maxBuffNum, mode, peClkSrc;
    bool enableFD;
    unsigned payloadSize;
    can_time_segment_t nominalBitrate, dataBitrate;
    void *extension;
} can_user_config_t;
#define CAN_NORMAL_MODE 0U
#define CAN_PAYLOAD_SIZE_8 0U
#define CAN_MSG_ID_STD 0U
extern const can_instance_t can_pal1_instance;
extern const can_user_config_t can_pal1_Config0;
status_t CAN_Init(const can_instance_t *, const can_user_config_t *);
status_t CAN_Deinit(const can_instance_t *);
status_t CAN_ConfigRxBuff(const can_instance_t *, uint32_t, const can_buff_config_t *, uint32_t);
status_t CAN_SetRxFilter(const can_instance_t *, unsigned, uint32_t, uint32_t);
status_t CAN_Receive(const can_instance_t *, uint32_t, can_message_t *);
status_t CAN_ConfigTxBuff(const can_instance_t *, uint32_t, const can_buff_config_t *);
status_t CAN_GetTransferStatus(const can_instance_t *, uint32_t);
status_t CAN_Send(const can_instance_t *, uint32_t, const can_message_t *);
#endif
