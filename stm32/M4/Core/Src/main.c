/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "dma.h"
#include "i2c.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "wifi.h"
#include "pms7003.h"
#include "rule_engine.h"
#include "bh1750.h"
#include "bme280.h"
#include "pir.h"
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
int _write(int file, char *ptr, int len) {
    for (int i = 0; i < len; i++) {
        ITM_SendChar((*ptr++));
    }
    return len;
}

// 摰??Environmental Guardian Node 閮剖??膩瑼?(摮 Flash 銝???RAM)
// (Old commented OIC-style device profile removed; see docs/td-acoustic-edge-sentinel.json for the WoT TD.)
const char *device_profile_json =
"{"
  "\"device_id\":\"stm32-01\","
  "\"title\":\"Environmental Guardian Node\","
  "\"role\":\"hybrid\","
  "\"functionality_tags\":[\"environmental\",\"security\",\"edge-logic\"],"
  "\"telemetry\":{"
    "\"pms\":{\"topic\":\"/stm32-01/telemetry/pms\",\"unit\":\"ug/m3\",\"description\":\"PM2.5 concentration\"},"
    "\"temperature\":{\"topic\":\"/stm32-01/telemetry/temperature\",\"unit\":\"C\",\"description\":\"Ambient temperature\"},"
    "\"humidity\":{\"topic\":\"/stm32-01/telemetry/humidity\",\"unit\":\"%RH\",\"description\":\"Relative humidity\"},"
    "\"illuminance\":{\"topic\":\"/stm32-01/ptelemetry/illuminance\",\"unit\":\"lux\",\"description\":\"Light intensity\"},"
    "\"motion\":{\"topic\":\"/stm32-01/telemetry/motion\",\"unit\":\"boolean\",\"description\":\"PIR motion detection\"}"
  "},"
  "\"commands\":{"
    "\"trigger_rule\":{"
      "\"topic\":\"/stm32-01/commands/trigger\","
      "\"payload_schema\":{"
        "\"op\":{\"type\":\"string\",\"enum\":[\"add\",\"delete\",\"update\",\"clear_all\"]},"
        "\"rule_id\":{\"type\":\"integer\"},"
        "\"logic\":{\"type\":\"string\",\"enum\":[\"AND\",\"NONE\"]},"
        "\"conditions\":{\"type\":\"array\",\"items\":{\"source\":{\"type\":\"string\"},\"operator\":{\"type\":\"string\"},\"threshold\":{\"type\":\"number\"}}},"
        "\"action\":{\"target_topic\":{\"type\":\"string\"},\"payload\":{\"type\":\"object\"}}"
      "}"
    "}"
  "}"
"}";

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_USART2_UART_Init();
  MX_USART3_UART_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  xESP8266_Mutex = xSemaphoreCreateMutex();
  xAT_Ack_Sem = xSemaphoreCreateBinary();

  pms_queue = xQueueCreate(1, sizeof(PMS7003_Data_t));
  mqtt_rx_queue = xQueueCreate(3, 512);

  if (xESP8266_Mutex == NULL || xAT_Ack_Sem == NULL || mqtt_rx_queue == NULL) {
      printf("FATAL: RTOS Resources Creation Failed!\r\n");
  }

  xTaskCreate(vPMS7003_Task, "PMS_Task", 256, NULL, 1, NULL);
  xTaskCreate(vBH1750_Task, "lum_Task", 256, NULL, 1, NULL);
  xTaskCreate(vBME280_Task, "temp_hum_press_Task", 256, NULL, 1, NULL);

  xTaskCreate(vPIR_Task, "pir_Task", 256, NULL, 2, NULL);
  xTaskCreate(vHeartbeat_Task, "Heartbeat", 256, NULL, 2, NULL);


  xTaskCreate(vRuleEvaluation_Task, "rule_Task", 512, NULL, 3, NULL);
  xTaskCreate(vRuleEngine_Task, "RuleEngine", 2048, NULL, 3, NULL);

  xTaskCreate(vWiFi_Setup_Task, "WiFi_Setup_Task", 1024, NULL, 4, NULL);

  vTaskStartScheduler();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 7;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM7 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM7)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
