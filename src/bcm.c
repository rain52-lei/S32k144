#include "bcm.h"
#include "app_config.h"
#include <string.h>
static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
uint8_t bcm_crc8(const uint8_t *p, size_t n) {
    uint8_t c = 0xFFU;
    unsigned k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++) {
            c = (uint8_t)((c & 0x80U) ? ((uint32_t)c << 1) ^ 0x1DU : ((uint32_t)c << 1));
        }
    }
    return c ^ 0xFFU;
}
uint32_t bcm_crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFU;
    unsigned k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++) {
            c = (c >> 1) ^ ((0U - (c & 1U)) & 0xEDB88320U);
        }
    }
    return c ^ 0xFFFFFFFFU;
}
void bcm_init(bcm_t *b, uint32_t now) {
    memset(b, 0, sizeof(*b));
    b->now = b->last_tick = b->blink_at = b->lin_at = now;
    b->request.brightness = 70U;
    b->request.interval = 20U;
    b->default_brightness = 70U;
    b->default_interval = 20U;
    b->request.battery = 120U;
    b->request.ignition = true;
    b->last_lock_token = 0xFFU;
}
bool bcm_trial_ready(const bcm_t *b, uint32_t completed_jobs) {
    /* 首次空白EEPROM必须完成提交和回读，不能在故障尚未暴露时提前确认升级。 */
    return completed_jobs >= 30U && !b->scheduler_fault && !b->output_fault && !b->nvm_fault &&
           b->nvm_loaded && !b->dirty;
}
void bcm_fault(bcm_t *b, unsigned i, bool active) {
    bcm_dtc_t *d;
    if (i >= BCM_DTC_COUNT) {
        return;
    }
    d = &b->dtc[i];
    if (d->active == active) {
        return;
    }
    d->active = active;
    b->dirty = true;
    ++b->nvm_revision;
    if (active) {
        if (!d->stored) {
            d->first_ms = b->now;
            d->snapshot =
                ((uint32_t)b->request.speed << 24) | ((uint32_t)b->request.battery << 16) |
                ((uint32_t)b->output.window_position << 8) | (b->request.ignition ? 1U : 0U) |
                (b->output.lin_online ? 2U : 0U) | (b->scheduler_fault ? 4U : 0U) |
                (b->bus_off ? 8U : 0U) | (b->output_fault ? 16U : 0U);
        }
        d->stored = true;
        if (d->hits < UINT16_MAX) {
            ++d->hits;
        }
    }
}
bool bcm_receive(bcm_t *b, uint32_t id, const uint8_t *p, size_t n, uint32_t now) {
    unsigned i;
    uint8_t delta;
    bool valid = false;
    if (id == 0x100U) {
        i = 0;
    } else if (id == 0x110U) {
        i = 1;
    } else if (id == 0x120U) {
        i = 2;
    } else if (id == 0x130U) {
        i = 3;
    } else {
        return false;
    }
    if (p == NULL || n != 8U || bcm_crc8(p, 7U) != p[7]) {
        ++b->rejected;
        return false;
    }
    if (i == 0) {
        valid = p[0] <= 1U && p[1] <= 250U && p[2] >= 60U && p[2] <= 180U && p[3] == 0U &&
                p[4] == 0U && p[5] == 0U;
    }
    if (i == 1) {
        valid = p[0] <= 3U && p[1] <= 3U && p[2] <= 100U && p[3] <= 1U && p[4] == 0U && p[5] == 0U;
    }
    if (i == 2) {
        valid = p[0] <= 2U && p[1] <= 2U && p[2] <= 100U && p[4] == 0U && p[5] == 0U;
    }
    if (i == 3) {
        valid = p[0] <= 3U && p[1] >= 5U && p[1] <= 100U && p[2] == 0U && p[3] == 0U &&
                p[4] == 0U && p[5] == 0U;
    }
    if (!valid) {
        ++b->rejected;
        return false;
    }
    if (b->channel[i].seen && now - b->channel[i].last_ms < BCM_CAN_TIMEOUT_MS) {
        delta = (uint8_t)(p[6] - b->channel[i].counter);
        if (delta == 0U || delta >= 128U) {
            ++b->rejected;
            return false;
        }
        b->missed += (uint32_t)delta - 1U;
    }
    b->channel[i].seen = true;
    b->channel[i].counter = p[6];
    b->channel[i].last_ms = now;
    ++b->accepted;
    if (i == 0) {
        b->request.ignition = p[0] != 0U;
        b->request.speed = p[1];
        b->request.battery = p[2];
    }
    if (i == 1) {
        b->request.turn = p[0];
        b->request.head = p[1];
        b->request.brightness = p[2];
        b->request.auto_light = p[3];
    }
    if (i == 2) {
        b->request.lock_action = p[0];
        b->request.window = p[1];
        b->request.window_target = p[2];
        b->request.lock_token = p[3];
    }
    if (i == 3) {
        b->request.wiper = p[0];
        b->request.interval = p[1];
    }
    return true;
}
void bcm_key(bcm_t *b, unsigned key) {
    if (key == 1U) {
        b->request.turn = b->request.turn == BCM_LEFT ? 0U : BCM_LEFT;
    }
    if (key == 2U) {
        b->request.turn = b->request.turn == BCM_RIGHT ? 0U : BCM_RIGHT;
    }
    if (key == 3U) {
        b->local_hazard = !b->local_hazard;
    }
    if (key == 4U) {
        b->request.head ^= 1U;
    }
    if (key == 5U) {
        b->request.lock_action = b->output.locked ? 2U : 1U;
        ++b->request.lock_token;
    }
}
void bcm_lin_feedback(bcm_t *b, uint8_t position, bool moving, bool simulated, uint32_t now) {
    (void)moving;
    if (position > 100U) {
        return;
    }
    b->lin_at = now;
    b->lin_seen = true;
    b->output.window_position = position;
    b->output.feedback_simulated = simulated;
}
void bcm_tick(bcm_t *b, uint32_t now, uint16_t ambient, bool valid) {
    bool expired[4];
    bool hazard;
    uint32_t elapsed = now - b->last_tick;
    unsigned i;
    uint8_t turn, head, window, wiper;
    b->now = now;
    b->last_tick = now;
    b->ambient_raw = ambient;
    if (elapsed >= 50U) {
        b->scheduler_fault = true;
    }
    for (i = 0; i < 4U; i++) {
        expired[i] = b->channel[i].seen && now - b->channel[i].last_ms >= BCM_CAN_TIMEOUT_MS;
        bcm_fault(b, i, expired[i]);
    }
    if (valid && ambient >= 32U && ambient <= 4063U) {
        b->bad_adc = 0U;
    } else if (b->bad_adc < 3U) {
        ++b->bad_adc;
    }
    bcm_fault(b, 4U, b->bad_adc >= 3U);
    b->output.lin_online = b->lin_seen && now - b->lin_at < BCM_LIN_TIMEOUT_MS;
    bcm_fault(b, 5U,
              (now - b->lin_at >= BCM_LIN_TIMEOUT_MS && !b->output.lin_online) ||
                  b->window_stalled);
    bcm_fault(b, 6U, b->bus_off || b->scheduler_fault || b->output_fault);
    bcm_fault(b, 7U, b->nvm_fault);
    turn = expired[1] ? 0U : b->request.turn;
    head = expired[1] ? 0U : b->request.head;
    window = (expired[0] || expired[2] || !b->request.ignition || !b->output.lin_online)
                 ? 0U
                 : b->request.window;
    wiper = (expired[0] || expired[3] || !b->request.ignition) ? 0U : b->request.wiper;
    hazard = b->local_hazard || turn == BCM_HAZARD;
    if (now - b->blink_at >= 500U) {
        uint32_t periods = (now - b->blink_at) / 500U;
        b->blink_at += periods * 500U;
        if (periods & 1U) {
            b->blink = !b->blink;
        }
    }
    b->output.left = (hazard || turn == BCM_LEFT) && b->blink;
    b->output.right = (hazard || turn == BCM_RIGHT) && b->blink;
    b->output.low = (head & 1U) != 0U;
    b->output.high = (head & 2U) != 0U && b->output.low && b->request.ignition && !expired[0];
    b->output.brightness =
        b->request.auto_light
            ? (uint8_t)(20U + (uint32_t)(4095U - (ambient > 4095U ? 4095U : ambient)) * 80U / 4095U)
            : b->request.brightness;
    if (b->bad_adc >= 3U && b->request.auto_light) {
        b->output.brightness = 100U;
    }
    if (b->request.lock_action != 0U &&
        (!b->lock_seen || b->request.lock_token != b->last_lock_token) && !expired[2]) {
        b->lock_seen = true;
        b->last_lock_token = b->request.lock_token;
        b->lock_at = now;
        b->output.lock = b->request.lock_action == 1U;
        b->output.unlock = !b->output.lock;
    }
    if (now - b->lock_at >= 250U && (b->output.lock || b->output.unlock)) {
        b->output.locked = b->output.lock;
        b->output.lock = b->output.unlock = false;
    }
    b->output.up = window == BCM_UP && b->output.window_position < b->request.window_target;
    b->output.down = window == BCM_DOWN && b->output.window_position > b->request.window_target;
    {
        uint8_t direction = b->output.up ? BCM_UP : b->output.down ? BCM_DOWN : BCM_STOP;
        if (direction == BCM_STOP) {
            b->window_stalled = false;
            b->motion_at = now;
        } else if (direction != b->motion_direction ||
                   b->motion_position != b->output.window_position) {
            b->motion_at = now;
        } else if (now - b->motion_at >= 500U) {
            b->window_stalled = true;
        }
        b->motion_position = b->output.window_position;
        b->motion_direction = direction;
        if (b->window_stalled) {
            b->output.up = b->output.down = false;
        }
    }
    b->output.wiper_low = wiper == 2U;
    b->output.wiper_high = wiper == 3U;
    if (wiper == 1U) {
        b->output.wiper_low = (now - b->wiper_at) % (100U * b->request.interval) < 400U;
    }
    if (wiper == 0U) {
        b->wiper_at = now;
    }
    if (b->scheduler_fault || b->output_fault) {
        b->output.up = b->output.down = b->output.lock = b->output.unlock = b->output.wiper_low =
            b->output.wiper_high = false;
    }
}
void bcm_status(const bcm_t *b, unsigned i, uint8_t counter, uint8_t p[8]) {
    unsigned k;
    memset(p, 0, 8U);
    if (i == 0U) {
        p[0] = (uint8_t)(b->output.left | b->output.right << 1 | b->output.low << 2 |
                         b->output.high << 3 | b->local_hazard << 4);
        p[1] = b->output.brightness;
        p[2] = b->request.turn;
        p[3] = b->request.head;
        p[4] = (uint8_t)((uint32_t)b->ambient_raw * 100U / 4095U);
    }
    if (i == 1U) {
        p[0] = b->output.locked;
        p[1] = b->output.window_position;
        p[2] = (uint8_t)(b->output.up ? 1U : b->output.down ? 2U : 0U);
        p[3] = b->request.wiper;
        p[4] = (uint8_t)(b->output.lock | b->output.unlock << 1 | b->output.wiper_low << 2 |
                         b->output.wiper_high << 3);
        p[5] = (uint8_t)(b->output.lin_online | b->output.feedback_simulated << 1);
    }
    if (i == 2U) {
        for (k = 0; k < BCM_DTC_COUNT; k++) {
            if (b->dtc[k].active) {
                p[0] |= (uint8_t)(1U << k);
            }
            if (b->dtc[k].stored) {
                p[2] |= (uint8_t)(1U << k);
            }
        }
        p[4] = BCM_DTC_COUNT;
        p[5] = b->nvm_loaded;
    }
    if (i == 3U) {
        be32(p, b->now);
        p[4] = 2U;
        p[5] = (uint8_t)(BCM_APP_BASE >= 0x44000U ? 1U : 0U);
    }
    p[6] = counter;
    p[7] = bcm_crc8(p, 7U);
}
bool bcm_clear_dtc(bcm_t *b) {
    unsigned i;
    if (b->request.ignition || b->request.speed) {
        return false;
    }
    for (i = 0; i < BCM_DTC_COUNT; i++) {
        if (b->dtc[i].active) {
            return false;
        }
    }
    memset(b->dtc, 0, sizeof(b->dtc));
    b->dirty = true;
    ++b->nvm_revision;
    return true;
}
void bcm_nv_encode(const bcm_t *b, uint32_t generation, uint8_t p[128]) {
    unsigned i;
    memset(p, 0xFF, 128U);
    memcpy(p, "BCNV", 4U);
    be32(p + 4U, generation);
    p[8] = 2U;
    p[9] = b->default_brightness;
    p[10] = b->default_interval;
    p[11] = 0U;
    for (i = 0; i < BCM_DTC_COUNT; i++) {
        uint8_t *q = p + 16U + i * 12U;
        q[0] = b->dtc[i].stored ? 8U : 0U;
        q[1] = 0U;
        q[2] = (uint8_t)(b->dtc[i].hits >> 8);
        q[3] = (uint8_t)b->dtc[i].hits;
        be32(q + 4U, b->dtc[i].first_ms);
        be32(q + 8U, b->dtc[i].snapshot);
    }
    be32(p + 120U, bcm_crc32(p, 120U));
    p[127] = 0xA5U;
}
bool bcm_nv_decode(bcm_t *b, const uint8_t p[128], uint32_t *generation) {
    unsigned i;
    if (memcmp(p, "BCNV", 4U) || p[8] != 2U || p[127] != 0xA5U ||
        rd32(p + 120U) != bcm_crc32(p, 120U) || p[9] > 100U || p[10] < 5U || p[10] > 100U) {
        return false;
    }
    b->request.brightness = p[9];
    b->request.interval = p[10];
    b->default_brightness = p[9];
    b->default_interval = p[10];
    for (i = 0; i < BCM_DTC_COUNT; i++) {
        const uint8_t *q = p + 16U + i * 12U;
        b->dtc[i].stored = (q[0] & 8U) != 0U;
        b->dtc[i].hits = (uint16_t)((uint16_t)q[2] << 8 | q[3]);
        b->dtc[i].first_ms = rd32(q + 4U);
        b->dtc[i].snapshot = rd32(q + 8U);
    }
    *generation = rd32(p + 4U);
    b->nvm_loaded = true;
    return true;
}
