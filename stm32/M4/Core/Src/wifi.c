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
 * @brief 蝮賣?撠?嚗???DMA ?交
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart->Instance == USART2) {
        esp8266_rx_buffer[Size] = '\0';

        // 1. ? JSON 銝 (+IPD)
        char *ipd_ptr = strstr((char*)esp8266_rx_buffer, "+IPD,");
        if (ipd_ptr != NULL) {

            // ??啣???':' ??蝵殷??蝝???韏琿?
            char *colon_ptr = strchr(ipd_ptr, ':');

            if (colon_ptr != NULL) {
                // ?? ?詨?靽格嚗蝙??memchr嚗?血?敺?撠?Size ?摨佗??∟? 0x00
                void *json_start = memchr(colon_ptr, '{', Size);

                if (json_start != NULL && mqtt_rx_queue != NULL) {

                    // ?賢?渲鈭?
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

        // 2. ? AT 蝣箄??誘
        if (strstr((char*)esp8266_rx_buffer, "OK") != NULL ||
            strstr((char*)esp8266_rx_buffer, ">") != NULL ||
            strstr((char*)esp8266_rx_buffer, "SEND OK") != NULL) {

            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(xAT_Ack_Sem, &xHigherPriorityTaskWoken);
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }

        // 3. ?? DMA ?交
        HAL_UARTEx_ReceiveToIdle_DMA(&huart2, esp8266_rx_buffer, RX_BUFFER_SIZE);
        __HAL_DMA_DISABLE_IT(huart2.hdmarx, DMA_IT_HT);
    }
}

/**
 * @brief ?箸??AT ?潮?撣嗆??脣????摰?
 */
uint8_t Send_AT_Command(char *cmd, uint32_t timeout_ms)
{
    // 1. 皜征?縑??
    while(xSemaphoreTake(xAT_Ack_Sem, 0) == pdTRUE);

    // 2. ?脫?頠?憒?銝?蝑???busy嚗撥?嗥?銝銝?
    if (strstr((char*)esp8266_rx_buffer, "busy")) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    __HAL_UART_CLEAR_OREFLAG(&huart2);
    HAL_UART_Transmit(&huart2, (uint8_t*)cmd, strlen(cmd), 500);

    // 3. 蝑?蝮賣?撠?暺漁??
    if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        return 1; // ??
    }

    // 4. 憭望??文?
    if (strstr((char*)esp8266_rx_buffer, "+IPD")) {
        return 1; // 憒??末?嗅?脩垢鞈??? OK嚗?????
    }

    printf("AT Timeout: %s", cmd);
    return 0; // 憭望?
}

void WiFi_Init(const char* ssid, const char* password)
{
    char cmd[128];
    printf("\r\n=== WiFi Setup ===\r\n");

    HAL_UARTEx_ReceiveToIdle_DMA(&huart2, esp8266_rx_buffer, RX_BUFFER_SIZE);
    __HAL_DMA_DISABLE_IT(huart2.hdmarx, DMA_IT_HT);

    // ?? ???嚗???Buffer 銋暹楊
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
//	?舀  heartbeats
	uint8_t mqtt_connect_packet[] = {
	        0x10,                       // 1. Packet Type (Connect)
	        0x5E,                       // 2. Remaining Length (??寞?敺?批捆閮?嚗迨??閮剔? 94 bytes)
	        0x00, 0x04, 'M', 'Q', 'T', 'T', // 3. Protocol Name
	        0x04,                       // 4. Protocol Level (v3.1.1)
	        0x26,                       // 5. Connect Flags (Clean Session + Will Flag + Will QoS1 + Will Retain)
	                                    //    0x26 = 0010 0110 (Will Retain=1, Will QoS=01, Will Flag=1, Clean=1)
	        0x00, 0x3C,                 // 6. Keep Alive (60s)
	        0x00, 0x05, 'S', 'T', 'M', '3', '2', // 7. Client ID (Payload ??)

	        // --- 隞乩???LWT ?批捆 (??Will Flag ??1 ????銝? ---
	        0x00, 0x1C,                 // 8. Will Topic Length (28 bytes)
	        '/', 'd', 'e', 'v', 'i', 'c', 'e', '/', 's', 't', 'm', '3', '2', '-', 'e', 'n', 'v', '-', '0', '0', '1', '/', 's', 't', 'a', 't', 'u', 's',
	        0x00, 0x2E,                 // 9. Will Msg Length (46 bytes)
	        '{', '\"', 'd', 'e', 'v', 'i', 'c', 'e', '_', 'i', 'd', '\"', ':', ' ', '\"', 's', 't', 'm', '3', '2', '-', 'e', 'n', 'v', '-', '0', '0', '1', '\"', ',', ' ', '\"', 's', 't', 'a', 't', 'u', 's', '\"', ':', ' ', '\"', 'o', 'f', 'f', 'l', 'i', 'n', 'e', '\"', '}'
	    };


    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", (int)sizeof(mqtt_connect_packet));

    // ?? ?芣????踹 > ????
    if (Send_AT_Command(cmd, 3000)) {
        xSemaphoreTake(xAT_Ack_Sem, 0);
        HAL_UART_Transmit(&huart2, mqtt_connect_packet, sizeof(mqtt_connect_packet), 500);

        // 蝯?MQTT Broker 憭?暺???閬?CONNACK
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

        // ?? ?湔?脣?嚗Ⅱ摰??> 銝?隞斗??????Payload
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
    // ?? ???颱???MQTT Subscribe 撠?
    // Topic: "/stm32-01/actions/trigger" (?瑕漲 25 Bytes)
    uint8_t sub_packet[] = {
        0x82, 0x1E,             // 0x82: Subscribe ?誘, 0x1E: ?拚??瑕漲 30 Bytes
        0x00, 0x01,             // 撠? ID (?其噶蝯血?1)
        0x00, 0x19,             // 銝駁??瑕漲 (25 Bytes)
        '/', 's', 't', 'm', '3', '2', '-', '0', '1',
        '/', 'a', 'c', 't', 'i', 'o', 'n', 's',
        '/', 't', 'r', 'i', 'g', 'g', 'e', 'r',
        0x00                    // 閬? QoS 0
    };

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", (int)sizeof(sub_packet));

    // ?潮摨血恐??蝑? >
    if (Send_AT_Command(cmd, 3000)) {
        xSemaphoreTake(xAT_Ack_Sem, 0); // 皜征??

        // 撠?甇?? Subscribe 撠????
        HAL_UART_Transmit(&huart2, sub_packet, sizeof(sub_packet), 500);

        // 蝑? ESP8266 ? SEND OK ? Broker ???SUBACK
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

    // 1. 撘瑕???航撌脩?甇餅???TCP ??? (撠梁?? ERROR 銋???)
    Send_AT_Command("AT+CIPCLOSE\r\n", 2000);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 2. ??? TCP ???
    MQTT_Connect_TCP(MQTT_BROKER_IP, MQTT_BROKER_PORT);
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 3. ??潮?MQTT Connect 撠?
    MQTT_Send_Connect_Packet();
    vTaskDelay(pdMS_TO_TICKS(1000));

    // 4. ???嚗?敹??啗??晞?雿?隞歹??血??嗡???Pi5 ?撩?????
    MQTT_Subscribe();
    printf("[!] Reconnect Sequence Completed.\r\n");
}

uint8_t MQTT_Ping(void)
{
    uint8_t ping_packet[] = {0xC0, 0x00}; // PINGREQ 撠?
    char cmd[32];
    uint8_t success = 0;

    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=2\r\n");

    // 蝣箔????> ?內蝚西?
    if (Send_AT_Command(cmd, 3000)) {
        if (strchr((char*)esp8266_rx_buffer, '>') != NULL) {
            xSemaphoreTake(xAT_Ack_Sem, 0);
            HAL_UART_Transmit(&huart2, ping_packet, 2, 500);

            // 蝑? ESP8266 隤?SEND OK
            if (xSemaphoreTake(xAT_Ack_Sem, pdMS_TO_TICKS(3000)) == pdTRUE) {
                success = 1;
                // printf("[MQTT] PINGREQ Sent.\r\n"); // 皜祈岫?隞交??????歲
            }
        }
    }
    return success;
}

void vWiFi_Setup_Task(void *pvParameters)
{
    WiFi_Init(WIFI_SSID, WIFI_PASSWORD);
    vTaskDelay(pdMS_TO_TICKS(2000)); // ?? 蝑? IP 蝛拙?

    MQTT_Connect_TCP(MQTT_BROKER_IP, MQTT_BROKER_PORT);
    vTaskDelay(pdMS_TO_TICKS(1000)); // ?? 蝑? TCP 蝛拙?

    MQTT_Send_Connect_Packet();
    vTaskDelay(pdMS_TO_TICKS(1000)); // ?? 蝑? Broker 蝣箄?

    printf("=== Initializing Device... ===\r\n");
    Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, "/device/registration", device_profile_json);

    printf("=== Subscribing to Actions ===\r\n");
    MQTT_Subscribe();

//    printf("=== Setup Complete! Launching Keep-Alive Task. ===\r\n");
//
//        // ?? ??Setup 隞餃?蝯?????敹歲隞餃? (?芸?蝝隞亥身??Normal)
//    xTaskCreate(vMQTT_KeepAlive_Task, "KeepAlive", 256, NULL, 4, NULL);

    vTaskDelete(NULL);
}


void vHeartbeat_Task(void *pvParameters)
{
    // 蝯?WiFi ???銝暺?????
    vTaskDelay(pdMS_TO_TICKS(15000));

    const char* status_topic = "/device/stm32-env-001/status";
    const char* online_payload = "{\"device_id\": \"stm32-env-001\", \"status\": \"online\"}";

    for(;;)
    {
        // 雿輻雿??砍神憟賜? Safe_MQTT_Publish
        // ?ㄐ??IP ??Port ?臭誑?喳?典?霈??摰儔
        Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT, status_topic, online_payload);

        // 撱園 30 蝘?(30000ms)
        vTaskDelay(pdMS_TO_TICKS(30000));
    }
}

/**
 * @brief MQTT 摰??∩遙??蝬剜?敹歲???蝺???
 */
void vMQTT_KeepAlive_Task(void *pvParameters)
{
    for(;;) {
        // ?望雿? Keep-Alive 閮剔 60 蝘?(0x3C)嚗??? 40 蝘銝甈∪?頝喳??
        vTaskDelay(pdMS_TO_TICKS(40000));

        if (xESP8266_Mutex != NULL) {
            // ??鈭???踹?頝??Sensor ?豢??遙??頠?
            if (xSemaphoreTake(xESP8266_Mutex, pdMS_TO_TICKS(5000)) == pdTRUE) {

                // ?岫?潮?頝喳?
                if (MQTT_Ping() == 0) {
                    // 憒??潮仃??(?航 Wi-Fi ?瑚?嚗? TCP 鋡思撩?頦Ｖ?)
                    printf("\r\n[ERROR] Ping Failed! Triggering Reconnect...\r\n");
                    MQTT_Reconnect();
                }

                xSemaphoreGive(xESP8266_Mutex);
            }
        }
    }
}
