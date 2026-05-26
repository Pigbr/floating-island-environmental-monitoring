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

// 摰??銝???閬????
Rule_t rule_list[MAX_RULES];

typedef struct {
    float pms;
    float temp;
    float hum;
    float lux;
    float press;
    float pir;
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
    // ?????????蝛?(rule_id 閮剔 -1 隞?”?芯蝙??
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
        default: return 0;
    }
}

/**
 * @brief 鞎痊?? mqtt_rx_queue ?喃???JSON 銝行?啗身摰?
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
    // ?? ?摩 1嚗?蝛箸?????(clear_all) - ???閬?rule_id
    // ---------------------------------------------------------
    if (strcmp(op->valuestring, "clear_all") == 0) {
        RuleEngine_Init();
        printf("clear all\r\n");
        cJSON_Delete(root);
        return;
    }

    // ?乩?靘????賡?閬?rule_id
    cJSON *rule_id_obj = cJSON_GetObjectItem(root, "rule_id");
    if (!cJSON_IsNumber(rule_id_obj)) {
        printf("lost 'rule_id'\r\n");
        cJSON_Delete(root);
        return;
    }
    int rule_id = rule_id_obj->valueint;

    // ---------------------------------------------------------
    // ?? ?摩 2嚗憓???(add)
    // ---------------------------------------------------------
    if (strcmp(op->valuestring, "add") == 0) {
        int slot = -1;
        // ?曄征雿???啁?? rule_id ?湔閬?
        for (int i = 0; i < MAX_RULES; i++) {
            if (rule_list[i].rule_id == rule_id || rule_list[i].rule_id == -1) {
                slot = i;
                break;
            }
        }

        if (slot != -1) {
            // 閫?? id
            rule_list[slot].rule_id = rule_id;

            // 閫?? enabled
            cJSON *enabled = cJSON_GetObjectItem(root, "enabled");
            rule_list[slot].enabled = cJSON_IsTrue(enabled) ? true : false;

            // 閫?? logic
            cJSON *logic_obj = cJSON_GetObjectItem(root, "logic");
                        rule_list[slot].logic = LOGIC_NONE;
                        if (logic_obj) {
                            if (strcmp(logic_obj->valuestring, "AND") == 0) rule_list[slot].logic = LOGIC_AND;
                        }



            // 閫?? Conditions ???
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

            // 閫?? Action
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
    // ?? ?摩 3嚗?方???(delete)
    // ---------------------------------------------------------
    else if (strcmp(op->valuestring, "delete") == 0) {
        bool found = false;
        for (int i = 0; i < MAX_RULES; i++) {
            if (rule_list[i].rule_id == rule_id) {
                rule_list[i].rule_id = -1;      // 閮剖? -1 隞?”?蝛粹?
                rule_list[i].enabled = false;
                found = true;
                printf("delete  id[%d]?r\n", rule_id);
                break;
            }
        }
        if (!found) printf("not found [%d]?r\n", rule_id);
    }

    // ---------------------------------------------------------
    // ?? ?摩 4嚗?啗???(update)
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
            // ?豢??扳?堆??芣? JSON 鋆⊿???雿????颱耨?孵?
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

    cJSON_Delete(root); // ?閮擃?
}
void RuleEngine_UpdateState(RuleSource_t current_source, float current_value){
	//蝝???
	switch(current_source) {
	        case SRC_PMS: current_state.pms = current_value; break;
	        case SRC_TEMP: current_state.temp = current_value; break;
	        case SRC_HUM: current_state.hum = current_value; break;
	        case SRC_LIGHT: current_state.lux = current_value; break;
	        case SRC_PRESS: current_state.press = current_value; break;
	        case SRC_PIR: current_state.pir = current_value; break;
	        default: break;
	}
}
/**
 * @brief ?葫?冽?潭?唳??澆甇文撘?瘥??????
 */
/* rule_engine.c */
// ... (???include ???詨恐???? ...

/**
 * @brief ?葫?冽?潭?唳??澆甇文撘?瘥??????
 */
void RuleEngine_Evaluate(void) {

    for (int i = 0; i < MAX_RULES; i++) {
        // 憒?閬?摮???嚗?靘??貊泵
    	if (rule_list[i].rule_id != -1 && rule_list[i].enabled && rule_list[i].condition_count > 0) {

    		bool is_triggered = true;
            bool has_pir_condition = false; // ?? ?啣?嚗靘?閮?閬??????PIR

    		for (int j = 0; j < rule_list[i].condition_count; j++) {
    			Condition_t *cond = &rule_list[i].conditions[j];
    			float val = GetStateValue(cond->source); // 敺??嗅????

                // ?? ?啣?嚗炎?仿?閬??臬? PIR 璇辣
                if (cond->source == SRC_PIR) {
                    has_pir_condition = true;
                }

    			bool pass = false;
    			if (cond->operator == OP_GREATER && val > cond->threshold) pass = true;
    			if (cond->operator == OP_LESS && val < cond->threshold) pass = true;
    			if (cond->operator == OP_EQUAL && val == cond->threshold) pass = true;

    			if (!pass) {
    				is_triggered = false; // ?芾?????蝚血?嚗ND 撠勗仃??
    			    break;
    			}
    		}

            if (is_triggered && (strlen(rule_list[i].target_topic) > 0 && strlen(rule_list[i].action_payload) > 0)) {

                // ?? ?啣?嚗??孛?潛?閬?? PIR嚗????唾?憭扳 0嚗停閮?撱園
                if (has_pir_condition) {
                	lat_timer.t2_rule_start = xTaskGetTickCount();


                    // 皜嚗? PIR 蝬剜? 1 ??1000ms ?改???甈∟孛?潸◤??閮?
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
 * @brief RTOS 撠惇隞餃?嚗?銝蝑? JSON 憌脖?
 */
void vRuleEngine_Task(void *pvParameters) {
    RuleEngine_Init();
    char rx_json[512];

    for(;;) {
        // 敺?? wifi.c 撖怠末??mqtt_rx_queue ??JSON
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
