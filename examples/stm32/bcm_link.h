#ifndef STM32_BCM_LINK_H
#define STM32_BCM_LINK_H
#include <stdbool.h>
#include <stdint.h>
/* 由STM32工程实现：成功加入CAN发送邮箱返回true，不在此处等待总线发送完成。 */
typedef bool (*bcm_link_send_t)(uint16_t id, const uint8_t data[8]);
typedef struct {
    uint8_t ignition, speed, battery_dV, turn, head, brightness, auto_light;
    uint8_t lock_action, lock_token, window_direction, window_target, wiper, interval;
    uint8_t counter[4], status[4][8];
    uint32_t sent_at[4], received_at[4];
    bool seen[4];
    bcm_link_send_t send;
} bcm_link_t;
void bcm_link_init(bcm_link_t *link, bcm_link_send_t send);
void bcm_link_tick(bcm_link_t *link, uint32_t now);
bool bcm_link_receive(bcm_link_t *link, uint16_t id, const uint8_t data[8], uint32_t now);
bool bcm_link_online(const bcm_link_t *link, unsigned channel, uint32_t now);
void bcm_link_lock(bcm_link_t *link, bool lock);
#endif
