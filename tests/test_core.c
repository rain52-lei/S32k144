#include "../examples/stm32/bcm_link.h"
#include "bcm.h"
#include "boot_manager.h"
#include "diagnostic.h"
#include "isotp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t flash_bytes[0x80000U], image[40960U];
static unsigned checks, operations;
static int fail_after = -1;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        assert(x);                                                                                 \
    } while (0)
static bool operation(void) {
    if (fail_after >= 0 && (int)operations >= fail_after) {
        return false;
    }
    ++operations;
    return true;
}
static bool read_flash(void *u, uint32_t a, uint8_t *p, size_t n) {
    (void)u;
    if (a > sizeof(flash_bytes) || n > sizeof(flash_bytes) - a) {
        return false;
    }
    memcpy(p, flash_bytes + a, n);
    return true;
}
static bool erase_flash(void *u, uint32_t a) {
    (void)u;
    if (a < BCM_SLOT_A || a >= 0x7A000U || (a & 4095U) || !operation()) {
        return false;
    }
    memset(flash_bytes + a, 0xFF, 4096U);
    return true;
}
static bool write_flash(void *u, uint32_t a, const uint8_t *p, size_t n) {
    size_t i, j;
    (void)u;
    if (a < BCM_SLOT_A || a + n > 0x7A000U || (a & 7U) || (n & 7U)) {
        return false;
    }
    for (i = 0; i < n; i += 8U) {
        if (!operation()) {
            return false;
        }
        for (j = 0; j < 8U; j++) {
            if (flash_bytes[a + i + j] != 0xFFU) {
                return false;
            }
            flash_bytes[a + i + j] = p[i + j];
        }
    }
    return true;
}
static const boot_flash_t flash = {NULL, read_flash, write_flash, erase_flash};
static void little32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void make_image(unsigned slot) {
    memset(image, 0x5A, sizeof(image));
    little32(image, 0x20006000U);
    little32(image + 4U, boot_slot_address(slot) + 0x411U);
}
static void factory(boot_manager_t *m) {
    memset(flash_bytes, 0xFF, sizeof(flash_bytes));
    memset(m, 0, sizeof(*m));
    operations = 0U;
    fail_after = -1;
    m->flash = flash;
    m->active = 0U;
    m->pending = 0xFFU;
    m->valid = true;
    make_image(0U);
    memcpy(flash_bytes + BCM_SLOT_A, image, sizeof(image));
    m->image[0].length = sizeof(image);
    m->image[0].crc = bcm_crc32(image, sizeof(image));
    m->image[0].version = 1U;
    CHECK(boot_store(m));
}
static void candidate(boot_manager_t *m) {
    size_t pos;
    unsigned before;
    CHECK(boot_begin_erase(m));
    while (m->erasing) {
        CHECK(boot_erase_step(m) >= 0);
    }
    make_image(1U);
    CHECK(!boot_request_download(m, 0U, sizeof(image)));
    CHECK(boot_request_download(m, BCM_SLOT_B, sizeof(image)));
    for (pos = 0; pos < sizeof(image); pos += 128U) {
        CHECK(boot_transfer(m, (uint8_t)(pos / 128U + 1U), image + pos, 128U));
        before = operations;
        CHECK(boot_transfer(m, (uint8_t)(pos / 128U + 1U), image + pos, 128U));
        CHECK(operations == before);
    }
    CHECK(boot_transfer_exit(m));
    CHECK(boot_verify_candidate(m, bcm_crc32(image, sizeof(image)), 2U));
}
static void boot_tests(void) {
    boot_manager_t m, reload;
    unsigned cut;
    uint8_t saved[8192U];
    factory(&m);
    CHECK(boot_image_valid(&m, 0U));
    CHECK(boot_select(&m) == 0);
    candidate(&m);
    CHECK(boot_select(&m) == 1);
    CHECK(boot_load(&reload, &flash));
    CHECK(boot_select(&reload) == 0);
    CHECK(reload.pending == 0xFFU);
    factory(&m);
    candidate(&m);
    CHECK(boot_select(&m) == 1);
    CHECK(!boot_confirm(&m, 1U, m.generation - 1U));
    CHECK(boot_confirm(&m, 1U, m.generation));
    CHECK(boot_load(&reload, &flash));
    CHECK(boot_select(&reload) == 1);
    CHECK(reload.active == 1U);
    factory(&m);
    memcpy(saved, flash_bytes + BCM_META_0, sizeof(saved));
    for (cut = 0U; cut < 19U; cut++) {
        memcpy(flash_bytes + BCM_META_0, saved, sizeof(saved));
        CHECK(boot_load(&reload, &flash));
        reload.pending = 1U;
        reload.tried = 0U;
        operations = 0U;
        fail_after = (int)cut;
        (void)boot_store(&reload);
        fail_after = -1;
        CHECK(boot_load(&reload, &flash));
        CHECK(reload.active == 0U);
        CHECK(boot_image_valid(&reload, 0U));
    }
    factory(&m);
    CHECK(boot_begin_erase(&m));
    CHECK(boot_erase_step(&m) == 0);
    CHECK(boot_load(&reload, &flash));
    CHECK(boot_select(&reload) == 0);
}
static void finish(uint8_t p[8]) {
    p[7] = bcm_crc8(p, 7U);
}
static void bcm_tests(void) {
    bcm_t b, restored;
    uint32_t generation;
    uint8_t p[8] = {1U, 0U, 120U, 0U, 0U, 0U, 0U, 0U}, record[128];
    unsigned i;
    uint32_t seed = 1U;
    CHECK(bcm_crc8((const uint8_t *)"123456789", 9U) == 0x4BU);
    CHECK(bcm_crc32((const uint8_t *)"123456789", 9U) == 0xCBF43926U);
    bcm_init(&b, 0U);
    finish(p);
    CHECK(bcm_receive(&b, 0x100U, p, 8U, 0U));
    CHECK(!bcm_receive(&b, 0x100U, p, 8U, 10U));
    p[6] = 255U;
    finish(p);
    CHECK(!bcm_receive(&b, 0x100U, p, 8U, 20U));
    p[6] = 1U;
    finish(p);
    CHECK(bcm_receive(&b, 0x100U, p, 8U, 30U));
    memset(p, 0, 8U);
    p[0] = 3U;
    p[1] = 3U;
    p[2] = 70U;
    finish(p);
    CHECK(bcm_receive(&b, 0x110U, p, 8U, 0U));
    bcm_tick(&b, 10U, 2048U, true);
    CHECK(!b.output.left && !b.output.right);
    b.local_hazard = true;
    bcm_tick(&b, 530U, 2048U, true);
    CHECK(b.output.left && b.output.right);
    CHECK(b.dtc[0].active);
    CHECK(!b.output.high);
    bcm_init(&b, 0U);
    bcm_lin_feedback(&b, 20U, false, true, 0U);
    b.request.window = BCM_UP;
    b.request.window_target = 80U;
    bcm_tick(&b, 10U, 2048U, true);
    CHECK(b.output.up && !b.output.down);
    bcm_tick(&b, 200U, 2048U, true);
    CHECK(!b.output.up && b.dtc[5].active);
    b.request.ignition = false;
    for (i = 0; i < BCM_DTC_COUNT; i++) {
        b.dtc[i].active = false;
    }
    CHECK(bcm_clear_dtc(&b));
    b.now = 400U;
    bcm_fault(&b, 2U, true);
    bcm_fault(&b, 2U, true);
    CHECK(b.dtc[2].hits == 1U);
    bcm_nv_encode(&b, 8U, record);
    bcm_init(&restored, 0U);
    CHECK(bcm_nv_decode(&restored, record, &generation));
    CHECK(generation == 8U && restored.dtc[2].stored && !restored.dtc[2].active);
    record[127] = 0U;
    CHECK(!bcm_nv_decode(&restored, record, &generation));
    record[127] = 0xA5U;
    record[10] ^= 1U;
    CHECK(!bcm_nv_decode(&restored, record, &generation));
    bcm_init(&b, 0U);
    for (i = 0; i < 20000U; i++) {
        unsigned j;
        for (j = 0; j < 8U; j++) {
            seed = 1664525U * seed + 1013904223U;
            p[j] = (uint8_t)(seed >> 24);
        }
        if (i & 1U) {
            finish(p);
        }
        (void)bcm_receive(&b, 0x100U + (i % 4U) * 0x10U, p, i % 10U, i * 10U);
        bcm_tick(&b, i * 10U, (uint16_t)(seed & 4095U), true);
        CHECK(!(b.output.up && b.output.down));
        CHECK(!(b.output.lock && b.output.unlock));
        CHECK(b.output.brightness <= 100U);
    }
}
static void uds_tests(void) {
    bcm_t b;
    diagnostic_t d;
    uint8_t q[16], r[256];
    size_t n;
    bcm_init(&b, 0U);
    diagnostic_init(&d, &b, NULL);
    q[0] = 0x22U;
    q[1] = 0xF1U;
    q[2] = 0x90U;
    n = diagnostic_process(&d, q, 3U, r, sizeof(r), 0U);
    CHECK(n == 20U && memcmp(r + 3U, "BCMSK144000000001", 17U) == 0);
    q[0] = 0x2EU;
    q[1] = 0xF1U;
    q[2] = 0xA1U;
    q[3] = 40U;
    q[4] = 20U;
    CHECK(diagnostic_process(&d, q, 5U, r, sizeof(r), 1U) == 3U && r[2] == 0x7FU);
    q[0] = 0x10U;
    q[1] = 3U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), 2U) == 6U);
    q[0] = 0x27U;
    q[1] = 1U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), 3U) == 6U);
    {
        uint32_t key = diagnostic_teaching_key(d.seed);
        q[0] = 0x27U;
        q[1] = 2U;
        q[2] = (uint8_t)(key >> 24);
        q[3] = (uint8_t)(key >> 16);
        q[4] = (uint8_t)(key >> 8);
        q[5] = (uint8_t)key;
        CHECK(diagnostic_process(&d, q, 6U, r, sizeof(r), 4U) == 2U);
    }
    b.request.ignition = false;
    q[0] = 0x2EU;
    q[1] = 0xF1U;
    q[2] = 0xA1U;
    q[3] = 40U;
    q[4] = 20U;
    CHECK(diagnostic_process(&d, q, 5U, r, sizeof(r), 5U) == 3U && r[2] == 0x78U);
    CHECK(diagnostic_poll(&d, r, sizeof(r), 105U) == 3U && r[2] == 0x78U);
    b.dirty = false; /* 模拟EEPROM提交并回读成功。 */
    CHECK(diagnostic_poll(&d, r, sizeof(r), 106U) == 3U && r[0] == 0x6EU);
    CHECK(b.request.brightness == 40U);
    q[0] = 0x22U;
    q[1] = 0xFFU;
    q[2] = 0xFFU;
    CHECK(diagnostic_process(&d, q, 3U, r, sizeof(r), 6U) == 3U && r[2] == 0x31U);
    q[0] = 0x10U;
    q[1] = 2U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), 7U) == 6U && d.program_requested);
}
static void put_be32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}
static void uds_flash_tests(void) {
    bcm_t b;
    diagnostic_t d;
    boot_manager_t m, loaded;
    uint8_t q[130], r[256];
    uint32_t now = 10U, offset;
    size_t n;
    factory(&m);
    bcm_init(&b, 0U);
    b.request.ignition = false;
    diagnostic_init(&d, &b, &m);
    q[0] = 0x10U;
    q[1] = 2U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
    q[0] = 0x27U;
    q[1] = 1U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
    q[1] = 2U;
    put_be32(q + 2U, diagnostic_teaching_key(d.seed));
    CHECK(diagnostic_process(&d, q, 6U, r, sizeof(r), now++) == 2U);
    q[0] = 0x31U;
    q[1] = 1U;
    q[2] = 0xFFU;
    q[3] = 0U;
    CHECK(diagnostic_process(&d, q, 4U, r, sizeof(r), now++) == 3U && r[2] == 0x78U);
    do {
        now += 20U;
        n = diagnostic_poll(&d, r, sizeof(r), now);
        CHECK(n == 0U || r[0] == 0x71U || r[2] == 0x78U);
    } while (d.erase_response_pending);
    CHECK(n == 4U && r[0] == 0x71U);
    q[0] = 0x34U;
    q[1] = 0U;
    q[2] = 0x44U;
    put_be32(q + 3U, BCM_SLOT_B);
    put_be32(q + 7U, sizeof(image));
    CHECK(diagnostic_process(&d, q, 11U, r, sizeof(r), now++) == 4U && r[3] == 130U);
    make_image(1U);
    for (offset = 0U; offset < sizeof(image); offset += 128U) {
        q[0] = 0x36U;
        q[1] = (uint8_t)(offset / 128U + 1U);
        memcpy(q + 2U, image + offset, 128U);
        CHECK(diagnostic_process(&d, q, sizeof(q), r, sizeof(r), now++) == 2U);
        CHECK(r[0] == 0x76U && r[1] == q[1]);
        CHECK(diagnostic_process(&d, q, sizeof(q), r, sizeof(r), now++) == 2U);
    }
    q[0] = 0x37U;
    CHECK(diagnostic_process(&d, q, 1U, r, sizeof(r), now++) == 1U && r[0] == 0x77U);
    q[0] = 0x31U;
    q[1] = 1U;
    q[2] = 0xFFU;
    q[3] = 1U;
    put_be32(q + 4U, 0U);
    put_be32(q + 8U, 2U);
    CHECK(diagnostic_process(&d, q, 12U, r, sizeof(r), now++) == 3U && r[2] == 0x72U);
    CHECK(m.pending == 0xFFU);
    put_be32(q + 4U, bcm_crc32(image, sizeof(image)));
    CHECK(diagnostic_process(&d, q, 12U, r, sizeof(r), now++) == 4U && r[0] == 0x71U);
    CHECK(boot_load(&loaded, &flash));
    CHECK(boot_select(&loaded) == 1);
    CHECK(boot_confirm(&loaded, 1U, loaded.generation));
    CHECK(boot_load(&m, &flash) && m.active == 1U && boot_image_valid(&m, 1U));
}
static bool stm32_send(uint16_t id, const uint8_t data[8]) {
    CHECK(id >= 0x100U && id <= 0x130U);
    CHECK(data[7] == bcm_crc8(data, 7U));
    return true;
}
static void edge_tests(void) {
    bcm_t b;
    bcm_link_t link;
    uint8_t p[8];
    uint32_t now;
    bcm_init(&b, 0U);
    b.request.lock_action = 1U;
    b.request.lock_token = 255U;
    bcm_tick(&b, 10U, 2048U, true);
    CHECK(b.output.lock && !b.output.unlock);
    bcm_init(&b, 0U);
    b.request.window = BCM_UP;
    b.request.window_target = 90U;
    for (now = 10U; now < 600U; now += 10U) {
        bcm_lin_feedback(&b, 10U, false, true, now);
        bcm_tick(&b, now, 2048U, true);
    }
    CHECK(b.window_stalled && !b.output.up && b.dtc[5].stored);
    b.request.window = BCM_STOP;
    bcm_tick(&b, 600U, 2048U, true);
    CHECK(!b.window_stalled);
    bcm_link_init(&link, stm32_send);
    bcm_link_tick(&link, 100U);
    bcm_status(&b, 1U, 2U, p);
    CHECK(bcm_link_receive(&link, 0x210U, p, 100U));
    CHECK(!bcm_link_receive(&link, 0x210U, p, 110U));
    CHECK(bcm_link_online(&link, 1U, 599U));
    CHECK(!bcm_link_online(&link, 1U, 600U));
}
static void diagnostic_edge_tests(void) {
    bcm_t b;
    diagnostic_t d;
    boot_manager_t m;
    uint8_t q[8], r[256], record[128];
    unsigned attempt;
    uint32_t generation, now = 0xFFFFFF00U;
    bcm_init(&b, now);
    b.request.ignition = false;
    diagnostic_init(&d, &b, NULL);
    q[0] = 0x10U;
    q[1] = 3U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
    for (attempt = 0U; attempt < 3U; ++attempt) {
        q[0] = 0x27U;
        q[1] = 1U;
        CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
        q[1] = 2U;
        put_be32(q + 2U, diagnostic_teaching_key(d.seed) ^ 1U);
        CHECK(diagnostic_process(&d, q, 6U, r, sizeof(r), now++) == 3U);
        CHECK(r[2] == (attempt == 2U ? 0x36U : 0x35U));
    }
    q[0] = 0x27U;
    q[1] = 1U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 3U && r[2] == 0x37U);
    now += 10001U;
    q[0] = 0x10U;
    q[1] = 3U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
    q[0] = 0x27U;
    q[1] = 1U;
    CHECK(diagnostic_process(&d, q, 2U, r, sizeof(r), now++) == 6U);
    q[1] = 2U;
    put_be32(q + 2U, diagnostic_teaching_key(d.seed));
    CHECK(diagnostic_process(&d, q, 6U, r, sizeof(r), now++) == 2U);
    q[0] = 0x2EU;
    q[1] = 0xF1U;
    q[2] = 0xA1U;
    q[3] = 40U;
    q[4] = 10U;
    CHECK(diagnostic_process(&d, q, 5U, r, sizeof(r), now++) == 3U && r[2] == 0x78U);
    b.request.brightness = 99U; /* 实时CAN请求不应改变持久默认参数。 */
    bcm_nv_encode(&b, 10U, record);
    CHECK(record[9] == 40U && record[10] == 10U);
    b.nvm_fault = true;
    CHECK(diagnostic_poll(&d, r, sizeof(r), now++) == 3U && r[2] == 0x72U);
    b.nvm_fault = false;
    CHECK(bcm_nv_decode(&b, record, &generation) && b.default_brightness == 40U);
    factory(&m);
    diagnostic_init(&d, &b, &m);
    d.session = 2U;
    d.last_request = now;
    m.downloading = m.erased = true;
    CHECK(diagnostic_poll(&d, r, sizeof(r), now + 5000U) == 0U);
    CHECK(d.session == 1U && !m.downloading && !m.erased);
}
typedef struct {
    uint8_t q[64][8];
    unsigned in, out;
    unsigned busy;
} wire_t;
static bool send_wire(void *u, const uint8_t p[8]) {
    wire_t *w = u;
    if (w->busy) {
        --w->busy;
        return false;
    }
    CHECK(w->in - w->out < 64U);
    memcpy(w->q[w->in++ % 64U], p, 8U);
    return true;
}
static void transport_tests(void) {
    isotp_t a, b;
    wire_t ab = {{{0}}, 0U, 0U, 3U}, ba = {{{0}}, 0U, 0U, 2U};
    uint8_t data[256], got[256];
    uint16_t length = 0U;
    uint32_t now;
    unsigned i;
    for (i = 0; i < 256U; i++) {
        data[i] = (uint8_t)i;
    }
    isotp_init(&a, send_wire, &ab);
    isotp_init(&b, send_wire, &ba);
    CHECK(isotp_reply(&a, data, 256U, 0U));
    for (now = 0U; now < 2000U; now++) {
        isotp_poll(&a, now);
        isotp_poll(&b, now);
        while (ab.out < ab.in) {
            isotp_receive(&b, ab.q[ab.out++ % 64U], 8U, now);
        }
        while (ba.out < ba.in) {
            isotp_receive(&a, ba.q[ba.out++ % 64U], 8U, now);
        }
        if (isotp_take(&b, got, sizeof(got), &length)) {
            break;
        }
    }
    CHECK(length == 256U && memcmp(data, got, 256U) == 0);
    CHECK(a.errors == 0U && b.errors == 0U);
    CHECK(a.sent == 1U && b.received == 1U);
}
int main(void) {
    bcm_tests();
    boot_tests();
    uds_tests();
    uds_flash_tests();
    edge_tests();
    diagnostic_edge_tests();
    transport_tests();
    printf("BCM core: %u assertions passed\n", checks);
    return 0;
}
