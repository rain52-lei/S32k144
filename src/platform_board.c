#include "can_pal1.h"
#include "clockMan1.h"
#include "device_registers.h"
#include "flexTimer_pwm1.h"
#include "ftm_common.h"
#include "ftm_pwm_driver.h"
#include "platform.h"
#include "timebase.h"
#include "watchdog_port.h"
#include <string.h>
static ftm_state_t ftm;
static uint8_t debounce[5];
static bool pressed[5];
static uint8_t pending_keys;
extern bool bcm_can_init(void);
static void pin(PORT_Type *port, unsigned index, unsigned mux) {
    port->PCR[index] = PORT_PCR_MUX(mux);
}
bool platform_init(bool boot) {
    const unsigned outputs[] = {2U, 3U, 4U, 5U, 10U, 11U};
    unsigned i;
    if (CLOCK_DRV_Init(&clockMan1_InitConfig0) != STATUS_SUCCESS) {
        return false;
    }
    PCC->PCCn[PCC_PORTA_INDEX] |= PCC_PCCn_CGC_MASK;
    PCC->PCCn[PCC_PORTB_INDEX] |= PCC_PCCn_CGC_MASK;
    PCC->PCCn[PCC_PORTC_INDEX] |= PCC_PCCn_CGC_MASK;
    PCC->PCCn[PCC_PORTD_INDEX] |= PCC_PCCn_CGC_MASK;
    PCC->PCCn[PCC_PORTE_INDEX] |= PCC_PCCn_CGC_MASK;
    /* 板载四路LED均低有效；先写灭灯电平，再配置输出。 */
    PTD->PSOR = (1U << 0) | (1U << 1) | (1U << 15) | (1U << 16);
    for (i = 0; i < 6U; i++) {
        pin(PORTD, outputs[i], 1U);
        PTD->PCOR = 1U << outputs[i];
        PTD->PDDR |= 1U << outputs[i];
    }
    pin(PORTC, 12U, 1U);
    pin(PORTC, 13U, 1U);
    pin(PORTB, 2U, 1U);
    pin(PORTB, 3U, 1U);
    pin(PORTC, 14U, 1U);
    PTC->PDDR &= ~((1U << 12) | (1U << 13) | (1U << 14));
    PTB->PDDR &= ~((1U << 2) | (1U << 3));
    pin(PORTC, 6U, 2U);
    pin(PORTC, 7U, 2U);
    pin(PORTE, 4U, 5U);
    pin(PORTE, 5U, 5U);
    pin(PORTA, 6U, 0U);
    if (timebase_init() != STATUS_SUCCESS || !watchdog_port_init()) {
        return false;
    }
    if (!bcm_can_init()) {
        return false;
    }
    if (!boot) {
        pin(PORTD, 15U, 2U);
        pin(PORTD, 16U, 2U);
        pin(PORTD, 0U, 2U);
        pin(PORTD, 1U, 2U);
        if (FTM_DRV_Init(INST_FLEXTIMER_PWM1, &flexTimer_pwm1_InitConfig, &ftm) != STATUS_SUCCESS) {
            return false;
        }
        if (FTM_DRV_InitPwm(INST_FLEXTIMER_PWM1, &flexTimer_pwm1_PwmConfig) != STATUS_SUCCESS) {
            return false;
        }
        platform_lin_init();
    }
    return true;
}
unsigned platform_key(void) {
    unsigned i, event = 0U;
    const uint32_t levels[5] = {PTC->PDIR & (1U << 12), PTC->PDIR & (1U << 13),
                                PTB->PDIR & (1U << 2), PTB->PDIR & (1U << 3),
                                PTC->PDIR & (1U << 14)};
    for (i = 0; i < 5U; i++) {
        if (levels[i]) {
            if (debounce[i] < 3U) {
                ++debounce[i];
            }
            if (debounce[i] == 3U && !pressed[i]) {
                pressed[i] = true;
                pending_keys |= (uint8_t)(1U << i);
            }
        } else {
            debounce[i] = 0U;
            pressed[i] = false;
        }
    }
    for (i = 0U; i < 5U; i++) {
        if (pending_keys & (1U << i)) {
            pending_keys &= (uint8_t)~(1U << i);
            event = i + 1U;
            break;
        }
    }
    return event;
}
bool platform_output(const bcm_output_t *o) {
    uint16_t duty[4];
    unsigned i;
    uint32_t set = 0U, clear = 0U;
    bool good = true;
    const bool state[6] = {o->lock, o->unlock, o->up, o->down, o->wiper_low, o->wiper_high};
    const unsigned pins[6] = {2U, 3U, 4U, 5U, 10U, 11U};
    duty[0] = o->left ? 32768U : 0U;
    duty[1] = o->right ? 32768U : 0U;
    duty[2] = o->low ? (uint16_t)((uint32_t)o->brightness * 32768U / 100U) : 0U;
    duty[3] = o->high ? 32768U : 0U;
    for (i = 0; i < 4U; i++) {
        if (FTM_DRV_UpdatePwmChannel(INST_FLEXTIMER_PWM1, (uint8_t)i, FTM_PWM_UPDATE_IN_DUTY_CYCLE,
                                     duty[i], 0U, true) != STATUS_SUCCESS) {
            good = false;
        }
    }
    for (i = 0; i < 6U; i++) {
        if (state[i]) {
            set |= 1U << pins[i];
        } else {
            clear |= 1U << pins[i];
        }
    }
    PTD->PCOR = clear;
    PTD->PSOR = set;
    return good;
}
void platform_shutdown(void) {
    unsigned i;
    (void)FTM_DRV_Deinit(INST_FLEXTIMER_PWM1);
    LPIT0->CLRTEN = 0xFU;
    (void)CAN_Deinit(&can_pal1_instance);
    for (i = 0U; i < 8U; i++) {
        S32_NVIC->ICER[i] = 0xFFFFFFFFU;
        S32_NVIC->ICPR[i] = 0xFFFFFFFFU;
    }
    S32_SysTick->CSR = 0U;
    S32_SCB->ICSR = S32_SCB_ICSR_PENDSTCLR_MASK | S32_SCB_ICSR_PENDSVCLR_MASK;
}
