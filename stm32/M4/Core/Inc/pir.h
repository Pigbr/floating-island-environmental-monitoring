/*
 * pir.h
 *
 *  Created on: Apr 6, 2026
 *      Author: User
 */

#ifndef INC_PIR_H_
#define INC_PIR_H_

#include "main.h"
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin);
void vPIR_Task(void *pvParameters);

#endif /* INC_PIR_H_ */
