/*
 * wifi.c
 *
 * Created on: Mar 30, 2026
 * Author: User
 */

#include "wifi.h"
#include "usart.h"
#include <stdio.h>
#include <string.h>
#include "task.h"

extern const char *device_profile_json;

SemaphoreHandle_t xESP8266_Mutex = NULL;
SemaphoreHandle_t xAT_Ack_Sem = NULL;
QueueHandle_t mqtt_rx_queue = NULL;

#define RX_BUFFER_SIZE 1024
uint8_t esp8266_rx_buffer[RX_BUFFER_SIZE];

/**
 * @brief 總機小姐：處理 DMA 接收
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart->Instance == USART2) {
        esp8266_rx_buffer[Size] = '\0';

        // 1. 攔截 JSON 下發 (+IPD)
        char *ipd_ptr = strstr((char*)esp8266_rx_buffer, "+IPD,");
        if (ipd_ptr != NULL) {

            // 先找到冒號 ':' 的位置，這是純資料的起點
            char *colon_ptr = strchr(ipd_ptr, ':');

            if (colon_ptr != NULL) {
                // 🌟 核心修改：使用 memchr，無腦往後搜尋 Size 的長度，無視 0x00
                void *json_start = memchr(colon_ptr, '{', Size);

                if (json_start != NULL && mqtt_rx_queue != NULL) {

                    // 聽到鈴聲了！
//                    printf("\r\n[MQTT MSG] %.50s...\r\n", (char*)json_start);
                    HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_15);

                    char json_copy[512];
                    strncpy(json_copy, (char*)json_start, sizeof(json_copy)-1);
                    json_copy[sizeof(json_copy)-1] = '\0';

                    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
                    xQueueSendFromISR(mqtt_rx_queue, json_copy, &xHigherPriorityTaskWoken);
                    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
                }
            }
        }

        // 2. 攔截 AT 確認指令
        if (strstr((char*)esp8266_rx_buffer, "OK") != NULL ||
            strstr((char*)esp8266_rx_buffer, ">") != NULL ||
            strstr((char*)esp8266_rx_buffer, "SEND OK") != NULL) {

            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(xAT_Ack_Sem, &xHigherPriorityTaskWoken);
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }

        // 3. 重啟 DMA 接收
        HAL_UARTEx_ReceiveToIdle_DMA(&huart2, esp8266_rx_buffer, RX_BUFFER_SIZE);
        __HAL_DMA_DISABLE_IT(huart2.hdmarx, DMA_IT_HT);
    }
}

/**
 * @brief 智慧型 AT 發送：帶有防呆與成功判定
 */
uint8_t Send_AT_Command(char *cmd, uint32_t timeout_ms)
{
    // 1. 清空舊信號
    while(xSemaphoreTake(xAT_Ack_Sem, 0) == pdTRUE);

    // 2. 防撞車：如果上一筆還在 busy，強制等一下
    if (strstr((char*)esp8266_rx_buffer, "busy")) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    __HAL_UART_CLEAR_OREFLAG(&huart2);
    HAL_UART_Transmit(&huart2, (uint8_t*)cmd, strlen(cmd), 500);

    // 3. 等待總機小姐點亮燈號
    if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        return 1; // 成功
    }

    // 4. 失敗判定
    if (strstr((char*)esp8266_rx_buffer, "+IPD")) {
        return 1; // 如果剛好收到雲端資料蓋掉 OK，視同成功
    }

    printf("AT Timeout: %s", cmd);
    return 0; // 失敗
}

void WiFi_Init(const char* ssid, const char* password)
{
    char cmd[128];
    printf("\r\n=== WiFi Setup ===\r\n");

    HAL_UARTEx_ReceiveToIdle_DMA(&huart2, esp8266_rx_buffer, RX_BUFFER_SIZE);
    __HAL_DMA_DISABLE_IT(huart2.hdmarx, DMA_IT_HT);

    // 🌟 關閉回音，保持 Buffer 乾淨
    Send_AT_Command("ATE0\r\n", 1000);

    Send_AT_Command("AT+CWMODE=1\r\n", 2000);
    snprintf(cmd, sizeof(cmd), "AT+CWJAP=\"%s\",\"%s\"\r\n", ssid, password);
    Send_AT_Command(cmd, 10000);
}

void MQTT_Connect_TCP(const char* broker_ip, int port)
{
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"TCP\",\"%s\",%d\r\n", broker_ip, port);
    Send_AT_Command(cmd, 5000);
}

void MQTT_Send_Connect_Packet(void)
{
//    uint8_t mqtt_connect_packet[] = {
//        0x10, 0x11, 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, 0x02, 0x00, 0x3C,
//        0x00, 0x05, 'S', 'T', 'M', '3', '2'
//    };
//	支援  heartbeats
	uint8_t mqtt_connect_packet[] = {
	        0x10,                       // 1. Packet Type (Connect)
	        0x5E,                       // 2. Remaining Length (需根據後面內容計算，此處假設約 94 bytes)
	        0x00, 0x04, 'M', 'Q', 'T', 'T', // 3. Protocol Name
	        0x04,                       // 4. Protocol Level (v3.1.1)
	        0x26,                       // 5. Connect Flags (Clean Session + Will Flag + Will QoS1 + Will Retain)
	                                    //    0x26 = 0010 0110 (Will Retain=1, Will QoS=01, Will Flag=1, Clean=1)
	        0x00, 0x3C,                 // 6. Keep Alive (60s)
	        0x00, 0x05, 'S', 'T', 'M', '3', '2', // 7. Client ID (Payload 開始)

	        // --- 以下為 LWT 內容 (當 Will Flag 為 1 時必須加上) ---
	        0x00, 0x1C,                 // 8. Will Topic Length (28 bytes)
	        '/', 'd', 'e', 'v', 'i', 'c', 'e', '/', 's', 't', 'm', '3', '2', '-', 'e', 'n', 'v', '-', '0', '0', '1', '/', 's', 't', 'a', 't', 'u', 's',
	        0x00, 0x2E,                 // 9. Will Msg Length (46 bytes)
	        '{', '\"', 'd', 'e', 'v', 'i', 'c', 'e', '_', 'i', 'd', '\"', ':', ' ', '\"', 's', 't', 'm', '3', '2', '-', 'e', 'n', 'v', '-', '0', '0', '1', '\"', ',', ' ', '\"', 's', 't', 'a', 't', 'u', 's', '\"', ':', ' ', '\"', 'o', 'f', 'f', 'l', 'i', 'n', 'e', '\"', '}'
	    };


    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", (int)sizeof(mqtt_connect_packet));

    // 🌟 只有成功拿到 > 才送資料
    if (Send_AT_Command(cmd, 3000)) {
        xSemaphoreTake(xAT_Ack_Sem, 0);
        HAL_UART_Transmit(&huart2, mqtt_connect_packet, sizeof(mqtt_connect_packet), 500);

        // 給 MQTT Broker 多一點時間回覆 CONNACK
        if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(5000)) != pdTRUE) {
            printf("MQTT Connect Wait Timeout!\r\n");
        }
    }
}

void Safe_MQTT_Publish(const char* ip, int port, const char* topic, const char* payload)
{
    if (xESP8266_Mutex == NULL) return;

    if (xSemaphoreTake(xESP8266_Mutex, pdMS_TO_TICKS(10000)) == pdTRUE) {

        uint16_t t_len = strlen(topic);
        uint32_t p_len = strlen(payload);
        uint32_t rem_len = 2 + t_len + p_len;
        char cmd[64];

        uint8_t header[5] = {0x30};
        int pos = 1;
        uint32_t len = rem_len;
        do {
            uint8_t b = len % 128;
            len /= 128;
            if (len > 0) b |= 128;
            header[pos++] = b;
        } while (len > 0);

        snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%lu\r\n", pos + rem_len);

        // 🌟 嚴格防呆：確定拿到 > 且指令成功，才發送 Payload
        if (Send_AT_Command(cmd, 3000)) {
            if (strchr((char*)esp8266_rx_buffer, '>') != NULL) {
                xSemaphoreTake(xAT_Ack_Sem, 0);

                HAL_UART_Transmit(&huart2, header, pos, 100);
                uint8_t tl_bytes[2] = {(uint8_t)(t_len >> 8), (uint8_t)(t_len & 0xFF)};
                HAL_UART_Transmit(&huart2, tl_bytes, 2, 100);
                HAL_UART_Transmit(&huart2, (uint8_t*)topic, t_len, 500);
                HAL_UART_Transmit(&huart2, (uint8_t*)payload, p_len, 2000);

                if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(3000)) != pdTRUE) {
                    printf("Payload Send Timeout!\r\n");
                }
            } else {
                 printf("Missing '>' prompt, aborting publish.\r\n");
            }
        }

        xSemaphoreGive(xESP8266_Mutex);
    }
}

void MQTT_Subscribe(void)
{
    // 🌟 手動刻一個 MQTT Subscribe 封包
    // Topic: "/stm32-01/actions/trigger" (長度 25 Bytes)
    uint8_t sub_packet[] = {
        0x82, 0x1E,             // 0x82: Subscribe 指令, 0x1E: 剩餘長度 30 Bytes
        0x00, 0x01,             // 封包 ID (隨便給個 1)
        0x00, 0x19,             // 主題長度 (25 Bytes)
        '/', 's', 't', 'm', '3', '2', '-', '0', '1',
        '/', 'a', 'c', 't', 'i', 'o', 'n', 's',
        '/', 't', 'r', 'i', 'g', 'g', 'e', 'r',
        0x00                    // 要求 QoS 0
    };

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", (int)sizeof(sub_packet));

    // 發送長度宣告，等待 >
    if (Send_AT_Command(cmd, 3000)) {
        xSemaphoreTake(xAT_Ack_Sem, 0); // 清空燈號

        // 將真正的 Subscribe 封包送出去
        HAL_UART_Transmit(&huart2, sub_packet, sizeof(sub_packet), 500);

        // 等待 ESP8266 回傳 SEND OK 或是 Broker 回傳的 SUBACK
        if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(3000)) != pdTRUE) {
            printf(" Subscribe Packet SEND OK Timeout!\r\n");
        } else {
            printf(" Successfully Subscribed to Actions!\r\n");
        }
    }
}

void MQTT_Reconnect(void)
{
    printf("\r\n[!] Connection Lost! Starting Reconnect Sequence...\r\n");

    // 1. 強制關閉可能已經死掉的 TCP 連線 (就算回傳 ERROR 也沒關係)
    Send_AT_Command("AT+CIPCLOSE\r\n", 2000);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 2. 重新啟動 TCP 連線
    MQTT_Connect_TCP(MQTT_BROKER_IP, MQTT_BROKER_PORT);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 3. 重新發送 MQTT Connect 封包
    MQTT_Send_Connect_Packet();
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 4. 重連後，務必「重新訂閱」動作指令，否則收不到 Pi5 或伺服器的訊息
    MQTT_Subscribe();
    printf("[!] Reconnect Sequence Completed.\r\n");
}

uint8_t MQTT_Ping(void)
{
    uint8_t ping_packet[] = {0xC0, 0x00}; // PINGREQ 封包
    char cmd[32];
    uint8_t success = 0;

    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=2\r\n");

    // 確保有拿到 > 提示符號
    if (Send_AT_Command(cmd, 3000)) {
        if (strchr((char*)esp8266_rx_buffer, '>') != NULL) {
            xSemaphoreTake(xAT_Ack_Sem, 0);
            HAL_UART_Transmit(&huart2, ping_packet, 2, 500);

            // 等待 ESP8266 說 SEND OK
            if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(3000)) == pdTRUE) {
                success = 1;
                // printf("[MQTT] PINGREQ Sent.\r\n"); // 測試時可以打開看有沒有跳
            }
        }
    }
    return success;
}

void vWiFi_Setup_Task(void *pvParameters)
{
    WiFi_Init(WIFI_SSID, WIFI_PASSWORD);
    vTaskDelay(pdMS_TO_TICKS(2000)); // 🌟 等待 IP 穩定

    MQTT_Connect_TCP(MQTT_BROKER_IP, MQTT_BROKER_PORT);
    vTaskDelay(pdMS_TO_TICKS(1000)); // 🌟 等待 TCP 穩定

    MQTT_Send_Connect_Packet();
    vTaskDelay(pdMS_TO_TICKS(1000)); // 🌟 等待 Broker 確認

    printf("=== Initializing Device... ===\r\n");
    Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/device/registration", device_profile_json);

    printf("=== Subscribing to Actions ===\r\n");
    MQTT_Subscribe();

//    printf("=== Setup Complete! Launching Keep-Alive Task. ===\r\n");
//
//        // 🌟 在 Setup 任務結束前，啟動心跳任務 (優先級可以設為 Normal)
//    xTaskCreate(vMQTT_KeepAlive_Task, "KeepAlive", 256, NULL, 4, NULL);

    vTaskDelete(NULL);
}


void vHeartbeat_Task(void *pvParameters)
{
    // 給 WiFi 連線一點啟動時間
    vTaskDelay(pdMS_TO_TICKS(15000));

    const char* status_topic = "/device/stm32-env-001/status";
    const char* online_payload = "{\"device_id\": \"stm32-env-001\", \"status\": \"online\"}";

    for(;;)
    {
        // 使用你原本寫好的 Safe_MQTT_Publish
        // 這裡的 IP 和 Port 可以傳入全域變數或宏定義
        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, status_topic, online_payload);

        // 延遲 30 秒 (30000ms)
        vTaskDelay(pdMS_TO_TICKS(30000));
    }
}

/**
 * @brief MQTT 守門員任務：維持心跳與處理斷線重連
 */
void vMQTT_KeepAlive_Task(void *pvParameters)
{
    for(;;) {
        // 由於你的 Keep-Alive 設為 60 秒 (0x3C)，我們每 40 秒發一次心跳即可
        vTaskDelay(pdMS_TO_TICKS(40000));

        if (xESP8266_Mutex != NULL) {
            // 取得互斥鎖，避免跟發送 Sensor 數據的任務撞車
            if (xSemaphoreTake(xESP8266_Mutex, pdMS_TO_TICKS(5000)) == pdTRUE) {

                // 嘗試發送心跳包
                if (MQTT_Ping() == 0) {
                    // 如果發送失敗 (可能 Wi-Fi 斷了，或 TCP 被伺服器踢了)
                    printf("\r\n[ERROR] Ping Failed! Triggering Reconnect...\r\n");
                    MQTT_Reconnect();
                }

                xSemaphoreGive(xESP8266_Mutex);
            }
        }
    }
}
