#ifndef TEST_FLEXCAN_DRIVER_H
#define TEST_FLEXCAN_DRIVER_H
#include "can_pal1.h"
#define CAN_ESR1_FLTCONF_MASK 0x30U
#define CAN_ESR1_FLTCONF(x) (((uint32_t)(x) << 4) & CAN_ESR1_FLTCONF_MASK)
uint32_t FLEXCAN_DRV_GetErrorStatus(uint32_t instance);
#endif
