#ifndef TEST_DEVICE_REGISTERS_H
#define TEST_DEVICE_REGISTERS_H
#include <stdint.h>
typedef struct {
    uint32_t PCR[32];
} test_port_t;
typedef struct {
    uint32_t PCCn[1];
} test_pcc_t;
extern test_port_t test_port;
extern test_pcc_t test_pcc;
#define PORTA (&test_port)
#define PCC (&test_pcc)
#define PORT_PCR_MUX(x) ((x) << 8)
#define PORT_PCR_PE_MASK 2U
#define PORT_PCR_PS_MASK 1U
#define PCC_LPI2C0_INDEX 0U
#define PCC_PCCn_PCS(x) ((x) << 24)
#define PCC_PCCn_CGC_MASK (1U << 30)
#endif
