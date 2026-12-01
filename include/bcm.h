#ifndef BCM_H
#define BCM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { BCM_DTC_COUNT = 8, BCM_CHANNELS = 4 };
typedef enum { BCM_LEFT_OFF = 0, BCM_LEFT = 1, BCM_RIGHT = 2, BCM_HAZARD = 3 } bcm_turn_t;
typedef enum { BCM_STOP = 0, BCM_UP = 1, BCM_DOWN = 2 } bcm_window_t;
typedef struct {
    uint8_t turn, head, brightness, auto_light;
    uint8_t lock_action, lock_token, window, window_target;
    uint8_t wiper, interval;
    bool ignition;
    uint8_t speed, battery;
} bcm_request_t;
typedef struct {
    bool left, right, low, high, lock, unlock, up, down, wiper_low, wiper_high;
    uint8_t brightness, window_position;
    bool locked, lin_online, feedback_simulated;
} bcm_output_t;
typedef struct {
    bool active, stored;
    uint16_t hits;
    uint32_t first_ms, snapshot;
} bcm_dtc_t;
typedef struct {
    bool seen;
    uint8_t counter;
    uint32_t last_ms;
} bcm_fresh_t;
typedef struct {
    bcm_request_t request;
    bcm_output_t output;
    bcm_fresh_t channel[BCM_CHANNELS];
    bcm_dtc_t dtc[BCM_DTC_COUNT];
    uint32_t now, blink_at, lock_at, wiper_at, lin_at, last_tick, motion_at;
    uint32_t accepted, rejected, missed, nvm_revision;
    uint16_t ambient_raw;
    uint8_t last_lock_token, bad_adc, default_brightness, default_interval;
    bool blink, local_hazard, lin_seen, bus_off, scheduler_fault, output_fault;
    bool lock_seen, window_stalled;
    uint8_t motion_position, motion_direction;
    bool nvm_fault, dirty, nvm_loaded;
} bcm_t;
uint8_t bcm_crc8(const uint8_t *data, size_t size);
uint32_t bcm_crc32(const uint8_t *data, size_t size);
void bcm_init(bcm_t *b, uint32_t now);
bool bcm_trial_ready(const bcm_t *b, uint32_t completed_jobs);
bool bcm_receive(bcm_t *b, uint32_t id, const uint8_t *data, size_t length, uint32_t now);
void bcm_key(bcm_t *b, unsigned key);
void bcm_lin_feedback(bcm_t *b, uint8_t position, bool moving, bool simulated, uint32_t now);
void bcm_tick(bcm_t *b, uint32_t now, uint16_t ambient, bool adc_valid);
void bcm_status(const bcm_t *b, unsigned index, uint8_t counter, uint8_t frame[8]);
bool bcm_clear_dtc(bcm_t *b);
void bcm_fault(bcm_t *b, unsigned index, bool active);
void bcm_nv_encode(const bcm_t *b, uint32_t generation, uint8_t record[128]);
bool bcm_nv_decode(bcm_t *b, const uint8_t record[128], uint32_t *generation);
#endif
