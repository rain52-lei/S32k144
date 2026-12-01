#include "bcm_link.h"
#include <string.h>
static uint8_t crc8(const uint8_t *p) {
    uint8_t c = 255U;
    unsigned i, bit;
    for (i = 0U; i < 7U; ++i) {
        c ^= p[i];
        for (bit = 0U; bit < 8U; ++bit) {
            c = (uint8_t)((c & 128U) ? ((unsigned)c << 1) ^ 0x1DU : (unsigned)c << 1);
        }
    }
    return c ^ 255U;
}
void bcm_link_init(bcm_link_t *l, bcm_link_send_t send) {
    memset(l, 0, sizeof(*l));
    l->send = send;
    l->battery_dV = 120U;
    l->brightness = 70U;
    l->interval = 20U;
}
void bcm_link_lock(bcm_link_t *l, bool lock) {
    l->lock_action = lock ? 1U : 2U;
    ++l->lock_token;
}
void bcm_link_tick(bcm_link_t *l, uint32_t now) {
    unsigned i;
    const uint8_t payload[4][6] = {
        {l->ignition, l->speed, l->battery_dV, 0U, 0U, 0U},
        {l->turn, l->head, l->brightness, l->auto_light, 0U, 0U},
        {l->lock_action, l->window_direction, l->window_target, l->lock_token, 0U, 0U},
        {l->wiper, l->interval, 0U, 0U, 0U, 0U}};
    for (i = 0U; i < 4U; ++i) {
        if (l->send && now - l->sent_at[i] >= 100U) {
            uint8_t data[8];
            memcpy(data, payload[i], 6U);
            data[6] = l->counter[i];
            data[7] = crc8(data);
            if (l->send((uint16_t)(0x100U + i * 0x10U), data)) {
                ++l->counter[i];
                l->sent_at[i] = now;
            }
        }
    }
}
bool bcm_link_receive(bcm_link_t *l, uint16_t id, const uint8_t data[8], uint32_t now) {
    unsigned i;
    if (id == 0x200U) {
        i = 0U;
    } else if (id == 0x210U) {
        i = 1U;
    } else if (id == 0x220U) {
        i = 2U;
    } else if (id == 0x300U) {
        i = 3U;
    } else {
        return false;
    }
    if (crc8(data) != data[7]) {
        return false;
    }
    if (l->seen[i] && bcm_link_online(l, i, now)) {
        uint8_t delta = (uint8_t)(data[6] - l->status[i][6]);
        if (delta == 0U || delta >= 128U) {
            return false;
        }
    }
    memcpy(l->status[i], data, 8U);
    l->seen[i] = true;
    l->received_at[i] = now;
    return true;
}
bool bcm_link_online(const bcm_link_t *l, unsigned i, uint32_t now) {
    return i < 4U && l->seen[i] && now - l->received_at[i] < (i == 3U ? 2500U : 500U);
}
