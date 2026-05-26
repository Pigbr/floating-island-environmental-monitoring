/*
 * wifi.h
 *
 *  Created on: Mar 30, 2026
 *      Author: User
 */

#ifndef INC_WIFI_H_
#define INC_WIFI_H_

#include "main.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "queue.h"
#include "secrets.h"   /* WIFI_SSID, WIFI_PASSWORD, MQTT_BROKER_IP, MQTT_BROKER_PORT.
                          Copy Core/Inc/secrets.h.example to secrets.h and fill in
                          your own values before building. */

// 全域 RTOS 資源
extern SemaphoreHandle_t xESP8266_Mutex;
extern SemaphoreHandle_t xAT_Ack_Sem;
extern QueueHandle_t mqtt_rx_queue;

// 函式原型
void WiFi_Init(const char* ssid, const char* password);
void MQTT_Connect_TCP(const char* broker_ip, int port);
void MQTT_Send_Connect_Packet(void);
void Safe_MQTT_Publish(const char* ip, int port, const char* topic, const char* payload);
void MQTT_Subscribe(void);

// 🌟 注意這裡改為 uint8_t 回傳值
uint8_t Send_AT_Command(char *cmd, uint32_t timeout_ms);

void MQTT_Reconnect(void);
uint8_t MQTT_Ping(void);

// 任務
void vWiFi_Setup_Task(void *pvParameters);

void vHeartbeat_Task(void *pvParameters);

void vMQTT_KeepAlive_Task(void *pvParameters);

#endif /* INC_WIFI_H_ */
