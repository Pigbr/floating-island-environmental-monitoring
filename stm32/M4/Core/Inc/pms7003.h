/*
 * pms7003.h
 *
 *  Created on: Mar 30, 2026
 *      Author: User
 */

#ifndef INC_PMS7003_H_
#define INC_PMS7003_H_

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

typedef struct {
    uint16_t pm1_0;
    uint16_t pm2_5;
    uint16_t pm10;
} PMS7003_Data_t;


extern QueueHandle_t pms_queue;

// 宣告函數
void PMS7003_Init(void);
void vPMS7003_Task(void *pvParameters);

#endif /* INC_PMS7003_H_ */
