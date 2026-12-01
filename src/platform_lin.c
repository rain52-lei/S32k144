#include "app_config.h"
#include "device_registers.h"
#include "lin_driver.h"
#include "platform.h"
#include "system_S32K144.h"
#include "timebase.h"
#include <string.h>
static lin_state_t master;
static lin_user_config_t master_config;
#if BCM_LOCAL_LIN_SLAVE
static lin_state_t slave;
static lin_user_config_t slave_config;
static uint8_t position, target, direction;
static uint32_t move_at, slave_cycle;
static uint32_t slave_command_at;
static volatile uint32_t slave_activity_at;
#endif
static uint8_t command[8], response[8], slave_command[8], slave_response[8];
static volatile bool response_ready, command_ready;
static bool started;
static uint8_t phase, sequence;
static uint32_t schedule_at, master_cycle;
static uint32_t cycles(void) {
    return *(volatile uint32_t *)0xE0001004U;
}
static uint32_t interval(uint32_t *previous, uint32_t *ns) {
    uint32_t current = cycles(), delta = current - *previous;
    *previous = current;
    *ns = (uint32_t)((uint64_t)delta * 1000000000ULL / SystemCoreClock);
    return 0U;
}
static uint32_t master_time(uint32_t *ns) {
    return interval(&master_cycle, ns);
}
#if BCM_LOCAL_LIN_SLAVE
static uint32_t slave_time(uint32_t *ns) {
    return interval(&slave_cycle, ns);
}
#endif
static void callback(uint32_t instance, void *driver_state) {
    lin_state_t *state = driver_state;
#if BCM_LOCAL_LIN_SLAVE
    if (instance == 0U) {
        slave_activity_at = timebase_ms();
    }
#endif
    if (state->timeoutCounterFlag) {
        LIN_DRV_GotoIdleState(instance);
        return;
    }
    switch (state->currentEventId) {
    case LIN_PID_OK:
        LIN_DRV_SetTimeoutCounter(instance, 30U);
        if (state->currentId == 0x10U) {
            if (instance == 2U) {
                (void)LIN_DRV_SendFrameData(instance, command, 8U);
            } else {
                (void)LIN_DRV_ReceiveFrameData(instance, slave_command, 8U);
            }
        } else if (state->currentId == 0x11U) {
            if (instance == 2U) {
                (void)LIN_DRV_ReceiveFrameData(instance, response, 8U);
            } else {
                (void)LIN_DRV_SendFrameData(instance, slave_response, 8U);
            }
        }
        break;
    case LIN_RX_COMPLETED:
        if (instance == 2U) {
            response_ready = true;
        } else {
            command_ready = true;
        }
        LIN_DRV_GotoIdleState(instance);
        break;
    case LIN_TX_COMPLETED:
        LIN_DRV_GotoIdleState(instance);
        break;
    case LIN_RECV_BREAK_FIELD_OK:
        LIN_DRV_SetTimeoutCounter(instance, 30U);
        break;
    case LIN_PID_ERROR:
    case LIN_CHECKSUM_ERROR:
    case LIN_READBACK_ERROR:
    case LIN_FRAME_ERROR:
    case LIN_SYNC_ERROR:
        LIN_DRV_GotoIdleState(instance);
        break;
    default:
        break;
    }
}
void platform_lin_init(void) {
    /* LIN1=LPUART2 PTD6/7；LIN2=LPUART0 PTB0/1；USB调试独占LPUART1。 */
    PORTD->PCR[6] = PORT_PCR_MUX(2U);
    PORTD->PCR[7] = PORT_PCR_MUX(2U);
    PORTB->PCR[0] = PORT_PCR_MUX(2U);
    PORTB->PCR[1] = PORT_PCR_MUX(2U);
    *(volatile uint32_t *)0xE000EDFCU |= 1U << 24;
    *(volatile uint32_t *)0xE0001000U |= 1U;
    LIN_DRV_GetDefaultConfig(true, &master_config);
    master_config.baudRate = 9600U;
    master_config.timerGetTimeIntervalCallback = master_time;
    master_config.classicPID = NULL;
    master_config.numOfClassicPID = 0U;
    started = LIN_DRV_Init(2U, &master_config, &master) == STATUS_SUCCESS;
    if (started) {
        (void)LIN_DRV_InstallCallback(2U, callback);
    }
#if BCM_LOCAL_LIN_SLAVE
    LIN_DRV_GetDefaultConfig(false, &slave_config);
    slave_config.baudRate = 9600U;
    slave_config.autobaudEnable = false;
    slave_config.timerGetTimeIntervalCallback = slave_time;
    slave_config.classicPID = NULL;
    slave_config.numOfClassicPID = 0U;
    if (LIN_DRV_Init(0U, &slave_config, &slave) != STATUS_SUCCESS) {
        started = false;
    } else {
        (void)LIN_DRV_InstallCallback(0U, callback);
    }
#endif
    master_cycle = cycles();
#if BCM_LOCAL_LIN_SLAVE
    slave_cycle = master_cycle;
#endif
}
void platform_lin_timeout(void) {
    if (started) {
        LIN_DRV_TimeoutService(2U);
#if BCM_LOCAL_LIN_SLAVE
        LIN_DRV_TimeoutService(0U);
#endif
    }
}
void platform_lin_tick(bcm_t *b, uint32_t now) {
    uint8_t local[8];
    uint32_t mask;
    if (!started) {
        return;
    }
    /* SDK超时服务只覆盖数据阶段；额外释放未完成的帧头。 */
    if (LIN_DRV_GetCurrentNodeState(2U) != LIN_NODE_STATE_IDLE && now - schedule_at >= 35U) {
        LIN_DRV_GotoIdleState(2U);
    }
    if (response_ready) {
        __asm__ volatile("mrs %0, primask\n cpsid i" : "=r"(mask)::"memory");
        memcpy(local, response, 8U);
        response_ready = false;
        __asm__ volatile("msr primask, %0" ::"r"(mask) : "memory");
        if (bcm_crc8(local, 7U) == local[7] && local[0] <= 100U) {
            bcm_lin_feedback(b, local[0], local[1] != 0U, (local[2] & 1U) != 0U, now);
        }
    }
#if BCM_LOCAL_LIN_SLAVE
    if (LIN_DRV_GetCurrentNodeState(0U) != LIN_NODE_STATE_IDLE && now - slave_activity_at >= 35U) {
        LIN_DRV_GotoIdleState(0U);
    }
    if (command_ready) {
        __asm__ volatile("mrs %0, primask\n cpsid i" : "=r"(mask)::"memory");
        memcpy(local, slave_command, 8U);
        command_ready = false;
        __asm__ volatile("msr primask, %0" ::"r"(mask) : "memory");
        if (bcm_crc8(local, 7U) == local[7] && local[0] <= 2U && local[1] <= 100U) {
            direction = local[0];
            target = local[1];
            slave_command_at = now;
        }
    }
    if (now - move_at >= 20U) {
        move_at = now;
        if (now - slave_command_at >= 100U) {
            direction = BCM_STOP;
        }
        if (direction == BCM_UP && position < target) {
            ++position;
        }
        if (direction == BCM_DOWN && position > target) {
            --position;
        }
        /* 本机第二路LIN仅模拟车窗机械位置，不伪装成真实电机反馈。 */
        if (LIN_DRV_GetCurrentNodeState(0U) == LIN_NODE_STATE_IDLE) {
            memset(slave_response, 0, 8U);
            slave_response[0] = position;
            slave_response[1] = direction;
            slave_response[2] = 1U;
            slave_response[6] = sequence;
            slave_response[7] = bcm_crc8(slave_response, 7U);
        }
    }
#endif
    if (now - schedule_at >= 20U && LIN_DRV_GetCurrentNodeState(2U) == LIN_NODE_STATE_IDLE) {
        schedule_at = now;
        if (phase == 0U) {
            memset(command, 0, 8U);
            command[0] = b->output.up ? BCM_UP : b->output.down ? BCM_DOWN : BCM_STOP;
            command[1] = b->request.window_target;
            command[6] = sequence++;
            command[7] = bcm_crc8(command, 7U);
        }
        if (LIN_DRV_MasterSendHeader(2U, phase == 0U ? 0x10U : 0x11U) == STATUS_SUCCESS) {
            phase ^= 1U;
        }
    }
}
