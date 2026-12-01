/* 复制到现有STM32F407工程后再编译；本目录不参加S32K构建，不重复开发LVGL。 */
#include "bcm_link.h"
#include "stm32f4xx_hal.h"
extern CAN_HandleTypeDef hcan1;
static bcm_link_t link;
static bool send_can(uint16_t id, const uint8_t data[8]) {
    CAN_TxHeaderTypeDef header = {0};
    uint32_t mailbox;
    if (!HAL_CAN_GetTxMailboxesFreeLevel(&hcan1)) {
        return false;
    }
    header.StdId = id;
    header.IDE = CAN_ID_STD;
    header.RTR = CAN_RTR_DATA;
    header.DLC = 8;
    return HAL_CAN_AddTxMessage(&hcan1, &header, (uint8_t *)data, &mailbox) == HAL_OK;
}
void bcm_screen_init(void) {
    /* 先在CubeMX将CAN1配成500kbit/s并启用接收过滤；避免与另一个节点共用CAN ID。 */
    bcm_link_init(&link, send_can);
    HAL_CAN_Start(&hcan1);
}
void bcm_screen_task(void) {
    CAN_RxHeaderTypeDef header;
    uint8_t data[8];
    uint32_t now = HAL_GetTick();
    /* 将UI事件写到请求结构；不要从CAN中断直接调用LVGL。 */
    bcm_link_tick(&link, now);
    while (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0)) {
        if (HAL_CAN_GetRxMessage(&hcan1, CAN_RX_FIFO0, &header, data) == HAL_OK &&
            header.IDE == CAN_ID_STD && header.RTR == CAN_RTR_DATA && header.DLC == 8) {
            (void)bcm_link_receive(&link, (uint16_t)header.StdId, data, now);
        }
    }
    /* UI可读取link.status；link_online为false时显示离线，不保留误导性的旧状态。
       设置示例：link.ignition=1; link.turn=1; bcm_link_lock(&link,true);
       车窗升：link.window_direction=1; link.window_target=80;
       停止：link.window_direction=0。周期调用本函数，避免长时间阻塞。 */
}
