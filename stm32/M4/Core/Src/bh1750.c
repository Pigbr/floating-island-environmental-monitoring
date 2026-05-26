/*
 * bh1750.c
 *
 *  Created on: Apr 1, 2026
 *      Author: User
 */


#include "bh1750.h"
#include "wifi.h"
#include "rule_engine.h"
#include "i2c.h"       // 蝣箔??賭蝙??hi2c1
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

void BH1750_Init(I2C_HandleTypeDef *hi2c) {
    uint8_t cmd = 0x10; // ???擃圾?漲璅∪?
    HAL_I2C_Master_Transmit(hi2c, BH1750_ADDR, &cmd, 1, HAL_MAX_DELAY);
    vTaskDelay(pdMS_TO_TICKS(200));
}

float BH1750_ReadLux(I2C_HandleTypeDef *hi2c) {
    uint8_t buf[2];
    if (HAL_I2C_Master_Receive(hi2c, BH1750_ADDR, buf, 2, HAL_MAX_DELAY) == HAL_OK) {
        uint16_t val = (buf[0] << 8) | buf[1];
        return (float)val / 1.2f;
    }
    return -1.0f; // 霈?仃??
}

/**
 * @brief BH1750 撠惇?葫隞餃?
 */

void vBH1750_Task(void *pvParameters) {
    // 1. ????皜砍
    BH1750_Init(&hi2c1);

    vTaskDelay(pdMS_TO_TICKS(20000));
    char payload[128];

    for(;;) {
        // 3. 霈???批漲
        float lux = BH1750_ReadLux(&hi2c1);

        if (lux >= 0) {
        	HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_13);

        	RuleEngine_UpdateState(SRC_LIGHT, lux);

            snprintf(payload, sizeof(payload), "{\"illuminance\":%.1f}", lux);
            Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/illuminance", payload);

            HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_13);

        }
        // 6. 瘥?1 蝘???甈?
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
