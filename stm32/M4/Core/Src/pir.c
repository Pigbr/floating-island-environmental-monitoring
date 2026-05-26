/*
 * pir.c
 *
 *  Created on: Apr 6, 2026
 *      Author: User
 */

#include "pir.h"
#include "wifi.h"
#include "FreeRTOS.h"
#include "task.h"
#include "rule_engine.h"
#include <stdio.h>

TaskHandle_t xPIRTaskHandle = NULL;

// 在 main.c 的 HAL_GPIO_EXTI_Callback 裡面呼叫這個
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    // 判斷是不是我們接 PIR 的那個腳位 (假設是 PA0)
    if (GPIO_Pin == GPIO_PIN_0)
    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        lat_timer.t0_interrupt = xTaskGetTickCountFromISR();

        // 發送「任務通知」給 PIR 處理任務，讓它從阻塞中醒來
        if (xPIRTaskHandle != NULL)
        {
            vTaskNotifyGiveFromISR(xPIRTaskHandle, &xHigherPriorityTaskWoken);

            // 如果喚醒的任務優先級更高，立即進行上下文切換 (Context Switch)
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }
}



extern TaskHandle_t xRuleEvaluationTaskHandle;

void vPIR_Task(void *pvParameters) {
    xPIRTaskHandle = xTaskGetCurrentTaskHandle();
//    char payload[64];
    vTaskDelay(pdMS_TO_TICKS(15000));

    for(;;) {
        // 1. 等待 PIR 中斷通知 (無限期阻塞，不占 CPU)
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);



        lat_timer.t1_pir_task = xTaskGetTickCount();

        RuleEngine_UpdateState(SRC_PIR, 1);
//        snprintf(payload, sizeof(payload), "{\"motion\":true}");
//        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/motion", payload);

        // 🌟 改進點：寫完狀態，立刻叫醒 Rule Task！
        if (xRuleEvaluationTaskHandle != NULL) {
        	xTaskNotifyGive(xRuleEvaluationTaskHandle);
            }

//        vTaskDelay(pdMS_TO_TICKS(200));

        RuleEngine_UpdateState(SRC_PIR, 0);
//        snprintf(payload, sizeof(payload), "{\"motion\":false}");
//        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/motion", payload);

    }
}
