#include "adc_input.h"
#include "app_config.h"
#include "bcm.h"
#include "boot_manager.h"
#include "device_registers.h"
#include "diagnostic.h"
#include "isotp.h"
#include "platform.h"
#include "serial_port.h"
#include "timebase.h"
#include "watchdog_port.h"
#include <stdio.h>
#include <string.h>
static bcm_t bcm;
static diagnostic_t diagnostic;
static isotp_t transport;
#ifdef BCM_BOOT
static boot_manager_t manager;
#endif
static uint8_t request[256], response[256];
volatile uint32_t g_bcm_jobs, g_bcm_skipped, g_bcm_diag_requests, g_bcm_boot_slot;
volatile bool g_bcm_boot_mode;
static bool send_diagnostic(void *user, const uint8_t data[8]) {
    (void)user;
    return platform_can_send(BCM_DIAG_TX, data, true);
}
#ifndef BCM_BOOT
static void uart_command(uint32_t now) {
    static char line[48];
    static unsigned used;
    static bool discard;
    uint8_t byte;
    if (serial_port_take_rx_overflow()) {
        discard = true;
        used = 0U;
    }
    while (serial_port_try_read(&byte)) {
        if (byte == '\r') {
            continue;
        }
        if (byte == '\n') {
            if (discard) {
                discard = false;
                used = 0U;
                continue;
            }
            line[used] = '\0';
            if (strcmp(line, "LEFT") == 0) {
                bcm_key(&bcm, 1U);
            } else if (strcmp(line, "RIGHT") == 0) {
                bcm_key(&bcm, 2U);
            } else if (strcmp(line, "HAZARD") == 0) {
                bcm_key(&bcm, 3U);
            } else if (strcmp(line, "LIGHT") == 0) {
                bcm_key(&bcm, 4U);
            } else if (strcmp(line, "LOCK") == 0) {
                bcm_key(&bcm, 5U);
            } else if (strcmp(line, "IGN OFF") == 0) {
                bcm.request.ignition = false;
            } else if (strcmp(line, "IGN ON") == 0) {
                bcm.request.ignition = true;
            } else if (strcmp(line, "STOP") == 0) {
                bcm.request.window = 0U;
                bcm.request.wiper = 0U;
                bcm.request.turn = 0U;
                bcm.local_hazard = false;
            } else if (strcmp(line, "BOOT") == 0 && !bcm.request.ignition &&
                       bcm.request.speed == 0U) {
                diagnostic.program_requested = true;
                diagnostic.reset_requested = true;
                diagnostic.reset_at = now;
            }
            used = 0U;
        } else if (discard) {
            continue;
        } else if (used < sizeof(line) - 1U) {
            line[used++] = (char)byte;
        } else {
            used = 0U;
            discard = true;
        }
    }
}
#endif
static void service_diagnostic(uint32_t now) {
    platform_frame_t frame;
    uint16_t length;
    size_t size;
    unsigned budget = 12U;
    while (budget-- && platform_can_take(&frame)) {
        if (frame.id == BCM_DIAG_RX) {
            isotp_receive(&transport, frame.data, frame.length, now);
        } else {
            (void)bcm_receive(&bcm, frame.id, frame.data, frame.length, now);
        }
    }
    if (isotp_take(&transport, request, sizeof(request), &length)) {
        ++g_bcm_diag_requests;
        size = diagnostic_process(&diagnostic, request, length, response, sizeof(response), now);
        if (size) {
            (void)isotp_reply(&transport, response, (uint16_t)size, now);
        }
    }
    isotp_poll(&transport, now);
    if (isotp_idle(&transport) && platform_can_tx_idle(true)) {
        size = diagnostic_poll(&diagnostic, response, sizeof(response), timebase_ms());
        if (size) {
            (void)isotp_reply(&transport, response, (uint16_t)size, timebase_ms());
        }
    }
}
static bool handoff_valid(void) {
    return platform_handoff(0U) == 0x42434D48U &&
           platform_handoff(4U) == (platform_handoff(0U) ^ platform_handoff(1U) ^
                                    platform_handoff(2U) ^ platform_handoff(3U) ^ 0xA55AA55AU);
}
int main(void) {
    uint32_t last_heartbeat, start, now;
    uint8_t counters[4] = {0U};
    uint32_t trial_slot = 0U, trial_generation = 0U;
#ifdef BCM_BOOT
    bool programming = false;
    int selected;
    /* POR后初始化保留区ECC；软复位保留编程请求和启动确认。 */
    if (RCM->SRS & (RCM_SRS_POR_MASK | RCM_SRS_LVD_MASK)) {
        platform_handoff_clear();
    }
    programming = handoff_valid() && platform_handoff(1U) == 1U;
    trial_slot = platform_handoff(2U);
    trial_generation = platform_handoff(3U);
    {
        boot_flash_t flash = platform_flash();
        (void)boot_load(&manager, &flash);
    }
    if (handoff_valid() && platform_handoff(1U) == 2U) {
        if (!boot_confirm(&manager, trial_slot, trial_generation)) {
            boot_flash_t flash = platform_flash();
            (void)boot_load(&manager, &flash);
            programming = true;
        }
    }
    platform_handoff_clear();
    if (!platform_init(true)) {
        for (;;) {
        }
    }
    bcm_init(&bcm, timebase_ms());
    bcm.request.ignition = false;
    diagnostic_init(&diagnostic, &bcm, &manager);
    g_bcm_boot_mode = true;
#else
    uint32_t last_control, last_status;
    unsigned status_index = 0U;
    bool trial = false;
    trial = handoff_valid() && platform_handoff(1U) == 3U;
    trial_slot = platform_handoff(2U);
    trial_generation = platform_handoff(3U);
    if (!platform_init(false)) {
        for (;;) {
        }
    }
    adc_input_init();
    if (serial_port_init() != STATUS_SUCCESS || serial_port_start_receive() != STATUS_SUCCESS) {
        for (;;) {
        }
    }
    bcm_init(&bcm, timebase_ms());
    platform_nv_init(&bcm);
    bcm.last_tick = timebase_ms();
    diagnostic_init(&diagnostic, &bcm, NULL);
    g_bcm_boot_slot = BCM_APP_BASE;
    g_bcm_boot_mode = false;
    {
        static const uint8_t ready[] = "BCM READY " BCM_VERSION_TEXT "\r\n";
        (void)serial_port_send(ready, sizeof(ready) - 1U);
    }
#endif
    isotp_init(&transport, send_diagnostic, NULL);
    start = last_heartbeat = timebase_ms();
#ifndef BCM_BOOT
    last_control = last_status = start;
#endif
    for (;;) {
        now = timebase_ms();
        platform_can_poll(now);
        service_diagnostic(now);
#ifdef BCM_BOOT
        if (!programming && platform_key() == 1U) {
            programming = true;
        }
        if (!programming && now - start >= 300U && !diagnostic.erase_response_pending &&
            isotp_idle(&transport)) {
            selected = boot_select(&manager);
            if (selected >= 0) {
                platform_jump(boot_slot_address((unsigned)selected), (uint32_t)selected,
                              manager.generation, manager.pending == (uint8_t)selected);
            }
            programming = true;
        }
        watchdog_port_refresh();
#else
        serial_port_poll();
        uart_command(now);
        if (now - last_control >= 10U) {
            uint32_t periods = (now - last_control) / 10U;
            uint16_t raw = 0U;
            bool valid;
            unsigned key;
            g_bcm_skipped += periods - 1U;
            last_control += periods * 10U;
            key = platform_key();
            if (key) {
                bcm_key(&bcm, key);
            }
            platform_lin_tick(&bcm, now);
            valid = adc_input_read(&raw);
            bcm.bus_off = platform_can_bus_off();
            bcm_tick(&bcm, timebase_ms(), raw, valid);
            if (!platform_output(&bcm.output)) {
                bcm.output_fault = true;
            }
            if (!bcm.scheduler_fault && !bcm.output_fault) {
                watchdog_port_refresh();
            }
            ++g_bcm_jobs;
        }
        platform_nv_poll(&bcm, timebase_ms());
        if (now - last_status >= 100U) {
            uint8_t data[8];
            static char message[180];
            int length;
            bcm_status(&bcm, status_index, counters[status_index], data);
            if (platform_can_send(0x200U + status_index * 0x10U, data, false)) {
                ++counters[status_index];
                if (++status_index == 3U) {
                    status_index = 0U;
                    last_status = now;
                }
            }
            if (status_index == 0U && serial_port_get_tx_status() == STATUS_SUCCESS) {
                length = snprintf(message, sizeof(message),
                                  "BCM T=%lu LEFT=%u RIGHT=%u LOW=%u HIGH=%u LOCK=%u WINDOW=%u "
                                  "LIN=%u FAULT=%u\r\n",
                                  (unsigned long)now, (unsigned)bcm.output.left,
                                  (unsigned)bcm.output.right, (unsigned)bcm.output.low,
                                  (unsigned)bcm.output.high, (unsigned)bcm.output.locked,
                                  (unsigned)bcm.output.window_position,
                                  (unsigned)bcm.output.lin_online, (unsigned)bcm.scheduler_fault);
                if (length > 0 && (size_t)length < sizeof(message)) {
                    (void)serial_port_send((uint8_t *)message, (uint32_t)length);
                }
            }
        }
        if (trial && now - start >= 500U && bcm_trial_ready(&bcm, g_bcm_jobs)) {
            platform_reset(2U, trial_slot, trial_generation);
        }
        if (trial && now - start >= 1500U) {
            platform_reset(0U, 0U, 0U);
        }
#endif
        if (now - last_heartbeat >= 1000U) {
            uint8_t heartbeat[8];
            bcm.now = now;
            bcm_status(&bcm, 3U, counters[3], heartbeat);
#ifdef BCM_BOOT
            heartbeat[5] |= 0x80U;
            heartbeat[7] = bcm_crc8(heartbeat, 7U);
#endif
            if (platform_can_send(0x300U, heartbeat, false)) {
                ++counters[3];
                last_heartbeat = now;
            }
        }
        if (diagnostic.reset_requested && now - diagnostic.reset_at >= 30U &&
            isotp_idle(&transport) && platform_can_tx_idle(true)) {
#ifndef BCM_BOOT
            if (!platform_nv_idle()) {
                continue;
            }
            if (bcm.dirty && !bcm.nvm_fault && now - diagnostic.reset_at < 2000U) {
                continue;
            }
#endif
            platform_reset(diagnostic.program_requested ? 1U : 0U, 0U, 0U);
        }
    }
}
