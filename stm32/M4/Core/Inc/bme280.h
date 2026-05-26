/*
 * bme280.h
 *
 * Created on: Apr 4, 2026
 * Author: User
 */

#ifndef INC_BME280_H_
#define INC_BME280_H_

#include "main.h"

// BME280 I2C 位址 (SDO 接 GND 時為 0x76 << 1 = 0xEC)
#define BME280_ADDR 0xEC

// 暫存器定義
#define BME280_REG_ID           0xD0
#define BME280_REG_RESET        0xE0
#define BME280_REG_CTRL_HUM     0xF2
#define BME280_REG_STATUS       0xF3
#define BME280_REG_CTRL_MEAS    0xF4
#define BME280_REG_CONFIG       0xF5
#define BME280_REG_DATA         0xF7

// 校正參數結構體
typedef struct {
    uint16_t dig_T1; int16_t dig_T2; int16_t dig_T3;
    uint16_t dig_P1; int16_t dig_P2; int16_t dig_P3; int16_t dig_P4;
    int16_t dig_P5; int16_t dig_P6; int16_t dig_P7; int16_t dig_P8; int16_t dig_P9;
    uint8_t  dig_H1; int16_t dig_H2; uint8_t  dig_H3; int16_t dig_H4;
    int16_t dig_H5; int8_t  dig_H6;
    int32_t t_fine;
} BME280_Calib_t;

// 基礎函式
HAL_StatusTypeDef BME280_Init(I2C_HandleTypeDef *hi2c);
void BME280_ReadRaw(I2C_HandleTypeDef *hi2c, float *temp, float *hum, float *press);

// RTOS Task
void vBME280_Task(void *pvParameters);

#endif /* INC_BME280_H_ */
