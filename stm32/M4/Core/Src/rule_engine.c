/*
 * rule_engine.c
 *
 *  Created on: Apr 1, 2026
 *      Author: User
 */

/* rule_engine.c */
#include "rule_engine.h"
#include "cJSON.h"
#include "wifi.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>


volatile Latency_Timer_t lat_timer = {0};

// 宣告一個全域的規則陣列
Rule_t rule_list[MAX_RULES];

typedef struct {
    float pms;
    float temp;
    float hum;
    float lux;
    float press;
    float pir;
    float audio;   /* 0.0~1.0 from the bird-call CNN */
} SystemState_t;

SystemState_t current_state = {0};


void Print_Latency_Report(void) {
    uint32_t d1 = (lat_timer.t1_pir_task - lat_timer.t0_interrupt) * portTICK_PERIOD_MS;
    uint32_t d2 = (lat_timer.t2_rule_start - lat_timer.t1_pir_task) * portTICK_PERIOD_MS;
    uint32_t d3 = (lat_timer.t3_mqtt_done - lat_timer.t2_rule_start) * portTICK_PERIOD_MS;
    uint32_t total = (lat_timer.t3_mqtt_done - lat_timer.t0_interrupt) * portTICK_PERIOD_MS;

    printf("\r\n--- PIR Full Path Latency Report ---\r\n");
    printf("1. ISR -> PIR Task (Scheduling): %lu ms\r\n", d1);
    printf("2. Task -> Rule Hit (Polling):   %lu ms\r\n", d2);
    printf("3. Rule -> MQTT Done (Network):  %lu ms\r\n", d3);
    printf(">> TOTAL LATENCY:            %lu ms\r\n", total);
    printf("------------------------------------\r\n");
}

void RuleEngine_Init(void) {
    // 開機時把所有規則清空 (rule_id 設為 -1 代表未使用)
    for (int i = 0; i < MAX_RULES; i++) {
    	memset(&rule_list[i], 0, sizeof(Rule_t));
        rule_list[i].rule_id = -1;
        rule_list[i].enabled = false;
    }
}


float GetStateValue(RuleSource_t src) {
    switch(src) {
        case SRC_PMS: return current_state.pms;
        case SRC_TEMP: return current_state.temp;
        case SRC_HUM: return current_state.hum;
        case SRC_LIGHT: return current_state.lux;
        case SRC_PRESS: return current_state.press;
        case SRC_PIR: return current_state.pir;
        case SRC_AUDIO: return current_state.audio;
        default: return 0;
    }
}

/**
 * @brief 負責吃下 mqtt_rx_queue 傳來的 JSON 並更新設定
 */
void RuleEngine_Process_JSON(const char *json_string) {
    cJSON *root = cJSON_Parse(json_string);
    if (root == NULL) {
        printf("Process_JSON error\r\n");
        return;
    }

    cJSON *op = cJSON_GetObjectItem(root, "op");
    if (!cJSON_IsString(op)) {
        printf("lost 'op'\r\n");
        cJSON_Delete(root);
        return;
    }

    // ---------------------------------------------------------
    // 🧠 邏輯 1：清空所有規則 (clear_all) - 這個不需要 rule_id
    // ---------------------------------------------------------
    if (strcmp(op->valuestring, "clear_all") == 0) {
        RuleEngine_Init();
        printf("clear all\r\n");
        cJSON_Delete(root);
        return;
    }

    // 接下來的操作都需要 rule_id
    cJSON *rule_id_obj = cJSON_GetObjectItem(root, "rule_id");
    if (!cJSON_IsNumber(rule_id_obj)) {
        printf("lost 'rule_id'\r\n");
        cJSON_Delete(root);
        return;
    }
    int rule_id = rule_id_obj->valueint;

    // ---------------------------------------------------------
    // 🧠 邏輯 2：新增規則 (add)
    // ---------------------------------------------------------
    if (strcmp(op->valuestring, "add") == 0) {
        int slot = -1;
        // 找空位，或找到相同的 rule_id 直接覆蓋
        for (int i = 0; i < MAX_RULES; i++) {
            if (rule_list[i].rule_id == rule_id || rule_list[i].rule_id == -1) {
                slot = i;
                break;
            }
        }

        if (slot != -1) {
            // 解析 id
            rule_list[slot].rule_id = rule_id;

            // 解析 enabled
            cJSON *enabled = cJSON_GetObjectItem(root, "enabled");
            rule_list[slot].enabled = cJSON_IsTrue(enabled) ? true : false;

            // 解析 logic
            cJSON *logic_obj = cJSON_GetObjectItem(root, "logic");
                        rule_list[slot].logic = LOGIC_NONE;
                        if (logic_obj) {
                            if (strcmp(logic_obj->valuestring, "AND") == 0) rule_list[slot].logic = LOGIC_AND;
                        }



            // 解析 Conditions 陣列
            cJSON *conditions_array = cJSON_GetObjectItem(root, "conditions");
            	if (cJSON_IsArray(conditions_array)) {
            		int count = cJSON_GetArraySize(conditions_array);
                    rule_list[slot].condition_count = (count > MAX_CONDITIONS_PER_RULE) ? MAX_CONDITIONS_PER_RULE : count;

                    for (int i = 0; i < rule_list[slot].condition_count; i++) {
                    	cJSON *cond_item = cJSON_GetArrayItem(conditions_array, i);
                        cJSON *src = cJSON_GetObjectItem(cond_item, "source");
                        cJSON *oper = cJSON_GetObjectItem(cond_item, "operator");
                        cJSON *thresh = cJSON_GetObjectItem(cond_item, "threshold");

                        if (src && strcmp(src->valuestring, "pms") == 0) rule_list[slot].conditions[i].source = SRC_PMS;
                        else if (src && strcmp(src->valuestring, "illuminance") == 0) rule_list[slot].conditions[i].source = SRC_LIGHT;
                        else if (src && strcmp(src->valuestring, "temperature") == 0) rule_list[slot].conditions[i].source = SRC_TEMP;
                        else if (src && strcmp(src->valuestring, "humidity") == 0) rule_list[slot].conditions[i].source = SRC_HUM;
                        else if (src && strcmp(src->valuestring, "pressure") == 0) rule_list[slot].conditions[i].source = SRC_PRESS;
                        else if (src && strcmp(src->valuestring, "motion") == 0) rule_list[slot].conditions[i].source = SRC_PIR;
                        else if (src && strcmp(src->valuestring, "audio_confidence") == 0) rule_list[slot].conditions[i].source = SRC_AUDIO;

                        if (oper && strcmp(oper->valuestring, ">") == 0) rule_list[slot].conditions[i].operator = OP_GREATER;
                        else if (oper && strcmp(oper->valuestring, "<") == 0) rule_list[slot].conditions[i].operator = OP_LESS;
                        else if (oper && strcmp(oper->valuestring, "==") == 0) rule_list[slot].conditions[i].operator = OP_EQUAL;

                        if (thresh) rule_list[slot].conditions[i].threshold = thresh->valuedouble;
                    }
            	}

            // 解析 Action
            cJSON *action = cJSON_GetObjectItem(root, "action");
            if (action) {
                cJSON *topic = cJSON_GetObjectItem(action, "target_topic");
                if (topic) strncpy(rule_list[slot].target_topic, topic->valuestring, sizeof(rule_list[slot].target_topic)-1);

                cJSON *payload_obj = cJSON_GetObjectItem(action, "payload");
                if (payload_obj) {
                    char *payload_str = cJSON_PrintUnformatted(payload_obj);
                    if (payload_str) {
                        strncpy(rule_list[slot].action_payload, payload_str, sizeof(rule_list[slot].action_payload)-1);
                        free(payload_str);
                    }
                }
            }
            printf("add [%d] task\r\n", rule_list[slot].rule_id);
        } else {
            printf("no slot\r\n");
        }
    }

    // ---------------------------------------------------------
    // 🧠 邏輯 3：刪除規則 (delete)
    // ---------------------------------------------------------
    else if (strcmp(op->valuestring, "delete") == 0) {
        bool found = false;
        for (int i = 0; i < MAX_RULES; i++) {
            if (rule_list[i].rule_id == rule_id) {
                rule_list[i].rule_id = -1;      // 設回 -1 代表釋放空間
                rule_list[i].enabled = false;
                found = true;
                printf("delete  id[%d]。\r\n", rule_id);
                break;
            }
        }
        if (!found) printf("not found [%d]。\r\n", rule_id);
    }

    // ---------------------------------------------------------
    // 🧠 邏輯 4：更新規則 (update)
    // ---------------------------------------------------------
    else if (strcmp(op->valuestring, "update") == 0) {
        int slot = -1;
        for (int i = 0; i < MAX_RULES; i++) {
            if (rule_list[i].rule_id == rule_id) {
                slot = i;
                break;
            }
        }

        if (slot != -1) {
            // 選擇性更新：只有 JSON 裡面有傳的欄位，我們才去修改它
            cJSON *enabled = cJSON_GetObjectItem(root, "enabled");
            if (cJSON_IsBool(enabled)) rule_list[slot].enabled = cJSON_IsTrue(enabled);


            cJSON *logic_obj = cJSON_GetObjectItem(root, "logic");
                        rule_list[slot].logic = LOGIC_NONE;
                        if (logic_obj) {
                            if (strcmp(logic_obj->valuestring, "AND") == 0) rule_list[slot].logic = LOGIC_AND;
                        }

            cJSON *conditions_array = cJSON_GetObjectItem(root, "conditions");
            if (cJSON_IsArray(conditions_array)) {
            	int count = cJSON_GetArraySize(conditions_array);
            	rule_list[slot].condition_count = (count > MAX_CONDITIONS_PER_RULE) ? MAX_CONDITIONS_PER_RULE : count;

            		for (int i = 0; i < rule_list[slot].condition_count; i++) {
            				cJSON *cond_item = cJSON_GetArrayItem(conditions_array, i);
                            cJSON *src = cJSON_GetObjectItem(cond_item, "source");
                            cJSON *oper = cJSON_GetObjectItem(cond_item, "operator");
                            cJSON *thresh = cJSON_GetObjectItem(cond_item, "threshold");

                            if (src && strcmp(src->valuestring, "pms") == 0) rule_list[slot].conditions[i].source = SRC_PMS;
                            else if (src && strcmp(src->valuestring, "illuminance") == 0) rule_list[slot].conditions[i].source = SRC_LIGHT;
                            else if (src && strcmp(src->valuestring, "temperature") == 0) rule_list[slot].conditions[i].source = SRC_TEMP;
                            else if (src && strcmp(src->valuestring, "humidity") == 0) rule_list[slot].conditions[i].source = SRC_HUM;
                            else if (src && strcmp(src->valuestring, "pressure") == 0) rule_list[slot].conditions[i].source = SRC_PRESS;
                            else if (src && strcmp(src->valuestring, "motion") == 0) rule_list[slot].conditions[i].source = SRC_PIR;


                            if (oper && strcmp(oper->valuestring, ">") == 0) rule_list[slot].conditions[i].operator = OP_GREATER;
                            else if (oper && strcmp(oper->valuestring, "<") == 0) rule_list[slot].conditions[i].operator = OP_LESS;
                            else if (oper && strcmp(oper->valuestring, "==") == 0) rule_list[slot].conditions[i].operator = OP_EQUAL;

                            if (thresh) rule_list[slot].conditions[i].threshold = thresh->valuedouble;
            		}
            }

            cJSON *action = cJSON_GetObjectItem(root, "action");
            if (action) {

            	cJSON *topic = cJSON_GetObjectItem(action, "target_topic");
            	if (topic) strncpy(rule_list[slot].target_topic, topic->valuestring, sizeof(rule_list[slot].target_topic)-1);

                cJSON *payload_obj = cJSON_GetObjectItem(action, "payload");
                if (payload_obj) {
                    char *payload_str = cJSON_PrintUnformatted(payload_obj);
                    if (payload_str) {
                        strncpy(rule_list[slot].action_payload, payload_str, sizeof(rule_list[slot].action_payload)-1);
                        free(payload_str);
                    }
                }
            }
            printf("task[%d] update\r\n", rule_id);
        } else {
            printf("no task [%d]\r\n", rule_id);
        }
    }
    else {
        printf("unknow op %s\r\n", op->valuestring);
    }

    cJSON_Delete(root); // 釋放記憶體
}
void RuleEngine_UpdateState(RuleSource_t current_source, float current_value){
	//紀錄數值
	switch(current_source) {
	        case SRC_PMS: current_state.pms = current_value; break;
	        case SRC_TEMP: current_state.temp = current_value; break;
	        case SRC_HUM: current_state.hum = current_value; break;
	        case SRC_LIGHT: current_state.lux = current_value; break;
	        case SRC_PRESS: current_state.press = current_value; break;
	        case SRC_PIR: current_state.pir = current_value; break;
	        case SRC_AUDIO: current_state.audio = current_value; break;
	        default: break;
	}
}
/**
 * @brief 感測器數值更新時呼叫此函式，比對所有規則
 */
/* rule_engine.c */
// ... (前面的 include 和變數宣告保留) ...

/**
 * @brief 感測器數值更新時呼叫此函式，比對所有規則
 */
void RuleEngine_Evaluate(void) {

    for (int i = 0; i < MAX_RULES; i++) {
        // 如果規則存在、有啟用，且來源相符
    	if (rule_list[i].rule_id != -1 && rule_list[i].enabled && rule_list[i].condition_count > 0) {

    		bool is_triggered = true;
            bool has_pir_condition = false; // 🌟 新增：用來標記這條規則有沒有用到 PIR

    		for (int j = 0; j < rule_list[i].condition_count; j++) {
    			Condition_t *cond = &rule_list[i].conditions[j];
    			float val = GetStateValue(cond->source); // 從記憶區抓數值

                // 🌟 新增：檢查這條規則是否包含 PIR 條件
                if (cond->source == SRC_PIR) {
                    has_pir_condition = true;
                }

    			bool pass = false;
    			if (cond->operator == OP_GREATER && val > cond->threshold) pass = true;
    			if (cond->operator == OP_LESS && val < cond->threshold) pass = true;
    			if (cond->operator == OP_EQUAL && val == cond->threshold) pass = true;

    			if (!pass) {
    				is_triggered = false; // 只要有一個不符合，AND 就失敗
    			    break;
    			}
    		}

            if (is_triggered && (strlen(rule_list[i].target_topic) > 0 && strlen(rule_list[i].action_payload) > 0)) {

                // 🌟 新增：如果觸發的規則包含 PIR，且時間戳記大於 0，就計算延遲
                if (has_pir_condition) {
                	lat_timer.t2_rule_start = xTaskGetTickCount();


                    // 清零：避免在 PIR 維持 1 的這 1000ms 內，同一次觸發被重複計算
                }

                Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT,
                                  rule_list[i].target_topic,
                                  rule_list[i].action_payload);
                lat_timer.t3_mqtt_done = xTaskGetTickCount();

                Print_Latency_Report();

            }
        }
    }
}


/**
 * @brief RTOS 專屬任務：在背景不斷等待 JSON 飛進來
 */
void vRuleEngine_Task(void *pvParameters) {
    RuleEngine_Init();
    char rx_json[512];

    for(;;) {
        // 從我們在 wifi.c 寫好的 mqtt_rx_queue 拿 JSON
        if (xQueueReceive(mqtt_rx_queue, rx_json, portMAX_DELAY) == pdTRUE) {
            RuleEngine_Process_JSON(rx_json);
            HAL_GPIO_TogglePin(GPIOD, GPIO_PIN_15);
        }
    }
}

TaskHandle_t xRuleEvaluationTaskHandle = NULL;

void vRuleEvaluation_Task(void *pvParameters) {
	xRuleEvaluationTaskHandle = xTaskGetCurrentTaskHandle();
	vTaskDelay(pdMS_TO_TICKS(20000));
    for(;;) {
    	ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));

        RuleEngine_Evaluate();

    }
}
