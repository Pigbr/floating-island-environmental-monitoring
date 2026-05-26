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

// ??main.c ??HAL_GPIO_EXTI_Callback 鋆⊿?澆??
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    // ?斗?臭??舀?? PIR ??雿?(?身??PA0)
    if (GPIO_Pin == GPIO_PIN_0)
    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;
        lat_timer.t0_interrupt = xTaskGetTickCountFromISR();

        // ?潮遙??策 PIR ??隞餃?嚗?摰??餃?銝剝?靘?
        if (xPIRTaskHandle != NULL)
        {
            vTaskNotifyGiveFromISR(xPIRTaskHandle, &xHigherPriorityTaskWoken);

            // 憒????遙????湧?嚗??喲脰?銝?????(Context Switch)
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
        // 1. 蝑? PIR 銝剜? (?⊿??憛?銝? CPU)
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);



        lat_timer.t1_pir_task = xTaskGetTickCount();

        RuleEngine_UpdateState(SRC_PIR, 1);
//        snprintf(payload, sizeof(payload), "{\"motion\":true}");
//        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/motion", payload);

        // ?? ?寥脤?嚗神摰???蝡?恍? Rule Task嚗?
        if (xRuleEvaluationTaskHandle != NULL) {
        	xTaskNotifyGive(xRuleEvaluationTaskHandle);
            }

//        vTaskDelay(pdMS_TO_TICKS(200));

        RuleEngine_UpdateState(SRC_PIR, 0);
//        snprintf(payload, sizeof(payload), "{\"motion\":false}");
//        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/motion", payload);

    }
}
