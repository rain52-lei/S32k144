/* Python端重启测试使用实际BCM接收函数，不另写一份计数器判定模型。 */
#include "bcm.h"
#include <stdio.h>
int main(void) {
    bcm_t b;
    unsigned long now, id;
    char text[17];
    bcm_init(&b, 0U);
    while (scanf("%lu %lx %16s", &now, &id, text) == 3) {
        uint8_t data[8];
        unsigned i, value;
        bool valid = true;
        for (i = 0U; i < 8U; ++i) {
            if (sscanf(text + i * 2U, "%2x", &value) != 1) {
                valid = false;
                break;
            }
            data[i] = (uint8_t)value;
        }
        if (!valid) {
            return 2;
        }
        {
            bool accepted = bcm_receive(&b, (uint32_t)id, data, 8U, (uint32_t)now);
            printf("%u %u\n", (unsigned)accepted, (unsigned)b.request.ignition);
        }
        fflush(stdout);
    }
    return 0;
}
