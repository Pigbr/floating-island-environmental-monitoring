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
#include "app_x-cube-ai.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "arm_math.h"
#include "mel_constants.h"
#include "FreeRTOS.h"
#include "task.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define HOP_LENGTH 1000
#define I2S_BUFFER_SIZE 8000

#define N_MFCC 32
#define MAX_TIME_STEPS 32

#define EVENT_HALF_BUFFER (1 << 0)
#define EVENT_FULL_BUFFER (1 << 1)

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2S_HandleTypeDef hi2s2;
DMA_HandleTypeDef hdma_spi2_rx;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
int16_t i2s_rx_buffer[I2S_BUFFER_SIZE];
float ai_input_buffer[HOP_LENGTH];

TaskHandle_t AudioTaskHandle = NULL;


// 存放給 CNN 用的最終圖片 (32 x 32)
float cnn_input_image[N_MFCC][MAX_TIME_STEPS];

// 記錄目前收集到第幾個 Time Step (0 ~ 31)
volatile uint8_t mfcc_frame_index = 0;



arm_rfft_fast_instance_f32 fft_handler;
float fft_buffer[1024];  // 補 0 後的 1024 點音訊
float fft_output[1024];  // FFT 轉換後的複數輸出
float fft_mag[513];      // 513 個頻率 Bin 的能量 (Power Spectrum)
float mel_energies[40];  // 經過 40 組 Mel 濾波器後的能量
float current_mfcc[N_MFCC];

arm_matrix_instance_f32 Mat_Mel;
arm_matrix_instance_f32 Mat_Mag;
arm_matrix_instance_f32 Mat_MelOut;
arm_matrix_instance_f32 Mat_DCT;
arm_matrix_instance_f32 Mat_MFCC_Out;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_I2S2_Init(void);
static void MX_USART2_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
void Compute_MFCC_CMSIS(float *input_frame, float *output_mfcc) {
    // 直接使用全域的 fft_buffer，不佔用 Stack
    for(int i = 0; i < 1000; i++) {
        fft_buffer[i] = input_frame[i] * hanning_window[i];
    }
    // 補零
    memset(&fft_buffer[1000], 0, (1024 - 1000) * sizeof(float));

    // FFT 運算
    arm_rfft_fast_f32(&fft_handler, fft_buffer, fft_output, 0);

    // 能量頻譜計算
    fft_mag[0] = fft_output[0] * fft_output[0];
    fft_mag[512] = fft_output[1] * fft_output[1];
    for(int i = 1; i < 512; i++) {
        fft_mag[i] = (fft_output[2*i] * fft_output[2*i]) + (fft_output[2*i+1] * fft_output[2*i+1]);
    }

    // 矩陣相乘 (Mel Filter)
    arm_mat_mult_f32(&Mat_Mel, &Mat_Mag, &Mat_MelOut);

    // Log 運算
    for(int i = 0; i < 40; i++) {
        if(mel_energies[i] < 1e-10f) mel_energies[i] = 1e-10f;
        mel_energies[i] = 10.0f * log10f(mel_energies[i]);
    }

    // 矩陣相乘 (DCT)
    arm_mat_mult_f32(&Mat_DCT, &Mat_MelOut, &Mat_MFCC_Out);

    // 將全域算的結果拷貝到輸出
    memcpy(output_mfcc, current_mfcc, sizeof(float) * N_MFCC);
}
void HAL_I2S_RxHalfCpltCallback(I2S_HandleTypeDef *hi2s) {
    if (hi2s->Instance == SPI2 && AudioTaskHandle != NULL) {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;

        // 發送通知: 前半段完成
        xTaskNotifyFromISR(AudioTaskHandle, EVENT_HALF_BUFFER, eSetBits, &xHigherPriorityTaskWoken);

        // 請求立即排程切換
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
}

// 改寫: DMA 接收後半段(全滿)完成中斷
void HAL_I2S_RxCpltCallback(I2S_HandleTypeDef *hi2s) {
    if (hi2s->Instance == SPI2 && AudioTaskHandle != NULL) {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;

        // 發送通知: 後半段完成
        xTaskNotifyFromISR(AudioTaskHandle, EVENT_FULL_BUFFER, eSetBits, &xHigherPriorityTaskWoken);

        // 請求立即排程切換
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
}

void Process_Audio_Chunk(int16_t *raw_stereo_data) {
    // ===== 除錯：印出前 4 個 DMA 值 =====
//    char debug[120];
//    sprintf(debug,
//        "[0]=0x%04X [1]=0x%04X [2]=0x%04X [3]=0x%04X\r\n",
//        (uint16_t)raw_stereo_data[0],
//        (uint16_t)raw_stereo_data[1],
//        (uint16_t)raw_stereo_data[4],
//        (uint16_t)raw_stereo_data[5]);
//    HAL_UART_Transmit(&huart2, (uint8_t*)debug, strlen(debug), 10);
    // ========================================

    int sample_count = 0;

    // 1. 數據轉換與正規化 (PCM 32-bit to float)
    // 遍歷當前 DMA 緩衝區的一半
    for (int i = 0; i < (I2S_BUFFER_SIZE / 2); i += 4) {
        // 拼接左聲道數據
        uint16_t high = (uint16_t)raw_stereo_data[i];
        uint16_t low  = (uint16_t)raw_stereo_data[i+1];
        int32_t combined = (int32_t)((high << 16) | low);

        // 轉換為浮點數 (-1.0 to 1.0)
        ai_input_buffer[sample_count] = (float)combined / 2147483648.0f;
        sample_count++;

        // 安全防護：避免緩衝區溢位
        if (sample_count >= HOP_LENGTH) break;
    }

    // 2. 計算 MFCC (使用全域 current_mfcc 避免 Stack 溢位)
    // 傳入全域變數位址，確保運算安全
    Compute_MFCC_CMSIS(ai_input_buffer, current_mfcc);

    // 3. 將特徵存入 CNN 輸入矩陣 (32x32)
    // 增加邊界保護：確保 mfcc_frame_index 絕對不會超過 31
    if (mfcc_frame_index < MAX_TIME_STEPS) {
        for(int j = 0; j < N_MFCC; j++) {
            cnn_input_image[j][mfcc_frame_index] = current_mfcc[j];
        }
        mfcc_frame_index++;
    }

    // 4. 觸發 CNN 推理 (Inference)
    if (mfcc_frame_index >= MAX_TIME_STEPS) {
        // 重置索引，防止下一輪存取越界 (關鍵修復)
        mfcc_frame_index = 0;

        // ===== 除錯：印出第一幀 MFCC =====
//        char dbg[120];
//        sprintf(dbg, "MFCC[0]: %d %d %d %d %d %d %d %d\r\n",
//            (int)(cnn_input_image[0][0]),
//            (int)(cnn_input_image[0][1]),
//            (int)(cnn_input_image[0][2]),
//            (int)(cnn_input_image[0][3]),
//            (int)(cnn_input_image[0][4]),
//            (int)(cnn_input_image[0][5]),
//            (int)(cnn_input_image[0][6]),
//            (int)(cnn_input_image[0][7]));
//        HAL_UART_Transmit(&huart2, (uint8_t*)dbg, strlen(dbg), 10);

        // ===== CNN 推理 =====
        float result = AI_Run_Inference((float*)cnn_input_image, MAX_TIME_STEPS, N_MFCC);

        // 判斷結果並輸出
        char msg[50];
        int pct = (int)(result * 100);
        if (result > 0.5f) {
            sprintf(msg, "BIRD! (%d%%)\r\n", pct);
            HAL_GPIO_WritePin(GPIOD, LD4_Pin, GPIO_PIN_SET);   // 綠燈亮
            HAL_GPIO_WritePin(GPIOD, LD5_Pin, GPIO_PIN_RESET);
        } else {
            sprintf(msg, "noise (%d%%)\r\n", pct);
            HAL_GPIO_WritePin(GPIOD, LD5_Pin, GPIO_PIN_SET);   // 紅燈亮
            HAL_GPIO_WritePin(GPIOD, LD4_Pin, GPIO_PIN_RESET);
        }
        HAL_UART_Transmit(&huart2, (uint8_t*)msg, strlen(msg), 10);
    }
}
// 新增: FreeRTOS 處理音訊的 Task
void AudioProcessTask(void *pvParameters) {
    uint32_t notifiedValue;

    while(1) {
        // 阻塞等待 ISR 發來的通知 (無限期等待 portMAX_DELAY)
        // 收到通知後自動清除旗標 (0xFFFFFFFF)
        if (xTaskNotifyWait(0x00, 0xFFFFFFFF, &notifiedValue, portMAX_DELAY) == pdTRUE) {

            // 判斷是前半段還是後半段準備好，並傳入正確的位址
            if (notifiedValue & EVENT_HALF_BUFFER) {
                Process_Audio_Chunk(&i2s_rx_buffer[0]);
            }
            if (notifiedValue & EVENT_FULL_BUFFER) {
                Process_Audio_Chunk(&i2s_rx_buffer[I2S_BUFFER_SIZE / 2]);
            }
        }
    }
}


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
  MX_I2S2_Init();
  MX_USART2_UART_Init();
  MX_X_CUBE_AI_Init();
  /* USER CODE BEGIN 2 */
  arm_rfft_fast_init_f32(&fft_handler, 1024);

  // 預先連結矩陣，之後運算時直接對應記憶體位址，不用再 init
  arm_mat_init_f32(&Mat_Mel, 40, 513, (float*)mel_matrix);
  arm_mat_init_f32(&Mat_Mag, 513, 1, fft_mag);
  arm_mat_init_f32(&Mat_MelOut, 40, 1, mel_energies);
  arm_mat_init_f32(&Mat_DCT, 32, 40, (float*)dct_matrix);
  arm_mat_init_f32(&Mat_MFCC_Out, 32, 1, current_mfcc);

  xTaskCreate(AudioProcessTask, "AudioTask", 2048, NULL, 4, &AudioTaskHandle);

  // 注意：I2S_DATAFORMAT_24B 時，HAL 內部會將 Size 乘以 2
  // 所以傳入 I2S_BUFFER_SIZE/2，讓 DMA 實際傳輸 I2S_BUFFER_SIZE 個 half-words
  HAL_I2S_Receive_DMA(&hi2s2, (uint16_t *)i2s_rx_buffer, I2S_BUFFER_SIZE / 2);


  char start_msg[] = "Microphone Started!\r\n";
  HAL_UART_Transmit(&huart2, (uint8_t*)start_msg, strlen(start_msg), HAL_MAX_DELAY);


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
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = 2;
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

/**
  * @brief I2S2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2S2_Init(void)
{

  /* USER CODE BEGIN I2S2_Init 0 */

  /* USER CODE END I2S2_Init 0 */

  /* USER CODE BEGIN I2S2_Init 1 */

  /* USER CODE END I2S2_Init 1 */
  hi2s2.Instance = SPI2;
  hi2s2.Init.Mode = I2S_MODE_MASTER_RX;
  hi2s2.Init.Standard = I2S_STANDARD_PHILIPS;
  hi2s2.Init.DataFormat = I2S_DATAFORMAT_24B;
  hi2s2.Init.MCLKOutput = I2S_MCLKOUTPUT_DISABLE;
  hi2s2.Init.AudioFreq = I2S_AUDIOFREQ_16K;
  hi2s2.Init.CPOL = I2S_CPOL_LOW;
  hi2s2.Init.ClockSource = I2S_CLOCK_PLL;
  hi2s2.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_ENABLE;
  if (HAL_I2S_Init(&hi2s2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2S2_Init 2 */

  /* USER CODE END I2S2_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream3_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream3_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream3_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(CS_I2C_SPI_GPIO_Port, CS_I2C_SPI_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(OTG_FS_PowerSwitchOn_GPIO_Port, OTG_FS_PowerSwitchOn_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, LD4_Pin|LD3_Pin|LD5_Pin|LD6_Pin
                          |Audio_RST_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : CS_I2C_SPI_Pin */
  GPIO_InitStruct.Pin = CS_I2C_SPI_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(CS_I2C_SPI_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : OTG_FS_PowerSwitchOn_Pin */
  GPIO_InitStruct.Pin = OTG_FS_PowerSwitchOn_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(OTG_FS_PowerSwitchOn_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : I2S3_WS_Pin */
  GPIO_InitStruct.Pin = I2S3_WS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF6_SPI3;
  HAL_GPIO_Init(I2S3_WS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : SPI1_SCK_Pin SPI1_MISO_Pin SPI1_MOSI_Pin */
  GPIO_InitStruct.Pin = SPI1_SCK_Pin|SPI1_MISO_Pin|SPI1_MOSI_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF5_SPI1;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : BOOT1_Pin */
  GPIO_InitStruct.Pin = BOOT1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(BOOT1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LD4_Pin LD3_Pin LD5_Pin LD6_Pin
                           Audio_RST_Pin */
  GPIO_InitStruct.Pin = LD4_Pin|LD3_Pin|LD5_Pin|LD6_Pin
                          |Audio_RST_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /*Configure GPIO pins : I2S3_MCK_Pin I2S3_SCK_Pin I2S3_SD_Pin */
  GPIO_InitStruct.Pin = I2S3_MCK_Pin|I2S3_SCK_Pin|I2S3_SD_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF6_SPI3;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : VBUS_FS_Pin */
  GPIO_InitStruct.Pin = VBUS_FS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(VBUS_FS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : OTG_FS_ID_Pin OTG_FS_DM_Pin OTG_FS_DP_Pin */
  GPIO_InitStruct.Pin = OTG_FS_ID_Pin|OTG_FS_DM_Pin|OTG_FS_DP_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF10_OTG_FS;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : OTG_FS_OverCurrent_Pin */
  GPIO_InitStruct.Pin = OTG_FS_OverCurrent_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(OTG_FS_OverCurrent_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : Audio_SCL_Pin Audio_SDA_Pin */
  GPIO_InitStruct.Pin = Audio_SCL_Pin|Audio_SDA_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF4_I2C1;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : MEMS_INT2_Pin */
  GPIO_InitStruct.Pin = MEMS_INT2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_EVT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(MEMS_INT2_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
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
