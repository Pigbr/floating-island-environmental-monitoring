/*
 * bme280.c
 *
 * Created on: Apr 2, 2026
 * Author: User
 */

#include "bme280.h"
#include "wifi.h"
#include "rule_engine.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

static BME280_Calib_t calib;

// 頛?賢?嚗??甇????
static void BME280_ReadCalibration(I2C_HandleTypeDef *hi2c) {
    uint8_t buf[26];
    HAL_I2C_Mem_Read(hi2c, BME280_ADDR, 0x88, 1, buf, 26, 100);
    calib.dig_T1 = (buf[1] << 8) | buf[0];
    calib.dig_T2 = (int16_t)((buf[3] << 8) | buf[2]);
    calib.dig_T3 = (int16_t)((buf[5] << 8) | buf[4]);
    calib.dig_P1 = (buf[7] << 8) | buf[6];
    calib.dig_P2 = (int16_t)((buf[9] << 8) | buf[8]);
    calib.dig_P3 = (int16_t)((buf[11] << 8) | buf[10]);
    calib.dig_P4 = (int16_t)((buf[13] << 8) | buf[12]);
    calib.dig_P5 = (int16_t)((buf[15] << 8) | buf[14]);
    calib.dig_P6 = (int16_t)((buf[17] << 8) | buf[16]);
    calib.dig_P7 = (int16_t)((buf[19] << 8) | buf[18]);
    calib.dig_P8 = (int16_t)((buf[21] << 8) | buf[20]);
    calib.dig_P9 = (int16_t)((buf[23] << 8) | buf[22]);
    HAL_I2C_Mem_Read(hi2c, BME280_ADDR, 0xA1, 1, &calib.dig_H1, 1, 100);
    HAL_I2C_Mem_Read(hi2c, BME280_ADDR, 0xE1, 1, buf, 7, 100);
    calib.dig_H2 = (int16_t)((buf[1] << 8) | buf[0]);
    calib.dig_H3 = buf[2];
    calib.dig_H4 = (int16_t)((buf[3] << 4) | (buf[4] & 0x0F));
    calib.dig_H5 = (int16_t)((buf[5] << 4) | (buf[4] >> 4));
    calib.dig_H6 = (int8_t)buf[6];
}

HAL_StatusTypeDef BME280_Init(I2C_HandleTypeDef *hi2c) {
    uint8_t id;
    HAL_I2C_Mem_Read(hi2c, BME280_ADDR, BME280_REG_ID, 1, &id, 1, 100);
    if (id != 0x60) return HAL_ERROR;

    BME280_ReadCalibration(hi2c);

    uint8_t hum_reg = 0x01; // Humidity oversampling x1
    HAL_I2C_Mem_Write(hi2c, BME280_ADDR, BME280_REG_CTRL_HUM, 1, &hum_reg, 1, 100);

    uint8_t meas_reg = 0x27; // Normal mode, Temp/Press oversampling x1
    HAL_I2C_Mem_Write(hi2c, BME280_ADDR, BME280_REG_CTRL_MEAS, 1, &meas_reg, 1, 100);

    return HAL_OK;
}

// 鋆?瞍?瘜?(靘 Bosch 摰??)
void BME280_ReadRaw(I2C_HandleTypeDef *hi2c, float *temp, float *hum, float *press) {
    uint8_t buf[8];
    HAL_I2C_Mem_Read(hi2c, BME280_ADDR, BME280_REG_DATA, 1, buf, 8, 100);

    int32_t adc_P = (buf[0] << 12) | (buf[1] << 4) | (buf[2] >> 4);
    int32_t adc_T = (buf[3] << 12) | (buf[4] << 4) | (buf[5] >> 4);
    int32_t adc_H = (buf[6] << 8) | buf[7];

    // 皞怠漲鋆?
    int32_t var1t = ((((adc_T >> 3) - ((int32_t)calib.dig_T1 << 1))) * ((int32_t)calib.dig_T2)) >> 11;
    int32_t var2t = (((((adc_T >> 4) - ((int32_t)calib.dig_T1)) * ((adc_T >> 4) - ((int32_t)calib.dig_T1))) >> 12) * ((int32_t)calib.dig_T3)) >> 14;
    calib.t_fine = var1t + var2t;
    *temp = (float)((calib.t_fine * 5 + 128) >> 8) / 100.0f;

    int64_t var1p, var2p, p;
    var1p = ((int64_t)calib.t_fine) - 128000;
    var2p = var1p * var1p * (int64_t)calib.dig_P6;
    var2p = var2p + ((var1p * (int64_t)calib.dig_P5) << 17);
    var2p = var2p + (((int64_t)calib.dig_P4) << 35);
    var1p = ((var1p * var1p * (int64_t)calib.dig_P3) >> 8) + ((var1p * (int64_t)calib.dig_P2) << 12);
    var1p = (((((int64_t)1) << 47) + var1p)) * ((int64_t)calib.dig_P1) >> 33;

    if (var1p == 0) {
        *press = 0; // ?踹??支誑?嗅???STM32 蝖祇??航炊 (HardFault)
    } else {
    	p = 1048576 - adc_P;
        p = (((p << 31) - var2p) * 3125) / var1p;
        var1p = (((int64_t)calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
        var2p = (((int64_t)calib.dig_P8) * p) >> 19;
        p = ((p + var1p + var2p) >> 8) + (((int64_t)calib.dig_P7) << 4);

        // ?蝯撓?粹隞?256.0f (摰?澆?頧?)嚗??支誑 100.0f 撠?Pa 頧撣貉???hPa (?曉?)
        *press = (float)p / 256.0f / 100.0f;
    }

    // 瞈漲鋆?
    int32_t v_x1_u32r = (calib.t_fine - ((int32_t)76800));
    v_x1_u32r = (((((adc_H << 14) - (((int32_t)calib.dig_H4) << 20) - (((int32_t)calib.dig_H5) * v_x1_u32r)) + ((int32_t)16384)) >> 15) * (((((((v_x1_u32r * ((int32_t)calib.dig_H6)) >> 10) * (((v_x1_u32r * ((int32_t)calib.dig_H3)) >> 11) + ((int32_t)32768))) >> 10) + ((int32_t)2097152)) * ((int32_t)calib.dig_H2) + 8192) >> 14));
    v_x1_u32r = (v_x1_u32r - (((((v_x1_u32r >> 15) * (v_x1_u32r >> 15)) >> 7) * ((int32_t)calib.dig_H1)) >> 4));
    v_x1_u32r = (v_x1_u32r < 0 ? 0 : v_x1_u32r);
    v_x1_u32r = (v_x1_u32r > 419430400 ? 419430400 : v_x1_u32r);
    *hum = (float)(v_x1_u32r >> 12) / 1024.0f;
}

/**
 * @brief BME280 撠惇?葫隞餃? (???
 */

void vBME280_Task(void *pvParameters) {

    vTaskDelay(pdMS_TO_TICKS(15000));
    if (BME280_Init(&hi2c1) != HAL_OK) {
        vTaskDelete(NULL);
    }
    char payload[128];

    for(;;) {
        float t, h, p;
        BME280_ReadRaw(&hi2c1, &t, &h, &p);

        // 1. ?湔憭扯?詨?(靘?Rule Evaluation Task 雿輻)
        RuleEngine_UpdateState(SRC_TEMP, t);
        RuleEngine_UpdateState(SRC_HUM, h);
        RuleEngine_UpdateState(SRC_PRESS, p);

        // 2. ?潮 MQTT 靘雯??Dashboard 憿舐內
        HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_14); // 璈 LED 隞?”?喲?

        snprintf(payload, sizeof(payload), "{\"temperature\":%.2f}", t);
        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/temperature", payload);

        snprintf(payload, sizeof(payload), "{\"humidity\":%.2f}", h);
        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/humidity", payload);

        snprintf(payload, sizeof(payload), "{\"pressure\":%.2f}", p);
        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/stm32-01/properties/pressure", payload);

        HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_14);

        // 瘥?3 蝘?唬?甈?
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
