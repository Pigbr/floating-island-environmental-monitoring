/*
 * bh1750.h
 *
 *  Created on: Apr 1, 2026
 *      Author: User
 */

#ifndef INC_BH1750_H_
#define INC_BH1750_H_

#include "main.h"

// BH1750 的 8-bit I2C 寫入位址 (ADDR 接 GND，0x23 << 1)
#define BH1750_ADDR 0x46

// 基礎操作函式
void BH1750_Init(I2C_HandleTypeDef *hi2c);
float BH1750_ReadLux(I2C_HandleTypeDef *hi2c);

// rtos task
void vBH1750_Task(void *pvParameters);

#endif /* INC_BH1750_H_ */
