/*
 * pms7003.c
 *
 *  Created on: Mar 30, 2026
 *      Author: User
 */
#include "pms7003.h"
#include "wifi.h"
#include "usart.h"
#include "rule_engine.h"
#include <stdio.h>

// ?? 霈摰儔 (?撖阡?)
extern UART_HandleTypeDef huart3;
uint8_t pms_raw_byte;
uint8_t pms_buf[32];
uint8_t pms_idx = 0;
PMS7003_Data_t current_pms_data;

// ?? 摰儔??撖阡? (??? NULL)
QueueHandle_t pms_queue = NULL;

void PMS7003_Init(void) {
    /* ?? ?脫迫??撱箇? Queue */
    if (pms_queue == NULL) {
        pms_queue = xQueueCreate(1, sizeof(PMS7003_Data_t));
    }
    // ??蝚砌?甈∩葉?瑟??
    HAL_UART_Receive_IT(&huart3, &pms_raw_byte, 1);
}

// HAL_UART_RxCpltCallback 靽?銝?嚗???頛舀甇?Ⅱ??
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart) {
    if (huart->Instance == USART3) {
        if (pms_idx == 0 && pms_raw_byte != 0x42) pms_idx = 0;
        else if (pms_idx == 1 && pms_raw_byte != 0x4D) pms_idx = 0;
        else pms_buf[pms_idx++] = pms_raw_byte;

        if (pms_idx == 32) {
            uint16_t checksum = 0;
            for (int i = 0; i < 30; i++) checksum += pms_buf[i];
            uint16_t packet_checksum = (pms_buf[30] << 8) | pms_buf[31];

            if (checksum == packet_checksum) {
                current_pms_data.pm1_0 = (pms_buf[10] << 8) | pms_buf[11];
                current_pms_data.pm2_5 = (pms_buf[12] << 8) | pms_buf[13];
                current_pms_data.pm10  = (pms_buf[14] << 8) | pms_buf[15];

                // ?? 敺葉?瑞憓??Queue嚗?摰???FromISR ?
                xQueueOverwriteFromISR(pms_queue, &current_pms_data, NULL);
            }
            pms_idx = 0;
        }
        HAL_UART_Receive_IT(&huart3, &pms_raw_byte, 1);
    }
}

void vPMS7003_Task(void *pvParameters) {
	PMS7003_Init();
	vTaskDelay(pdMS_TO_TICKS(20000));
	char payload[128];
    for (;;) {
        PMS7003_Data_t data;
        if (xQueueReceive(pms_queue, &data, portMAX_DELAY)) {

            HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_12);

        	RuleEngine_UpdateState(SRC_PMS, (float)data.pm2_5);

            snprintf(payload, sizeof(payload), "{\"pms25\":%d}",data.pm2_5);
            Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT,"/stm32-01/properties/pms", payload);

            HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_12);

        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

