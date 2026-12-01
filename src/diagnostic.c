#include "diagnostic.h"
#include "app_config.h"
#include <string.h>
static uint32_t rd(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}
static size_t neg(uint8_t *r, uint8_t sid, uint8_t reason) {
    r[0] = 0x7FU;
    r[1] = sid;
    r[2] = reason;
    return 3U;
}
static bool stopped(const diagnostic_t *d, uint32_t now) {
    const bcm_fresh_t *vehicle = &d->bcm->channel[0];
    return (!vehicle->seen || now - vehicle->last_ms < BCM_CAN_TIMEOUT_MS) &&
           !d->bcm->request.ignition && d->bcm->request.speed == 0U && !d->bcm->output.up &&
           !d->bcm->output.down;
}
uint32_t diagnostic_teaching_key(uint32_t seed) {
    uint32_t k = seed ^ 0x5A32BC14U;
    return (k << 7) | (k >> 25);
}
void diagnostic_init(diagnostic_t *d, bcm_t *b, boot_manager_t *boot) {
    memset(d, 0, sizeof(*d));
    d->bcm = b;
    d->boot = boot;
    d->session = 1U;
}
size_t diagnostic_process(diagnostic_t *d, const uint8_t *q, size_t n, uint8_t *r, size_t cap,
                          uint32_t now) {
    uint8_t sid, sub;
    uint16_t did;
    size_t used;
    unsigned i;
    bool suppress;
    if (q == NULL || r == NULL || n == 0U || n > 256U || cap < 256U) {
        return 0U;
    }
    if (d->session != 1U && now - d->last_request >= 5000U && !d->erase_response_pending) {
        d->session = 1U;
        d->unlocked = false;
        d->seed_valid = false;
        if (d->boot) {
            d->boot->downloading = d->boot->erased = d->boot->exited = false;
        }
    }
    d->last_request = now;
    sid = q[0];
    if ((d->erase_response_pending || d->nv_pending_sid) && sid != 0x3EU) {
        return neg(r, sid, 0x21U);
    }
    switch (sid) {
    case 0x10U:
        if (n != 2U) {
            return neg(r, sid, 0x13U);
        }
        sub = q[1] & 0x7FU;
        suppress = (q[1] & 0x80U) != 0U;
        if (sub != 1U && sub != 2U && sub != 3U) {
            return neg(r, sid, 0x12U);
        }
        if (sub == 2U && !stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        d->session = sub;
        if (d->boot) {
            d->boot->downloading = d->boot->erased = d->boot->exited = false;
        }
        d->unlocked = false;
        d->seed_valid = false;
        if (sub == 2U && d->boot == NULL) {
            d->program_requested = true;
            d->reset_requested = true;
            d->reset_at = now;
        }
        r[0] = 0x50U;
        r[1] = sub;
        r[2] = 0U;
        r[3] = 50U;
        r[4] = 1U;
        r[5] = 0xF4U;
        return suppress ? 0U : 6U;
    case 0x3EU:
        if (n != 2U) {
            return neg(r, sid, 0x13U);
        }
        if ((q[1] & 0x7FU) != 0U) {
            return neg(r, sid, 0x12U);
        }
        r[0] = 0x7EU;
        r[1] = 0U;
        return q[1] & 0x80U ? 0U : 2U;
    case 0x11U:
        if (n != 2U) {
            return neg(r, sid, 0x13U);
        }
        if ((q[1] & 0x7FU) != 1U) {
            return neg(r, sid, 0x12U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        d->reset_requested = true;
        d->reset_at = now;
        r[0] = 0x51U;
        r[1] = 1U;
        return q[1] & 0x80U ? 0U : 2U;
    case 0x27U:
        if (n < 2U) {
            return neg(r, sid, 0x13U);
        }
        if (d->session == 1U) {
            return neg(r, sid, 0x7FU);
        }
        if (d->security_delay && (int32_t)(now - d->lock_until) < 0) {
            return neg(r, sid, 0x37U);
        }
        d->security_delay = false;
        if (q[1] == 1U) {
            if (n != 2U) {
                return neg(r, sid, 0x13U);
            }
            d->seed = (now * 1664525U + 1013904223U) ^ d->bcm->accepted ^ d->last_request;
            if (!d->seed) {
                d->seed = 1U;
            }
            d->seed_at = now;
            d->seed_valid = true;
            d->unlocked = false;
            r[0] = 0x67U;
            r[1] = 1U;
            wr(r + 2U, d->seed);
            return 6U;
        }
        if (q[1] != 2U) {
            return neg(r, sid, 0x12U);
        }
        if (n != 6U) {
            return neg(r, sid, 0x13U);
        }
        if (!d->seed_valid || now - d->seed_at >= 5000U) {
            return neg(r, sid, 0x24U);
        }
        d->seed_valid = false;
        if (rd(q + 2U) != diagnostic_teaching_key(d->seed)) {
            if (++d->failed_keys >= 3U) {
                d->lock_until = now + 10000U;
                d->security_delay = true;
                d->failed_keys = 0U;
                return neg(r, sid, 0x36U);
            }
            return neg(r, sid, 0x35U);
        }
        d->unlocked = true;
        d->failed_keys = 0U;
        r[0] = 0x67U;
        r[1] = 2U;
        return 2U;
    case 0x22U:
        if (n != 3U) {
            return neg(r, sid, 0x13U);
        }
        did = (uint16_t)((uint16_t)q[1] << 8 | q[2]);
        r[0] = 0x62U;
        r[1] = q[1];
        r[2] = q[2];
        if (did == 0xF180U) {
            const char *v = d->boot ? BCM_BOOT_VERSION_TEXT : BCM_VERSION_TEXT;
            used = strlen(v);
            memcpy(r + 3U, v, used);
            return used + 3U;
        }
        if (did == 0xF190U) {
            memcpy(r + 3U, "BCMSK144000000001", 17U);
            return 20U;
        }
        if (did == 0xF1A0U) {
            for (i = 0; i < 3U; i++) {
                bcm_status(d->bcm, i, 0U, r + 3U + 8U * i);
            }
            return 27U;
        }
        if (did == 0xF1A1U) {
            r[3] = d->bcm->default_brightness;
            r[4] = d->bcm->default_interval;
            return 5U;
        }
        if (did == 0xF1B0U) {
            boot_manager_t *m = d->boot;
            r[3] = (uint8_t)(m ? m->active : (BCM_APP_BASE >= BCM_SLOT_B));
            r[4] = m ? m->pending : 0xFFU;
            wr(r + 5U, m ? boot_slot_address(m->valid ? (m->active ^ 1U) : 0U) : BCM_APP_BASE);
            wr(r + 9U, BCM_SLOT_SIZE);
            wr(r + 13U, BCM_VERSION);
            return 17U;
        }
        return neg(r, sid, 0x31U);
    case 0x2EU:
        if (d->boot) {
            return neg(r, sid, 0x7FU);
        }
        if (n != 5U) {
            return neg(r, sid, 0x13U);
        }
        if (q[1] != 0xF1U || q[2] != 0xA1U) {
            return neg(r, sid, 0x31U);
        }
        if (d->session != 3U) {
            return neg(r, sid, 0x7FU);
        }
        if (!d->unlocked) {
            return neg(r, sid, 0x33U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        if (q[3] > 100U || q[4] < 5U || q[4] > 100U) {
            return neg(r, sid, 0x31U);
        }
        d->bcm->request.brightness = q[3];
        d->bcm->request.interval = q[4];
        d->bcm->default_brightness = q[3];
        d->bcm->default_interval = q[4];
        d->bcm->dirty = true;
        ++d->bcm->nvm_revision;
        d->nv_pending_sid = sid;
        d->nv_started = d->pending_at = now;
        return neg(r, sid, 0x78U);
    case 0x19U:
        if (n < 2U) {
            return neg(r, sid, 0x13U);
        }
        sub = q[1] & 0x7FU;
        suppress = (q[1] & 0x80U) != 0U;
        r[0] = 0x59U;
        r[1] = sub;
        if (sub == 2U) {
            if (n != 3U) {
                return neg(r, sid, 0x13U);
            }
            r[2] = 9U;
            used = 3U;
            for (i = 0; i < BCM_DTC_COUNT; i++) {
                uint8_t status =
                    (uint8_t)(d->bcm->dtc[i].active | (d->bcm->dtc[i].stored ? 8U : 0U));
                if (status & q[2]) {
                    r[used++] = 0xC2U;
                    r[used++] = 0U;
                    r[used++] = (uint8_t)(i + 1U);
                    r[used++] = status;
                }
            }
            return suppress ? 0U : used;
        }
        if (sub == 4U) {
            if (n != 6U) {
                return neg(r, sid, 0x13U);
            }
            i = q[4];
            if (q[2] != 0xC2U || q[3] != 0U || i == 0U || i > BCM_DTC_COUNT ||
                (q[5] != 1U && q[5] != 0xFFU) || !d->bcm->dtc[i - 1U].stored) {
                return neg(r, sid, 0x31U);
            }
            memcpy(r + 2U, q + 2U, 3U);
            r[5] = (uint8_t)(d->bcm->dtc[i - 1U].active | 8U);
            r[6] = 1U;
            r[7] = 1U;
            r[8] = 0xF1U;
            r[9] = 0xB1U;
            wr(r + 10U, d->bcm->dtc[i - 1U].first_ms);
            wr(r + 14U, d->bcm->dtc[i - 1U].snapshot);
            return suppress ? 0U : 18U;
        }
        return neg(r, sid, 0x12U);
    case 0x14U:
        if (d->boot) {
            return neg(r, sid, 0x7FU);
        }
        if (n != 4U) {
            return neg(r, sid, 0x13U);
        }
        if (q[1] != 0xFFU || q[2] != 0xFFU || q[3] != 0xFFU) {
            return neg(r, sid, 0x31U);
        }
        if (!stopped(d, now) || !bcm_clear_dtc(d->bcm)) {
            return neg(r, sid, 0x22U);
        }
        d->nv_pending_sid = sid;
        d->nv_started = d->pending_at = now;
        return neg(r, sid, 0x78U);
    case 0x31U:
        if (n < 4U) {
            return neg(r, sid, 0x13U);
        }
        if ((q[1] & 0x7FU) != 1U) {
            return neg(r, sid, 0x12U);
        }
        if (d->boot == NULL || d->session != 2U) {
            return neg(r, sid, 0x7FU);
        }
        if (!d->unlocked) {
            return neg(r, sid, 0x33U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        if (q[2] != 0xFFU) {
            return neg(r, sid, 0x31U);
        }
        if (q[3] == 0U) {
            if (n != 4U) {
                return neg(r, sid, 0x13U);
            }
            if (!boot_begin_erase(d->boot)) {
                return neg(r, sid, 0x22U);
            }
            d->erase_response_pending = true;
            d->pending_at = now;
            return neg(r, sid, 0x78U);
        }
        if (q[3] == 1U) {
            if (n != 12U) {
                return neg(r, sid, 0x13U);
            }
            if (!boot_verify_candidate(d->boot, rd(q + 4U), rd(q + 8U))) {
                return neg(r, sid, 0x72U);
            }
            r[0] = 0x71U;
            r[1] = 1U;
            r[2] = 0xFFU;
            r[3] = 1U;
            return 4U;
        }
        return neg(r, sid, 0x31U);
    case 0x34U:
        if (n != 11U) {
            return neg(r, sid, 0x13U);
        }
        if (d->boot == NULL || d->session != 2U) {
            return neg(r, sid, 0x7FU);
        }
        if (!d->unlocked) {
            return neg(r, sid, 0x33U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        if (q[1] != 0U || q[2] != 0x44U) {
            return neg(r, sid, 0x31U);
        }
        if (!boot_request_download(d->boot, rd(q + 3U), rd(q + 7U))) {
            return neg(r, sid, 0x31U);
        }
        r[0] = 0x74U;
        r[1] = 0x20U;
        r[2] = 0U;
        r[3] = 130U;
        return 4U;
    case 0x36U:
        if (n < 3U || n > 130U) {
            return neg(r, sid, 0x13U);
        }
        if (d->boot == NULL || d->session != 2U) {
            return neg(r, sid, 0x7FU);
        }
        if (!d->unlocked) {
            return neg(r, sid, 0x33U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        if (!boot_transfer(d->boot, q[1], q + 2U, n - 2U)) {
            return neg(r, sid, 0x73U);
        }
        r[0] = 0x76U;
        r[1] = q[1];
        return 2U;
    case 0x37U:
        if (n != 1U) {
            return neg(r, sid, 0x13U);
        }
        if (d->boot == NULL || d->session != 2U) {
            return neg(r, sid, 0x7FU);
        }
        if (!d->unlocked) {
            return neg(r, sid, 0x33U);
        }
        if (!stopped(d, now)) {
            return neg(r, sid, 0x22U);
        }
        if (!boot_transfer_exit(d->boot)) {
            return neg(r, sid, 0x24U);
        }
        r[0] = 0x77U;
        return 1U;
    default:
        return neg(r, sid, 0x11U);
    }
}
size_t diagnostic_poll(diagnostic_t *d, uint8_t *r, size_t cap, uint32_t now) {
    int status;
    if (cap < 4U) {
        return 0U;
    }
    if (d->nv_pending_sid) {
        uint8_t sid = d->nv_pending_sid;
        d->last_request = now;
        if (d->bcm->nvm_fault || now - d->nv_started >= 3000U) {
            d->nv_pending_sid = 0U;
            return neg(r, sid, 0x72U);
        }
        if (!d->bcm->dirty) {
            d->nv_pending_sid = 0U;
            r[0] = (uint8_t)(sid + 0x40U);
            r[1] = 0xF1U;
            r[2] = 0xA1U;
            return sid == 0x2EU ? 3U : 1U;
        }
        if (now - d->pending_at >= 100U) {
            d->pending_at = now;
            return neg(r, sid, 0x78U);
        }
        return 0U;
    }
    if (d->erase_response_pending) {
        if (!stopped(d, now)) {
            d->erase_response_pending = false;
            d->boot->erasing = d->boot->erased = d->boot->downloading = d->boot->exited = false;
            return neg(r, 0x31U, 0x22U);
        }
        status = boot_erase_step(d->boot);
        d->last_request = now;
        if (status != 0) {
            d->erase_response_pending = false;
            if (status < 0) {
                return neg(r, 0x31U, 0x72U);
            }
            r[0] = 0x71U;
            r[1] = 1U;
            r[2] = 0xFFU;
            r[3] = 0U;
            return 4U;
        }
        if (now - d->pending_at >= 100U) {
            d->pending_at = now;
            return neg(r, 0x31U, 0x78U);
        }
    }
    if (d->session != 1U && now - d->last_request >= 5000U && !d->erase_response_pending) {
        d->session = 1U;
        d->unlocked = false;
        d->seed_valid = false;
        if (d->boot) {
            d->boot->downloading = d->boot->erased = d->boot->exited = false;
        }
    }
    return 0U;
}
