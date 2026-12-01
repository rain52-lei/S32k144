#include "app_config.h"
#include "bcm.h"
#include "boot_manager.h"
#include "diagnostic.h"
#include "isotp.h"
#include <stdio.h>
#include <string.h>
static unsigned checks, failures, writes, erases;
#define EXPECT(condition, message)                                                                 \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(condition)) {                                                                        \
            ++failures;                                                                            \
            printf("FAIL: %s\n", message);                                                         \
        }                                                                                          \
    } while (0)
static bool fake_read(void *user, uint32_t address, uint8_t *data, size_t length) {
    (void)user;
    (void)address;
    memset(data, 0, length);
    return true;
}
static bool fake_program(void *user, uint32_t address, const uint8_t *data, size_t length) {
    (void)user;
    (void)address;
    (void)data;
    (void)length;
    ++writes;
    return true;
}
static bool fake_erase(void *user, uint32_t address) {
    (void)user;
    (void)address;
    ++erases;
    return true;
}
static void setup(bcm_t *b, diagnostic_t *d, boot_manager_t *m) {
    bcm_init(b, 0U);
    b->request.ignition = false;
    memset(m, 0, sizeof(*m));
    m->pending = 0xFFU;
    m->flash.user = NULL;
    m->flash.read = fake_read;
    m->flash.program = fake_program;
    m->flash.erase = fake_erase;
    diagnostic_init(d, b, m);
    d->session = 2U;
    d->unlocked = true;
    writes = erases = 0U;
}
static void lin_startup_grace(void) {
    const uint32_t starts[] = {0U, 5000U, 0xFFFFFF80U};
    unsigned i;
    for (i = 0U; i < sizeof(starts) / sizeof(starts[0]); ++i) {
        bcm_t b;
        uint32_t elapsed;
        bool premature = false;
        bcm_init(&b, starts[i]);
        for (elapsed = 10U; elapsed < BCM_LIN_TIMEOUT_MS; elapsed += 10U) {
            bcm_tick(&b, starts[i] + elapsed, 2048U, true);
            premature = premature || b.dtc[5].active;
        }
        EXPECT(!premature,
               "LIN startup grace must be relative to initialization, including wraparound");
        bcm_tick(&b, starts[i] + BCM_LIN_TIMEOUT_MS, 2048U, true);
        EXPECT(b.dtc[5].active, "missing LIN feedback must fault after the grace period");
    }
}
static void programming_conditions(void) {
    const uint8_t services[] = {0x31U, 0x34U, 0x36U, 0x37U};
    unsigned mode, i;
    for (mode = 0U; mode < 2U; ++mode) {
        for (i = 0U; i < sizeof(services); ++i) {
            bcm_t b;
            diagnostic_t d;
            boot_manager_t m;
            uint8_t q[12] = {0U}, r[256];
            size_t n;
            setup(&b, &d, &m);
            b.request.ignition = mode == 0U;
            b.request.speed = mode == 1U ? 10U : 0U;
            q[0] = services[i];
            if (q[0] == 0x31U) {
                q[1] = 1U;
                q[2] = 0xFFU;
                n = 4U;
            } else if (q[0] == 0x34U) {
                q[2] = 0x44U;
                q[4] = 1U;
                q[9] = 0x10U;
                n = 11U;
                m.erased = true;
            } else if (q[0] == 0x36U) {
                q[1] = 1U;
                n = 10U;
                m.downloading = true;
                m.download_size = 4096U;
            } else {
                n = 1U;
                m.downloading = true;
                m.download_size = m.download_pos = 4096U;
            }
            EXPECT(diagnostic_process(&d, q, n, r, sizeof(r), 10U) == 3U && r[0] == 0x7FU &&
                       r[2] == 0x22U,
                   "every programming write service must reject ignition-on or moving vehicle");
            EXPECT(writes == 0U && erases == 0U,
                   "rejected programming request must not modify Flash");
        }
    }
    {
        bcm_t b;
        diagnostic_t d;
        boot_manager_t m;
        uint8_t q[] = {0x31U, 1U, 0xFFU, 0U}, r[256];
        setup(&b, &d, &m);
        EXPECT(diagnostic_process(&d, q, sizeof(q), r, sizeof(r), 0U) == 3U && r[2] == 0x78U,
               "erase may start while the vehicle is stopped");
        b.request.ignition = true;
        EXPECT(diagnostic_poll(&d, r, sizeof(r), 20U) == 3U && r[2] == 0x22U,
               "asynchronous erase must stop when vehicle conditions change");
        EXPECT(erases == 0U && !m.erasing && !d.erase_response_pending,
               "aborted asynchronous erase must not execute another sector command");
    }
    {
        bcm_t b;
        diagnostic_t d;
        boot_manager_t m;
        uint8_t q[] = {0x10U, 2U}, r[256];
        setup(&b, &d, &m);
        b.channel[0].seen = true;
        b.channel[0].last_ms = 0U;
        EXPECT(diagnostic_process(&d, q, sizeof(q), r, sizeof(r), BCM_CAN_TIMEOUT_MS) == 3U &&
                   r[2] == 0x22U,
               "expired vehicle state must not authorize programming");
    }
}
static uint8_t sent_frame[8];
static bool capture_frame(void *user, const uint8_t data[8]) {
    (void)user;
    memcpy(sent_frame, data, 8U);
    return true;
}
static void transport_errors(void) {
    isotp_t tp;
    uint8_t data[8] = {0x10U, 20U, 1U, 2U, 3U, 4U, 5U, 6U}, output[256];
    uint16_t length = 0U;
    unsigned i;
    isotp_init(&tp, capture_frame, NULL);
    isotp_receive(&tp, data, 8U, 0U);
    isotp_poll(&tp, 0U);
    data[0] = 0x22U; /* 首个CF必须为序号1。 */
    isotp_receive(&tp, data, 8U, 10U);
    EXPECT(!isotp_take(&tp, output, sizeof(output), &length) && tp.errors == 1U,
           "wrong CF sequence must never deliver a partial request");
    isotp_init(&tp, capture_frame, NULL);
    data[0] = 0x10U;
    isotp_receive(&tp, data, 8U, 0xFFFFFFF0U);
    isotp_poll(&tp, 0xFFFFFFF0U);
    isotp_poll(&tp, 0xFFFFFFF0U + TG_TP_TIMEOUT_MS);
    EXPECT(tp.timeouts == 1U && isotp_idle(&tp), "missing CF times out across uint32 wrap");
    isotp_init(&tp, capture_frame, NULL);
    data[0] = 0x11U;
    data[1] = 1U;
    isotp_receive(&tp, data, 8U, 0U);
    isotp_poll(&tp, 0U);
    EXPECT(sent_frame[0] == 0x32U && !tp.ready, "oversized FF generates FlowControl overflow");
    isotp_init(&tp, capture_frame, NULL);
    EXPECT(isotp_reply(&tp, data, 8U, 0U), "long response can start");
    isotp_poll(&tp, 0U);
    data[0] = 0x31U;
    for (i = 1U; i <= 4U; ++i) {
        isotp_receive(&tp, data, 8U, i);
    }
    EXPECT(tp.errors == 1U && isotp_idle(&tp), "unbounded FC WAIT must abort");
    isotp_init(&tp, capture_frame, NULL);
    data[0] = 0x03U;
    isotp_receive(&tp, data, 8U, 0U);
    EXPECT(!isotp_take(&tp, output, 2U, &length) && tp.ready,
           "small destination preserves complete message");
    EXPECT(isotp_take(&tp, output, sizeof(output), &length) && length == 3U,
           "complete message can be read after increasing destination capacity");
}
static void trial_confirmation_health(void) {
    bcm_t b;
    uint8_t record[128];
    uint32_t generation = 0U;
    bcm_init(&b, 0U);
    EXPECT(!bcm_trial_ready(&b, 100U), "blank EEPROM must not confirm a trial before its first save");
    bcm_nv_encode(&b, 1U, record);
    EXPECT(bcm_nv_decode(&b, record, &generation), "valid committed record loads startup health");
    EXPECT(bcm_trial_ready(&b, 30U), "verified storage and enough control jobs allow confirmation");
    EXPECT(!bcm_trial_ready(&b, 29U), "too few control jobs cannot confirm a trial");
    bcm_fault(&b, 0U, true);
    EXPECT(!bcm_trial_ready(&b, 100U), "pending durable changes must finish before confirmation");
    b.dirty = false;
    b.nvm_fault = true;
    EXPECT(!bcm_trial_ready(&b, 100U), "storage failure must retain the previous active slot");
    b.nvm_fault = false;
    b.output_fault = true;
    EXPECT(!bcm_trial_ready(&b, 100U), "failed output must not confirm a trial");
    b.output_fault = false;
    b.scheduler_fault = true;
    EXPECT(!bcm_trial_ready(&b, 100U), "failed scheduler must not confirm a trial");
}
int main(void) {
    lin_startup_grace();
    programming_conditions();
    transport_errors();
    trial_confirmation_health();
    printf("Boundary checks: %u checked, %u failed\n", checks, failures);
    return failures ? 1 : 0;
}
